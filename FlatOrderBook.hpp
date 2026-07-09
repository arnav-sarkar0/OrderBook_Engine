#pragma once
#include "PriceLevel.hpp"
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

// An alternative to OrderBook that stores price levels in flat arrays
// indexed by integer "tick" (price / tickSize, rounded) instead of a
// std::map<Price, PriceLevel>. This is the classic "price-level array"
// design used when the tradable price range is bounded and levels are
// reasonably dense (e.g. a single equity/future during a trading session).
//
// TRADE-OFFS VS OrderBook (std::map-based) - read this before assuming
// "array = always faster":
//
//   Add order:        O(1) amortized (array index + occasional grow/rebase)
//                      vs O(log n) for std::map's tree insert.
//
//   Best bid/ask read: O(1) - a cached index - vs O(1) for std::map too
//                      (map keeps begin()/rbegin() cheap already), so no
//                      win here.
//
//   Remove the BEST level: O(k) where k = number of contiguous EMPTY tick
//                      slots between the removed level and the next
//                      occupied one, since the array has to be walked one
//                      slot at a time looking for the next occupied level.
//                      std::map does this in O(log n) regardless of
//                      sparsity. If your book is dense (ticks close
//                      together, few gaps) k is usually tiny and the array
//                      wins easily. If your book is sparse (orders spread
//                      across a wide price range with big gaps - e.g. an
//                      illiquid instrument, or a benchmark with a wide
//                      random price distribution) k can become large and
//                      the array can lose to the map.
//
//   availableToMatch (FOK feasibility, Market with no limit): same
//                      sparsity caveat as above, and notably a Market
//                      order (no price limit) with a FlatOrderBook has to
//                      walk every slot to the end of the allocated range -
//                      this is the one place the array design is
//                      genuinely worse in the general case, not just in a
//                      sparse-book edge case. std::map's version instead
//                      just iterates real levels, however many exist.
//
//   Memory: the array pre-allocates slots across the whole touched price
//   range, including empty ones - std::map only pays for levels that
//   actually exist. For a wide price range with few real levels, the array
//   wastes memory; for a narrow, dense range, the overhead is negligible.
//
// Bottom line: this design wins when the instrument's price stays in a
// bounded, reasonably dense range (typical for a single symbol during
// normal trading) - which is exactly the workload this project's
// benchmark generates. It is not a strict upgrade over OrderBook in
// general; which one is faster is a property of the price distribution
// you actually see, and that's worth measuring, not assuming.
class FlatOrderBook
{
public:
    // tickSize defines the granularity prices are rounded to when mapped
    // onto the integer tick axis - e.g. 0.01 for cent-denominated prices.
    explicit FlatOrderBook(double tickSize = 0.01);

    void addOrder(Order order);

    // Marks the order Cancelled and removes it from the book.
    // Throws std::invalid_argument if the id is unknown.
    void cancelOrder(OrderID id);

    // Removes an order from the book WITHOUT touching its status. Used by
    // the matching engine once an order has already been fully filled.
    // Throws std::invalid_argument if the id is unknown.
    void removeOrder(OrderID id);

    [[nodiscard]] Order* findOrder(OrderID id);
    [[nodiscard]] const Order* findOrder(OrderID id) const;

    [[nodiscard]] const PriceLevel* bestBid() const noexcept;
    [[nodiscard]] const PriceLevel* bestAsk() const noexcept;
    [[nodiscard]] PriceLevel* bestBid() noexcept;
    [[nodiscard]] PriceLevel* bestAsk() noexcept;

    [[nodiscard]] bool empty() const noexcept;
    [[nodiscard]] std::size_t size() const noexcept;

    // Same contract as OrderBook::availableToMatch - see the warning in the
    // class comment above about the `hasLimit == false` (Market order)
    // case, which scans the full allocated range on this implementation.
    [[nodiscard]] Quantity availableToMatch(
        Side incomingSide,
        bool hasLimit,
        Price limitPrice) const noexcept;

private:
    using TickIndex = std::int64_t;

    static constexpr TickIndex kInitialPadding = 512;
    static constexpr TickIndex kGrowthPadding = 512;

    [[nodiscard]] TickIndex priceToTick(Price p) const noexcept;

    // Grows/rebases the slot arrays so `tick` is a valid index. Both sides
    // always share the same base/size so a single tick maps to the same
    // array index on both sides.
    void ensureCapacity(TickIndex tick);

    struct OrderLocation
    {
        Side side;
        TickIndex tick;
        PriceLevel::Iterator orderIterator;
    };

    using LookupTable = std::unordered_map<OrderID, OrderLocation>;

    void eraseFromBook(const LookupTable::iterator& lookupIt);
    void recomputeBestBid();
    void recomputeBestAsk();

    double tickSize_;
    TickIndex baseTick_ = 0;

    std::vector<std::unique_ptr<PriceLevel>> bidSlots_;
    std::vector<std::unique_ptr<PriceLevel>> askSlots_;

    bool hasBid_ = false;
    bool hasAsk_ = false;
    TickIndex bestBidTick_ = 0;
    TickIndex bestAskTick_ = 0;

    LookupTable lookup_;
};
