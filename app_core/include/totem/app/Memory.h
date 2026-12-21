#pragma once

#include "totem/app/Presets.h"

#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace totem::app {

class DrumMachine;

// The drum machine's internal memory: a folder of files.
//
//   presets/instruments/   instrument presets (*.json)
//   presets/rooms/         room presets (*.json)
//   songs/<song>/          one folder per saved song
//   sequences/             sequences (not used yet)
//   samples/               WAV files, used by the instrument presets
//   default song/          the song loaded at power-on, laid out as a song folder
//
// A song folder:
//   song.json              the song: which instrument file each pad plays, and the room file
//   room.json              the song's room
//   instruments/           the song's own copy of each pad's instrument ("Pad 1 - Rock Kick.json")
//   samples/               the samples its instruments play, copied in
//   sequences/             (not used yet)
//
// A song keeps copies, so changing an instrument in a song never changes the preset it came from.
// Nothing is written until the song is saved (saveSong(), saveSongAs()).
//
// All names are UTF-8. Not thread-safe: use it from the control thread, like DrumMachine.
class Memory {
public:
    static constexpr const char* kDefaultSong = "Default song"; // the name the default song is listed by

    // `factorySamples`: a folder of WAVs copied into samples/ the first time (each also becomes an
    // instrument preset); empty = none.
    explicit Memory(std::filesystem::path root, std::filesystem::path factorySamples = {});

    // Makes the folders that are missing. The first time, fills them: the built-in instruments
    // and rooms as presets, the factory samples, and the default song.
    bool prepare(std::string& error);

    const std::filesystem::path& root() const { return root_; }
    std::filesystem::path instrumentFolder() const { return root_ / "presets" / "instruments"; }
    std::filesystem::path roomFolder() const { return root_ / "presets" / "rooms"; }
    std::filesystem::path songsFolder() const { return root_ / "songs"; }
    std::filesystem::path samplesFolder() const { return root_ / "samples"; }
    std::filesystem::path defaultSongFolder() const { return root_ / "default song"; }

    // What there is, by name, sorted.
    std::vector<std::string> instrumentPresets() const;
    std::vector<std::string> roomPresets() const;
    std::vector<std::string> songs() const; // the saved songs, not the default song

    // --- Songs ---
    // Loading a song replaces what all 8 pads play and the room. Returns false if the song can't
    // be read (then nothing changes). A pad whose instrument can't be read is left silent; then
    // the song is still loaded, returns true, and `error` says what went wrong.
    bool loadDefaultSong(DrumMachine& machine, std::string& error);
    bool loadSong(DrumMachine& machine, const std::string& name, std::string& error); // kDefaultSong too
    bool saveSong(const DrumMachine& machine, std::string& error); // into the song's own folder
    bool saveSongAs(const DrumMachine& machine, const std::string& name, std::string& error);
    bool songExists(const std::string& name) const;
    const std::string& songName() const { return songName_; } // the song loaded or saved last
    const std::filesystem::path& songFolder() const { return songFolder_; }

    // --- Instrument presets ---
    // Makes the pad play the preset (with its settings and place in the room). The song gets its
    // own copy when it is saved.
    bool loadInstrument(DrumMachine& machine, int pad, const std::string& name, std::string& error);
    // Saves what the pad plays as a preset; the pad's instrument takes the name.
    bool saveInstrumentAs(DrumMachine& machine, int pad, const std::string& name, std::string& error);
    bool instrumentExists(const std::string& name) const;

    // --- Room presets ---
    bool loadRoom(DrumMachine& machine, const std::string& name, std::string& error);
    bool saveRoomAs(const DrumMachine& machine, const std::string& name, std::string& error);
    bool roomExists(const std::string& name) const;
    const std::string& roomName() const { return roomName_; } // the room loaded or saved last

    // A name typed by the player as a file name: without the characters a file name can't have.
    // Empty if nothing is left.
    static std::string fileName(const std::string& name);

private:
    struct SongFile {
        std::string name;
        std::array<std::optional<InstrumentPreset>, kNumPads> pads;
        RoomPreset room;
    };
    bool readSong(const std::filesystem::path& folder, SongFile& song, std::string& error) const;
    bool writeSong(const std::filesystem::path& folder, const SongFile& song, std::string& error) const;
    bool useSong(DrumMachine& machine, const std::filesystem::path& folder, std::string& error);
    SongFile machineSong(const DrumMachine& machine, const std::string& name) const;
    bool makeDefaultSong(std::string& error) const;
    std::filesystem::path songPath(const std::string& name) const;

    std::filesystem::path root_;
    std::filesystem::path factorySamples_;
    std::string songName_;
    std::filesystem::path songFolder_;
    std::string roomName_;
};

} // namespace totem::app
