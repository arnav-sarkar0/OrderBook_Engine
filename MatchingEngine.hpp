#pragma once
#include "OrderBook.hpp"
#include "FlatOrderBook.hpp"
#include "Trade.hpp"
#include <algorithm>
#include <vector>

// Templated on the order book implementation so the exact same matching
// logic (price-time priority, self-trade prevention, order-type handling)
// can run against either OrderBook (std::map-based) or FlatOrderBook
// (tick-array-based) - which is what makes an apples-to-apples A/B
// benchmark between the two possible without duplicating this logic.
//
// This has to be header-only (no separate .cpp) because it's a class
// template: the compiler needs to see the full definition at the point
// each BookT specialization is instantiated (in main.cpp / test_main.cpp),
// not just a declaration.
template <typename BookT>
class MatchingEngineT
{
public:
    explicit MatchingEngineT(BookT& book)
        : book_(book)
    {
    }

    std::vector<Trade> submitOrder(Order order)
    {
        // FOK must be checked BEFORE any matching happens: either the whole
        // quantity can fill right now, or none of it does.
        if (order.type() == OrderType::FOK && !canFullyFill(order))
        {
            ++fokKills_;
            order.cancel();
            return {};
        }

        auto trades = match(order);

        if (!order.isFilled())
        {
            // Only plain Limit orders rest in the book. Market/IOC/FOK
            // orders never rest - any unfilled remainder is killed instead.
            if (order.type() == OrderType::Limit)
            {
                book_.addOrder(std::move(order));
            }
            else
            {
                order.cancel();
            }
        }

        return trades;
    }

    // Diagnostics - how many times a match was skipped due to self-trade
    // prevention, and how many Fill-Or-Kill orders were killed for lack of
    // liquidity. Handy for tests and for the benchmark's summary output.
    [[nodiscard]] std::size_t selfTradePreventions() const noexcept
    {
        return selfTradePreventions_;
    }

    [[nodiscard]] std::size_t fokKills() const noexcept
    {
        return fokKills_;
    }

private:
    [[nodiscard]] bool canMatch(const Order& incoming) const
    {
        if (incoming.side() == Side::Buy)
        {
            const PriceLevel* bestAsk = book_.bestAsk();
            if (bestAsk == nullptr)
            {
                return false;
            }
            if (incoming.type() == OrderType::Market)
            {
                return true;
            }
            return incoming.price() >= bestAsk->price();
        }

        const PriceLevel* bestBid = book_.bestBid();
        if (bestBid == nullptr)
        {
            return false;
        }
        if (incoming.type() == OrderType::Market)
        {
            return true;
        }
        return incoming.price() <= bestBid->price();
    }

    // Used only for FOK orders: can the incoming order's full remaining
    // quantity be filled right now, without actually mutating the book?
    [[nodiscard]] bool canFullyFill(const Order& incoming) const noexcept
    {
        const bool hasLimit = incoming.type() != OrderType::Market;
        Quantity available =
            book_.availableToMatch(incoming.side(), hasLimit, incoming.price());
        return available >= incoming.remainingQuantity();
    }

    std::vector<Trade> match(Order& incoming)
    {
        std::vector<Trade> trades;
        // Most orders generate 0-3 trades; reserving avoids the vector
        // reallocating (and copying/moving existing Trade elements) on the
        // second or third push in the common case.
        trades.reserve(4);

        while (!incoming.isFilled() && canMatch(incoming))
        {
            PriceLevel* level =
                incoming.side() == Side::Buy
                    ? book_.bestAsk()
                    : book_.bestBid();

            Order& resting = level->front();

            // Self-trade prevention: an order should never trade against
            // another resting order from the same account. Policy here is
            // "cancel resting" - the resting order is pulled from the book
            // (marked Cancelled, same as a user-initiated cancel) and we
            // try again against whatever is next.
            if (incoming.account() == resting.account())
            {
                ++selfTradePreventions_;
                book_.cancelOrder(resting.id());
                continue;
            }

            Quantity traded = std::min(
                incoming.remainingQuantity(),
                resting.remainingQuantity());

            OrderID buyId =
                incoming.side() == Side::Buy ? incoming.id() : resting.id();
            OrderID sellId =
                incoming.side() == Side::Sell ? incoming.id() : resting.id();

            trades.emplace_back(buyId, sellId, resting.price(), traded);

            incoming.fill(traded);
            resting.fill(traded);

            if (resting.isFilled())
            {
                // Use removeOrder(), not cancelOrder(): this order was
                // fully executed, not cancelled by a user.
                book_.removeOrder(resting.id());
            }
        }

        return trades;
    }

    BookT& book_;
    std::size_t selfTradePreventions_ = 0;
    std::size_t fokKills_ = 0;
};

// Aliases for the two concrete book implementations this project ships.
using MatchingEngine = MatchingEngineT<OrderBook>;
using FlatMatchingEngine = MatchingEngineT<FlatOrderBook>;
