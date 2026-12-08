#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace totem::platform {

// Receives MIDI from one input port. The callback runs on the MIDI driver's thread with each
// complete message and the host time (steady clock, nanoseconds) it arrived.
class MidiInput {
public:
    using Callback = std::function<void(const std::uint8_t* data, std::size_t size, std::int64_t timestampNs)>;

    MidiInput();
    ~MidiInput();
    MidiInput(const MidiInput&) = delete;
    MidiInput& operator=(const MidiInput&) = delete;

    static std::vector<std::string> listPorts();

    // Opens the first port whose name contains portHint (case-insensitive); "" = first port.
    bool open(const std::string& portHint, Callback callback, std::string& error);
    void close();

    bool isOpen() const;
    std::string portName() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace totem::platform
