#pragma once
#include <cstdint>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace rime_ime {
using Json = nlohmann::json;
namespace fs = std::filesystem;
inline std::string path_utf8(const fs::path &path) {
    auto text = path.u8string();
    return {text.begin(), text.end()};
}
struct Paths {
    fs::path config, data, cache, runtime;
    static Paths from_environment();
};
Json default_config();
// Shortcut keys and modifier bits use the same X11 values as input requests.
struct Shortcut {
    enum Modifier : std::uint32_t { Shift = 1, Control = 4, Alt = 8, Super = 64 };
    enum Key : std::uint32_t {
        Tab = 0xff09, Escape = 0xff1b, PageUp = 0xff55, PageDown = 0xff56,
        F1 = 0xffbe, F12 = F1 + 11, ShiftTap = 0xffe1
    };
    std::uint32_t key = 0, modifiers = 0;
    bool operator==(const Shortcut &) const = default;
    bool is_shift_tap() const { return key == ShiftTap; }
    bool matches(std::uint32_t event_key, std::uint32_t event_modifiers) const;
};
struct ShortcutBindings {
    Shortcut toggle_ascii, next_page, previous_page, cancel;
};
ShortcutBindings active_shortcuts(const Json &shortcuts);
// A partial object is accepted for preflight checks. An action limits the diagnostics to
// issues involving that action so a legacy draft can be repaired one field at a time.
std::string shortcut_diagnostic(const Json &shortcuts, std::string_view action = {});
struct ShortcutError : std::runtime_error {
    using std::runtime_error::runtime_error;
};
void validate_shortcuts(const Json &shortcuts);
enum class ConfigValidation { Strict, Stored };
// All invalid input and I/O failures throw std::runtime_error (JSON errors may
// derive from std::exception). Callers must display the exception, not overwrite.
// Stored validation keeps editable shortcut text available from older installations.
void validate_config(const Json &config, ConfigValidation validation = ConfigValidation::Strict);
// Validate and fill optional version-1 fields without changing existing values.
Json normalize_config(Json config, ConfigValidation validation = ConfigValidation::Strict);
Json load_config(const fs::path &file);
// Use Stored for already deployed snapshots and rollback, never for a new user edit.
void save_config(const fs::path &file, const Json &config,
                 ConfigValidation validation = ConfigValidation::Strict);
void atomic_write(const fs::path &file, const std::string &data);
std::string read_file(const fs::path &file, std::size_t limit = 16 * 1024 * 1024);
struct Phrase {
    std::string code, text;
    int weight = 100;
};
std::vector<Phrase> parse_phrases(const std::string &tsv);
std::string format_phrases(const std::vector<Phrase> &phrases);
// Backup/restore must be invoked while the worker is stopped, or through its
// backup/restore operations, so LevelDB files cannot change during the snapshot.
Json backup(const Paths &paths);
void restore(const Paths &paths, const Json &document);
} // namespace rime_ime
