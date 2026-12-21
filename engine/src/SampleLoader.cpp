#include "totem/engine/SampleLoader.h"

#include <dr_wav.h>

#include <fstream>
#include <iterator>
#include <vector>

namespace totem {

std::shared_ptr<Sample> makeSample(std::string name, int sampleRate, int numChannels, std::int64_t numFrames) {
    auto sample = std::make_shared<Sample>();
    sample->name = std::move(name);
    sample->sampleRate = sampleRate;
    sample->numChannels = numChannels;
    sample->numFrames = numFrames;
    sample->data.assign(static_cast<std::size_t>(numChannels * numFrames), 0.0f);
    return sample;
}

std::shared_ptr<Sample> loadSampleFile(const std::filesystem::path& path, std::string& error) {
    // Read through std::ifstream so non-ASCII Windows paths work.
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        error = "cannot open file";
        return nullptr;
    }
    const std::vector<char> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());

    unsigned int channels = 0;
    unsigned int sampleRate = 0;
    drwav_uint64 frames = 0;
    float* interleaved = drwav_open_memory_and_read_pcm_frames_f32(bytes.data(), bytes.size(), &channels,
                                                                   &sampleRate, &frames, nullptr);
    if (interleaved == nullptr || channels == 0 || frames == 0) {
        drwav_free(interleaved, nullptr);
        error = "not a readable WAV file";
        return nullptr;
    }

    const int keptChannels = channels >= 2 ? 2 : 1;
    const std::u8string stem = path.stem().u8string(); // UTF-8, also for non-ASCII names on Windows
    auto sample = makeSample(std::string(stem.begin(), stem.end()), static_cast<int>(sampleRate), keptChannels,
                             static_cast<std::int64_t>(frames));
    for (int c = 0; c < keptChannels; ++c) {
        float* dst = sample->channel(c);
        for (drwav_uint64 f = 0; f < frames; ++f)
            dst[f] = interleaved[f * channels + static_cast<unsigned int>(c)];
    }
    drwav_free(interleaved, nullptr);
    return sample;
}

} // namespace totem
