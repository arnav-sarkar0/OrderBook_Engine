#include "PriceLevel.hpp"
#include <iterator>
#include <stdexcept>

PriceLevel::PriceLevel(Price price)
    : price_(price)
{
}

bool PriceLevel::empty() const noexcept
{
    return orders_.empty();
}

std::size_t PriceLevel::size() const noexcept
{
    return orders_.size();
}

Price PriceLevel::price() const noexcept
{
    return price_;
}

PriceLevel::Iterator PriceLevel::addOrder(Order order)
{
    if (order.price() != price_)
    {
        throw std::invalid_argument("Order price does not match price level");
    }
    orders_.push_back(std::move(order));
    return std::prev(orders_.end());
}

void PriceLevel::removeOrder(Iterator it)
{
    orders_.erase(it);
}

Quantity PriceLevel::totalQuantity() const noexcept
{
    Quantity total{0};
    for (const Order& order : orders_)
    {
        total += order.remainingQuantity();
    }
    return total;
}

Order& PriceLevel::front() noexcept
{
    return orders_.front();
}

const Order& PriceLevel::front() const noexcept
{
    return orders_.front();
}
