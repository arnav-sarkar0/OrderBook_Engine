#pragma once
#include "PriceLevel.hpp"
#include <functional>
#include <map>
#include <unordered_map>

class OrderBook
{
public:
    void addOrder(Order order);

    // Marks the order Cancelled and removes it from the book.
    // Throws std::invalid_argument if the id is unknown.
    void cancelOrder(OrderID id);

    // Removes an order from the book WITHOUT touching its status.
    // Used by the matching engine once an order has already been fully
    // filled (its status is already Filled) - calling cancelOrder() there
    // would incorrectly overwrite that status.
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

    // Sums resting quantity on the opposite side of `incomingSide` that is
    // eligible to trade against a limit of `limitPrice` (or against any
    // price at all, if hasLimit is false - used for Market orders). Stops
    // scanning as soon as price levels stop crossing, since both maps are
    // kept in matching-priority order. Used to answer "could a Fill-Or-Kill
    // order for this quantity fill completely right now?" without mutating
    // the book.
    [[nodiscard]] Quantity availableToMatch(
        Side incomingSide,
        bool hasLimit,
        Price limitPrice) const noexcept;

private:
    using BidLevels = std::map<Price, PriceLevel, std::greater<>>;
    using AskLevels = std::map<Price, PriceLevel>;

    struct OrderLocation
    {
        Side side;
        Price price;
        PriceLevel::Iterator orderIterator;
    };

    using LookupTable = std::unordered_map<OrderID, OrderLocation>;

    // Shared removal logic: erases the order from its price level (and the
    // level itself if it becomes empty) and from the lookup table. Does not
    // touch the order's status - callers decide that.
    void eraseFromBook(const LookupTable::iterator& lookupIt);

    BidLevels bids_;
    AskLevels asks_;
    LookupTable lookup_;
};
