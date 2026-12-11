#pragma once

#include <atomic>
#include <cstddef>
#include <functional>
#include <thread>
#include <utility>

#include "me/matching_engine.hpp"
#include "me/spsc_queue.hpp"

namespace me {

struct Command {
    enum class Kind : std::uint8_t { New, Cancel };
    Kind kind;
    NewOrder order;  // only order.id is used for Cancel
};

// Runs a MatchingEngine on its own thread, fed through a lock-free queue.
// submit() and stop() must be called from a single producer thread.
// on_trade runs on the matching thread and must not throw.
class Pipeline {
public:
    using TradeHandler = std::function<void(const Trade&)>;

    Pipeline(MatchingEngine engine, std::size_t queue_capacity, TradeHandler on_trade)
        : engine_(std::move(engine)),
          queue_(queue_capacity),
          on_trade_(std::move(on_trade)),
          worker_([this] { run(); }) {}

    ~Pipeline() { stop(); }

    Pipeline(const Pipeline&) = delete;
    Pipeline& operator=(const Pipeline&) = delete;

    // Spins while the queue is full (backpressure).
    void submit(const Command& command) {
        while (!queue_.try_push(command)) std::this_thread::yield();
    }

    // Processes everything already submitted, then joins the matching thread.
    void stop() {
        done_.store(true, std::memory_order_release);
        if (worker_.joinable()) worker_.join();
    }

    // Safe to read only after stop().
    const MatchingEngine& engine() const { return engine_; }

private:
    void run() {
        Command command{};
        for (;;) {
            if (queue_.try_pop(command)) {
                apply(command);
            } else if (done_.load(std::memory_order_acquire)) {
                while (queue_.try_pop(command)) apply(command);
                return;
            } else {
                std::this_thread::yield();
            }
        }
    }

    void apply(const Command& command) {
        if (command.kind == Command::Kind::Cancel) {
            engine_.cancel(command.order.id);
        } else {
            engine_.submit(command.order, on_trade_);
        }
    }

    MatchingEngine engine_;
    SpscQueue<Command> queue_;
    TradeHandler on_trade_;
    std::atomic<bool> done_{false};
    std::thread worker_;  // last member: starts after everything above exists
};

}  // namespace me
