#include "totem/engine/SampleBank.h"

#include <algorithm>

namespace totem {

const Sample* SampleBank::retain(std::shared_ptr<const Sample> sample) {
    if (!sample)
        return nullptr;
    const Sample* raw = sample.get();
    auto [it, inserted] = live_.try_emplace(raw, Entry{std::move(sample), 0});
    ++it->second.refs;
    return raw;
}

void SampleBank::release(const Sample* sample) {
    if (sample == nullptr)
        return;
    auto it = live_.find(sample);
    if (it == live_.end() || --it->second.refs > 0)
        return;
    // The command that stopped the engine using this sample was pushed before now. The block
    // in progress may have missed it, but the block after will apply it, so once two more
    // blocks have completed the audio thread can no longer hold the pointer.
    pending_.push_back({std::move(it->second.sample), engine_.blocksProcessed() + 2});
    live_.erase(it);
}

void SampleBank::collectGarbage() {
    const std::uint64_t done = engine_.blocksProcessed();
    std::erase_if(pending_, [done](const Pending& p) { return done >= p.freeAfterBlock; });
}

} // namespace totem
