#pragma once

#include "totem/engine/Instrument.h"
#include "totem/engine/PadSettings.h"
#include "totem/engine/Sample.h"

#include <cstdint>

namespace totem {

// One playing instance of a sample. Owned and used only by the audio thread.
class Voice {
public:
    struct StartParams {
        const Sample* sample = nullptr;
        int pad = -1;
        float pitch = kDefaultPitch; // MIDI note; transposes the sample by (pitch - 60) semitones
        NoteSource source = NoteSource::Live;
        float velocity = 1.0f;
        PadSettings settings;
        double outputSampleRate = 48000.0;
        std::uint64_t order = 0; // monotonically increasing, used for voice stealing
    };

    void start(const StartParams& p) noexcept;
    void release() noexcept;
    // Releases over at most `samples` frames (shorter than the pad's release if that is longer).
    void fadeOut(int samples) noexcept;
    void kill() noexcept;
    void setPressure(float pressure) noexcept;
    // Envelope change per frame: after release() (`release`), and while still held (`damp`, 0 = none).
    void setReleaseSteps(float release, float damp) noexcept {
        releaseStep_ = release;
        dampStep_ = damp;
    }
    float releaseStep() const noexcept { return releaseStep_; }

    bool isActive() const noexcept { return stage_ != Stage::Off; }
    bool isReleasing() const noexcept { return stage_ == Stage::Release; }
    int pad() const noexcept { return pad_; }
    float pitch() const noexcept { return pitch_; }
    NoteSource source() const noexcept { return source_; }
    const Sample* sample() const noexcept { return sample_; }
    std::uint64_t order() const noexcept { return order_; }

    // Adds this voice's output to outL/outR.
    void render(float* outL, float* outR, int numFrames) noexcept;

private:
    enum class Stage : std::uint8_t { Off, Attack, Sustain, Release };

    const Sample* sample_ = nullptr;
    int pad_ = -1;
    float pitch_ = kDefaultPitch;
    NoteSource source_ = NoteSource::Live;
    std::uint64_t order_ = 0;

    double position_ = 0.0;
    double increment_ = 1.0;
    float gainL_ = 0.0f;
    float gainR_ = 0.0f;

    Stage stage_ = Stage::Off;
    float env_ = 0.0f;
    float attackStep_ = 1.0f;
    float releaseStep_ = 1.0f;
    float dampStep_ = 0.0f;

    float pressure_ = 1.0f;
    float pressureTarget_ = 1.0f;
    float pressureAmount_ = 0.0f;
    float pressureCoeff_ = 1.0f;
};

} // namespace totem
