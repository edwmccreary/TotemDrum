#include "totem/app/Memory.h"

#include "totem/app/DrumMachine.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <set>

namespace totem::app {

namespace fs = std::filesystem;
using Json = nlohmann::ordered_json;

namespace {

constexpr int kVersion = 1;
constexpr const char* kSongKind = "TotemDrum song";
constexpr const char* kSongFile = "song.json";
constexpr const char* kRoomFile = "room.json";

// Names are UTF-8; on Windows a path made from a std::string would read it in the local code page.
fs::path pathOf(const std::string& utf8) { return fs::path(std::u8string(utf8.begin(), utf8.end())); }
std::string textOf(const fs::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

std::string trimmed(const std::string& text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos)
        return {};
    return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

bool readFile(const fs::path& path, std::string& text, std::string& error) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        error = "can't open " + textOf(path.filename());
        return false;
    }
    text.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    return true;
}

// Writes the whole file or nothing: to a temporary file first, then put in place of the old one,
// so a power cut while saving leaves the old file whole.
bool writeFile(const fs::path& path, const std::string& text, std::string& error) {
    fs::path temporary = path;
    temporary += ".tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file.write(text.data(), static_cast<std::streamsize>(text.size()));
        file.flush();
        if (!file) {
            error = "can't write " + textOf(path.filename());
            return false;
        }
    }
    std::error_code ec;
    fs::rename(temporary, path, ec);
    if (ec) {
        fs::remove(temporary, ec);
        error = "can't write " + textOf(path.filename());
        return false;
    }
    return true;
}

bool sameContents(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    if (fs::file_size(a, ec) != fs::file_size(b, ec) || ec)
        return false;
    std::ifstream fa(a, std::ios::binary), fb(b, std::ios::binary);
    return std::equal(std::istreambuf_iterator<char>(fa), std::istreambuf_iterator<char>(),
                      std::istreambuf_iterator<char>(fb), std::istreambuf_iterator<char>());
}

// Copies a sample into `folder` (unless it is there already) and returns its file name there. A
// different sample of the same name already there gets the copy a number: "Kick 2.wav".
bool copySample(const fs::path& source, const fs::path& folder, std::string& file, std::string& error) {
    std::error_code ec;
    const fs::path name = source.filename();
    if (fs::equivalent(source.parent_path(), folder, ec) || (!fs::exists(source, ec) && fs::exists(folder / name, ec))) {
        file = textOf(name); // there already (or only there: the file it came from has gone)
        return true;
    }
    fs::path target = folder / name;
    for (int n = 2; fs::exists(target, ec) && !sameContents(source, target); ++n)
        target = folder / pathOf(textOf(name.stem()) + " " + std::to_string(n) + textOf(name.extension()));
    if (!fs::exists(target, ec) && !fs::copy_file(source, target, ec)) {
        error = "can't copy the sample " + textOf(name) + ": " + ec.message();
        return false;
    }
    file = textOf(target.filename());
    return true;
}

// The names (file names without .json) of the presets in a folder, sorted.
std::vector<std::string> jsonNames(const fs::path& folder) {
    std::vector<std::string> names;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(folder, ec))
        if (entry.is_regular_file(ec) && lower(textOf(entry.path().extension())) == ".json")
            names.push_back(textOf(entry.path().stem()));
    std::sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) { return lower(a) < lower(b); });
    return names;
}

bool makeFolder(const fs::path& folder, std::string& error) {
    std::error_code ec;
    fs::create_directories(folder, ec);
    if (ec || !fs::is_directory(folder, ec)) {
        error = "can't make the folder " + textOf(folder) + (ec ? ": " + ec.message() : "");
        return false;
    }
    return true;
}

// "1 Hard Kick" -> "Hard Kick": the numbers that order the default kit's files.
std::string sampleName(const fs::path& file) {
    const std::string stem = textOf(file.stem());
    std::size_t i = 0;
    while (i < stem.size() && std::isdigit(static_cast<unsigned char>(stem[i])))
        ++i;
    const std::string rest = trimmed(stem.substr(i));
    return i > 0 && !rest.empty() ? rest : stem;
}

} // namespace

Memory::Memory(fs::path root, fs::path factorySamples)
    : root_(std::move(root)), factorySamples_(std::move(factorySamples)) {}

std::string Memory::fileName(const std::string& name) {
    std::string file;
    for (const char c : trimmed(name)) {
        const auto u = static_cast<unsigned char>(c);
        if (u < 0x20 || std::string_view("<>:\"/\\|?*").find(c) != std::string_view::npos)
            file += '-';
        else
            file += c;
    }
    while (!file.empty() && (file.back() == '.' || file.back() == ' '))
        file.pop_back();
    // Names Windows keeps for devices.
    static const std::set<std::string> kReserved = {"con",  "prn",  "aux",  "nul",  "com1", "com2", "com3", "com4",
                                                    "com5", "com6", "com7", "com8", "com9", "lpt1", "lpt2", "lpt3",
                                                    "lpt4", "lpt5", "lpt6", "lpt7", "lpt8", "lpt9"};
    if (kReserved.count(lower(file)) != 0)
        file += '_';
    return file;
}

