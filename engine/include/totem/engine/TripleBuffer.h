#pragma once

#include <array>
#include <atomic>
#include <cstdint>

namespace totem {

// Hands the latest version of a value from one thread to another without either ever waiting:
// the writer fills a spare copy and swaps it in; the reader takes whichever copy is newest.
// One writer thread and one reader thread. Versions the reader doesn't pick up in time are skipped.
template <typename T>
class TripleBuffer {
public:
    // Writer: fill this, then publish().
    T& back() noexcept { return slots_[back_]; }
    void publish() noexcept {
        const std::uint8_t old = middle_.exchange(static_cast<std::uint8_t>(back_ | kFresh), std::memory_order_acq_rel);
        back_ = old & kIndex;
    }

    // Reader: copies the newest version into out. False if there is nothing new since last time.
    bool read(T& out) noexcept {
        if ((middle_.load(std::memory_order_relaxed) & kFresh) == 0)
            return false;
        const std::uint8_t old = middle_.exchange(front_, std::memory_order_acq_rel);
        front_ = old & kIndex;
        out = slots_[front_];
        return true;
    }

private:
    static constexpr std::uint8_t kIndex = 3;
    static constexpr std::uint8_t kFresh = 4;

    std::array<T, 3> slots_{};
    std::uint8_t back_ = 0;  // writer's
    std::uint8_t front_ = 1; // reader's
    std::atomic<std::uint8_t> middle_{2};
};

} // namespace totem
