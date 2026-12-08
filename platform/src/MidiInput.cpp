#include "totem/platform/MidiInput.h"

#include <RtMidi.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <exception>

namespace totem::platform {

namespace {
std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return s;
}

std::int64_t nowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}
} // namespace

struct MidiInput::Impl {
    std::unique_ptr<RtMidiIn> in;
    Callback callback;
    std::string portName;

    static void rtCallback(double /*deltaSeconds*/, std::vector<unsigned char>* message, void* user) {
        auto* self = static_cast<Impl*>(user);
        if (message != nullptr && !message->empty() && self->callback)
            self->callback(message->data(), message->size(), nowNs());
    }
};

MidiInput::MidiInput() : impl_(std::make_unique<Impl>()) {}

MidiInput::~MidiInput() { close(); }

std::vector<std::string> MidiInput::listPorts() {
    std::vector<std::string> ports;
    try {
        RtMidiIn in;
        for (unsigned i = 0; i < in.getPortCount(); ++i)
            ports.push_back(in.getPortName(i));
    } catch (const std::exception&) {
        // No MIDI subsystem available: report no ports.
    }
    return ports;
}

bool MidiInput::open(const std::string& portHint, Callback callback, std::string& error) {
    close();
    try {
        auto in = std::make_unique<RtMidiIn>(RtMidi::UNSPECIFIED, "TotemDrum");
        const unsigned count = in->getPortCount();
        const std::string wanted = toLower(portHint);
        unsigned port = count;
        for (unsigned i = 0; i < count; ++i) {
            if (wanted.empty() || toLower(in->getPortName(i)).find(wanted) != std::string::npos) {
                port = i;
                break;
            }
        }
        if (port == count) {
            error = count == 0 ? "no MIDI input ports" : "no MIDI input port matching '" + portHint + "'";
            return false;
        }

        impl_->callback = std::move(callback);
        impl_->portName = in->getPortName(port);
        in->setCallback(&Impl::rtCallback, impl_.get());
        in->ignoreTypes(/*sysex*/ true, /*timing (clock)*/ false, /*active sensing*/ true);
        in->openPort(port, "TotemDrum In");
        impl_->in = std::move(in);
        return true;
    } catch (const std::exception& e) {
        error = e.what();
        impl_->in.reset();
        return false;
    }
}

void MidiInput::close() {
    if (impl_->in) {
        impl_->in->closePort();
        impl_->in.reset();
    }
    impl_->portName.clear();
}

bool MidiInput::isOpen() const { return impl_->in && impl_->in->isPortOpen(); }

std::string MidiInput::portName() const { return impl_->portName; }

} // namespace totem::platform
