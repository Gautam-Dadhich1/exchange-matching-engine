#include <gtest/gtest.h>

#include <algorithm>
#include <random>
#include <vector>

#include "me/matching_engine.hpp"

namespace {

using me::MatchingEngine;
using me::NewOrder;
using me::OrderType;
using me::Side;
using me::Status;
using me::Trade;

class EngineTest : public ::testing::Test {
protected:
    me::Result send(me::OrderId id, Side side, OrderType type, me::Price price, me::Qty qty) {
        return engine.submit({id, side, type, price, qty},
                             [this](const Trade& t) { trades.push_back(t); });
    }
    me::Result buy(me::OrderId id, me::Price p, me::Qty q, OrderType t = OrderType::Limit) {
        return send(id, Side::Buy, t, p, q);
    }
    me::Result sell(me::OrderId id, me::Price p, me::Qty q, OrderType t = OrderType::Limit) {
        return send(id, Side::Sell, t, p, q);
    }

    MatchingEngine engine{1, 10'000, 1024};
    std::vector<Trade> trades;
};

TEST_F(EngineTest, LimitRestsWhenNothingCrosses) {
    EXPECT_EQ(buy(1, 100, 5).status, Status::Resting);
    EXPECT_EQ(sell(2, 101, 5).status, Status::Resting);
    EXPECT_EQ(engine.best_bid(), 100);
    EXPECT_EQ(engine.best_ask(), 101);
    EXPECT_TRUE(trades.empty());
}

TEST_F(EngineTest, BetterPriceThenEarlierTimeFillsFirst) {
    sell(1, 102, 5);
    sell(2, 101, 5);
    sell(3, 101, 5);
    EXPECT_EQ(buy(4, 102, 12).status, Status::Filled);
    EXPECT_EQ(trades, (std::vector<Trade>{{2, 4, 101, 5}, {3, 4, 101, 5}, {1, 4, 102, 2}}));
    EXPECT_EQ(engine.depth(102), 3u);
}

TEST_F(EngineTest, PartiallyFilledLimitRestsRemainder) {
    sell(1, 100, 3);
    const auto result = buy(2, 100, 10);
    EXPECT_EQ(result.status, Status::Resting);
    EXPECT_EQ(result.filled, 3u);
    EXPECT_EQ(engine.depth(100), 7u);
    EXPECT_EQ(engine.best_bid(), 100);
    EXPECT_FALSE(engine.best_ask());
}

TEST_F(EngineTest, MarketSweepsLevelsAndDiscardsRemainder) {
    sell(1, 100, 2);
    sell(2, 500, 2);
    const auto result = buy(3, 0, 10, OrderType::Market);
    EXPECT_EQ(result.status, Status::Cancelled);
    EXPECT_EQ(result.filled, 4u);
    EXPECT_EQ(engine.open_orders(), 0u);
}

TEST_F(EngineTest, IocStopsAtLimitAndNeverRests) {
    buy(1, 100, 5);
    buy(2, 99, 5);
    const auto result = sell(3, 100, 8, OrderType::IOC);
    EXPECT_EQ(result.status, Status::Cancelled);
    EXPECT_EQ(result.filled, 5u);
    EXPECT_FALSE(engine.best_ask());
    EXPECT_EQ(engine.best_bid(), 99);
}

TEST_F(EngineTest, FokIsAllOrNothing) {
    sell(1, 100, 3);
    sell(2, 101, 3);
    sell(3, 105, 3);
    EXPECT_EQ(buy(4, 101, 7, OrderType::FOK).filled, 0u);
    EXPECT_TRUE(trades.empty());
    EXPECT_EQ(engine.open_orders(), 3u);
    EXPECT_EQ(buy(5, 101, 6, OrderType::FOK).status, Status::Filled);
    EXPECT_EQ(engine.best_ask(), 105);
}

TEST_F(EngineTest, CancelRemovesFromMiddleOfQueue) {
    sell(1, 100, 1);
    sell(2, 100, 1);
    sell(3, 100, 1);
    EXPECT_TRUE(engine.cancel(2));
    EXPECT_FALSE(engine.cancel(2));
    buy(4, 100, 2);
    EXPECT_EQ(trades, (std::vector<Trade>{{1, 4, 100, 1}, {3, 4, 100, 1}}));
}

TEST_F(EngineTest, RejectsInvalidInput) {
    EXPECT_EQ(buy(1, 100, 0).status, Status::Rejected);
    EXPECT_EQ(buy(1, 0, 1).status, Status::Rejected);
    EXPECT_EQ(buy(1, 10'001, 1).status, Status::Rejected);
    buy(1, 100, 1);
    EXPECT_EQ(buy(1, 99, 1).status, Status::Rejected);
    EXPECT_EQ(engine.open_orders(), 1u);
}

TEST(EngineCapacity, FullPoolDiscardsInsteadOfResting) {
    MatchingEngine engine{1, 100, 1};
    const auto ignore = [](const Trade&) {};
    engine.submit({1, Side::Buy, OrderType::Limit, 10, 1}, ignore);
    EXPECT_EQ(engine.submit({2, Side::Buy, OrderType::Limit, 10, 1}, ignore).status,
              Status::Cancelled);
    engine.cancel(1);
    EXPECT_EQ(engine.submit({3, Side::Buy, OrderType::Limit, 10, 1}, ignore).status,
              Status::Resting);
}

// Regression: compare against an obviously-correct O(n) book on random input.
struct ReferenceBook {
    struct Order {
        me::OrderId id;
        Side side;
        me::Price price;
        me::Qty qty;
    };
    std::vector<Order> orders;  // arrival order

    void submit(const NewOrder& o, std::vector<Trade>& out) {
        const bool buy = o.side == Side::Buy;
        const auto crosses = [&](const Order& m) {
            if (m.side == o.side) return false;
            if (o.type == OrderType::Market) return true;
            return buy ? m.price <= o.price : m.price >= o.price;
        };
        if (o.type == OrderType::FOK) {
            me::Qty available = 0;
            for (const auto& m : orders)
                if (crosses(m)) available += m.qty;
            if (available < o.qty) return;
        }
        me::Qty left = o.qty;
        while (left > 0) {
            auto best = orders.end();
            for (auto it = orders.begin(); it != orders.end(); ++it) {
                if (!crosses(*it)) continue;
                if (best == orders.end() ||
                    (buy ? it->price < best->price : it->price > best->price))
                    best = it;
            }
            if (best == orders.end()) break;
            const me::Qty q = std::min(left, best->qty);
            out.push_back({best->id, o.id, best->price, q});
            left -= q;
            best->qty -= q;
            if (best->qty == 0) orders.erase(best);
        }
        if (left > 0 && o.type == OrderType::Limit)
            orders.push_back({o.id, o.side, o.price, left});
    }

    bool cancel(me::OrderId id) {
        return std::erase_if(orders, [id](const Order& o) { return o.id == id; }) > 0;
    }
};

TEST(EngineRegression, MatchesReferenceBookOnRandomFlow) {
    for (unsigned seed = 1; seed <= 20; ++seed) {
        std::mt19937 rng(seed);
        const auto pick = [&](int lo, int hi) {
            return std::uniform_int_distribution<int>(lo, hi)(rng);
        };
        MatchingEngine engine{1, 10'000, 4096};
        ReferenceBook reference;
        std::vector<Trade> actual;
        std::vector<Trade> expected;

        for (me::OrderId id = 1; id <= 2000; ++id) {
            if (pick(0, 9) < 3) {
                const auto target = static_cast<me::OrderId>(pick(1, static_cast<int>(id)));
                ASSERT_EQ(engine.cancel(target), reference.cancel(target)) << "seed " << seed;
                continue;
            }
            const NewOrder order{id,
                                 pick(0, 1) ? Side::Buy : Side::Sell,
                                 static_cast<OrderType>(pick(0, 3)),
                                 // wide range, so the bitmap's summary words are exercised
                                 4000 + pick(0, 20) * 100,
                                 static_cast<me::Qty>(pick(1, 50))};
            engine.submit(order, [&](const Trade& t) { actual.push_back(t); });
            reference.submit(order, expected);
            ASSERT_EQ(actual, expected) << "seed " << seed << " id " << id;
            ASSERT_EQ(engine.open_orders(), reference.orders.size()) << "seed " << seed;
        }
    }
}

}  // namespace
