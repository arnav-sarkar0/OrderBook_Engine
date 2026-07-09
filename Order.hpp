#pragma once
#include "Types.hpp"
#include "Side.hpp"

// NOTE: Order.hpp was never successfully uploaded (it came through as an
// empty file both times), so this is reconstructed from how Order.cpp uses
// it. Please diff this against your real header and let me know if anything
// doesn't match - member types, extra methods, etc.

enum class OrderStatus
{
    New,
    PartiallyFilled,
    Filled,
    Cancelled
};

// Limit  - rests in the book at its own price if not immediately filled.
// Market - matches at whatever price is available; any unfilled remainder
//          is killed rather than rested (there's no price to rest at).
// IOC    - Immediate-Or-Cancel: matches what it can right now at its limit
//          price or better; any unfilled remainder is killed, never rested.
// FOK    - Fill-Or-Kill: matches only if the ENTIRE quantity can be filled
//          immediately; otherwise nothing is filled at all and the order
//          is killed.
enum class OrderType
{
    Limit,
    Market,
    IOC,
    FOK
};

class Order
{
public:
    Order(
        OrderID id,
        Price price,
        Quantity quantity,
        Side side,
        AccountID account,
        OrderType type = OrderType::Limit);

    [[nodiscard]] OrderID id() const noexcept;
    [[nodiscard]] Price price() const noexcept;
    [[nodiscard]] Quantity originalQuantity() const noexcept;
    [[nodiscard]] Quantity remainingQuantity() const noexcept;
    [[nodiscard]] Quantity filledQuantity() const noexcept;
    [[nodiscard]] Side side() const noexcept;
    [[nodiscard]] AccountID account() const noexcept;
    [[nodiscard]] OrderType type() const noexcept;
    [[nodiscard]] OrderStatus status() const noexcept;

    [[nodiscard]] bool isNew() const noexcept;
    [[nodiscard]] bool isPartiallyFilled() const noexcept;
    [[nodiscard]] bool isFilled() const noexcept;
    [[nodiscard]] bool isCancelled() const noexcept;
    [[nodiscard]] bool isActive() const noexcept;

    void fill(Quantity amount);
    void cancel();

private:
    OrderID id_;
    Price price_;
    Quantity originalQuantity_;
    Quantity remainingQuantity_;
    Side side_;
    AccountID account_;
    OrderType type_;
    OrderStatus status_;
};
