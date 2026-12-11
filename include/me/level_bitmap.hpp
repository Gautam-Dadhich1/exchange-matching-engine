#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace me {

// Two-level bitmap of occupied price levels. A summary bit marks each non-empty
// 64-bit word, so finding the best price skips 4096 empty levels per step.
class LevelBitmap {
public:
    explicit LevelBitmap(std::size_t size)
        : words_((size + 63) / 64), summary_((words_.size() + 63) / 64) {}

    void set(std::size_t i) {
        words_[i / 64] |= bit(i % 64);
        summary_[i / 4096] |= bit((i / 64) % 64);
    }

    void clear(std::size_t i) {
        words_[i / 64] &= ~bit(i % 64);
        if (words_[i / 64] == 0) summary_[i / 4096] &= ~bit((i / 64) % 64);
    }

    std::optional<std::size_t> lowest() const {
        for (std::size_t s = 0; s < summary_.size(); ++s) {
            if (summary_[s] == 0) continue;
            const std::size_t w = s * 64 + static_cast<std::size_t>(std::countr_zero(summary_[s]));
            return w * 64 + static_cast<std::size_t>(std::countr_zero(words_[w]));
        }
        return std::nullopt;
    }

    std::optional<std::size_t> highest() const {
        for (std::size_t s = summary_.size(); s-- > 0;) {
            if (summary_[s] == 0) continue;
            const std::size_t w = s * 64 + top(summary_[s]);
            return w * 64 + top(words_[w]);
        }
        return std::nullopt;
    }

private:
    static std::uint64_t bit(std::size_t n) { return std::uint64_t{1} << n; }
    static std::size_t top(std::uint64_t v) { return 63U - static_cast<std::size_t>(std::countl_zero(v)); }

    std::vector<std::uint64_t> words_;
    std::vector<std::uint64_t> summary_;
};

}  // namespace me
