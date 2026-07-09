#include "OrderBook.hpp"
#include <stdexcept>
#include <utility>

void OrderBook::addOrder(Order order)
{
    if (lookup_.contains(order.id()))
    {
        throw std::invalid_argument("Duplicate OrderID");
    }

    OrderID id = order.id();
    Side side = order.side();
    Price price = order.price();

    if (side == Side::Buy)
    {
        auto [levelIt, inserted] = bids_.try_emplace(price, price);
        auto orderIt = levelIt->second.addOrder(std::move(order));
        lookup_.emplace(id, OrderLocation{side, price, orderIt});
    }
    else
    {
        auto [levelIt, inserted] = asks_.try_emplace(price, price);
        auto orderIt = levelIt->second.addOrder(std::move(order));
        lookup_.emplace(id, OrderLocation{side, price, orderIt});
    }
}

void OrderBook::eraseFromBook(const LookupTable::iterator& lookupIt)
{
    const auto& location = lookupIt->second;

    if (location.side == Side::Buy)
    {
        auto levelIt = bids_.find(location.price);
        if (levelIt == bids_.end())
        {
            throw std::logic_error("Corrupted OrderBook");
        }

        levelIt->second.removeOrder(location.orderIterator);
        if (levelIt->second.empty())
        {
            bids_.erase(levelIt);
        }
    }
    else
    {
        auto levelIt = asks_.find(location.price);
        if (levelIt == asks_.end())
        {
            throw std::logic_error("Corrupted OrderBook");
        }

        levelIt->second.removeOrder(location.orderIterator);
        if (levelIt->second.empty())
        {
            asks_.erase(levelIt);
        }
    }

    lookup_.erase(lookupIt);
}

void OrderBook::cancelOrder(OrderID id)
{
    auto lookupIt = lookup_.find(id);
    if (lookupIt == lookup_.end())
    {
        throw std::invalid_argument("Unknown OrderID");
    }

    // Mark the order Cancelled before it's erased from the list, so its
    // final observable status is correct for anyone still holding a
    // reference/pointer to it (e.g. for logging or notifications) at the
    // moment this call is made.
    Order& order = *lookupIt->second.orderIterator;
    order.cancel();

    eraseFromBook(lookupIt);
}

void OrderBook::removeOrder(OrderID id)
{
    auto lookupIt = lookup_.find(id);
    if (lookupIt == lookup_.end())
    {
        throw std::invalid_argument("Unknown OrderID");
    }

    eraseFromBook(lookupIt);
}

Quantity OrderBook::availableToMatch(
    Side incomingSide,
    bool hasLimit,
    Price limitPrice) const noexcept
{
    Quantity total{0};

    if (incomingSide == Side::Buy)
    {
        // asks_ is sorted ascending by price (std::map default order) -
        // the moment we hit a level priced above the limit, nothing
        // further down the map can cross either, so we can stop early.
        for (const auto& [levelPrice, level] : asks_)
        {
            if (hasLimit && levelPrice > limitPrice)
            {
                break;
            }
            total += level.totalQuantity();
        }
    }
    else
    {
        // bids_ is sorted descending (std::greater<>) - the moment we hit
        // a level priced below the limit, we can stop early.
        for (const auto& [levelPrice, level] : bids_)
        {
            if (hasLimit && levelPrice < limitPrice)
            {
                break;
            }
            total += level.totalQuantity();
        }
    }

    return total;
}

bool OrderBook::empty() const noexcept
{
    return bids_.empty() && asks_.empty();
}

std::size_t OrderBook::size() const noexcept
{
    return lookup_.size();
}

const PriceLevel* OrderBook::bestBid() const noexcept
{
    if (bids_.empty())
    {
        return nullptr;
    }
    return &bids_.begin()->second;
}

const PriceLevel* OrderBook::bestAsk() const noexcept
{
    if (asks_.empty())
    {
        return nullptr;
    }
    return &asks_.begin()->second;
}

PriceLevel* OrderBook::bestBid() noexcept
{
    if (bids_.empty())
    {
        return nullptr;
    }
    return &bids_.begin()->second;
}

PriceLevel* OrderBook::bestAsk() noexcept
{
    if (asks_.empty())
    {
        return nullptr;
    }
    return &asks_.begin()->second;
}

Order* OrderBook::findOrder(OrderID id)
{
    auto lookupIt = lookup_.find(id);
    if (lookupIt == lookup_.end())
    {
        return nullptr;
    }
    return &(*lookupIt->second.orderIterator);
}

const Order* OrderBook::findOrder(OrderID id) const
{
    auto lookupIt = lookup_.find(id);
    if (lookupIt == lookup_.end())
    {
        return nullptr;
    }
    return &(*lookupIt->second.orderIterator);
}
