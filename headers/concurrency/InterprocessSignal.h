#ifndef __GICAME__CONCURRENCY__INTERPROCESSSIGNAL_H__
#define __GICAME__CONCURRENCY__INTERPROCESSSIGNAL_H__


#include "../common.h"
#include "../configuration.h"
#include "../utils/NotCopyable.h"
#include "./ConcurrencyRole.h"
#include "./WaitResult.h"
#include "../sm/SharedMemory.h"
#include <string>
#include <chrono>
#if defined(GICAME_USE_FUTEX)
#include <atomic>
#endif


namespace Gicame::Concurrency::Impl { struct PosixMutexCV; };


namespace Gicame::Concurrency {

	/*
	 * @brief Interprocess signal.
	 * 
	 * Signaling is sticky
	 * The slave must be constructed after the master constructor has returned: on POSIX the
	 * master initializes the shared state and the slave constructor throws if it is not ready.
	 */
	class InterprocessSignal {

		NOT_COPYABLE(InterprocessSignal)

	private:
#if defined(WINDOWS)
		void* eventHandle;
#elif defined(GICAME_USE_FUTEX)
		Gicame::SharedMemory shmem;
		std::atomic<uint32_t>* futexp;
#else
		Gicame::SharedMemory shmem;
		Impl::PosixMutexCV* sharedData;
#endif

	public:
		GICAME_API InterprocessSignal(const std::string& name, const ConcurrencyRole cr);
		GICAME_API InterprocessSignal(InterprocessSignal&& other);
		GICAME_API ~InterprocessSignal();
		GICAME_API WaitResult wait();

		/**
		 * @brief As wait(), giving up after timeout with TIMEOUT_ELAPSED
		 */
		GICAME_API WaitResult wait(const std::chrono::milliseconds timeout);

		GICAME_API void signal();

	};


	/*
	 * @brief Fake interprocess signal used as stub
	 */
	class StubInterprocessSignal {

		NOT_COPYABLE(StubInterprocessSignal)

	public:
		StubInterprocessSignal(const std::string&, const ConcurrencyRole) noexcept {}
		StubInterprocessSignal(StubInterprocessSignal&&) noexcept {}
		~StubInterprocessSignal() = default;
		WaitResult wait() noexcept { return WaitResult::TIMEOUT_ELAPSED; }
		WaitResult wait(const std::chrono::milliseconds) noexcept { return WaitResult::TIMEOUT_ELAPSED; }
		void signal() noexcept {}

	};

};

#endif
