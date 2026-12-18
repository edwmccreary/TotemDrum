#include "totem/hal/TrillBar.h"

#include <algorithm>
#include <array>
#include <cstdio>

namespace totem::hal {

namespace {

// Memory map (7.3)
constexpr std::uint8_t kOffsetCommand = 0;
constexpr std::uint8_t kOffsetStatus = 3; // the payload follows at 4

// Commands (7.5)
constexpr std::uint8_t kMode = 1;
constexpr std::uint8_t kScanSettings = 2;
constexpr std::uint8_t kPrescaler = 3;
constexpr std::uint8_t kNoiseThreshold = 4;
constexpr std::uint8_t kUpdateBaseline = 6;
constexpr std::uint8_t kMinimumSize = 7;
constexpr std::uint8_t kReset = 12;
constexpr std::uint8_t kScanTrigger = 15;
constexpr std::uint8_t kIdentify = 255;
constexpr std::uint8_t kAck = 254;

// Command arguments
constexpr std::uint8_t kModeCentroid = 0; // the sensor works out the touches
constexpr std::uint8_t kSpeedUltraFast = 0;
constexpr std::uint8_t kPrescalerBar = 2;
constexpr std::uint8_t kTriggerOff = 0;
constexpr std::uint8_t kTriggerOnRead = 1;
constexpr std::uint8_t kDeviceBar = 1;
constexpr std::uint8_t kRequiredFirmware = 3;

// Status byte (7.6)
constexpr std::uint8_t kStatusFrameId = 0x3F;
constexpr std::uint8_t kStatusInitialised = 0x80;

constexpr int kNumChannels = 26;
constexpr float kMaxPosition = 128.0f * (kNumChannels - 1); // 7.7.1
constexpr float kMaxSizeAt12Bits = 4566.0f;                 // from Bela's library
constexpr int kNoTouch = 0xFFFF;

constexpr std::chrono::milliseconds kAckTimeout{200};
constexpr std::chrono::milliseconds kAckPoll{1};

// Touch sizes are sums of raw readings, so they grow with the resolution.
float maxSize(int bits) { return kMaxSizeAt12Bits * static_cast<float>(1 << bits) / 4096.0f; }

} // namespace

TrillBar::TrillBar(I2cBus& bus, std::uint8_t address, const TrillSettings& settings)
    : bus_(bus), address_(address), settings_(settings) {
    settings_.bits = std::clamp(settings_.bits, 9, 16);
}

std::chrono::microseconds TrillBar::scanTime(int bits) {
    constexpr int kPerChannel[] = {57, 78, 125, 205, 380, 720, 1400, 2800}; // 9..16 bits
    return std::chrono::microseconds(kPerChannel[std::clamp(bits, 9, 16) - 9] * kNumChannels);
}

bool TrillBar::reset() {
    const std::uint8_t message[] = {kOffsetCommand, kReset};
    return bus_.write(address_, message);
}

// Sends a command and waits for the sensor to confirm it (7.4).
bool TrillBar::command(std::uint8_t code, std::initializer_list<std::uint8_t> arguments,
                       std::span<std::uint8_t, 3> reply) {
    std::array<std::uint8_t, 4> message{kOffsetCommand, code};
    std::copy(arguments.begin(), arguments.end(), message.begin() + 2);
    if (!bus_.write(address_, std::span(message).first(2 + arguments.size())))
        return false;
    for (std::chrono::milliseconds waited{0}; waited < kAckTimeout; waited += kAckPoll) {
        bus_.wait(kAckPoll);
        // Reads start at the offset written last, which is the command area.
        if (!bus_.read(address_, reply))
            return false;
        if (reply[0] == kAck && (reply[1] == code || code == kIdentify))
            return true;
    }
    return false;
}

bool TrillBar::setup(std::string& error) {
    std::array<std::uint8_t, 3> reply{};
    auto fail = [&](const std::string& why) {
        char where[32];
        std::snprintf(where, sizeof(where), "Trill Bar at 0x%02X: ", address_);
        error = where + why;
        return false;
    };

    // Pause scanning while configuring, so the sensor answers quickly.
    if (!command(kScanTrigger, {kTriggerOff}, reply))
        return fail("no answer (not connected, or firmware older than 3)");
    if (!command(kIdentify, {}, reply))
        return fail("did not identify itself");
    if (reply[1] != kDeviceBar)
        return fail("a different device is at this address (type " + std::to_string(reply[1]) + ")");
    if (reply[2] < kRequiredFirmware)
        return fail("needs firmware 3 (revision C), has " + std::to_string(reply[2]));

    const auto bits = static_cast<std::uint8_t>(settings_.bits);
    const auto threshold = static_cast<std::uint8_t>(
        std::clamp(settings_.noiseThreshold * static_cast<float>(1 << bits) + 0.5f, 0.0f, 255.0f));
    const auto minSize =
        static_cast<std::uint16_t>(std::clamp(settings_.minimumSize * maxSize(bits), 0.0f, 65535.0f));

    const bool ok = command(kMode, {kModeCentroid}, reply) && command(kPrescaler, {kPrescalerBar}, reply) &&
                    command(kScanSettings, {kSpeedUltraFast, bits}, reply) &&
                    command(kMinimumSize,
                            {static_cast<std::uint8_t>(minSize >> 8), static_cast<std::uint8_t>(minSize & 0xFF)},
                            reply) &&
                    command(kUpdateBaseline, {}, reply) && command(kNoiseThreshold, {threshold}, reply) &&
                    command(kScanTrigger, {kTriggerOnRead}, reply);
    if (!ok)
        return fail("stopped answering during setup");

    // From now on every read starts at the status byte.
    const std::uint8_t offset[] = {kOffsetStatus};
    if (!bus_.write(address_, offset))
        return fail("stopped answering during setup");
    bus_.wait(std::chrono::milliseconds(1));
    lastFrameId_ = -1;
    return true;
}

TrillBar::ReadResult TrillBar::read(StripFrame& frame) {
    std::array<std::uint8_t, 1 + kPayloadBytes> data{};
    if (!bus_.read(address_, data))
        return ReadResult::Error;
    // A restarted sensor has forgotten our settings, and clears this bit until it is identified.
    const std::uint8_t status = data[0];
    if ((status & kStatusInitialised) == 0)
        return ReadResult::NeedsSetup;
    const int frameId = status & kStatusFrameId;
    // The first read after setup only starts a scan; what it returns is left over from before.
    const bool isNew = lastFrameId_ >= 0 && frameId != lastFrameId_;
    lastFrameId_ = frameId;
    if (!isNew)
        return ReadResult::NoNewFrame;
    frame = decode(std::span(data).last<kPayloadBytes>(), settings_.bits);
    return ReadResult::NewFrame;
}

StripFrame TrillBar::decode(std::span<const std::uint8_t, kPayloadBytes> payload, int bits) {
    auto word = [&](int index) {
        const auto i = static_cast<std::size_t>(index) * 2;
        return payload[i] << 8 | payload[i + 1];
    };
    StripFrame frame;
    for (int t = 0; t < kMaxTouchesPerPad; ++t) {
        const int position = word(t);
        if (position == kNoTouch)
            break; // the remaining entries are unused too
        const int size = word(kMaxTouchesPerPad + t);
        frame.touches[t] = {std::clamp(static_cast<float>(position) / kMaxPosition, 0.0f, 1.0f),
                            std::clamp(static_cast<float>(size) / maxSize(bits), 0.0f, 1.0f)};
        ++frame.count;
    }
    return frame;
}

} // namespace totem::hal
