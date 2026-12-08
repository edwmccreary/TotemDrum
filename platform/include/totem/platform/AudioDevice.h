#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace totem::platform {

// Implemented by whatever produces audio (the app wraps the Engine in one of these).
class AudioCallback {
public:
    virtual ~AudioCallback() = default;
    // Called on the opening thread before the stream starts, with the real stream settings.
    virtual void audioPrepare(double sampleRate, int bufferFrames) = 0;
    // Called on the real-time audio thread. outputs[c] holds numFrames samples (non-interleaved).
    virtual void audioRender(float* const* outputs, int numChannels, int numFrames) noexcept = 0;
};

struct AudioDeviceConfig {
    std::string api;          // "" = platform default; "wasapi", "asio" (Windows); "alsa", "jack" (Linux)
    std::string device;       // "" = default output; otherwise a case-insensitive name substring
    unsigned sampleRate = 48000;
    unsigned bufferFrames = 128; // 128 frames @ 48 kHz = 2.7 ms per buffer
    unsigned numBuffers = 2;     // ALSA periods; lower = less latency, more dropout risk
};

struct AudioDeviceInfo {
    std::string name;
    unsigned outputChannels = 0;
    unsigned preferredSampleRate = 0;
    bool isDefault = false;
};

// A stereo output stream. Not thread-safe: open/close from one (control) thread.
class AudioDevice {
public:
    AudioDevice();
    ~AudioDevice();
    AudioDevice(const AudioDevice&) = delete;
    AudioDevice& operator=(const AudioDevice&) = delete;

    static std::vector<std::string> availableApis();
    static std::vector<AudioDeviceInfo> listOutputDevices(const std::string& api);

    bool open(const AudioDeviceConfig& config, AudioCallback& callback, std::string& error);
    void close();

    bool isOpen() const;
    std::string apiName() const;
    std::string deviceName() const;
    double sampleRate() const;
    unsigned bufferFrames() const;
    double latencyMs() const;        // as reported by the driver
    std::uint64_t underruns() const; // output underflows reported since open

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace totem::platform
