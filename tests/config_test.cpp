#include "rime_ime/config.hpp"
#include <iostream>
#include <stdexcept>
#ifdef _WIN32
#include <process.h>
#define getpid _getpid
#else
#include <unistd.h>
#endif
using namespace rime_ime;
void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}
template <class F> void rejects(F f) {
    bool rejected = false;
    try {
        f();
    } catch (const std::exception &) {
        rejected = true;
    }
    require(rejected, "invalid input was accepted");
}
void shortcuts_roundtrip(const Paths &paths) {
    auto config = default_config();
    require(active_shortcuts(config.at("shortcuts")).toggle_ascii.is_shift_tap(),
            "default single Shift remains a toggle");
    config["shortcuts"]["toggle_ascii"] = "Alt+Control+J";
    config["shortcuts"]["cancel"] = "Control+Shift+j";
    config["appearance"]["theme"] = "dark";
    config["custom"] = {{"keep", 17}};
    save_config(paths.config, config);
    require(load_config(paths.config) == config, "legal shortcut spellings and other fields roundtrip");
    const auto original = read_file(paths.config);
    auto active = active_shortcuts(config.at("shortcuts"));
    require(active.toggle_ascii.matches('j', Shortcut::Control | Shortcut::Alt) &&
                active.toggle_ascii.matches('J', Shortcut::Control | Shortcut::Alt) &&
                active.cancel.matches('J', Shortcut::Control | Shortcut::Shift) &&
                !active.cancel.matches('j', Shortcut::Control | Shortcut::Alt),
            "case and modifier order are equivalent while distinct modifiers remain distinct");

    auto legacy = config;
    legacy["shortcuts"]["cancel"] = "Control+Alt+j";
    auto warning = shortcut_diagnostic(legacy.at("shortcuts"));
    require(warning.find("toggle_ascii") != std::string::npos &&
                warning.find("cancel") != std::string::npos &&
                warning.find("Control+Alt+j") != std::string::npos &&
                warning.find("选择不同组合") != std::string::npos,
            "collision identifies both actions and how to resolve it");
    rejects([&] { save_config(paths.config, legacy); });
    require(read_file(paths.config) == original && load_config(paths.config) == config,
            "rejected shortcut edit preserves disk and effective bindings");
    legacy["shortcuts"]["previous_page"] = "Control+Shift";
    legacy["general"].erase("full_shape");
    const auto legacy_bytes = legacy.dump(4) + "\n\n";
    atomic_write(paths.config, legacy_bytes);
    auto loaded = load_config(paths.config);
    save_config(paths.config, loaded, ConfigValidation::Stored);
    require(read_file(paths.config) == legacy_bytes && loaded.at("custom") == config.at("custom"),
            "loading and syncing a legacy snapshot preserve the original file");
    warning = shortcut_diagnostic(loaded.at("shortcuts"));
    require(warning.find("previous_page") != std::string::npos &&
                warning.find("只有修饰键") != std::string::npos,
            "legacy modifier-only binding has an actionable diagnostic");
    active = active_shortcuts(loaded.at("shortcuts"));
    require(!active.toggle_ascii.key && !active.cancel.key && !active.previous_page.key &&
                active.next_page.matches(Shortcut::PageDown, 0),
            "all ambiguous bindings stay inactive and the unrelated binding remains active");
    rejects([&] { save_config(paths.config, loaded); });
    require(read_file(paths.config) == legacy_bytes, "rejected legacy edit preserves exact bytes");

    auto archive = paths.config;
    archive += ".shortcuts-legacy";
    atomic_write(archive, "earlier original");
    loaded["shortcuts"]["cancel"] = "Shift+j";
    loaded["shortcuts"]["previous_page"] = "F7";
    save_config(paths.config, loaded);
    auto newer_archive = archive;
    newer_archive += ".2";
    auto corrected = load_config(paths.config);
    require(corrected == loaded && read_file(archive) == "earlier original" &&
                read_file(newer_archive) == legacy_bytes,
            "explicit correction roundtrips and preserves both original copies");
    active = active_shortcuts(corrected.at("shortcuts"));
    require(active.toggle_ascii.matches('J', Shortcut::Control | Shortcut::Alt) &&
                active.cancel.matches('J', Shortcut::Shift) &&
                !active.cancel.matches('J', 0),
            "only the corrected bindings activate after reloading");
    for (const auto *invalid : {"Control+Shift", "Alt+Alt+Tab", "Control", "Shift"}) {
        corrected["shortcuts"]["cancel"] = invalid;
        rejects([&] { save_config(paths.config, corrected); });
    }
    require(load_config(paths.config) == loaded, "rejected reserved or modifier-only keys leave config intact");
}
int main() {
    try {
        auto root = fs::temp_directory_path() / ("r-ime-config-test-" + std::to_string(getpid()));
        fs::create_directories(root);
        Paths paths{root / "config.json", root / "data", root / "cache", root / "runtime"};
        auto cfg = default_config();
        validate_config(cfg);
        auto shortcut_paths = paths;
        shortcut_paths.config = root / "shortcuts.json";
        shortcuts_roundtrip(shortcut_paths);
        require(cfg["appearance"]["page_size"] == 5, "default candidate count");
        require(cfg["general"].value("full_shape", true) == false, "default half-width input");
        auto bad = cfg;
        bad["appearance"]["page_size"] = 10;
        rejects([&] { validate_config(bad); });
        bad["appearance"]["page_size"] = 4294967303ULL;
        rejects([&] { validate_config(bad); });
        bad = cfg;
        bad["appearance"]["font_size"] = -4294967280LL;
        rejects([&] { validate_config(bad); });
        bad = cfg;
        bad["version"] = 1.5;
        rejects([&] { validate_config(bad); });
        bad = cfg;
        bad["input"]["schema"] = "../../evil";
        rejects([&] { validate_config(bad); });
        bad = cfg;
        bad["general"]["learning"] = "true";
        rejects([&] { validate_config(bad); });
        bad = cfg;
        bad["general"]["full_shape"] = "true";
        rejects([&] { validate_config(bad); });
        auto legacy = cfg;
        legacy["general"].erase("full_shape");
        validate_config(legacy);
        atomic_write(paths.config, legacy.dump());
        require(load_config(paths.config) == cfg, "legacy configuration migrates to half-width");
        save_config(paths.config, cfg);
        require(load_config(paths.config) == cfg, "config roundtrip");
        auto limit_config = cfg;
        limit_config["padding"] = "";
        limit_config["padding"] = std::string(1024 * 1024 - limit_config.dump().size(), 'x');
        save_config(paths.config, limit_config);
        require(load_config(paths.config) == limit_config, "configuration at byte limit roundtrips");
        const auto cwd = fs::current_path();
        fs::current_path(root);
        atomic_write("relative.tsv", "native working directory\n");
        fs::current_path(cwd);
        require(read_file(root / "relative.tsv") == "native working directory\n",
                "atomic write accepts a bare relative filename");
        auto full_shape = cfg;
        full_shape["general"]["full_shape"] = true;
        save_config(paths.config, full_shape);
        require(load_config(paths.config) == full_shape, "full-width preference roundtrip");
        save_config(paths.config, cfg);
        rejects([&] { save_config(paths.config, bad); });
        require(load_config(paths.config) == cfg, "invalid save damaged last config");
        auto phrases = parse_phrases("# comment\nrime\t定制输入法\t100\nnihao\t你好\t9\n");
        require(phrases.size() == 2, "phrase count");
        require(parse_phrases(format_phrases(phrases))[0].text == "定制输入法", "phrase roundtrip");
        rejects([] { parse_phrases("bad code\t词语\t1\n"); });
        rejects([] { parse_phrases("ok\t词语\t-1\n"); });
        rejects([] { parse_phrases("ok\t词语\t1extra\n"); });
        rejects([] { parse_phrases("ok\t词语\t1\nok\t词语\t2\n"); });
        rejects([] { format_phrases({{"#ok", "词语", 1}}); });
        rejects([] { format_phrases({{"ok", "词语\t1\nother\t两行", 1}}); });
        const auto dictionary = paths.data / "rime" / "rime_ime_pinyin.userdb";
        const auto table = dictionary / "000001.ldb";
        const auto later_table = dictionary / "000002.ldb";
        const auto build = paths.data / "rime" / "build";
        const fs::path unicode_file = fs::path(u8"用户样本/词库-🧪.txt");
        const std::string dictionary_bytes("a\0b", 3);
        atomic_write(paths.data / "phrases.tsv", format_phrases(phrases));
        atomic_write(dictionary / "CURRENT", "MANIFEST-000001\n");
        atomic_write(table, dictionary_bytes);
        atomic_write(dictionary / "LOCK", "");
        atomic_write(build / "rime_ime_pinyin.schema.yaml", "generated schema");
        atomic_write(paths.data / unicode_file, "portable UTF-8 path");
        auto archive = backup(paths);
        require(archive.at("files").size() == 4, "backup omits the dictionary lock and build cache");
        fs::remove(paths.data / unicode_file);
        atomic_write(paths.data / "phrases.tsv", "");
        atomic_write(dictionary / "CURRENT", "MANIFEST-000002\n");
        atomic_write(table, "changed after backup");
        atomic_write(later_table, "created after backup");
        restore(paths, archive);
        require(read_file(dictionary / "CURRENT") == "MANIFEST-000001\n",
                "restore rolls back the user dictionary metadata");
        require(read_file(table) == dictionary_bytes, "restore rolls back the user dictionary bytes");
        require(!fs::exists(later_table), "restore removes dictionary files created after backup");
        require(!fs::exists(dictionary / "LOCK") && !fs::exists(build),
                "restore omits the dictionary lock and build cache");
        require(read_file(paths.data / unicode_file) == "portable UTF-8 path",
                "restore preserves portable Unicode entry names");
        auto full_shape_archive = archive;
        full_shape_archive["config"]["general"]["full_shape"] = true;
        restore(paths, full_shape_archive);
        require(load_config(paths.config) == full_shape, "restore preserves full-width preference");
        auto legacy_archive = archive;
        legacy_archive["config"]["general"].erase("full_shape");
        restore(paths, legacy_archive);
        require(load_config(paths.config) == cfg, "legacy backup migrates to half-width");
        auto evil = archive;
        evil["files"][0]["path"] = "../escape";
        rejects([&] { restore(paths, evil); });
        require(read_file(paths.data / "phrases.tsv") == format_phrases(phrases),
                "failed restore damaged data");
        evil = archive;
        evil["files"].push_back(evil["files"][0]);
        rejects([&] { restore(paths, evil); });
        atomic_write(paths.config, "{");
        rejects([&] { load_config(paths.config); });
        fs::remove_all(root);
        std::cout << "config, phrases, binary backup, traversal rejection passed\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
