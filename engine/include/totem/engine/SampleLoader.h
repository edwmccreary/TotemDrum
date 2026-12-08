#pragma once

#include "totem/engine/Sample.h"

#include <filesystem>
#include <memory>
#include <string>

namespace totem {

// Loads a WAV file (any common bit depth) into a float sample. Channels beyond 2 are dropped.
// Not real-time safe: call from a loader/control thread. Returns nullptr and fills `error` on failure.
std::shared_ptr<const Sample> loadSampleFile(const std::filesystem::path& path, std::string& error);

// Allocates a zeroed sample, e.g. for synthesised sounds or tests.
std::shared_ptr<Sample> makeSample(std::string name, int sampleRate, int numChannels, std::int64_t numFrames);

} // namespace totem
