#include "totem/app/DemoKit.h"

#include "totem/engine/SampleLoader.h"

#include <cmath>
#include <random>

namespace totem::app {

namespace {

constexpr double kTwoPi = 6.28318530717958647692;

std::shared_ptr<const Sample> makeKick(int sr) {
    auto s = makeSample("Demo Kick", sr, 1, sr / 2);
    float* d = s->channel(0);
    double phase = 0.0;
    for (std::int64_t i = 0; i < s->numFrames; ++i) {
        const double t = static_cast<double>(i) / sr;
        const double freq = 50.0 + 110.0 * std::exp(-t * 30.0);
        phase += kTwoPi * freq / sr;
        d[i] = static_cast<float>(0.9 * std::sin(phase) * std::exp(-t * 7.0));
    }
    return s;
}

std::shared_ptr<const Sample> makeSnare(int sr, std::mt19937& rng) {
    std::uniform_real_distribution<float> noise(-1.0f, 1.0f);
    auto s = makeSample("Demo Snare", sr, 1, sr / 4);
    float* d = s->channel(0);
    for (std::int64_t i = 0; i < s->numFrames; ++i) {
        const double t = static_cast<double>(i) / sr;
        const double tone = std::sin(kTwoPi * 185.0 * t) * std::exp(-t * 25.0);
        const double rattle = noise(rng) * std::exp(-t * 18.0);
        d[i] = static_cast<float>(0.4 * tone + 0.5 * rattle);
    }
    return s;
}

std::shared_ptr<const Sample> makeHat(int sr, std::mt19937& rng, const char* name, double seconds, double decay) {
    std::uniform_real_distribution<float> noise(-1.0f, 1.0f);
    auto s = makeSample(name, sr, 1, static_cast<std::int64_t>(sr * seconds));
    float* d = s->channel(0);
    float prev = 0.0f;
    for (std::int64_t i = 0; i < s->numFrames; ++i) {
        const double t = static_cast<double>(i) / sr;
        const float n = noise(rng);
        d[i] = static_cast<float>(0.4 * (n - prev) * std::exp(-t * decay)); // crude high-pass
        prev = n;
    }
    return s;
}

} // namespace

std::vector<std::shared_ptr<const Sample>> makeDemoKit(int sampleRate) {
    std::mt19937 rng(1234);
    return {makeKick(sampleRate), makeSnare(sampleRate, rng),
            makeHat(sampleRate, rng, "Demo Closed Hat", 0.1, 60.0),
            makeHat(sampleRate, rng, "Demo Open Hat", 0.6, 6.0)};
}

} // namespace totem::app
