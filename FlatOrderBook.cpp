#include "FlatOrderBook.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

FlatOrderBook::FlatOrderBook(double tickSize)
    : tickSize_(tickSize)
{
    if (tickSize_ <= 0.0)
    {
        throw std::invalid_argument("tickSize must be positive");
    }
}

FlatOrderBook::TickIndex FlatOrderBook::priceToTick(Price p) const noexcept
{
    return static_cast<TickIndex>(std::llround(p.value() / tickSize_));
}

void FlatOrderBook::ensureCapacity(TickIndex tick)
{
    if (bidSlots_.empty())
    {
        baseTick_ = tick - kInitialPadding;
        std::size_t size = static_cast<std::size_t>(kInitialPadding * 2 + 1);
        bidSlots_.resize(size);
        askSlots_.resize(size);
        return;
    }

    if (tick < baseTick_)
    {
        const TickIndex deficit = baseTick_ - tick;
        const TickIndex shift = deficit + kGrowthPadding;
        const std::size_t oldSize = bidSlots_.size();
        const std::size_t newSize = oldSize + static_cast<std::size_t>(shift);

        std::vector<std::unique_ptr<PriceLevel>> newBid(newSize);
        std::vector<std::unique_ptr<PriceLevel>> newAsk(newSize);

        for (std::size_t i = 0; i < oldSize; ++i)
        {
            newBid[i + static_cast<std::size_t>(shift)] = std::move(bidSlots_[i]);
            newAsk[i + static_cast<std::size_t>(shift)] = std::move(askSlots_[i]);
        }

        bidSlots_ = std::move(newBid);
        askSlots_ = std::move(newAsk);
        baseTick_ -= shift;
        return;
    }

    const std::size_t idx = static_cast<std::size_t>(tick - baseTick_);
    if (idx >= bidSlots_.size())
    {
        const std::size_t needed =
            idx + 1 + static_cast<std::size_t>(kGrowthPadding);
        const std::size_t newSize = std::max(needed, bidSlots_.size() * 2);
        bidSlots_.resize(newSize);
        askSlots_.resize(newSize);
    }
}

void FlatOrderBook::addOrder(Order order)
{
    if (lookup_.contains(order.id()))
    {
        throw std::invalid_argument("Duplicate OrderID");
    }

    const OrderID id = order.id();
    const Side side = order.side();
    const TickIndex tick = priceToTick(order.price());

    ensureCapacity(tick);
    const std::size_t idx = static_cast<std::size_t>(tick - baseTick_);

    auto& slots = (side == Side::Buy) ? bidSlots_ : askSlots_;
    if (!slots[idx])
    {
        slots[idx] = std::make_unique<PriceLevel>(order.price());
    }

    auto orderIt = slots[idx]->addOrder(std::move(order));
    lookup_.emplace(id, OrderLocation{side, tick, orderIt});

    if (side == Side::Buy)
    {
        if (!hasBid_ || tick > bestBidTick_)
        {
            bestBidTick_ = tick;
            hasBid_ = true;
        }
    }
    else
    {
        if (!hasAsk_ || tick < bestAskTick_)
        {
            bestAskTick_ = tick;
            hasAsk_ = true;
        }
    }
}

void FlatOrderBook::recomputeBestBid()
{
    for (TickIndex tick = bestBidTick_ - 1; tick >= baseTick_; --tick)
    {
        const auto idx = static_cast<std::size_t>(tick - baseTick_);
        if (bidSlots_[idx])
        {
            bestBidTick_ = tick;
            return;
        }
    }
    hasBid_ = false;
}

void FlatOrderBook::recomputeBestAsk()
{
    for (TickIndex tick = bestAskTick_ + 1;
         static_cast<std::size_t>(tick - baseTick_) < askSlots_.size();
         ++tick)
    {
        const auto idx = static_cast<std::size_t>(tick - baseTick_);
        if (askSlots_[idx])
        {
            bestAskTick_ = tick;
            return;
        }
    }
    hasAsk_ = false;
}

