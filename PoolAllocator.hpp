#pragma once
#include <cstddef>
#include <new>
#include <vector>

// A simple, single-threaded free-list allocator for node-based containers
// (std::list, std::map, etc.) that churn through many same-sized
// allocations/deallocations - exactly the pattern PriceLevel's
// std::list<Order> has: every incoming order that rests is a heap
// allocation, every fill/cancel that removes it is a heap deallocation.
//
// HOW IT WORKS
// When the free list is empty, one big "slab" of BlockSize objects is
// requested from the OS in a single allocation, and each slot in the slab
// is threaded onto an intrusive free list (the unused memory itself stores
// the "next free slot" pointer - no separate bookkeeping structure needed).
// Allocating pops the head of the free list; deallocating pushes back onto
// it. Memory is only ever handed back to the OS when the process ends -
// freed nodes are kept around for the next allocation of the same type,
// so a std::list that adds and removes N orders over its lifetime does
// roughly one real heap allocation per BlockSize orders, not one per order.
//
// This trades a bit of memory footprint (slabs are never released early)
// for a large reduction in allocator/deallocator overhead and, often more
// importantly for tail latency, avoids the OS's own allocator internals
// (locking, coalescing, page faults on growth) on the hot path.
//
// NOT thread-safe: the free list and slab registry are plain static state
// shared by every instance of PoolAllocator<T, BlockSize>. This matches the
// rest of this codebase, which is single-threaded. If you parallelize the
// matching engine later, this allocator needs a mutex (cheapest fix) or a
// per-thread free list (fastest fix) before it's safe to share across
// threads.
template <typename T, std::size_t BlockSize = 1024>
class PoolAllocator
{
    struct FreeNode
    {
        FreeNode* next;
    };

    static_assert(sizeof(T) >= sizeof(FreeNode),
        "PoolAllocator requires sizeof(T) >= sizeof(void*) to store the "
        "free-list link inside unused slots");

public:
    using value_type = T;

    PoolAllocator() noexcept = default;

    // Allocators must be constructible from a PoolAllocator<U, BlockSize>
    // of any other type U - std::list needs this when it rebinds the
    // allocator internally to allocate its own node type instead of T
    // directly. All instantiations for a given BlockSize are effectively
    // stateless (state lives in static members keyed by T), so there's
    // nothing to actually copy here.
    template <typename U>
    PoolAllocator(const PoolAllocator<U, BlockSize>&) noexcept
    {
    }

    template <typename U>
    struct rebind
    {
        using other = PoolAllocator<U, BlockSize>;
    };

    [[nodiscard]] T* allocate(std::size_t n)
    {
        if (n != 1)
        {
            // The pool only optimizes the single-object case (the pattern
            // node-based containers actually use). Bulk requests fall back
            // to the global allocator.
            return static_cast<T*>(::operator new(n * sizeof(T)));
        }

        if (freeList() == nullptr)
        {
            refill();
        }

        FreeNode* node = freeList();
        freeList() = node->next;
        return reinterpret_cast<T*>(node);
    }

    void deallocate(T* p, std::size_t n) noexcept
    {
        if (n != 1)
        {
            ::operator delete(p);
            return;
        }

        auto* node = reinterpret_cast<FreeNode*>(p);
        node->next = freeList();
        freeList() = node;
    }

    // All instances of PoolAllocator<T, BlockSize> share the same static
    // free list, so memory allocated through one instance can always be
    // safely deallocated through another (required for std::list, which
    // copies/moves/swaps its allocator around).
    template <typename U>
    bool operator==(const PoolAllocator<U, BlockSize>&) const noexcept
    {
        return true;
    }

    template <typename U>
    bool operator!=(const PoolAllocator<U, BlockSize>&) const noexcept
    {
        return false;
    }

private:
    static void refill()
    {
        auto* slab = static_cast<std::byte*>(::operator new(BlockSize * sizeof(T)));
        slabs().push_back(slab);

        for (std::size_t i = 0; i < BlockSize; ++i)
        {
            auto* node = reinterpret_cast<FreeNode*>(slab + i * sizeof(T));
            node->next = freeList();
            freeList() = node;
        }
    }

    // Meyers-singleton statics: guarantees the free list and slab registry
    // are initialized exactly once per T/BlockSize, in whatever order
    // static initialization actually happens (unlike a plain
    // `static inline` data member, this has no static-initialization-order
    // concerns across translation units).
    static FreeNode*& freeList()
    {
        static FreeNode* head = nullptr;
        return head;
    }

    static std::vector<std::byte*>& slabs()
    {
        static std::vector<std::byte*> registry;
        return registry;
    }
};
