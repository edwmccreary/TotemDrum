#include "totem/engine/Room.h"

#include <algorithm>
#include <cmath>

namespace totem {

namespace {

constexpr float kPi = 3.14159265f;
constexpr float kLevel = 1.5f;        // a pad 1.5 m away sounds about as loud as when dry
constexpr float kLongestSeconds = 0.4f; // the longest path (about 137 m)
constexpr float kHeadRadius = 0.0875f;  // metres
constexpr float kGlide = 0.05f;         // most a delay changes per sample (a 5 % pitch bend while moving)
constexpr float kRearCutoff = 6000.0f;  // Hz straight behind, with headphones
constexpr float kRearCutoffSpeakers = 9000.0f;
constexpr float kWallCutoff = 500.0f;   // through a wall
constexpr float kShadowSmoothing = 0.3f; // per block
// The reverb lines, as shares of the time sound takes to cross the room once (mean free path).
constexpr float kLineShares[8] = {0.63f, 0.71f, 0.82f, 0.93f, 1.06f, 1.18f, 1.31f, 1.47f};
constexpr float kLeftSigns[8] = {1, -1, 1, -1, 1, 1, -1, -1};
constexpr float kRightSigns[8] = {1, 1, -1, -1, 1, -1, 1, -1};
constexpr float kInSigns[8] = {1, -1, -1, 1, -1, 1, 1, -1};

int powerOfTwoAtLeast(int n) {
    int p = 1;
    while (p < n)
        p *= 2;
    return p;
}

float lowPass(float hz, double sampleRate) {
    return 1.0f - std::exp(-2.0f * kPi * std::min(hz, 0.45f * static_cast<float>(sampleRate)) / static_cast<float>(sampleRate));
}

// Several low-pass cutoffs one after another, as one.
float combined(std::initializer_list<float> cutoffs) {
    float sum = 0.0f;
    for (float c : cutoffs)
        sum += 1.0f / c;
    return 1.0f / sum;
}

} // namespace

void Room::prepare(double sampleRate) {
    sampleRate_ = sampleRate;
    const int length = powerOfTwoAtLeast(static_cast<int>(kLongestSeconds * sampleRate) + 256);
    mask_ = length - 1;
    longest_ = length - 128;
    for (Pad& p : pads_)
        p.line.assign(static_cast<std::size_t>(length), 0.0f);
    const int lineLength = powerOfTwoAtLeast(static_cast<int>(0.1 * sampleRate) + 16);
    lineMask_ = lineLength - 1;
    for (auto& line : lines_)
        line.assign(static_cast<std::size_t>(lineLength), 0.0f);
    write_ = lineWrite_ = 0;
    silence();
    dirty_ = true;
}

void Room::silence() noexcept {
    for (Pad& p : pads_) {
        std::fill(p.line.begin(), p.line.end(), 0.0f);
        p.asleep = true;
        p.quiet = longest_;
        p.primed = false;
        for (auto& path : p.ears)
            for (Ear& e : path) {
                e.filter.z = 0.0f;
                e.shelf.x1 = e.shelf.y1 = 0.0f;
            }
    }
    for (auto& line : lines_)
        std::fill(line.begin(), line.end(), 0.0f);
    for (Filter& f : damping_)
        f.z = 0.0f;
    reverbAsleep_ = true;
    reverbQuiet_ = 0;
}

void Room::setParam(RoomParam param, float value) noexcept {
    if (roomParamValue(settings_, param) == value)
        return;
    applyRoomParam(settings_, param, value);
    dirty_ = true;
}

void Room::setPadParam(int pad, PadParam param, float value) noexcept {
    if (pad < 0 || pad >= kNumPads)
        return;
    if (param != PadParam::InRoom && param != PadParam::RoomX && param != PadParam::RoomY && param != PadParam::RoomZ)
        return;
    Pad& p = pads_[static_cast<std::size_t>(pad)];
    const bool was = p.settings.inRoom;
    applyPadParam(p.settings, param, value);
    if (p.settings.inRoom && !was)
        p.primed = false; // starts where it is, rather than gliding there
    dirty_ = true;
}

float* Room::bus(int pad) noexcept {
    if (pad < 0 || pad >= kNumPads || !pads_[static_cast<std::size_t>(pad)].settings.inRoom)
        return nullptr;
    return buses_[static_cast<std::size_t>(pad)].data();
}

void Room::clear(int numFrames) noexcept {
    for (std::size_t i = 0; i < pads_.size(); ++i)
        if (pads_[i].settings.inRoom)
            std::fill_n(buses_[i].data(), numFrames, 0.0f);
}

float Room::read(const std::vector<float>& line, int mask, float position) const noexcept {
    const float floor = std::floor(position);
    const int i = static_cast<int>(floor);
    const float frac = position - floor;
    const float a = line[static_cast<std::size_t>(i & mask)];
    const float b = line[static_cast<std::size_t>((i + 1) & mask)];
    return a + frac * (b - a);
}

void Room::update() noexcept {
    dirty_ = false;
    for (Pad& p : pads_)
        updatePad(p);

    // The reverb: its lines as long as the sound takes to cross the room, its loop as lossy as the
    // walls, its highs dying faster the softer they are.
    const float rate = static_cast<float>(sampleRate_);
    const float decay = std::max(room::decaySeconds(settings_), 0.01f);
    const float crossing = room::meanFreePath(settings_) / room::kSpeedOfSound * rate;
    float energy = 0.0f; // kept per pass, on average
    for (int i = 0; i < kLines; ++i) {
        const auto k = static_cast<std::size_t>(i);
        targetLength_[k] = std::clamp(crossing * kLineShares[i], 50.0f, static_cast<float>(lineMask_ - 4));
        loop_[k] = std::pow(10.0f, -3.0f * targetLength_[k] / (decay * rate));
        energy += loop_[k] * loop_[k] / kLines;
        damping_[k].a = lowPass(1500.0f + 14000.0f * std::pow(settings_.tone, 1.5f), sampleRate_);
    }
    if (length_[0] <= 0.0f)
        length_ = targetLength_;
    // As loud as the room's reverberant sound is, for a pad 1 m away: 16 pi (1 - a) / (S a).
    const float r = room::reflection(settings_);
    const float absorbed = 1.0f - r * r;
    const float surface = 2.0f * (settings_.width * settings_.depth + settings_.width * settings_.height +
                                  settings_.depth * settings_.height);
    const float reverberant = 16.0f * kPi * (1.0f - absorbed) / (surface * absorbed);
    reverbInGain_ = 1.0f / std::sqrt(static_cast<float>(kLines));
    // The network keeps `energy` of its sound each pass, so a sound sent in comes out
    // energy / (1 - energy) times, shared by the 8 lines; each ear should get as much as a pad
    // straight ahead (half its energy) times `reverberant`.
    reverbOut_ = kLevel * std::sqrt(4.0f * reverberant * (1.0f - energy) / std::max(energy, 1e-6f));
    if (!room::inside(settings_, room::listenerPlace(settings_)))
        reverbOut_ *= room::transmission(settings_); // heard from outside
}

void Room::updatePad(Pad& pad) noexcept {
    if (!pad.settings.inRoom && pad.asleep)
        return;
    const RoomSettings& s = settings_;
    const float rate = static_cast<float>(sampleRate_);
    const RoomVec listener = room::listenerPlace(s);
    const RoomVec source = room::padPlace(s, pad.settings);
    std::array<room::Path, 1 + room::kWalls> paths;
    const int count = room::paths(s, source, listener, paths);
    pad.paths = count;

    // Which way the listener faces.
    const float facing = s.facing * kPi / 180.0f;
    const RoomVec forward{std::sin(facing), std::cos(facing), 0.0f};
    const RoomVec right{std::cos(facing), -std::sin(facing), 0.0f};
    const float wallCutoff = 1500.0f + 18000.0f * std::pow(s.tone, 1.5f);

    for (int i = 0; i < count; ++i) {
        const room::Path& path = paths[static_cast<std::size_t>(i)];
        RoomVec d = path.from - listener;
        const float distance = length(d);
        d = distance > 1e-4f ? d * (1.0f / distance) : RoomVec{forward.x, forward.y, 0.0f};
        const float side = std::clamp(d.x * right.x + d.y * right.y, -1.0f, 1.0f); // + = to the right
        const float ahead = std::clamp(d.x * forward.x + d.y * forward.y, -1.0f, 1.0f);
        const float up = std::clamp(d.z, -1.0f, 1.0f);
        const float delay = std::clamp(path.distance / room::kSpeedOfSound * rate, 1.0f, static_cast<float>(longest_ - 64));
        const float behind = std::max(0.0f, -ahead);
        const float rear = s.headphones ? kRearCutoff : kRearCutoffSpeakers;
        float cutoff = combined({22000.0f / (1.0f + path.distance / 12.0f), // the air
                                 behind > 0.0f ? rear / behind : 1e9f,
                                 path.echo ? wallCutoff : 1e9f,
                                 path.throughWall ? kWallCutoff : 1e9f});
        const float low = lowPass(cutoff, sampleRate_);
        const float gain = kLevel * path.gain;
        auto& ears = pad.ears[static_cast<std::size_t>(i)];
        if (s.headphones) {
            // The far ear hears it later (Woodworth) and in the head's shadow (Brown and Duda).
            const float lateral = std::asin(side);
            const float lag = kHeadRadius / room::kSpeedOfSound * (std::abs(lateral) + std::abs(side)) * rate;
            // The outer ear's echoes: later the higher the sound comes from, fading from behind.
            const float azimuth = std::atan2(side, ahead);
            const float elevation = std::asin(up);
            const float scale = rate / 44100.0f;
            for (int e = 0; e < 2; ++e) {
                Ear& ear = ears[static_cast<std::size_t>(e)];
                const float towards = e == 0 ? -side : side; // cos of the angle from this ear's axis
                const float theta = std::acos(towards) * 180.0f / kPi;
                ear.targetShadow = 1.05f + 0.95f * std::cos(theta / 150.0f * kPi);
                ear.targetDelay = delay + (towards < 0.0f ? lag : 0.0f);
                ear.targetGain = gain * 0.75f;
                ear.low = low;
                const bool pinna = !path.echo;
                const float front = std::cos(azimuth / 2.0f);
                ear.pinnaDelay[0] = (1.0f * front * std::sin(90.0f * kPi / 180.0f - elevation) + 2.0f) * scale;
                ear.pinnaDelay[1] = (5.0f * front * std::sin(90.0f * kPi / 180.0f - elevation) + 4.0f) * scale;
                ear.pinnaGain[0] = pinna ? 0.5f : 0.0f;
                ear.pinnaGain[1] = pinna ? -0.45f : 0.0f;
            }
        } else {
            // Speakers: panned by the direction, equal power.
            const float angle = (side + 1.0f) * 0.25f * kPi;
            const float pans[2] = {std::cos(angle), std::sin(angle)};
            for (int e = 0; e < 2; ++e) {
                Ear& ear = ears[static_cast<std::size_t>(e)];
                ear.targetShadow = 1.0f;
                ear.targetDelay = delay;
                ear.targetGain = gain * pans[e];
                ear.low = low;
                ear.pinnaGain[0] = ear.pinnaGain[1] = 0.0f;
            }
        }
        if (!pad.primed)
            for (Ear& ear : ears) {
                ear.delay = ear.targetDelay;
                ear.gain = ear.targetGain;
                ear.shadow = ear.targetShadow;
            }
    }
    for (int i = count; i < 1 + room::kWalls; ++i)
        for (Ear& ear : pad.ears[static_cast<std::size_t>(i)])
            ear.targetGain = 0.0f; // fades out, then is skipped
    pad.primed = true;

    // The reverb hears the pad after it has crossed the room about once.
    const bool sourceIn = room::inside(s, source), listenerIn = room::inside(s, listener);
    pad.reverbSend = sourceIn ? 1.0f : listenerIn ? room::transmission(s) : 0.0f;
    pad.reverbDelay = std::clamp((paths[0].distance + 0.5f * room::meanFreePath(s)) / room::kSpeedOfSound * rate,
                                 1.0f, static_cast<float>(longest_ - 64));
}

void Room::process(float* outL, float* outR, int numFrames, float* const* padL, float* const* padR) noexcept {
    numFrames = std::min(numFrames, kMaxBlock);
    if (dirty_)
        update();
    std::fill_n(reverbIn_.data(), numFrames, 0.0f);
    bool anySend = false;

    // The ear's shadow as a filter: (1 + alpha tau s) / (1 + tau s), tau = a / 2c, by the bilinear transform.
    const float tauK = kHeadRadius / (2.0f * room::kSpeedOfSound) * 2.0f * static_cast<float>(sampleRate_);

    for (std::size_t index = 0; index < pads_.size(); ++index) {
        Pad& pad = pads_[index];
        const float* in = pad.settings.inRoom ? buses_[index].data() : nullptr;
        bool sent = false;
        if (in != nullptr)
            for (int i = 0; i < numFrames && !sent; ++i)
                sent = in[i] != 0.0f;
        if (sent) {
            if (pad.asleep) { // the line holds old sound: start afresh
                std::fill(pad.line.begin(), pad.line.end(), 0.0f);
                pad.asleep = false;
                pad.primed = false; // where it is now: no gliding from where it was
                updatePad(pad);
            }
            pad.quiet = 0;
        } else {
            pad.quiet += numFrames;
            if (pad.asleep || pad.quiet > longest_ + 4096) {
                pad.asleep = true;
                continue;
            }
        }

        for (int i = 0; i < numFrames; ++i)
            pad.line[static_cast<std::size_t>((write_ + i) & mask_)] = in != nullptr ? in[i] * 0.70710678f : 0.0f;

        for (int p = 0; p < 1 + room::kWalls; ++p) {
            for (int e = 0; e < 2; ++e) {
                Ear& ear = pad.ears[static_cast<std::size_t>(p)][static_cast<std::size_t>(e)];
                if (ear.gain == 0.0f && ear.targetGain == 0.0f)
                    continue;
                ear.shadow += kShadowSmoothing * (ear.targetShadow - ear.shadow);
                const float norm = 1.0f / (1.0f + tauK);
                ear.shelf.b0 = (1.0f + ear.shadow * tauK) * norm;
                ear.shelf.b1 = (1.0f - ear.shadow * tauK) * norm;
                ear.shelf.a1 = (1.0f - tauK) * norm;
                ear.filter.a = ear.low;
                const float gainStep = (ear.targetGain - ear.gain) / static_cast<float>(numFrames);
                float* const* own = e == 0 ? padL : padR;
                float* out = own != nullptr && own[index] != nullptr ? own[index] : e == 0 ? outL : outR;
                const bool pinna = ear.pinnaGain[0] != 0.0f || ear.pinnaGain[1] != 0.0f;
                for (int i = 0; i < numFrames; ++i) {
                    ear.delay += std::clamp(ear.targetDelay - ear.delay, -kGlide, kGlide);
                    const float at = static_cast<float>(write_ + i) - ear.delay;
                    float x = read(pad.line, mask_, at);
                    if (pinna)
                        x += ear.pinnaGain[0] * read(pad.line, mask_, at - ear.pinnaDelay[0]) +
                             ear.pinnaGain[1] * read(pad.line, mask_, at - ear.pinnaDelay[1]);
                    x = ear.shelf.run(ear.filter.run(x));
                    ear.gain += gainStep;
                    out[i] += x * ear.gain;
                }
                ear.gain = ear.targetGain;
            }
        }

        if (pad.reverbSend > 0.0f) {
            anySend = true;
            for (int i = 0; i < numFrames; ++i)
                reverbIn_[static_cast<std::size_t>(i)] +=
                    pad.reverbSend * read(pad.line, mask_, static_cast<float>(write_ + i) - pad.reverbDelay);
        }
    }
    write_ = (write_ + numFrames) & mask_;

    // The reverb.
    if (anySend) {
        if (reverbAsleep_)
            for (auto& line : lines_)
                std::fill(line.begin(), line.end(), 0.0f);
        reverbAsleep_ = false;
        reverbQuiet_ = 0;
    } else if (!reverbAsleep_) {
        reverbQuiet_ += numFrames;
        const float seconds = std::max(room::decaySeconds(settings_), 0.05f) * 1.2f;
        if (static_cast<float>(reverbQuiet_) > seconds * static_cast<float>(sampleRate_))
            reverbAsleep_ = true;
    }
    if (reverbAsleep_)
        return;
    const float outStep = (reverbOut_ - reverbOutNow_) / static_cast<float>(numFrames);
    for (int i = 0; i < numFrames; ++i) {
        std::array<float, kLines> y{};
        for (int k = 0; k < kLines; ++k) {
            const auto n = static_cast<std::size_t>(k);
            length_[n] += 0.0005f * (targetLength_[n] - length_[n]);
            const float out = read(lines_[n], lineMask_, static_cast<float>(lineWrite_) - length_[n]);
            y[n] = damping_[n].run(out) * loop_[n];
        }
        float left = 0.0f, right = 0.0f;
        for (int k = 0; k < kLines; ++k) {
            left += kLeftSigns[k] * y[static_cast<std::size_t>(k)];
            right += kRightSigns[k] * y[static_cast<std::size_t>(k)];
        }
        // Mix the lines into each other (Hadamard: loses nothing) and feed them back.
        for (int h = 1; h < kLines; h *= 2)
            for (int a = 0; a < kLines; a += 2 * h)
                for (int b = a; b < a + h; ++b) {
                    const float u = y[static_cast<std::size_t>(b)], v = y[static_cast<std::size_t>(b + h)];
                    y[static_cast<std::size_t>(b)] = u + v;
                    y[static_cast<std::size_t>(b + h)] = u - v;
                }
        const float x = reverbIn_[static_cast<std::size_t>(i)] * reverbInGain_;
        constexpr float kNorm = 0.35355339f; // 1 / sqrt(8)
        for (int k = 0; k < kLines; ++k)
            lines_[static_cast<std::size_t>(k)][static_cast<std::size_t>(lineWrite_)] =
                y[static_cast<std::size_t>(k)] * kNorm + kInSigns[k] * x;
        lineWrite_ = (lineWrite_ + 1) & lineMask_;
        reverbOutNow_ += outStep;
        outL[i] += left * reverbOutNow_ * kNorm;
        outR[i] += right * reverbOutNow_ * kNorm;
    }
    reverbOutNow_ = reverbOut_;
}

} // namespace totem
