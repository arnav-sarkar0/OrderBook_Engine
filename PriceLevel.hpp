#pragma once
#include "Order.hpp"
#include "Types.hpp"
#include <list>

#ifdef USE_POOL_ALLOCATOR
#include "PoolAllocator.hpp"
#endif

class PriceLevel
{
public:
#ifdef USE_POOL_ALLOCATOR
    // Every order that rests at this level is a std::list node allocation;
    // every fill/cancel that removes it is a deallocation. The pool
    // allocator turns most of those into free-list pops instead of real
    // heap traffic. See PoolAllocator.hpp for how/why.
    using OrderList = std::list<Order, PoolAllocator<Order>>;
#else
    using OrderList = std::list<Order>;
#endif

    // Nested so OrderBook.hpp can refer to PriceLevel::Iterator.
    using Iterator = OrderList::iterator;
    using ConstIterator = OrderList::const_iterator;

    explicit PriceLevel(Price price);

    [[nodiscard]] Price price() const noexcept;
    [[nodiscard]] bool empty() const noexcept;
    [[nodiscard]] std::size_t size() const noexcept;

    // Sum of remainingQuantity() across every order resting at this level.
    // O(n) in the number of orders at the level - fine for an occasional
    // FOK feasibility check, not something to call in a hot per-order loop.
    [[nodiscard]] Quantity totalQuantity() const noexcept;

    Iterator addOrder(Order order);
    void removeOrder(Iterator it);

    [[nodiscard]] Order& front() noexcept;
    [[nodiscard]] const Order& front() const noexcept;

private:
    Price price_;
    OrderList orders_;
};
