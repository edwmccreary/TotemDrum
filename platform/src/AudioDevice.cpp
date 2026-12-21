#include "totem/platform/AudioDevice.h"

#include <RtAudio.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmdeviceapi.h>
#include <propsys.h>
#endif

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

// What an output is, from its name alone (where the system cannot say).
OutputKind kindFromName(const std::string& name) {
    const std::string n = toLower(name);
    for (const char* word : {"headphone", "headset", "earphone", "earbud"})
        if (n.find(word) != std::string::npos)
            return OutputKind::Headphones;
    for (const char* word : {"hdmi", "display audio", "displayport", " tv", "tv "})
        if (n.find(word) != std::string::npos)
            return OutputKind::Display;
    if (n.find("speaker") != std::string::npos)
        return OutputKind::Speakers;
    return OutputKind::Other;
}

struct Endpoint {
    std::string name;
    OutputKind kind = OutputKind::Other;
    bool isDefault = false;
};

#if defined(_WIN32)
std::string narrow(const wchar_t* text) {
    const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1)
        return {};
    std::string out(static_cast<std::size_t>(size - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), size, nullptr, nullptr);
    return out;
}

// The playback endpoints Windows has now (only those plugged in), and what each one is. Quick: no
// device is opened.
std::vector<Endpoint> windowsEndpoints() {
    // {a45c254e-df1c-4efd-8020-67d146a850e0},14 and {1da5d803-d492-4edd-8c23-e0c0ffee7f0e},0
    static const PROPERTYKEY kFriendlyName{{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14};
    static const PROPERTYKEY kFormFactor{{0x1da5d803, 0xd492, 0x4edd, {0x8c, 0x23, 0xe0, 0xc0, 0xff, 0xee, 0x7f, 0x0e}}, 0};
    enum { kSpeakers = 1, kHeadphones = 3, kHeadset = 5, kDisplay = 9 }; // EndpointFormFactor

    std::vector<Endpoint> result;
    const HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IMMDeviceEnumerator* enumerator = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                   reinterpret_cast<void**>(&enumerator)))) {
        std::wstring defaultId;
        IMMDevice* fallback = nullptr;
        if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &fallback))) {
            LPWSTR id = nullptr;
            if (SUCCEEDED(fallback->GetId(&id))) {
                defaultId = id;
                CoTaskMemFree(id);
            }
            fallback->Release();
        }
        IMMDeviceCollection* devices = nullptr;
        if (SUCCEEDED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &devices))) {
            UINT count = 0;
            devices->GetCount(&count);
            for (UINT i = 0; i < count; ++i) {
                IMMDevice* device = nullptr;
                if (FAILED(devices->Item(i, &device)))
                    continue;
                Endpoint e;
                LPWSTR id = nullptr;
                if (SUCCEEDED(device->GetId(&id))) {
                    e.isDefault = defaultId == id;
                    CoTaskMemFree(id);
                }
                IPropertyStore* store = nullptr;
                if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, &store))) {
                    PROPVARIANT value;
                    PropVariantInit(&value);
                    if (SUCCEEDED(store->GetValue(kFriendlyName, &value)) && value.vt == VT_LPWSTR)
                        e.name = narrow(value.pwszVal);
                    PropVariantClear(&value);
                    e.kind = kindFromName(e.name);
                    if (SUCCEEDED(store->GetValue(kFormFactor, &value)) && value.vt == VT_UI4) {
                        if (value.ulVal == kHeadphones || value.ulVal == kHeadset)
                            e.kind = OutputKind::Headphones;
                        else if (value.ulVal == kDisplay)
                            e.kind = OutputKind::Display;
                        else if (value.ulVal == kSpeakers)
                            e.kind = OutputKind::Speakers;
                    }
                    PropVariantClear(&value);
                    store->Release();
                }
                device->Release();
                if (!e.name.empty())
                    result.push_back(e);
            }
            devices->Release();
        }
        enumerator->Release();
    }
    if (SUCCEEDED(init))
        CoUninitialize();
    return result;
}
#endif

} // namespace