void FlatOrderBook::eraseFromBook(const LookupTable::iterator& lookupIt)
{
    const auto& location = lookupIt->second;
    const auto idx = static_cast<std::size_t>(location.tick - baseTick_);
    auto& slots = (location.side == Side::Buy) ? bidSlots_ : askSlots_;

    if (!slots[idx])
    {
        throw std::logic_error("Corrupted FlatOrderBook");
    }

    slots[idx]->removeOrder(location.orderIterator);

    if (slots[idx]->empty())
    {
        slots[idx].reset();

        if (location.side == Side::Buy)
        {
            if (hasBid_ && bestBidTick_ == location.tick)
            {
                recomputeBestBid();
            }
        }
        else
        {
            if (hasAsk_ && bestAskTick_ == location.tick)
            {
                recomputeBestAsk();
            }
        }
    }

    lookup_.erase(lookupIt);
}

void FlatOrderBook::cancelOrder(OrderID id)
{
    auto lookupIt = lookup_.find(id);
    if (lookupIt == lookup_.end())
    {
        throw std::invalid_argument("Unknown OrderID");
    }

    Order& order = *lookupIt->second.orderIterator;
    order.cancel();

    eraseFromBook(lookupIt);
}

void FlatOrderBook::removeOrder(OrderID id)
{
    auto lookupIt = lookup_.find(id);
    if (lookupIt == lookup_.end())
    {
        throw std::invalid_argument("Unknown OrderID");
    }

    eraseFromBook(lookupIt);
}

Quantity FlatOrderBook::availableToMatch(
    Side incomingSide,
    bool hasLimit,
    Price limitPrice) const noexcept
{
    Quantity total{0};
    const TickIndex limitTick = hasLimit ? priceToTick(limitPrice) : 0;

    if (incomingSide == Side::Buy)
    {
        if (!hasAsk_)
        {
            return total;
        }

        for (TickIndex tick = bestAskTick_;
             static_cast<std::size_t>(tick - baseTick_) < askSlots_.size();
             ++tick)
        {
            if (hasLimit && tick > limitTick)
            {
                break;
            }
            const auto idx = static_cast<std::size_t>(tick - baseTick_);
            if (askSlots_[idx])
            {
                total += askSlots_[idx]->totalQuantity();
            }
        }
    }
    else
    {
        if (!hasBid_)
        {
            return total;
        }

        for (TickIndex tick = bestBidTick_; tick >= baseTick_; --tick)
        {
            if (hasLimit && tick < limitTick)
            {
                break;
            }
            const auto idx = static_cast<std::size_t>(tick - baseTick_);
            if (bidSlots_[idx])
            {
                total += bidSlots_[idx]->totalQuantity();
            }
        }
    }

    return total;
}

bool FlatOrderBook::empty() const noexcept
{
    return !hasBid_ && !hasAsk_;
}

std::size_t FlatOrderBook::size() const noexcept
{
    return lookup_.size();
}

const PriceLevel* FlatOrderBook::bestBid() const noexcept
{
    if (!hasBid_)
    {
        return nullptr;
    }
    return bidSlots_[static_cast<std::size_t>(bestBidTick_ - baseTick_)].get();
}

const PriceLevel* FlatOrderBook::bestAsk() const noexcept
{
    if (!hasAsk_)
    {
        return nullptr;
    }
    return askSlots_[static_cast<std::size_t>(bestAskTick_ - baseTick_)].get();
}

PriceLevel* FlatOrderBook::bestBid() noexcept
{
    if (!hasBid_)
    {
        return nullptr;
    }
    return bidSlots_[static_cast<std::size_t>(bestBidTick_ - baseTick_)].get();
}

PriceLevel* FlatOrderBook::bestAsk() noexcept
{
    if (!hasAsk_)
    {
        return nullptr;
    }
    return askSlots_[static_cast<std::size_t>(bestAskTick_ - baseTick_)].get();
}

Order* FlatOrderBook::findOrder(OrderID id)
{
    auto lookupIt = lookup_.find(id);
    if (lookupIt == lookup_.end())
    {
        return nullptr;
    }
    return &(*lookupIt->second.orderIterator);
}

const Order* FlatOrderBook::findOrder(OrderID id) const
{
    auto lookupIt = lookup_.find(id);
    if (lookupIt == lookup_.end())
    {
        return nullptr;
    }
    return &(*lookupIt->second.orderIterator);
}
