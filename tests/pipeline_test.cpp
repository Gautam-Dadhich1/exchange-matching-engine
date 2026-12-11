#include <gtest/gtest.h>

#include <random>
#include <thread>
#include <vector>

#include "me/pipeline.hpp"

namespace {

TEST(SpscQueue, PreservesOrderAcrossThreads) {
    me::SpscQueue<int> queue(8);  // tiny, to force wrap-around and full/empty
    constexpr int kCount = 100'000;
    std::thread consumer([&] {
        int value = 0;
        for (int expected = 0; expected < kCount;) {
            if (queue.try_pop(value)) {
                EXPECT_EQ(value, expected++);
            } else {
                std::this_thread::yield();
            }
        }
    });
    for (int i = 0; i < kCount; ++i) {
        while (!queue.try_push(i)) std::this_thread::yield();
    }
    consumer.join();
}

TEST(Pipeline, ProducesSameTradesAsDirectCalls) {
    std::mt19937 rng(7);
    std::vector<me::Command> commands;
    for (me::OrderId id = 1; id <= 20'000; ++id) {
        commands.push_back({me::Command::Kind::New,
                            {id, rng() % 2 ? me::Side::Buy : me::Side::Sell, me::OrderType::Limit,
                             static_cast<me::Price>(95 + rng() % 11), 1 + rng() % 20}});
    }

    std::vector<me::Trade> direct;
    me::MatchingEngine engine{1, 200, 1 << 16};
    for (const auto& c : commands) {
        engine.submit(c.order, [&](const me::Trade& t) { direct.push_back(t); });
    }

    std::vector<me::Trade> threaded;
    me::Pipeline pipeline{me::MatchingEngine{1, 200, 1 << 16}, 64,
                          [&](const me::Trade& t) { threaded.push_back(t); }};
    for (const auto& c : commands) pipeline.submit(c);
    pipeline.stop();

    EXPECT_FALSE(direct.empty());
    EXPECT_EQ(threaded, direct);
    EXPECT_EQ(pipeline.engine().open_orders(), engine.open_orders());
}

}  // namespace
