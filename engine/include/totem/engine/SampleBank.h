#pragma once

#include "totem/engine/Engine.h"
#include "totem/engine/Sample.h"

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

namespace totem {

// Owns sample memory on the control thread and frees it only once the audio thread can no
// longer be using it, so the audio thread never deallocates and never reads freed memory.
//
// Usage (control thread only):
//   const Sample* raw = bank.retain(sample);           // keep alive, get pointer for the engine
//   engine.pushCommand(..., cmd::assignSample(pad, raw));
//   ...
//   engine.pushCommand(..., cmd::assignSample(pad, other));  // stop the engine using it
//   bank.release(raw);                                 // only AFTER that command was pushed
//   bank.collectGarbage();                             // call regularly
class SampleBank {
public:
    explicit SampleBank(const Engine& engine) : engine_(engine) {}

    const Sample* retain(std::shared_ptr<const Sample> sample);
    void release(const Sample* sample);
    void collectGarbage();

    std::size_t liveCount() const noexcept { return live_.size(); }
    std::size_t pendingCount() const noexcept { return pending_.size(); }

private:
    struct Entry {
        std::shared_ptr<const Sample> sample;
        int refs = 0;
    };
    struct Pending {
        std::shared_ptr<const Sample> sample;
        std::uint64_t freeAfterBlock = 0;
    };

    const Engine& engine_;
    std::unordered_map<const Sample*, Entry> live_;
    std::vector<Pending> pending_;
};

} // namespace totem
