#include "totem/platform/AudioDevice.h"

#include <RtAudio.h>

#include <algorithm>
#include <atomic>
#include <cctype>

namespace totem::platform {

namespace {

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return s;
}

RtAudio::Api resolveApi(const std::string& name) {
    if (!name.empty())
        return RtAudio::getCompiledApiByName(toLower(name));
#if defined(_WIN32)
    return RtAudio::WINDOWS_WASAPI;
#elif defined(__linux__)
    return RtAudio::LINUX_ALSA;
#else
    return RtAudio::UNSPECIFIED;
#endif
}

} // namespace

struct AudioDevice::Impl {
    std::unique_ptr<RtAudio> rt;
    AudioCallback* callback = nullptr;
    std::string lastError;
    std::string deviceName;
    double sampleRate = 0.0;
    unsigned bufferFrames = 0;
    std::atomic<std::uint64_t> underruns{0};

    static int rtCallback(void* output, void* /*input*/, unsigned int numFrames, double /*streamTime*/,
                          RtAudioStreamStatus status, void* user) {
        auto* self = static_cast<Impl*>(user);
        if (status & RTAUDIO_OUTPUT_UNDERFLOW)
            self->underruns.fetch_add(1, std::memory_order_relaxed);
        auto* out = static_cast<float*>(output);
        float* channels[2] = {out, out + numFrames};
        self->callback->audioRender(channels, 2, static_cast<int>(numFrames));
        return 0;
    }
};

AudioDevice::AudioDevice() : impl_(std::make_unique<Impl>()) {}

AudioDevice::~AudioDevice() { close(); }

std::vector<std::string> AudioDevice::availableApis() {
    std::vector<RtAudio::Api> apis;
    RtAudio::getCompiledApi(apis);
    std::vector<std::string> names;
    for (auto api : apis)
        names.push_back(RtAudio::getApiName(api));
    return names;
}

std::vector<AudioDeviceInfo> AudioDevice::listOutputDevices(const std::string& api) {
    std::vector<AudioDeviceInfo> result;
    RtAudio rt(resolveApi(api));
    rt.showWarnings(false);
    for (unsigned id : rt.getDeviceIds()) {
        const RtAudio::DeviceInfo info = rt.getDeviceInfo(id);
        if (info.outputChannels == 0)
            continue;
        result.push_back({info.name, info.outputChannels, info.preferredSampleRate, info.isDefaultOutput});
    }
    return result;
}

bool AudioDevice::open(const AudioDeviceConfig& config, AudioCallback& callback, std::string& error) {
    close();

    const RtAudio::Api api = resolveApi(config.api);
    if (api == RtAudio::UNSPECIFIED && !config.api.empty()) {
        error = "audio API '" + config.api + "' is not compiled in";
        return false;
    }

    Impl* impl = impl_.get();
    impl->lastError.clear();
    impl->rt = std::make_unique<RtAudio>(
        api, [impl](RtAudioErrorType, const std::string& text) { impl->lastError = text; });
    impl->rt->showWarnings(false);

    // Pick the device.
    unsigned deviceId = 0;
    if (config.device.empty()) {
        deviceId = impl->rt->getDefaultOutputDevice();
    } else {
        const std::string wanted = toLower(config.device);
        for (unsigned id : impl->rt->getDeviceIds()) {
            const RtAudio::DeviceInfo info = impl->rt->getDeviceInfo(id);
            if (info.outputChannels >= 2 && toLower(info.name).find(wanted) != std::string::npos) {
                deviceId = id;
                break;
            }
        }
    }
    if (deviceId == 0) {
        error = config.device.empty() ? "no default output device" : "no output device matching '" + config.device + "'";
        impl->rt.reset();
        return false;
    }

    RtAudio::StreamParameters params;
    params.deviceId = deviceId;
    params.nChannels = 2;
    params.firstChannel = 0;

    RtAudio::StreamOptions options;
    options.flags = RTAUDIO_NONINTERLEAVED | RTAUDIO_MINIMIZE_LATENCY | RTAUDIO_SCHEDULE_REALTIME;
    options.numberOfBuffers = config.numBuffers;
    options.priority = 80; // SCHED_FIFO priority on Linux (needs rtprio permission)
    options.streamName = "TotemDrum";

    unsigned frames = config.bufferFrames;
    impl->callback = &callback;
    if (impl->rt->openStream(&params, nullptr, RTAUDIO_FLOAT32, config.sampleRate, &frames, &Impl::rtCallback,
                             impl, &options) != RTAUDIO_NO_ERROR) {
        error = "failed to open audio stream: " + impl->lastError;
        impl->rt.reset();
        return false;
    }

    impl->deviceName = impl->rt->getDeviceInfo(deviceId).name;
    impl->sampleRate = impl->rt->getStreamSampleRate();
    impl->bufferFrames = frames;
    impl->underruns = 0;
    callback.audioPrepare(impl->sampleRate, static_cast<int>(frames));

    if (impl->rt->startStream() != RTAUDIO_NO_ERROR) {
        error = "failed to start audio stream: " + impl->lastError;
        impl->rt->closeStream();
        impl->rt.reset();
        return false;
    }
    return true;
}

void AudioDevice::close() {
    if (!impl_->rt)
        return;
    if (impl_->rt->isStreamRunning())
        impl_->rt->stopStream();
    if (impl_->rt->isStreamOpen())
        impl_->rt->closeStream();
    impl_->rt.reset();
}

bool AudioDevice::isOpen() const { return impl_->rt && impl_->rt->isStreamOpen(); }

std::string AudioDevice::apiName() const {
    return impl_->rt ? RtAudio::getApiDisplayName(impl_->rt->getCurrentApi()) : std::string();
}

std::string AudioDevice::deviceName() const { return impl_->deviceName; }
double AudioDevice::sampleRate() const { return impl_->sampleRate; }
unsigned AudioDevice::bufferFrames() const { return impl_->bufferFrames; }

double AudioDevice::latencyMs() const {
    if (!isOpen() || impl_->sampleRate <= 0.0)
        return 0.0;
    return 1000.0 * static_cast<double>(impl_->rt->getStreamLatency()) / impl_->sampleRate;
}

std::uint64_t AudioDevice::underruns() const { return impl_->underruns.load(std::memory_order_relaxed); }

} // namespace totem::platform