// --- The folders ----------------------------------------------------------------------------------

bool Memory::prepare(std::string& error) {
    std::error_code ec;
    const bool newSamples = !fs::exists(samplesFolder(), ec);
    const bool newInstruments = !fs::exists(instrumentFolder(), ec);
    const bool newRooms = !fs::exists(roomFolder(), ec);
    for (const fs::path& folder : {root_, instrumentFolder(), roomFolder(), songsFolder(), root_ / "sequences",
                                   samplesFolder(), defaultSongFolder()})
        if (!makeFolder(folder, error))
            return false;

    // The factory samples, in order.
    std::vector<fs::path> factory;
    for (const auto& entry : fs::directory_iterator(factorySamples_, ec))
        if (entry.is_regular_file(ec) && lower(textOf(entry.path().extension())) == ".wav")
            factory.push_back(entry.path());
    std::sort(factory.begin(), factory.end());

    if (newSamples)
        for (const fs::path& wav : factory)
            if (std::string file; !copySample(wav, samplesFolder(), file, error))
                return false;

    if (newInstruments) {
        for (const InstrumentPreset& preset : factoryInstruments())
            if (!writeFile(instrumentFolder() / pathOf(fileName(preset.name) + ".json"), instrumentToJson(preset, {}), error))
                return false;
        // Each factory sample as an instrument, in the arc as the default kit had them.
        for (std::size_t i = 0; i < factory.size(); ++i) {
            const fs::path wav = samplesFolder() / factory[i].filename();
            if (!fs::exists(wav, ec))
                continue;
            InstrumentPreset preset;
            preset.name = sampleName(wav);
            preset.sample = wav;
            preset.settings.inRoom = true;
            const RoomVec place = arcPlace(static_cast<int>(i % kNumPads), 0.9f);
            preset.settings.roomX = place.x;
            preset.settings.roomY = place.y;
            preset.settings.roomZ = place.z;
            if (lower(preset.name).find("hihat") != std::string::npos || lower(preset.name).find("hi-hat") != std::string::npos)
                preset.settings.chokeGroup = 1; // a closed hi-hat cuts off an open one
            if (!writeFile(instrumentFolder() / pathOf(fileName(preset.name) + ".json"),
                           instrumentToJson(preset, textOf(wav.filename())), error))
                return false;
        }
    }

    if (newRooms)
        for (const RoomPreset& room : factoryRooms())
            if (!writeFile(roomFolder() / pathOf(fileName(room.name) + ".json"), roomToJson(room), error))
                return false;

    if (!fs::exists(defaultSongFolder() / kSongFile, ec))
        return makeDefaultSong(error);
    return true;
}

bool Memory::makeDefaultSong(std::string& error) const {
    SongFile song;
    song.name = kDefaultSong;
    const auto factory = factoryInstruments();
    const auto names = defaultSongInstruments();
    for (std::size_t pad = 0; pad < song.pads.size() && pad < names.size(); ++pad)
        for (const InstrumentPreset& preset : factory)
            if (preset.name == names[pad])
                song.pads[pad] = preset;
    song.room = factoryRooms().front();
    return writeSong(defaultSongFolder(), song, error);
}

std::vector<std::string> Memory::instrumentPresets() const { return jsonNames(instrumentFolder()); }
std::vector<std::string> Memory::roomPresets() const { return jsonNames(roomFolder()); }

std::vector<std::string> Memory::songs() const {
    std::vector<std::string> names;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(songsFolder(), ec))
        if (entry.is_directory(ec) && fs::exists(entry.path() / kSongFile, ec))
            names.push_back(textOf(entry.path().filename()));
    std::sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) { return lower(a) < lower(b); });
    return names;
}

// --- Songs --------------------------------------------------------------------------------------

fs::path Memory::songPath(const std::string& name) const {
    const std::string file = fileName(name);
    if (lower(file) == lower(kDefaultSong))
        return defaultSongFolder();
    return songsFolder() / pathOf(file);
}

bool Memory::songExists(const std::string& name) const {
    std::error_code ec;
    return !fileName(name).empty() && fs::exists(songPath(name) / kSongFile, ec);
}

