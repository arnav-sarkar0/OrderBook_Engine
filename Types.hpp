#pragma once
#include <compare>
#include <cstdint>
#include <functional>

// NOTE: Price is stored as a raw double. This is convenient but risky for a
// matching engine, since two "equal" prices can compare unequal due to
// floating point rounding, and Price is used as a std::map key. Consider
// migrating to a fixed-point / integer-tick representation (e.g. price in
// minimum ticks as an int64_t) before relying on this in anything beyond a
// prototype.
class Price
{
public:
    explicit constexpr Price(double value) noexcept
        : value_(value)
    {
    }

    constexpr double value() const noexcept
    {
        return value_;
    }

    auto operator<=>(const Price&) const = default;

private:
    double value_;
};

class Quantity
{
public:
    explicit constexpr Quantity(std::uint64_t quantity) noexcept
        : quantity_(quantity)
    {
    }

    constexpr std::uint64_t value() const noexcept
    {
        return quantity_;
    }

    auto operator<=>(const Quantity&) const = default;

    constexpr Quantity operator+(const Quantity& other) const noexcept
    {
        return Quantity{quantity_ + other.quantity_};
    }

    // NOTE: underflows silently (wraps around) if other > *this. Every call
    // site in this codebase currently checks `amount > remaining` before
    // subtracting, but if you use this operator elsewhere, make sure the
    // caller guarantees other <= *this, or add an explicit check here.
    constexpr Quantity operator-(const Quantity& other) const noexcept
    {
        return Quantity{quantity_ - other.quantity_};
    }

    Quantity& operator+=(const Quantity& other) noexcept
    {
        quantity_ += other.quantity_;
        return *this;
    }

    Quantity& operator-=(const Quantity& other) noexcept
    {
        quantity_ -= other.quantity_;
        return *this;
    }

private:
    std::uint64_t quantity_;
};

class OrderID
{
public:
    explicit constexpr OrderID(std::int32_t id) noexcept
        : id_(id)
    {
    }

    constexpr std::int32_t value() const noexcept
    {
        return id_;
    }

    auto operator<=>(const OrderID&) const = default;

private:
    std::int32_t id_;
};

template <>
struct std::hash<OrderID>
{
    std::size_t operator()(const OrderID& id) const noexcept
    {
        return std::hash<std::int32_t>{}(id.value());
    }
};

// Identifies which account/participant an order belongs to. Used for
// self-trade prevention (STP): an incoming order should never match against
// a resting order from the same account.
class AccountID
{
public:
    explicit constexpr AccountID(std::int32_t id) noexcept
        : id_(id)
    {
    }

    constexpr std::int32_t value() const noexcept
    {
        return id_;
    }

    auto operator<=>(const AccountID&) const = default;

private:
    std::int32_t id_;
};

template <>
struct std::hash<AccountID>
{
    std::size_t operator()(const AccountID& id) const noexcept
    {
        return std::hash<std::int32_t>{}(id.value());
    }
};
