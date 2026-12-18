#pragma once

#include <array>
#include <cstddef>
#include <utility>

namespace totem::app {

// Fixed-depth undo stack: pushing beyond Depth discards the oldest entry.
// Each entry is a snapshot of state from before a recording take (a take is everything
// recorded between the playhead starting/resuming and it stopping/pausing).
template <typename T, std::size_t Depth>
class UndoHistory {
public:
    void push(T snapshot) {
        top_ = (top_ + 1) % Depth;
        entries_[top_] = std::move(snapshot);
        if (size_ < Depth)
            ++size_;
    }

    // Moves the most recent snapshot into `out`. Returns false when there is nothing to undo.
    bool pop(T& out) {
        if (size_ == 0)
            return false;
        out = std::move(entries_[top_]);
        entries_[top_] = T{};
        top_ = (top_ + Depth - 1) % Depth;
        --size_;
        return true;
    }

    void clear() {
        entries_.fill(T{});
        size_ = 0;
    }

    std::size_t size() const { return size_; }
    bool empty() const { return size_ == 0; }
    static constexpr std::size_t depth() { return Depth; }

private:
    std::array<T, Depth> entries_{};
    std::size_t top_ = Depth - 1;
    std::size_t size_ = 0;
};

} // namespace totem::app