struct AudioDevice::Impl {
    std::unique_ptr<RtAudio> rt;
    AudioCallback* callback = nullptr;
    std::string lastError;
    std::string deviceName;
    OutputKind kind = OutputKind::Other;
    double sampleRate = 0.0;
    unsigned bufferFrames = 0;
    std::atomic<std::uint64_t> underruns{0};
    std::atomic<bool> lost{false}; // its device went away
    // As last opened, to open again when following the preferred output.
    AudioDeviceConfig config;
    bool configured = false;
    std::chrono::steady_clock::time_point nextCheck{};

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
        result.push_back({info.name, info.outputChannels, info.preferredSampleRate, info.isDefaultOutput,
                          kindFromName(info.name)});
    }
#if defined(_WIN32)
    if (resolveApi(api) == RtAudio::WINDOWS_WASAPI)
        for (const Endpoint& e : windowsEndpoints())
            for (AudioDeviceInfo& d : result)
                if (d.name == e.name)
                    d.kind = e.kind;
#endif
    return result;
}

std::string AudioDevice::preferredOutput(const std::string& api) {
#if defined(_WIN32)
    if (resolveApi(api) != RtAudio::WINDOWS_WASAPI)
        return {};
    const std::vector<Endpoint> endpoints = windowsEndpoints();
    for (const OutputKind kind : {OutputKind::Headphones, OutputKind::Display})
        for (const Endpoint& e : endpoints)
            if (e.kind == kind)
                return e.name;
    for (const Endpoint& e : endpoints)
        if (e.isDefault)
            return e.name;
    return endpoints.empty() ? std::string() : endpoints.front().name;
#else
    (void)api;
    return {};
#endif
}

bool AudioDevice::automatic() const { return impl_->configured && impl_->config.device.empty(); }

bool AudioDevice::follow(std::string& error) {
    Impl* impl = impl_.get();
    if (!automatic() || impl->callback == nullptr)
        return false;
    const auto now = std::chrono::steady_clock::now();
    if (now < impl->nextCheck)
        return false;
    impl->nextCheck = now + std::chrono::seconds(1);
    const std::string wanted = preferredOutput(impl->config.api);
    if (wanted.empty())
        return false;
    if (isOpen() && !impl->lost && wanted == impl->deviceName)
        return false;
    const AudioDeviceConfig config = impl->config;
    AudioCallback& callback = *impl->callback;
    open(config, callback, error); // on failure, tried again in a second
    return true;
}

bool AudioDevice::open(const AudioDeviceConfig& config, AudioCallback& callback, std::string& error) {
    close();
    impl_->config = config;
    impl_->configured = true;
    impl_->callback = &callback;
    impl_->lost = false;

    const RtAudio::Api api = resolveApi(config.api);
    if (api == RtAudio::UNSPECIFIED && !config.api.empty()) {
        error = "audio API '" + config.api + "' is not compiled in";
        return false;
    }

    Impl* impl = impl_.get();
    impl->lastError.clear();
    impl->rt = std::make_unique<RtAudio>(
        api, [impl](RtAudioErrorType type, const std::string& text) {
            if (type == RTAUDIO_DEVICE_DISCONNECT)
                impl->lost = true;
            impl->lastError = text;
        });
    impl->rt->showWarnings(false);

    // Pick the device.
    unsigned deviceId = 0;
    if (config.device.empty()) {
        if (const std::string wanted = preferredOutput(config.api); !wanted.empty())
            for (unsigned id : impl->rt->getDeviceIds()) {
                const RtAudio::DeviceInfo info = impl->rt->getDeviceInfo(id);
                if (info.outputChannels >= 2 && info.name == wanted) {
                    deviceId = id;
                    break;
                }
            }
        if (deviceId == 0)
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
    impl->kind = kindFromName(impl->deviceName);
#if defined(_WIN32)
    if (impl->rt->getCurrentApi() == RtAudio::WINDOWS_WASAPI)
        for (const Endpoint& e : windowsEndpoints())
            if (e.name == impl->deviceName)
                impl->kind = e.kind;
#endif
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
OutputKind AudioDevice::outputKind() const { return impl_->kind; }
double AudioDevice::sampleRate() const { return impl_->sampleRate; }
unsigned AudioDevice::bufferFrames() const { return impl_->bufferFrames; }

double AudioDevice::latencyMs() const {
    if (!isOpen() || impl_->sampleRate <= 0.0)
        return 0.0;
    return 1000.0 * static_cast<double>(impl_->rt->getStreamLatency()) / impl_->sampleRate;
}

std::uint64_t AudioDevice::underruns() const { return impl_->underruns.load(std::memory_order_relaxed); }

} // namespace totem::platform
