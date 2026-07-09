#pragma once
#include "Order.hpp"
#include <compare>
#include <cstdint>

class Trade
{
public:
    Trade(
        OrderID buyOrder,
        OrderID sellOrder,
        Price price,
        Quantity quantity);

    [[nodiscard]] OrderID buyOrder() const noexcept;
    [[nodiscard]] OrderID sellOrder() const noexcept;
    [[nodiscard]] Price price() const noexcept;
    [[nodiscard]] Quantity quantity() const noexcept;

private:
    OrderID buyOrder_;
    OrderID sellOrder_;
    Price price_;
    Quantity quantity_;
};
