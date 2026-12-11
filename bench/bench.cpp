// Synthetic load: limit, cancel, market, IOC and FOK orders around a
// fixed mid price. Cancels are forced once 10k limit orders are outstanding, so
// the book stays bounded. Reports throughput and per-operation latency.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <random>
#include <vector>

#include "me/pipeline.hpp"

namespace {

using Clock = std::chrono::steady_clock;

constexpr std::size_t kOps = 5'000'000;
constexpr std::size_t kMaxOrders = 1 << 20;
constexpr std::size_t kMaxLive = 10'000;
constexpr me::Price kMaxPrice = 100'000;
constexpr me::Price kMid = 50'000;

std::vector<me::Command> make_commands() {
    std::mt19937_64 rng(42);
    std::vector<me::Command> commands;
    std::vector<me::OrderId> live;  // ids that may still be resting
    commands.reserve(kOps);
    for (me::OrderId id = 1; commands.size() < kOps; ++id) {
        const auto roll = rng() % 100;
        const auto side = rng() % 2 ? me::Side::Buy : me::Side::Sell;
        if (!live.empty() && (roll < 25 || live.size() > kMaxLive)) {
            const auto at = rng() % live.size();
            commands.push_back({me::Command::Kind::Cancel, {live[at], side, {}, 0, 0}});
            live[at] = live.back();
            live.pop_back();
            continue;
        }
        const auto type = roll < 90   ? me::OrderType::Limit
                          : roll < 94 ? me::OrderType::Market
                          : roll < 97 ? me::OrderType::IOC
                                      : me::OrderType::FOK;
        // Buys sit mostly below the mid and sells above, with some overlap.
        const auto offset = static_cast<me::Price>(rng() % 60) - 10;
        const me::Price price = side == me::Side::Buy ? kMid - offset : kMid + offset;
        commands.push_back({me::Command::Kind::New, {id, side, type, price, 1 + rng() % 100}});
        if (type == me::OrderType::Limit) live.push_back(id);
    }
    return commands;
}

me::MatchingEngine make_engine() { return {1, kMaxPrice, kMaxOrders}; }

template <class OnTrade>
void apply(me::MatchingEngine& engine, const me::Command& c, OnTrade&& on_trade) {
    if (c.kind == me::Command::Kind::Cancel) {
        engine.cancel(c.order.id);
    } else {
        engine.submit(c.order, on_trade);
    }
}

double millions_per_sec(Clock::time_point start) {
    const std::chrono::duration<double> elapsed = Clock::now() - start;
    return static_cast<double>(kOps) / elapsed.count() / 1e6;
}

}  // namespace

int main() {
    const auto commands = make_commands();
    std::size_t trades = 0;
    const auto count = [&trades](const me::Trade&) { ++trades; };

    {
        auto engine = make_engine();
        const auto start = Clock::now();
        for (const auto& c : commands) apply(engine, c, count);
        std::printf("single thread : %.2f M ops/sec (%zu trades, %zu resting at end)\n",
                    millions_per_sec(start), trades, engine.open_orders());
    }
    {
        me::Pipeline pipeline{make_engine(), 1 << 16, count};
        const auto start = Clock::now();
        for (const auto& c : commands) pipeline.submit(c);
        pipeline.stop();
        std::printf("two threads   : %.2f M ops/sec via SPSC queue\n", millions_per_sec(start));
    }
    {
        // Timed separately so clock reads do not distort the throughput numbers.
        auto engine = make_engine();
        std::vector<long long> ns;
        ns.reserve(kOps);
        for (const auto& c : commands) {
            const auto start = Clock::now();
            apply(engine, c, count);
            ns.push_back(std::chrono::nanoseconds(Clock::now() - start).count());
        }
        std::sort(ns.begin(), ns.end());
        const auto at = [&](double q) {
            return ns[static_cast<std::size_t>(q * static_cast<double>(ns.size() - 1))];
        };
        std::printf("engine latency: p50 %lld ns, p99 %lld ns, p99.9 %lld ns, max %lld ns\n",
                    at(0.50), at(0.99), at(0.999), ns.back());
    }
}
