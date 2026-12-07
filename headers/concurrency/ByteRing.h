#ifndef __GICAME__CONCURRENCY__BYTERING_H__
#define __GICAME__CONCURRENCY__BYTERING_H__


#include "../common.h"
#include "../configuration.h"
#include "../utils/NotCopyable.h"
#include "../interfaces/IDataExchanger.h"
#include "./IDataExchangerQueueAdapter.h"
#include "./ConcurrencyRole.h"
#include "./WaitResult.h"
#include "./implementation_details/CircularBuffer.h"
#include <atomic>
#include <chrono>
#include <cstring>
#include <utility>


namespace Gicame::Concurrency {

	/**
	 * @brief A byte-wise single producer single consumer ring
	 */
	template <typename WaitPolicy>
	class ByteRing : public IDataExchangerQueueAdapter<ByteRing<WaitPolicy>> {

		NOT_COPYABLE(ByteRing)

	protected:
		Impl::CircularBufferDescriptor* header;
		uint8_t* buffer;
		size_t capacity;
		ipc_size_t cachedHead;
		ipc_size_t cachedTail;
		WaitPolicy waiter;

	protected:
		void waitElemPresent(const size_t dataSize);
		void waitFreeSpace(const size_t dataSize);
		bool waitElemPresent(const size_t dataSize, const std::chrono::milliseconds timeout);
		bool waitFreeSpace(const size_t dataSize, const std::chrono::milliseconds timeout);
		bool waitElemPresent(const size_t dataSize, const std::atomic<bool>& interrupted);
		void writeChunk(const uint8_t* ptr, const size_t chunkSize);
		void readChunk(uint8_t* ptr, const size_t chunkSize);
		ByteRing(WaitPolicy&& waiter_);
		void initRing(
			Impl::CircularBufferDescriptor* header_, uint8_t* buffer_, size_t capacity_,
			ConcurrencyRole cr
		);

	public:
		virtual ~ByteRing() = default;
		void push(const void* data, size_t dataSize);
		void pop(void* outBuffer, size_t dataSize);

		/**
		 * @brief Push all of data, or nothing if the timeout expires first (then return false)
		 *
		 * dataSize must fit in the ring (at most capacity - 1, otherwise it throws): a message
		 * split in chunks could time out halfway and leave the consumer with a truncated one.
		 */
		bool push(const void* data, const size_t dataSize, const std::chrono::milliseconds timeout);

		/**
		 * @brief Pop all of dataSize bytes, or nothing if the timeout expires first (then return
		 *        false). Same size limit as the timed push().
		 */
		bool pop(void* outBuffer, const size_t dataSize, const std::chrono::milliseconds timeout);

		/**
		 * @brief Pop all of dataSize bytes, or nothing if it would have to wait while interrupted
		 *        is true (then return false). Same size limit as the timed pop().
		 *
		 * To interrupt a consumer blocked here, another thread sets interrupted and then calls
		 * wakeConsumer(). Data already in the ring is returned even when interrupted is true.
		 */
		bool pop(void* outBuffer, const size_t dataSize, const std::atomic<bool>& interrupted);

		/**
		 * @brief Wake the consumer blocked in pop() without writing anything
		 *
		 * The interruptible pop() then checks its flag again; any other pop() just waits again.
		 * The wake is sticky: one sent before the consumer starts waiting is not lost.
		 */
		void wakeConsumer();

		size_t size() const noexcept;
		size_t freeSpace() const noexcept;

	};


	/*
	 * Inline implementation
	 */

	template <typename WaitPolicy>
	inline void ByteRing<WaitPolicy>::waitElemPresent(const size_t dataSize) {
		// Consumer view: tail is ours, head comes from the snapshot. A stale snapshot can only
		// under-report how much data is available, because the producer only ever advances head.
		const ipc_size_t t = header->tail.load(std::memory_order_relaxed);
		if (Impl::circularBufferSize(capacity, cachedHead, t) >= dataSize)
			return;

		// cachedHead may be too old or not updated yet
		cachedHead = header->head.load(std::memory_order_acquire);
		while (Impl::circularBufferSize(capacity, cachedHead, t) < dataSize) {
			waiter.waitDataPresent();
			cachedHead = header->head.load(std::memory_order_acquire);
		}
	}

	template <typename WaitPolicy>
	inline void ByteRing<WaitPolicy>::waitFreeSpace(const size_t dataSize) {
		// Producer view: head is ours, tail comes from the snapshot. Symmetrically, a stale snapshot
		// can only under-report the free space.
		const ipc_size_t h = header->head.load(std::memory_order_relaxed);
		if (Impl::circularBufferFreeSpace(capacity, h, cachedTail) >= dataSize)
			return;

		cachedTail = header->tail.load(std::memory_order_acquire);
		while (Impl::circularBufferFreeSpace(capacity, h, cachedTail) < dataSize) {
			waiter.waitDataFree();
			cachedTail = header->tail.load(std::memory_order_acquire);
		}
	}

