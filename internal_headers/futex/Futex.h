#ifndef __GICAME__INTERNAL_HEADERS__FUTEX_H__
#define __GICAME__INTERNAL_HEADERS__FUTEX_H__


#include "configuration.h"


#ifdef GICAME_USE_FUTEX


#include <errno.h>
#include <linux/futex.h>
#include <atomic>
#include <chrono>
#include <stdint.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>


namespace Gicame {

	// FWord = Futex Word :)
    // The kernel futex word is always 32 bits wide
    using FWord = uint32_t;

    static inline long int futex(
        FWord* uaddr, int op, FWord val,
        const struct timespec* timeout, FWord* uaddr2, FWord val3
    ) {
        return syscall(SYS_futex, uaddr, op, val, timeout, uaddr2, val3);
    }

    // Acquire the futex pointed to by 'futexp': wait for its value to
    // become 1, and then set the value to 0.
    static inline void fwait(std::atomic<FWord>* futexp) {
        while (true) {
            // Reset at every attempt: a failed compare-exchange overwrites it with the current
            // value, and comparing against 0 would then "acquire" a signal nobody sent.
            FWord one = 1;
            if (futexp->compare_exchange_strong(one, 0))
                return;

            const long int s = futex(reinterpret_cast<FWord*>(futexp), FUTEX_WAIT, 0, NULL, NULL, 0);
            // EAGAIN: the word changed before sleeping; EINTR: a signal handler ran. Retry both.
            if (s == -1 && errno != EAGAIN && errno != EINTR)
                throw RUNTIME_ERROR("futex failed");
        }
    }

    // As fwait(), giving up after timeout. Return false when the timeout expires.
    static inline bool fwaitFor(std::atomic<FWord>* futexp, const std::chrono::milliseconds timeout) {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (true) {
            FWord one = 1;
            if (futexp->compare_exchange_strong(one, 0))
                return true;

            const auto remaining = deadline - std::chrono::steady_clock::now();
            if (remaining <= std::chrono::steady_clock::duration::zero())
                return false;
            const long long remainingNs = std::chrono::duration_cast<std::chrono::nanoseconds>(remaining).count();
            struct timespec relativeTimeout;
            relativeTimeout.tv_sec = static_cast<time_t>(remainingNs / 1000000000LL);
            relativeTimeout.tv_nsec = static_cast<long>(remainingNs % 1000000000LL);

            // FUTEX_WAIT measures a relative timeout on CLOCK_MONOTONIC, so changes of the system
            // clock do not affect it. After ETIMEDOUT the loop checks the word once more.
            const long int s = futex(reinterpret_cast<FWord*>(futexp), FUTEX_WAIT, 0, &relativeTimeout, NULL, 0);
            if (s == -1 && errno != EAGAIN && errno != EINTR && errno != ETIMEDOUT)
                throw RUNTIME_ERROR("futex failed");
        }
    }

    // Release the futex pointed to by 'futexp': if the futex currently
    // has the value 0, set its value to 1 and then wake any futex waiters,
    // so that if the peer is blocked in fwait(), it can proceed.
    static inline void fpost(std::atomic<FWord>* futexp) {
        FWord zero = 0;
        if (futexp->compare_exchange_strong(zero, 1)) {
            const long int s = futex(reinterpret_cast<FWord*>(futexp), FUTEX_WAKE, 1, NULL, NULL, 0);
            if (s == -1)
                throw RUNTIME_ERROR("futex failed");
        }
    }

};


#endif


#endif
