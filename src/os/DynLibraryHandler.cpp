#include "os/DynLibraryHandler.h"
#ifdef WINDOWS
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#else
#include <dlfcn.h>
#endif


using namespace Gicame::Os;


// A path with a directory is made absolute and canonical, so that the in-process check and the
// load or open agree on one file. A bare name is left alone: the system searches its own
// directories for it.
static std::filesystem::path resolveLibPath(const std::filesystem::path& libPath) {
	return libPath.has_parent_path()
		? std::filesystem::weakly_canonical(std::filesystem::absolute(libPath))
		: libPath;
}

static bool isResolvedInProcess(const std::filesystem::path& resolvedPath) {
#ifdef WINDOWS
	// Matches the loaded modules by file name, or by full path when one is given
	return GetModuleHandleW(resolvedPath.wstring().c_str()) != nullptr;
#else
	void* const handle = dlopen(resolvedPath.string().c_str(), RTLD_NOW | RTLD_NOLOAD);
	if (handle == nullptr)
		return false;
	dlclose(handle);  // RTLD_NOLOAD takes a reference all the same
	return true;
#endif
}


void DynLibraryHandler::xLibraryNotLoaded() {
	throw RUNTIME_ERROR("Library not loaded");
}

void DynLibraryHandler::unload() noexcept
{
	if (nativeHandle == nullptr)
		return;

	// A library attached with open() belongs to whoever loaded it: it is only let go.
	if (owned) {
#ifdef WINDOWS
		FreeLibrary(reinterpret_cast<HINSTANCE>(nativeHandle));
#else
		dlclose(nativeHandle);
#endif
	}
	nativeHandle = nullptr;
	owned = false;
}

DynLibraryHandler::DynLibraryHandler() noexcept :
	nativeHandle(nullptr),
	unloadOnDestruction(false),
	owned(false)
{}

DynLibraryHandler::DynLibraryHandler(DynLibraryHandler&& other) noexcept :
	nativeHandle(other.nativeHandle),
	unloadOnDestruction(other.unloadOnDestruction),
	owned(other.owned)
{
	// The destructor keys off nativeHandle, so clearing it is what makes the source inert.
	other.nativeHandle = nullptr;
}

DynLibraryHandler& DynLibraryHandler::operator=(DynLibraryHandler&& other) noexcept {
	if (this != &other) {
		// The library held so far is let go as the destructor would do.
		if (unloadOnDestruction && isLoaded())
			unload();
		nativeHandle = other.nativeHandle;
		unloadOnDestruction = other.unloadOnDestruction;
		owned = other.owned;
		other.nativeHandle = nullptr;
	}
	return *this;
}

DynLibraryHandler::~DynLibraryHandler() {
	if (unloadOnDestruction && isLoaded())
		unload();
}

bool DynLibraryHandler::load(const std::filesystem::path& libPath)
{
	if (isLoaded())
		throw RUNTIME_ERROR("Library already loaded");

	const std::filesystem::path resolvedPath = resolveLibPath(libPath);

	// A library already in the process belongs to whoever loaded it: loading it again would only
	// add a reference, and this handler would not really own it.
	if (isResolvedInProcess(resolvedPath))
		throw RUNTIME_ERROR("Library already in the process, attach to it with open(): " + resolvedPath.string());

#ifdef WINDOWS
	HINSTANCE libHandle = LoadLibraryW(resolvedPath.wstring().c_str());
#else
	void* libHandle = dlopen(resolvedPath.string().c_str(), RTLD_NOW);
#endif

	if (!libHandle)
		return false;
	
	nativeHandle = libHandle;
	owned = true;
	return true;
}

bool DynLibraryHandler::open(const std::string& libName)
{
	if (isLoaded())
		throw RUNTIME_ERROR("Library already loaded");

	const std::filesystem::path resolvedPath = resolveLibPath(libName);

	// Pinned, so that whoever loaded it cannot unload it while this handle and the symbols taken
	// from it are in use.
#ifdef WINDOWS
	HMODULE libHandle = nullptr;
	if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN, resolvedPath.wstring().c_str(), &libHandle))
		return false;
#else
	void* const libHandle = dlopen(resolvedPath.string().c_str(), RTLD_NOW | RTLD_NOLOAD | RTLD_NODELETE);
	if (libHandle == nullptr)
		return false;
#endif

	nativeHandle = libHandle;
	owned = false;
	return true;
}

bool DynLibraryHandler::isInProcess(const std::filesystem::path& libPath) {
	return isResolvedInProcess(resolveLibPath(libPath));
}

bool DynLibraryHandler::isLoaded() const noexcept {
	return nativeHandle != nullptr;
}

void* DynLibraryHandler::getSymbolAddress(const char* symbolName) {
	if (!nativeHandle)
		xLibraryNotLoaded();

#ifdef WINDOWS
	return GetProcAddress(reinterpret_cast<HINSTANCE>(nativeHandle), symbolName);
#else
	return dlsym(nativeHandle, symbolName);
#endif
}

void DynLibraryHandler::setUnloadOnDestruction(bool uod) noexcept {
	unloadOnDestruction = uod;
}
