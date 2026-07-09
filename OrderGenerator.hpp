#pragma once
#include "Order.hpp"
#include "Side.hpp"
#include "Types.hpp"

#include <cmath>
#include <cstdint>
#include <random>
#include <vector>

// One (side, price, quantity, type, account) tuple - generated once and
// replayed identically wherever it's needed (direct-call benchmark, queue
// benchmark, comparisons between book implementations), so every benchmark
// in this project is working from the exact same order stream rather than
// separate random draws that could make an A/B comparison unfair.
struct GeneratedOrder
{
    OrderID id;
    Side side;
    Price price;
    Quantity quantity;
    OrderType type;
    AccountID account;
};

// Generates a stream of orders around a moving mid-price so that a
// realistic mix of resting (book-building) and crossing (matching) orders
// is produced, rather than either all-resting or all-matching. Also mixes
// in a small fraction of Market/IOC/FOK orders, and a small pool of
// accounts (so self-trade prevention gets exercised occasionally), to give
// a representative workload rather than just plain limit orders.
inline std::vector<GeneratedOrder> generateOrders(std::size_t count)
{
    std::vector<GeneratedOrder> orders;
    orders.reserve(count);

    std::mt19937_64 rng(42); // fixed seed -> reproducible, replayable runs
    std::uniform_int_distribution<int> sideDist(0, 1);
    std::uniform_real_distribution<double> offsetDist(-0.10, 0.10);
    std::uniform_int_distribution<std::uint64_t> qtyDist(1, 100);
    std::uniform_int_distribution<int> typeDist(1, 100);   // percentage roll
    std::uniform_int_distribution<std::int32_t> accountDist(1, 20); // small pool -> occasional self-trades

    double mid = 100.00;
    std::int32_t nextId = 1;

    for (std::size_t i = 0; i < count; ++i)
    {
        const Side side = sideDist(rng) == 0 ? Side::Buy : Side::Sell;

        // Buys are quoted slightly above mid, sells slightly below, on
        // average -> a healthy fraction of orders cross the spread and
        // generate trades, while others rest in the book.
        const double raw = side == Side::Buy
            ? mid + 0.05 + offsetDist(rng)
            : mid - 0.05 + offsetDist(rng);

        // Snap to a cent tick so price levels don't fragment into
        // thousands of near-duplicate values.
        const double tickPrice = std::round(raw * 100.0) / 100.0;

        // 90% plain Limit orders, 10% split across Market/IOC/FOK so the
        // benchmark actually exercises every order type.
        const int roll = typeDist(rng);
        const OrderType type =
            roll <= 90 ? OrderType::Limit :
            roll <= 94 ? OrderType::Market :
            roll <= 97 ? OrderType::IOC :
                         OrderType::FOK;

        orders.push_back(GeneratedOrder{
            OrderID{nextId++},
            side,
            Price{tickPrice},
            Quantity{qtyDist(rng)},
            type,
            AccountID{accountDist(rng)}});

        // Let the mid price drift slowly so the book doesn't just grow
        // forever at one level.
        mid += (side == Side::Buy ? 0.001 : -0.001);
    }

    return orders;
}
