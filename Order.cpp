#include "Order.hpp"
#include <stdexcept>

Order::Order(
    OrderID id,
    Price price,
    Quantity quantity,
    Side side,
    AccountID account,
    OrderType type)
    : id_(id),
      price_(price),
      originalQuantity_(quantity),
      remainingQuantity_(quantity),
      side_(side),
      account_(account),
      type_(type),
      status_(OrderStatus::New)
{
}

OrderID Order::id() const noexcept
{
    return id_;
}

Price Order::price() const noexcept
{
    return price_;
}

Quantity Order::originalQuantity() const noexcept
{
    return originalQuantity_;
}

Quantity Order::remainingQuantity() const noexcept
{
    return remainingQuantity_;
}

OrderStatus Order::status() const noexcept
{
    return status_;
}

Quantity Order::filledQuantity() const noexcept
{
    return originalQuantity_ - remainingQuantity_;
}

bool Order::isFilled() const noexcept
{
    return status_ == OrderStatus::Filled;
}

bool Order::isCancelled() const noexcept
{
    return status_ == OrderStatus::Cancelled;
}

bool Order::isActive() const noexcept
{
    return !isFilled() && !isCancelled();
}

void Order::fill(Quantity amount)
{
    if (!isActive())
    {
        throw std::logic_error("Cannot fill inactive order");
    }
    if (amount == Quantity{0})
    {
        throw std::invalid_argument("fill quantity cannot be zero");
    }
    if (amount > remainingQuantity_)
    {
        throw std::invalid_argument("Cannot overfill order");
    }

    remainingQuantity_ -= amount;
    status_ = (remainingQuantity_ == Quantity{0})
        ? OrderStatus::Filled
        : OrderStatus::PartiallyFilled;
}

void Order::cancel()
{
    if (!isActive())
    {
        throw std::logic_error("Cannot cancel inactive order");
    }
    status_ = OrderStatus::Cancelled;
}

Side Order::side() const noexcept
{
    return side_;
}

AccountID Order::account() const noexcept
{
    return account_;
}

OrderType Order::type() const noexcept
{
    return type_;
}

bool Order::isNew() const noexcept
{
    return status_ == OrderStatus::New;
}

bool Order::isPartiallyFilled() const noexcept
{
    return status_ == OrderStatus::PartiallyFilled;
}