bool Memory::readSong(const fs::path& folder, SongFile& song, std::string& error) const {
    std::string text;
    if (!readFile(folder / kSongFile, text, error))
        return false;
    std::string problems; // with single pads or the room: the song is still loaded
    auto problem = [&problems](const std::string& what) { problems += (problems.empty() ? "" : "; ") + what; };
    try {
        const Json j = Json::parse(text);
        if (!j.is_object() || j.value("kind", std::string()) != kSongKind) {
            error = "not a song file";
            return false;
        }
        if (j.value("version", 0) > kVersion) {
            error = "made by a newer TotemDrum";
            return false;
        }
        SongFile s;
        s.name = j.value("name", textOf(folder.filename()));
        const Json pads = j.contains("pads") ? j["pads"] : Json::array();
        for (std::size_t pad = 0; pad < s.pads.size() && pad < pads.size(); ++pad) {
            if (!pads[pad].is_string())
                continue; // a silent pad
            const std::string file = pads[pad].get<std::string>();
            std::string instrument, why;
            InstrumentPreset preset;
            if (!readFile(folder / pathOf(file), instrument, why) ||
                !instrumentFromJson(instrument, folder / "samples", preset, why)) {
                problem("pad " + std::to_string(pad + 1) + ": " + why);
                continue;
            }
            s.pads[pad] = std::move(preset);
        }
        std::string room, why;
        if (!readFile(folder / pathOf(j.value("room", std::string(kRoomFile))), room, why) ||
            !roomFromJson(room, s.room, why))
            problem("room: " + why);
        song = std::move(s);
    } catch (const std::exception& e) {
        error = std::string("can't read the song: ") + e.what();
        return false;
    }
    error = problems;
    return true;
}

bool Memory::writeSong(const fs::path& folder, const SongFile& song, std::string& error) const {
    const fs::path instruments = folder / "instruments";
    const fs::path samples = folder / "samples";
    for (const fs::path& f : {folder, instruments, samples, folder / "sequences"})
        if (!makeFolder(f, error))
            return false;

    std::string problems;
    std::set<fs::path> keepInstruments, keepSamples;
    Json pads = Json::array();
    for (std::size_t pad = 0; pad < song.pads.size(); ++pad) {
        const auto& preset = song.pads[pad];
        if (!preset) {
            pads.push_back(nullptr);
            continue;
        }
        std::string sampleFile;
        if (!preset->patch && !preset->sample.empty()) {
            std::string why;
            if (!copySample(preset->sample, samples, sampleFile, why)) {
                problems += (problems.empty() ? "" : "; ") + ("pad " + std::to_string(pad + 1) + ": " + why);
                pads.push_back(nullptr);
                continue;
            }
            keepSamples.insert(pathOf(sampleFile));
        }
        const std::string name = fileName(preset->name).empty() ? "Instrument" : fileName(preset->name);
        const std::string file = "Pad " + std::to_string(pad + 1) + " - " + name + ".json";
        if (!writeFile(instruments / pathOf(file), instrumentToJson(*preset, sampleFile), error))
            return false;
        keepInstruments.insert(pathOf(file));
        pads.push_back("instruments/" + file);
    }
    if (!writeFile(folder / kRoomFile, roomToJson(song.room), error))
        return false;
    const Json j{{"kind", kSongKind}, {"version", kVersion}, {"name", song.name}, {"room", kRoomFile}, {"pads", pads}};
    if (!writeFile(folder / kSongFile, j.dump(2) + "\n", error))
        return false;

    // What the song no longer uses: the copies of instruments it had before, and their samples.
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(instruments, ec))
        if (entry.is_regular_file(ec) && lower(textOf(entry.path().extension())) == ".json" &&
            keepInstruments.count(entry.path().filename()) == 0)
            fs::remove(entry.path(), ec);
    for (const auto& entry : fs::directory_iterator(samples, ec))
        if (entry.is_regular_file(ec) && keepSamples.count(entry.path().filename()) == 0)
            fs::remove(entry.path(), ec);

    error = problems;
    return problems.empty();
}

Memory::SongFile Memory::machineSong(const DrumMachine& machine, const std::string& name) const {
    SongFile song;
    song.name = name;
    for (int pad = 0; pad < kNumPads; ++pad) {
        InstrumentPreset preset = padInstrument(machine, pad);
        if (preset.patch || !preset.sample.empty()) // else silent (or a sample not from a file)
            song.pads[static_cast<std::size_t>(pad)] = std::move(preset);
    }
    song.room = machineRoom(machine, roomName_.empty() ? std::string("Room") : roomName_);
    return song;
}

