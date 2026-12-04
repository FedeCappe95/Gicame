#include "sm/SharedMemory.h"
#include "os/ObjectName.h"
#include "utils/Numbers.h"


#ifdef __CYGWIN__
#ifdef __POSIX_VISIBLE
#undef __POSIX_VISIBLE
#endif
#define __POSIX_VISIBLE 200112
#endif

#ifdef WINDOWS
#include <windows.h>
#else
#include <sys/mman.h>
#include <sys/stat.h>        // For mode constants
#include <fcntl.h>           // For O_* constants
#include <unistd.h>
#include <sys/types.h>
#include <errno.h>
#endif
#include "os/ErrorHandling.h"
#include <stdint.h>


#ifdef MSVC
#pragma comment(lib, "user32.lib")
#endif


using namespace Gicame;



SharedMemory::SharedMemory(const std::string& name, const size_t size) :
#ifdef WINDOWS
	name(std::string("Local\\") + name),
	size(size),
	ptr(NULL),
	fileHandle(NULL),
#else
	name(std::string("/") + name),
	size(size),
	ptr(NULL),
#endif
	unlinkOnDestruction(true)
{
	if (!Os::isValidObjectName(name))
		throw RUNTIME_ERROR("invalid shared memory name: " + name);
}

SharedMemory::SharedMemory(SharedMemory&& other) :
	name(other.name),
	size(other.size),
	ptr(other.ptr),
#ifdef WINDOWS
	fileHandle(other.fileHandle),
#endif
	unlinkOnDestruction(other.unlinkOnDestruction)
{
	// The destructor keys off ptr, so clearing it is what makes the source inert.
	other.ptr = NULL;
#ifdef WINDOWS
	other.fileHandle = NULL;
#endif
	other.unlinkOnDestruction = false;
}

SharedMemory::~SharedMemory() {
	if (ptr) {
		close();
		if (unlinkOnDestruction)
			unlink();
	}
}

bool SharedMemory::open(const bool createIfNotExisting) {
	if (ptr)
		throw RUNTIME_ERROR("SharedMemory already open");

#ifdef WINDOWS

	if (createIfNotExisting) {
		const DWORD sizeAsDword = Gicame::Utilities::safeNumericCast<DWORD>(size);
		fileHandle = CreateFileMappingA(
			INVALID_HANDLE_VALUE,    // use paging file
			NULL,                    // default security
			PAGE_READWRITE,          // read/write access
			0,                       // maximum object size (high-order DWORD)
			sizeAsDword,             // maximum object size (low-order DWORD)
			name.c_str()             // name of mapping object
		);
		if (!fileHandle)
			return false;
	}
	else {
		fileHandle = OpenFileMappingA(
			FILE_MAP_ALL_ACCESS,   // read/write access
			FALSE,                 // do not inherit the name
			name.c_str()           // name of mapping object
		);

		if (!fileHandle)
			return false;
	}

	ptr = MapViewOfFile(
		fileHandle,           // handle to map object
		FILE_MAP_ALL_ACCESS,  // read/write permission
		0, 0, size
	);

	if (!ptr) {
		CloseHandle(fileHandle);
		return false;
	}

#else

	const int flags = createIfNotExisting ? (O_CREAT | O_RDWR) : (O_RDWR);
	const int fd = shm_open(name.c_str(), flags, 0666);
	if (unlikely(fd < 0))
		return false;

	// Only the creator sizes the object: an opener with a smaller size would truncate it under
	// the creator, whose accesses past the new end then raise SIGBUS. An opener checks instead
	// that the object is big enough (its size is 0 until the creator has sized it).
	bool sizeOk;
	if (createIfNotExisting) {
		sizeOk = (ftruncate(fd, size) == 0);
#if defined(_POSIX_ADVISORY_INFO) && _POSIX_ADVISORY_INFO > 0
		// ftruncate leaves the object sparse: with the backing storage full, the first write to a
		// page never touched would raise SIGBUS. Reserving every page turns that into an open()
		// failure. Systems that cannot reserve for this kind of object keep the sparse behaviour.
		if (sizeOk) {
			const int reserveError = posix_fallocate(fd, 0, static_cast<off_t>(size));
			sizeOk = (reserveError == 0 || reserveError == EINVAL || reserveError == ENODEV || reserveError == EOPNOTSUPP);
		}
#endif
	}
	else {
		struct stat st;
		sizeOk = (fstat(fd, &st) == 0 && static_cast<size_t>(st.st_size) >= size);
	}

	void* const mapped = sizeOk ? mmap(0, size, PROT_WRITE | PROT_READ, MAP_SHARED, fd, 0) : MAP_FAILED;

	// The mapping keeps the object alive: the descriptor is no longer needed.
	::close(fd);

	// Failures never unlink the name: it may belong to another process.
	if (unlikely(mapped == MAP_FAILED))
		return false;

	ptr = mapped;

#endif

	return true;
}

void SharedMemory::close() {
	if (!ptr)
		throw RUNTIME_ERROR("SharedMemory not created or opened");

#ifdef WINDOWS
	UnmapViewOfFile(ptr);
	CloseHandle(fileHandle);
	fileHandle = NULL;
#else
	munmap(ptr, size);
#endif

	ptr = NULL;
}

void SharedMemory::unlink() {
	if (ptr)
		close();

	// Windows has no name to remove: the object goes away with its last handle.
#ifndef WINDOWS
	shm_unlink(name.c_str());
#endif
}

void SharedMemory::setUnlinkOnDestruction(bool uod) {
	unlinkOnDestruction = uod;
}

// One read per page maps every page in this process. A read is enough: these mappings are
// shared, with no copy-on-write, so a later write does not fault again. Writing instead would
// corrupt the data of a peer already using the memory.
static void touchEveryPage(const void* ptr, const size_t size) {
#ifdef WINDOWS
	SYSTEM_INFO systemInfo;
	GetSystemInfo(&systemInfo);
	const size_t pageSize = systemInfo.dwPageSize;
#else
	const size_t pageSize = static_cast<size_t>(sysconf(_SC_PAGESIZE));
#endif
	const volatile uint8_t* const bytes = static_cast<const volatile uint8_t*>(ptr);
	for (size_t offset = 0; offset < size; offset += pageSize)
		(void)bytes[offset];
	if (size > 0u)
		(void)bytes[size - 1u];
}

void SharedMemory::prefault() {
	if (!ptr)
		throw RUNTIME_ERROR("SharedMemory not created or opened");

#if defined(MADV_POPULATE_WRITE)
	// Linux 5.14+: one call, ready for writing, and errors are reported. Older kernels answer
	// EINVAL and fall back to touching the pages.
	if (madvise(ptr, size, MADV_POPULATE_WRITE) == 0)
		return;
	if (errno != EINVAL)
		throw RUNTIME_ERROR("madvise(MADV_POPULATE_WRITE) failed: " + Error::getLastErrorAsString());
#endif

	touchEveryPage(ptr, size);
}

bool SharedMemory::lockMemory() {
	if (!ptr)
		throw RUNTIME_ERROR("SharedMemory not created or opened");

#ifdef WINDOWS
	return VirtualLock(ptr, size) != 0;
#else
	return mlock(ptr, size) == 0;
#endif
}
