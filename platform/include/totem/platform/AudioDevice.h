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
    // "" = automatic: headphones when plugged in, else a TV or monitor (HDMI, DisplayPort), else the
    // system default; and it follows as they are plugged in and out (see follow()). Otherwise a
    // case-insensitive name substring, kept to.
    std::string device;
    unsigned sampleRate = 48000;
    unsigned bufferFrames = 128; // 128 frames @ 48 kHz = 2.7 ms per buffer
    unsigned numBuffers = 2;     // ALSA periods; lower = less latency, more dropout risk
};

enum class OutputKind { Speakers, Headphones, Display, Other };

struct AudioDeviceInfo {
    std::string name;
    unsigned outputChannels = 0;
    unsigned preferredSampleRate = 0;
    bool isDefault = false;
    OutputKind kind = OutputKind::Other;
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
    // The output the automatic choice would take now: headphones, else a display, else the system
    // default. "" = no choice to make here (not WASAPI, or not Windows): the API's default is used.
    static std::string preferredOutput(const std::string& api);

    // Call regularly from the opening thread. Opened with an automatic device, it checks about once a
    // second which output is preferred and moves the stream there when that changed or its device
    // went away. Returns true when it moved (or tried to: see `error`).
    bool follow(std::string& error);
    bool automatic() const; // opened with config.device ""

    bool open(const AudioDeviceConfig& config, AudioCallback& callback, std::string& error);
    void close();

    bool isOpen() const;
    std::string apiName() const;
    std::string deviceName() const;
    OutputKind outputKind() const; // of the open device: headphones, a display, ...
    double sampleRate() const;
    unsigned bufferFrames() const;
    double latencyMs() const;        // as reported by the driver
    std::uint64_t underruns() const; // output underflows reported since open

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace totem::platform
