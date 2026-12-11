#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <unordered_map>
#include <vector>

#include "me/level_bitmap.hpp"
#include "me/types.hpp"

namespace me {

// Single-instrument limit order book with price-time priority.
//
// Single-threaded by design: the same input sequence always produces the same
// trades. Prices live in a fixed [min_price, max_price] tick range, so each
// level is an array slot, and resting orders come from a preallocated pool.
class MatchingEngine {
public:
    MatchingEngine(Price min_price, Price max_price, std::size_t max_orders)
        : min_(min_price),
          max_(max_price),
          levels_(range(min_price, max_price)),
          bids_(levels_.size()),
          asks_(levels_.size()),
          nodes_(max_orders) {
        index_.reserve(max_orders);
        for (std::size_t i = 0; i < max_orders; ++i) {
            nodes_[i].next = i + 1 < max_orders ? static_cast<std::uint32_t>(i + 1) : kNil;
        }
        free_ = max_orders > 0 ? 0 : kNil;
    }

    // Calls on_trade(const Trade&) once per fill, in execution order.
    template <class OnTrade>
    Result submit(const NewOrder& order, OnTrade&& on_trade) {
        const bool priced = order.type != OrderType::Market;
        if (order.qty == 0 || (priced && (order.price < min_ || order.price > max_)) ||
            index_.contains(order.id)) {
            return {Status::Rejected, 0};
        }

        const bool buy = order.side == Side::Buy;
        const Price limit = priced ? order.price : (buy ? max_ : min_);

        if (order.type == OrderType::FOK && !fillable(order.side, limit, order.qty)) {
            return {Status::Cancelled, 0};
        }

        Qty left = order.qty;
        while (left > 0) {
            const auto best = buy ? asks_.lowest() : bids_.highest();
            if (!best) break;
            const Price price = min_ + static_cast<Price>(*best);
            if (buy ? price > limit : price < limit) break;

            Level& level = levels_[*best];
            Node& maker = nodes_[level.head];
            const Qty qty = std::min(left, maker.qty);
            on_trade(Trade{maker.id, order.id, price, qty});
            left -= qty;
            maker.qty -= qty;
            level.total -= qty;
            if (maker.qty == 0) remove(level.head);
        }

        const Qty filled = order.qty - left;
        if (left == 0) return {Status::Filled, filled};
        if (order.type != OrderType::Limit || free_ == kNil) return {Status::Cancelled, filled};
        rest(order, left);
        return {Status::Resting, filled};
    }

    bool cancel(OrderId id) {
        const auto it = index_.find(id);
        if (it == index_.end()) return false;
        const std::uint32_t slot = it->second;
        levels_[nodes_[slot].level].total -= nodes_[slot].qty;
        remove(slot);
        return true;
    }

    std::optional<Price> best_bid() const { return price_of(bids_.highest()); }
    std::optional<Price> best_ask() const { return price_of(asks_.lowest()); }

    // Total resting quantity at a price.
    Qty depth(Price price) const {
        if (price < min_ || price > max_) return 0;
        return levels_[static_cast<std::size_t>(price - min_)].total;
    }

    std::size_t open_orders() const { return index_.size(); }

private:
    static constexpr std::uint32_t kNil = UINT32_MAX;

    struct Node {
        OrderId id = 0;
        Qty qty = 0;
        std::uint32_t prev = kNil;
        std::uint32_t next = kNil;
        std::uint32_t level = 0;
        Side side = Side::Buy;
    };

    struct Level {
        std::uint32_t head = kNil;
        std::uint32_t tail = kNil;
        Qty total = 0;
    };

    static std::size_t range(Price lo, Price hi) {
        if (hi < lo) throw std::invalid_argument("max_price < min_price");
        return static_cast<std::size_t>(hi - lo) + 1;
    }

    std::optional<Price> price_of(std::optional<std::size_t> level) const {
        if (!level) return std::nullopt;
        return min_ + static_cast<Price>(*level);
    }

    bool fillable(Side side, Price limit, Qty qty) const {
        const bool buy = side == Side::Buy;
        const auto best = buy ? asks_.lowest() : bids_.highest();
        if (!best) return false;
        const Price step = buy ? 1 : -1;
        Qty available = 0;
        for (Price p = min_ + static_cast<Price>(*best); buy ? p <= limit : p >= limit; p += step) {
            // The book is never crossed, so these levels hold only the opposite side.
            available += depth(p);
            if (available >= qty) return true;
        }
        return false;
    }

    void rest(const NewOrder& order, Qty qty) {
        const std::uint32_t slot = free_;
        free_ = nodes_[slot].next;

        const auto at = static_cast<std::uint32_t>(order.price - min_);
        Level& level = levels_[at];
        nodes_[slot] = Node{order.id, qty, level.tail, kNil, at, order.side};
        if (level.tail != kNil) {
            nodes_[level.tail].next = slot;
        } else {
            level.head = slot;
            (order.side == Side::Buy ? bids_ : asks_).set(at);
        }
        level.tail = slot;
        level.total += qty;
        index_.emplace(order.id, slot);
    }

    // Unlinks a node and returns it to the free list. Level total is the caller's job.
    void remove(std::uint32_t slot) {
        Node& node = nodes_[slot];
        Level& level = levels_[node.level];
        (node.prev != kNil ? nodes_[node.prev].next : level.head) = node.next;
        (node.next != kNil ? nodes_[node.next].prev : level.tail) = node.prev;
        if (level.head == kNil) (node.side == Side::Buy ? bids_ : asks_).clear(node.level);
        index_.erase(node.id);
        node.next = free_;
        free_ = slot;
    }

    Price min_;
    Price max_;
    std::vector<Level> levels_;
    LevelBitmap bids_;
    LevelBitmap asks_;
    std::vector<Node> nodes_;
    std::uint32_t free_ = kNil;
    std::unordered_map<OrderId, std::uint32_t> index_;
};

}  // namespace me