bool Memory::useSong(DrumMachine& machine, const fs::path& folder, std::string& error) {
    SongFile song;
    if (!readSong(folder, song, error))
        return false;
    std::string problems = error;
    for (int pad = 0; pad < kNumPads; ++pad) {
        const auto& preset = song.pads[static_cast<std::size_t>(pad)];
        std::string why;
        if (preset)
            usePadInstrument(machine, pad, *preset, why);
        else
            usePadInstrument(machine, pad, InstrumentPreset{.settings = machine.padSettings(pad)}, why); // silent
        if (!why.empty())
            problems += (problems.empty() ? "" : "; ") + ("pad " + std::to_string(pad + 1) + ": " + why);
    }
    useRoom(machine, song.room);
    songName_ = song.name;
    songFolder_ = folder;
    roomName_ = song.room.name;
    error = problems;
    return true;
}

bool Memory::loadDefaultSong(DrumMachine& machine, std::string& error) {
    return useSong(machine, defaultSongFolder(), error);
}

bool Memory::loadSong(DrumMachine& machine, const std::string& name, std::string& error) {
    if (!songExists(name)) {
        error = "there is no song called " + trimmed(name);
        return false;
    }
    return useSong(machine, songPath(name), error);
}

bool Memory::saveSong(const DrumMachine& machine, std::string& error) {
    if (songFolder_.empty()) {
        error = "no song is loaded: use Save As";
        return false;
    }
    return writeSong(songFolder_, machineSong(machine, songName_), error);
}

bool Memory::saveSongAs(const DrumMachine& machine, const std::string& name, std::string& error) {
    if (fileName(name).empty()) {
        error = "the song needs a name";
        return false;
    }
    const fs::path folder = songPath(name);
    const std::string songName = folder == defaultSongFolder() ? std::string(kDefaultSong) : trimmed(name);
    const bool ok = writeSong(folder, machineSong(machine, songName), error);
    std::error_code ec;
    if (ok || fs::exists(folder / kSongFile, ec)) { // written, perhaps without a sample: it is the song now
        songName_ = songName;
        songFolder_ = folder;
    }
    return ok;
}

// --- Instrument presets -------------------------------------------------------------------------

bool Memory::instrumentExists(const std::string& name) const {
    std::error_code ec;
    return !fileName(name).empty() && fs::exists(instrumentFolder() / pathOf(fileName(name) + ".json"), ec);
}

bool Memory::loadInstrument(DrumMachine& machine, int pad, const std::string& name, std::string& error) {
    std::string text;
    InstrumentPreset preset;
    if (!readFile(instrumentFolder() / pathOf(fileName(name) + ".json"), text, error) ||
        !instrumentFromJson(text, samplesFolder(), preset, error))
        return false;
    return usePadInstrument(machine, pad, preset, error);
}

bool Memory::saveInstrumentAs(DrumMachine& machine, int pad, const std::string& name, std::string& error) {
    if (fileName(name).empty()) {
        error = "the instrument needs a name";
        return false;
    }
    InstrumentPreset preset = padInstrument(machine, pad);
    preset.name = trimmed(name);
    std::string sampleFile;
    if (!preset.patch) {
        if (preset.sample.empty()) {
            error = machine.padSample(pad) != nullptr ? "the pad's sample isn't from a file" : "the pad plays nothing";
            return false;
        }
        if (!copySample(preset.sample, samplesFolder(), sampleFile, error))
            return false;
    }
    if (!writeFile(instrumentFolder() / pathOf(fileName(name) + ".json"), instrumentToJson(preset, sampleFile), error))
        return false;
    // The pad's instrument is that preset now, by name.
    if (preset.patch) {
        preset.patch->name = preset.name;
        machine.setPadPatch(pad, std::move(*preset.patch), error);
    } else {
        std::string why;
        machine.loadSample(pad, samplesFolder() / pathOf(sampleFile), why, preset.name);
    }
    return true;
}

// --- Room presets -------------------------------------------------------------------------------

bool Memory::roomExists(const std::string& name) const {
    std::error_code ec;
    return !fileName(name).empty() && fs::exists(roomFolder() / pathOf(fileName(name) + ".json"), ec);
}

bool Memory::loadRoom(DrumMachine& machine, const std::string& name, std::string& error) {
    std::string text;
    RoomPreset preset;
    if (!readFile(roomFolder() / pathOf(fileName(name) + ".json"), text, error) || !roomFromJson(text, preset, error))
        return false;
    useRoom(machine, preset);
    roomName_ = preset.name.empty() ? trimmed(name) : preset.name;
    return true;
}

bool Memory::saveRoomAs(const DrumMachine& machine, const std::string& name, std::string& error) {
    if (fileName(name).empty()) {
        error = "the room needs a name";
        return false;
    }
    if (!writeFile(roomFolder() / pathOf(fileName(name) + ".json"), roomToJson(machineRoom(machine, trimmed(name))), error))
        return false;
    roomName_ = trimmed(name);
    return true;
}

} // namespace totem::app
