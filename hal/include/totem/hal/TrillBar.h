#pragma once

#include "totem/hal/I2cBus.h"
#include "totem/hal/TouchTracker.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <string>

namespace totem::hal {

struct TrillSettings {
    int bits = 12;                          // 9..16: more bits = less noise, but slower scans
    float noiseThreshold = 40.0f / 4096.0f; // readings below this fraction of full scale are ignored
    float minimumSize = 0.0f;               // ignore touches smaller than this (0..1)
};

// Driver for one Bela Trill Bar touch strip (revision C, firmware 3) on an I2C bus.
// Written from the Trill datasheet v1.3 (section numbers below refer to it) and checked against
// Bela's own library: https://github.com/BelaPlatform/Trill
//
// The sensor does the finger detection itself and reports up to 5 touches, each with a position
// and a size. Every read also starts its next scan, so a read returns the scan before it.
class TrillBar {
public:
    static constexpr std::uint8_t kFirstAddress = 0x20; // default; solder pads select 0x20..0x28
    static constexpr std::size_t kPayloadBytes = 20;    // 5 positions then 5 sizes, 16 bits each
    static constexpr std::chrono::milliseconds kResetTime{500};

    enum class ReadResult {
        NewFrame,   // `frame` was filled in
        NoNewFrame, // the scan isn't finished yet; `frame` is untouched
        NeedsSetup, // the sensor restarted (e.g. a power dip): call setup() again
        Error,      // no answer
    };

    TrillBar(I2cBus& bus, std::uint8_t address, const TrillSettings& settings);

    // Restarts the sensor. Wait kResetTime before calling setup().
    bool reset();

    // Checks that this is a Trill Bar and configures it. Nothing may be touching the strip: the
    // sensor measures its "no touch" level here.
    bool setup(std::string& error);

    ReadResult read(StripFrame& frame);

    std::uint8_t address() const { return address_; }

    // Time the sensor needs to scan its whole length (table 7, fastest speed).
    static std::chrono::microseconds scanTime(int bits);
    static StripFrame decode(std::span<const std::uint8_t, kPayloadBytes> payload, int bits);

private:
    bool command(std::uint8_t code, std::initializer_list<std::uint8_t> arguments, std::span<std::uint8_t, 3> reply);

    I2cBus& bus_;
    std::uint8_t address_;
    TrillSettings settings_;
    int lastFrameId_ = -1;
};

} // namespace totem::hal
