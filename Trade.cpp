#include "Trade.hpp"

Trade::Trade(
    OrderID buyOrder,
    OrderID sellOrder,
    Price price,
    Quantity quantity)
    : buyOrder_(buyOrder),
      sellOrder_(sellOrder),
      price_(price),
      quantity_(quantity)
{
}

OrderID Trade::buyOrder() const noexcept
{
    return buyOrder_;
}

OrderID Trade::sellOrder() const noexcept
{
    return sellOrder_;
}

Price Trade::price() const noexcept
{
    return price_;
}

Quantity Trade::quantity() const noexcept
{
    return quantity_;
}
