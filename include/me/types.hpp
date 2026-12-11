#pragma once

#include <cstdint>

namespace me {

using OrderId = std::uint64_t;
using Price = std::int64_t;  // integer ticks, never floating point
using Qty = std::uint64_t;

enum class Side : std::uint8_t { Buy, Sell };

enum class OrderType : std::uint8_t {
    Limit,   // match, then rest any remainder
    Market,  // match at any price, discard remainder
    IOC,     // match up to the limit price, discard remainder
    FOK,     // fill completely up to the limit price, or do nothing
};

enum class Status : std::uint8_t {
    Resting,    // remainder (possibly all) is on the book
    Filled,     // fully executed
    Cancelled,  // unfilled remainder was discarded
    Rejected,   // invalid input; the book is unchanged
};

struct NewOrder {
    OrderId id;
    Side side;
    OrderType type;
    Price price;  // ignored for Market
    Qty qty;
};

struct Trade {
    OrderId maker_id;
    OrderId taker_id;
    Price price;  // always the maker's price
    Qty qty;

    friend bool operator==(const Trade&, const Trade&) = default;
};

struct Result {
    Status status;
    Qty filled;
};

}  // namespace me