	template <typename WaitPolicy>
	inline bool ByteRing<WaitPolicy>::waitElemPresent(const size_t dataSize, const std::chrono::milliseconds timeout) {
		const ipc_size_t t = header->tail.load(std::memory_order_relaxed);
		if (Impl::circularBufferSize(capacity, cachedHead, t) >= dataSize)
			return true;

		cachedHead = header->head.load(std::memory_order_acquire);
		if (Impl::circularBufferSize(capacity, cachedHead, t) >= dataSize)
			return true;

		// The clock is read only from here on, never when the data is already there.
		auto now = std::chrono::steady_clock::now();
		const auto deadline = now + timeout;
		while (now < deadline) {
			// Rounded up: a remainder below 1 ms must not become a zero wait spinning on the signal.
			const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - now);
			if (waiter.waitDataPresent(remaining) == WaitResult::FAILED)
				throw RUNTIME_ERROR("Wait for data failed");
			cachedHead = header->head.load(std::memory_order_acquire);
			if (Impl::circularBufferSize(capacity, cachedHead, t) >= dataSize)
				return true;
			now = std::chrono::steady_clock::now();
		}
		return false;
	}

	template <typename WaitPolicy>
	inline bool ByteRing<WaitPolicy>::waitFreeSpace(const size_t dataSize, const std::chrono::milliseconds timeout) {
		const ipc_size_t h = header->head.load(std::memory_order_relaxed);
		if (Impl::circularBufferFreeSpace(capacity, h, cachedTail) >= dataSize)
			return true;

		cachedTail = header->tail.load(std::memory_order_acquire);
		if (Impl::circularBufferFreeSpace(capacity, h, cachedTail) >= dataSize)
			return true;

		// The clock is read only from here on, never when the space is already there.
		auto now = std::chrono::steady_clock::now();
		const auto deadline = now + timeout;
		while (now < deadline) {
			const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - now);
			if (waiter.waitDataFree(remaining) == WaitResult::FAILED)
				throw RUNTIME_ERROR("Wait for free space failed");
			cachedTail = header->tail.load(std::memory_order_acquire);
			if (Impl::circularBufferFreeSpace(capacity, h, cachedTail) >= dataSize)
				return true;
			now = std::chrono::steady_clock::now();
		}
		return false;
	}

	template <typename WaitPolicy>
	inline bool ByteRing<WaitPolicy>::waitElemPresent(const size_t dataSize, const std::atomic<bool>& interrupted) {
		const ipc_size_t t = header->tail.load(std::memory_order_relaxed);
		if (Impl::circularBufferSize(capacity, cachedHead, t) >= dataSize)
			return true;

		cachedHead = header->head.load(std::memory_order_acquire);
		while (Impl::circularBufferSize(capacity, cachedHead, t) < dataSize) {
			// Checked before every wait: wakeConsumer() is sent after the flag is set, so either
			// the flag is seen here or the wait below returns at once and the loop sees it next.
			if (interrupted.load(std::memory_order_acquire))
				return false;
			waiter.waitDataPresent();
			cachedHead = header->head.load(std::memory_order_acquire);
		}
		return true;
	}

	template <typename WaitPolicy>
	inline void ByteRing<WaitPolicy>::writeChunk(const uint8_t* ptr, const size_t chunkSize) {
		// Producer-private index: nobody else writes head, so no ordering is needed to read it.
		const ipc_size_t h = header->head.load(std::memory_order_relaxed);

		// At most one wrap: fill up to the end of the ring, then the remainder from its start.
		const size_t avail = capacity - h;
		const size_t first = (chunkSize < avail) ? chunkSize : avail;

		std::memcpy(buffer + h, ptr, first);
		if (first != chunkSize)
			std::memcpy(buffer, ptr + first, chunkSize - first);

		// h <= capacity - 1 and chunkSize <= capacity - 1, so h + chunkSize < 2 * capacity:
		// a single conditional subtraction does what the modulo used to do.
		size_t nextHead = static_cast<size_t>(h) + chunkSize;
		if (nextHead >= capacity)
			nextHead -= capacity;

		// Release: the bytes written above must be visible to whoever acquires head.
		header->head.store(static_cast<ipc_size_t>(nextHead), std::memory_order_release);

		waiter.signalDataPresent();
	}

	template <typename WaitPolicy>
	inline void ByteRing<WaitPolicy>::readChunk(uint8_t* ptr, const size_t chunkSize) {
		// Consumer-private index: nobody else writes tail, so no ordering is needed to read it.
		const ipc_size_t t = header->tail.load(std::memory_order_relaxed);

		// At most one wrap: drain up to the end of the ring, then the remainder from its start.
		const size_t avail = capacity - t;
		const size_t first = (chunkSize < avail) ? chunkSize : avail;

		std::memcpy(ptr, buffer + t, first);
		if (first != chunkSize)
			std::memcpy(ptr + first, buffer, chunkSize - first);

		// t <= capacity - 1 and chunkSize <= capacity - 1, so t + chunkSize < 2 * capacity:
		// a single conditional subtraction does what the modulo used to do.
		size_t nextTail = static_cast<size_t>(t) + chunkSize;
		if (nextTail >= capacity)
			nextTail -= capacity;

		// Release: the reads above must complete before the producer is told the space is free.
		header->tail.store(static_cast<ipc_size_t>(nextTail), std::memory_order_release);

		waiter.signalDataFree();
	}

	template <typename WaitPolicy>
	ByteRing<WaitPolicy>::ByteRing(WaitPolicy&& waiter_) :
		header(nullptr),
		buffer(nullptr),
		capacity(0u),
		cachedHead(0u),
		cachedTail(0u),
		waiter(std::move(waiter_))
	{}

	template <typename WaitPolicy>
	void ByteRing<WaitPolicy>::initRing(
		Impl::CircularBufferDescriptor* header_, uint8_t* buffer_, size_t capacity_,
		ConcurrencyRole cr
	) {
		constexpr ipc_size_t maxCapacity = ~ipc_size_t(0);
		if (capacity_ > maxCapacity)
			throw RUNTIME_ERROR("Capacity too big");
		if (capacity_ < 2u)
			throw RUNTIME_ERROR("Insufficient capacity");

		header = header_;
		buffer = buffer_;
		capacity = capacity_;

		if (cr == ConcurrencyRole::MASTER) {
			header->head = cachedHead = 0u;
			header->tail = cachedTail = 0u;
		}
		else {
			cachedHead = header->head.load(std::memory_order_acquire);
			cachedTail = header->tail.load(std::memory_order_acquire);
		}
	}

	template <typename WaitPolicy>
	inline void ByteRing<WaitPolicy>::push(const void* data, size_t dataSize) {
		const uint8_t* ptr = static_cast<const uint8_t*>(data);

		while (dataSize) {
			const size_t chunkSize = likely(dataSize < (capacity - 1u)) ? dataSize : (capacity - 1u);
			waitFreeSpace(chunkSize);
			writeChunk(ptr, chunkSize);
			dataSize -= chunkSize;
			ptr = ptr + chunkSize;
		}
	}

	template <typename WaitPolicy>
	inline void ByteRing<WaitPolicy>::pop(void* outBuffer, size_t dataSize) {
		uint8_t* ptr = static_cast<uint8_t*>(outBuffer);

		while (dataSize) {
			const size_t chunkSize = likely(dataSize < (capacity - 1u)) ? dataSize : (capacity - 1u);
			waitElemPresent(chunkSize);
			readChunk(ptr, chunkSize);
			dataSize -= chunkSize;
			ptr += chunkSize;
		}
	}

	template <typename WaitPolicy>
	inline bool ByteRing<WaitPolicy>::push(const void* data, const size_t dataSize, const std::chrono::milliseconds timeout) {
		if (unlikely(dataSize > capacity - 1u))
			throw RUNTIME_ERROR("Data larger than the ring cannot be pushed with a timeout");
		if (dataSize == 0u)
			return true;

		if (!waitFreeSpace(dataSize, timeout))
			return false;
		writeChunk(static_cast<const uint8_t*>(data), dataSize);
		return true;
	}

	template <typename WaitPolicy>
	inline bool ByteRing<WaitPolicy>::pop(void* outBuffer, const size_t dataSize, const std::chrono::milliseconds timeout) {
		if (unlikely(dataSize > capacity - 1u))
			throw RUNTIME_ERROR("Data larger than the ring cannot be popped with a timeout");
		if (dataSize == 0u)
			return true;

		if (!waitElemPresent(dataSize, timeout))
			return false;
		readChunk(static_cast<uint8_t*>(outBuffer), dataSize);
		return true;
	}

	template <typename WaitPolicy>
	inline bool ByteRing<WaitPolicy>::pop(void* outBuffer, const size_t dataSize, const std::atomic<bool>& interrupted) {
		if (unlikely(dataSize > capacity - 1u))
			throw RUNTIME_ERROR("Data larger than the ring cannot be popped interruptibly");
		if (dataSize == 0u)
			return true;

		if (!waitElemPresent(dataSize, interrupted))
			return false;
		readChunk(static_cast<uint8_t*>(outBuffer), dataSize);
		return true;
	}

	template <typename WaitPolicy>
	inline void ByteRing<WaitPolicy>::wakeConsumer() {
		waiter.signalDataPresent();
	}

	template <typename WaitPolicy>
	inline size_t ByteRing<WaitPolicy>::size() const noexcept {
		// Acquire on both: this function is used by producer and consumer alike, and each one
		// has to see the other's index together with the data published before it.
		const ipc_size_t h = header->head.load(std::memory_order_acquire);
		const ipc_size_t t = header->tail.load(std::memory_order_acquire);
		return Impl::circularBufferSize(capacity, h, t);
	}

	template <typename WaitPolicy>
	inline size_t ByteRing<WaitPolicy>::freeSpace() const noexcept {
		// Acquire on both: this function is used by producer and consumer alike, and each one
		// has to see the other's index together with the data published before it.
		const ipc_size_t h = header->head.load(std::memory_order_acquire);
		const ipc_size_t t = header->tail.load(std::memory_order_acquire);
		return Impl::circularBufferFreeSpace(capacity, h, t);
	}

};

#endif
