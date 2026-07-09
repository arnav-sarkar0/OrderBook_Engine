#pragma once
#include <array>
#include <atomic>
#include <cstddef>
#include <optional>

// A bounded, lock-free single-producer/single-consumer (SPSC) ring buffer.
// This is the "LMAX Disruptor"-style building block for decoupling order
// entry (a producer thread accepting incoming orders) from the matching
// engine (a consumer thread that owns the book and processes them one at a
// time) without either side ever taking a lock or blocking the OS
// scheduler.
//
// WHY THIS IS SAFE WITHOUT LOCKS
// There is exactly one producer and exactly one consumer, each touching a
// different atomic index:
//   - the producer only ever WRITES tail_ and READS head_
//   - the consumer only ever WRITES head_ and READS tail_
// Because each index has a single writer, there's no data race on the
// indices themselves - std::atomic here is providing memory ordering
// (making sure the slot contents are visible before the index update that
// publishes them), not mutual exclusion. This is a fundamentally cheaper
// synchronization primitive than a mutex: no kernel involvement, no
// possibility of priority inversion, and (baring cache-line contention) no
// blocking - tryPush()/tryPop() either succeed immediately or report
// "not right now" (full/empty) and return, they never wait.
//
// CAPACITY
// Must be a power of two, so wrap-around is a cheap bitmask (`& mask_`)
// instead of a modulo. Like most ring buffer implementations, one slot is
// always left empty to distinguish "full" from "empty" using only the two
// indices (no separate size counter, which would itself need to be shared
// and synchronized) - so a buffer declared with Capacity N can actually
// hold N-1 items at once.
//
// FALSE SHARING
// head_ and tail_ are each written by a different thread. If they lived on
// the same cache line, every push would force the consumer's core to
// reload a line the producer just wrote (and vice versa) even though the
// two threads aren't logically touching the same data - "false sharing".
// Padding each atomic out to its own cache line (assumed 64 bytes, true on
// effectively all current x86/ARM) avoids that entirely.
template <typename T, std::size_t Capacity>
class SpscRingBuffer
{
    static_assert(Capacity >= 2 && (Capacity & (Capacity - 1)) == 0,
        "Capacity must be a power of two (>= 2) so index wraparound can "
        "use a bitmask instead of a modulo");

public:
    SpscRingBuffer() = default;

    SpscRingBuffer(const SpscRingBuffer&) = delete;
    SpscRingBuffer& operator=(const SpscRingBuffer&) = delete;

    // Producer-side only. Never blocks: returns false immediately if the
    // buffer is full rather than waiting for space.
    [[nodiscard]] bool tryPush(T item)
    {
        const std::size_t currentTail = tail_.load(std::memory_order_relaxed);
        const std::size_t nextTail = (currentTail + 1) & kMask;

        // acquire: must see the consumer's latest head_ before deciding
        // whether there's room, otherwise we could wrongly report "full"
        // (harmless) or, worse, overwrite a slot the consumer hasn't
        // finished reading yet (not harmless).
        if (nextTail == head_.load(std::memory_order_acquire))
        {
            return false; // full
        }

        buffer_[currentTail] = std::move(item);

        // release: publishes both the new tail_ value AND everything
        // written to buffer_[currentTail] above it - the consumer's
        // matching acquire load of tail_ is what guarantees it sees the
        // fully-constructed item, not a partial write.
        tail_.store(nextTail, std::memory_order_release);
        return true;
    }

    // Consumer-side only. Never blocks: returns std::nullopt immediately
    // if the buffer is empty rather than waiting for an item.
    [[nodiscard]] std::optional<T> tryPop()
    {
        const std::size_t currentHead = head_.load(std::memory_order_relaxed);

        if (currentHead == tail_.load(std::memory_order_acquire))
        {
            return std::nullopt; // empty
        }

        std::optional<T> result = std::move(buffer_[currentHead]);
        buffer_[currentHead].reset();

        head_.store((currentHead + 1) & kMask, std::memory_order_release);
        return result;
    }

    // Approximate only - by the time the caller reads the result, the
    // producer and/or consumer may have already changed it. Useful for
    // diagnostics/monitoring, not for correctness decisions.
    [[nodiscard]] std::size_t sizeApprox() const noexcept
    {
        const std::size_t t = tail_.load(std::memory_order_acquire);
        const std::size_t h = head_.load(std::memory_order_acquire);
        return (t - h) & kMask;
    }

    [[nodiscard]] static constexpr std::size_t capacity() noexcept
    {
        return Capacity - 1; // one slot is always kept empty, see above
    }

private:
    static constexpr std::size_t kMask = Capacity - 1;
    static constexpr std::size_t kCacheLineSize = 64;

    // std::optional<T> per slot rather than T directly: this lets the
    // ring buffer hold types like Order that have no default constructor,
    // since std::array<std::optional<T>, N> only needs T to be
    // destructible to default-construct (each slot starts "empty", never
    // constructing a T at all until assigned).
    std::array<std::optional<T>, Capacity> buffer_;

    alignas(kCacheLineSize) std::atomic<std::size_t> tail_{0};
    char padTail_[kCacheLineSize - sizeof(std::atomic<std::size_t>)];

    alignas(kCacheLineSize) std::atomic<std::size_t> head_{0};
    char padHead_[kCacheLineSize - sizeof(std::atomic<std::size_t>)];
};
