#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace totem::testapp {

// A Load button and a Save As button with their pop-ups, and a line saying how it went: for
// songs, instrument presets and room presets.
class FileButtons {
public:
    // Load: lists what `names` gives when pressed; returns the one chosen.
    std::optional<std::string> load(const char* label, const std::function<std::vector<std::string>()>& names);
    // Save As: asks for a name (starting from `suggestion`); asks before replacing one that
    // `exists`. Returns the name once confirmed.
    std::optional<std::string> saveAs(const char* label, const std::string& suggestion,
                                      const std::function<bool(const std::string&)>& exists);

    // What happened, shown by drawMessage(): `problems` that didn't stop it are shown as a warning.
    void report(bool ok, const std::string& done, const std::string& problems);
    void drawMessage() const;

private:
    std::vector<std::string> names_;
    char text_[128] = {};
    bool focus_ = false;
    std::string message_;
    int level_ = 0; // 0 fine, 1 warning, 2 failed
};

} // namespace totem::testapp
