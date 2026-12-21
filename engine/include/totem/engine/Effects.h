#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace totem {

// Audio effects on a pad's sound. Each pad has kEffectSlots slots, run in order; each effect is
// either before the room (on the pad's own sound, which then goes into the room and is heard
// from where the pad stands) or after it (on the pad's sound as it reaches the listener: straight
// and off the walls; the room's own reverb tail is shared by all pads and isn't put through it).
// A pad that isn't in the room runs both, the ones before first.
inline constexpr int kEffectSlots = 4;
inline constexpr int kMaxEffectParams = 8;

enum class EffectType : std::uint8_t { None, Delay, Reverb, Count };
enum class EffectPlace : std::uint8_t { BeforeRoom, AfterRoom };

struct EffectParamInfo {
    const char* name;
    const char* unit;
    float min;
    float max;
    float initial;
    bool logarithmic = false;
    std::span<const char* const> choices = {}; // a choice of these (value = index), e.g. Off / On
};

struct EffectInfo {
    const char* name;
    std::span<const EffectParamInfo> params;
};

const EffectInfo& effectInfo(EffectType type) noexcept;

// Delay settings:
//   Sync       0 = Time in milliseconds, 1 = Note, a length in beats of the tempo
//   Time       ms between echoes when not synced
//   Note       when synced: kDelayNotes
//   Feedback   how much of each echo comes back as the next
//   Tone       the echoes lose the highs above this, each a little more
//   Ping-pong  echoes go left, right, left...
//   Mix        0 = only the sound itself .. 0.5 = both in full .. 1 = only the echoes
namespace delay { enum { Sync, Time, Note, Feedback, Tone, PingPong, Mix }; }
// Reverb settings:
//   Size       0 small .. 1 large: how far apart the reflections are
//   Decay      seconds for the tail to die away by 60 dB
//   Tone       the tail loses the highs above this
//   Pre-delay  ms before the tail starts
//   Width      0 = mono .. 1 = full stereo
//   Mix        as for the delay
namespace reverb { enum { Size, Decay, Tone, PreDelay, Width, Mix }; }

struct DelayNote {
    const char* name;
    double beats;
};
inline constexpr DelayNote kDelayNotes[] = {
    {"1/32", 0.125},       {"1/16 T", 1.0 / 6.0}, {"1/16", 0.25}, {"1/16 D", 0.375}, {"1/8 T", 1.0 / 3.0},
    {"1/8", 0.5},          {"1/8 D", 0.75},       {"1/4 T", 2.0 / 3.0}, {"1/4", 1.0}, {"1/4 D", 1.5},
    {"1/2 T", 4.0 / 3.0}, {"1/2", 2.0},          {"1/2 D", 3.0}, {"1/1", 4.0},
};
inline constexpr double kMaxDelaySeconds = 4.0; // longer synced times are kept to this

// One slot's effect, as set. Settings are in their own units (ms, Hz, ...).
struct EffectSettings {
    EffectType type = EffectType::None;
    EffectPlace place = EffectPlace::AfterRoom;
    bool on = true;
    std::array<float, kMaxEffectParams> params{};

    bool operator==(const EffectSettings&) const = default;
};
using PadEffects = std::array<EffectSettings, kEffectSlots>;

// A new effect of the type, with its settings as they start.
EffectSettings makeEffect(EffectType type, EffectPlace place = EffectPlace::AfterRoom);
// Keeps a setting to its range (and a choice to a whole number).
float clampEffectParam(EffectType type, int param, float value) noexcept;

// What the effects need to know as they run.
struct EffectContext {
    double samplesPerBeat = 24000.0; // the tempo, for synced delays
};

class Effect {
public:
    virtual ~Effect() = default;
    virtual void setParam(int param, float value) noexcept = 0;
    // In place: l and r hold the sound coming in and get the sound going out.
    virtual void process(float* l, float* r, int numFrames, const EffectContext& context) noexcept = 0;
    // How long, in samples, a sound can stay inside before it comes out.
    virtual int memory() const noexcept = 0;
};

// The effects of one pad, ready to play. Built on the control thread (it allocates), then played
// on the audio thread: setParam() and process() don't allocate.
class EffectChain {
public:
    EffectChain(const PadEffects& effects, double sampleRate);

    bool empty() const noexcept;
    bool has(EffectPlace place) const noexcept;
    void setParam(int slot, int param, float value) noexcept;
    // Runs the effects in that place, in slot order. An effect whose input has been silent for
    // longer than it can hold a sound rests.
    void process(EffectPlace place, float* l, float* r, int numFrames, const EffectContext& context) noexcept;

private:
    struct Slot {
        std::unique_ptr<Effect> effect; // nullptr = empty or off
        EffectPlace place = EffectPlace::AfterRoom;
        long long silentFor = 0;
    };
    std::array<Slot, kEffectSlots> slots_;
};

std::unique_ptr<EffectChain> makeEffectChain(const PadEffects& effects, double sampleRate); // nullptr: no effects

} // namespace totem
