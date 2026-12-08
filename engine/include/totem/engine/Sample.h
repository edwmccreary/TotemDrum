#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace totem {

// Immutable PCM audio once handed to the engine. Stored planar (non-interleaved):
// channel c occupies data[c * numFrames, (c + 1) * numFrames).
struct Sample {
    std::string name;
    int sampleRate = 48000;
    int numChannels = 0; // 1 or 2
    std::int64_t numFrames = 0;
    std::vector<float> data;

    // Returns the requested channel; a mono sample returns its only channel for any index.
    const float* channel(int c) const noexcept {
        if (numChannels <= 0)
            return nullptr;
        return data.data() + static_cast<std::int64_t>(std::min(c, numChannels - 1)) * numFrames;
    }
    float* channel(int c) noexcept {
        return const_cast<float*>(static_cast<const Sample*>(this)->channel(c));
    }
};

} // namespace totem
