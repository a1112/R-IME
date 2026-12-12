#include "rime_ime/config.hpp"
#include <array>
#include <charconv>
#include <stdexcept>

namespace rime_ime {
namespace {
constexpr struct {
    const char *id, *label;
    Shortcut ShortcutBindings::*member;
} actions[] = {
    {"toggle_ascii", "切换中英文", &ShortcutBindings::toggle_ascii},
    {"next_page", "下一页候选", &ShortcutBindings::next_page},
    {"previous_page", "上一页候选", &ShortcutBindings::previous_page},
    {"cancel", "取消当前组合", &ShortcutBindings::cancel},
};

constexpr struct {
    std::string_view token, label;
    std::uint32_t value;
} modifiers[] = {
    {"control", "Control", Shortcut::Control}, {"alt", "Alt", Shortcut::Alt},
    {"shift", "Shift", Shortcut::Shift}, {"super", "Super", Shortcut::Super},
}, named_keys[] = {
    {"page_up", "Page_Up", Shortcut::PageUp}, {"page_down", "Page_Down", Shortcut::PageDown},
    {"escape", "Escape", Shortcut::Escape}, {"tab", "Tab", Shortcut::Tab},
};

constexpr const char *key_help = "请使用字母、F1 至 F12、Page_Up、Page_Down、Escape 或 Tab，例如 Control+j。";

constexpr std::uint32_t lower_ascii(std::uint32_t key) {
    return key >= 'A' && key <= 'Z' ? key - 'A' + 'a' : key;
}

std::uint32_t modifier_bit(std::string_view token) {
    for (const auto &modifier : modifiers)
        if (modifier.token == token)
            return modifier.value;
    return 0;
}

Shortcut parse_shortcut(std::string_view text) {
    if (text.empty() || text.size() > 64)
        throw std::runtime_error(key_help);
    std::string lower(text);
    for (auto &character : lower)
        character = static_cast<char>(lower_ascii(static_cast<unsigned char>(character)));
    if (lower == "shift")
        return {Shortcut::ShiftTap, 0};

    std::string_view key = lower;
    std::uint32_t mask = 0;
    for (auto plus = key.find('+'); plus != key.npos; plus = key.find('+')) {
        auto modifier = modifier_bit(key.substr(0, plus));
        if (!modifier)
            throw std::runtime_error("修饰键可用 Control、Alt、Shift 和 Super。请用 + 连接，例如 Control+j。");
        mask |= modifier;
        key.remove_prefix(plus + 1);
    }
    if (modifier_bit(key))
        throw std::runtime_error("此组合只有修饰键。请加一个普通键，例如 Control+Shift+j。");
    if ((mask == Shortcut::Alt && key == "tab") ||
        ((mask == Shortcut::Control || mask == Shortcut::Super) && key == "space"))
        throw std::runtime_error("此组合与系统快捷键冲突。请选择其他组合。");

    for (const auto &named : named_keys)
        if (key == named.token)
            return {named.value, mask};
    if (key.size() == 1 && key[0] >= 'a' && key[0] <= 'z')
        return {static_cast<std::uint32_t>(key[0]), mask};
    if (key.size() >= 2 && key[0] == 'f' && key[1] != '0') {
        int number = 0;
        auto end = key.data() + key.size();
        auto [parsed, error] = std::from_chars(key.data() + 1, end, number);
        if (error == std::errc{} && parsed == end && number >= 1 && number <= 12)
            return {Shortcut::F1 + static_cast<std::uint32_t>(number - 1), mask};
    }
    throw std::runtime_error(key_help);
}

std::string display_shortcut(const Shortcut &shortcut) {
    std::string text;
    for (const auto &modifier : modifiers)
        if (shortcut.modifiers & modifier.value) {
            text += modifier.label;
            text += '+';
        }
    for (const auto &named : named_keys)
        if (shortcut.key == named.value)
            return text.append(named.label);
    if (shortcut.is_shift_tap())
        return "Shift";
    if (shortcut.key >= Shortcut::F1 && shortcut.key <= Shortcut::F12)
        return text + "F" + std::to_string(shortcut.key - Shortcut::F1 + 1);
    return text + static_cast<char>(shortcut.key);
}

std::string action_name(std::size_t index) {
    const auto &action = actions[index];
    return std::string("“") + action.label + "”（" + action.id + "）";
}

struct ShortcutReport {
    ShortcutBindings bindings;
    std::string diagnostic;
};

ShortcutReport inspect_shortcuts(const Json &shortcuts, std::string_view edited = {}) {
    ShortcutReport report;
    std::array<Shortcut, std::size(actions)> parsed{};
    std::array<bool, std::size(actions)> disabled{};
    auto append = [&](const std::string &message) {
        if (!report.diagnostic.empty())
            report.diagnostic += '\n';
        report.diagnostic += message;
    };
    for (std::size_t i = 0; i < parsed.size(); ++i) {
        const auto &action = actions[i];
        if (!shortcuts.contains(action.id))
            continue;
        const auto &text = shortcuts.at(action.id);
        std::string_view binding;
        if (text.is_string())
            binding = text.get_ref<const std::string &>();
        try {
            parsed[i] = parse_shortcut(binding);
            if (parsed[i].is_shift_tap() && action.member != &ShortcutBindings::toggle_ascii)
                throw std::runtime_error("单按 Shift 仅用于切换中英文。请为此动作选择其他组合。");
        } catch (const std::exception &error) {
            disabled[i] = true;
            if (edited.empty() || edited == action.id) {
                auto message = action_name(i) + "的快捷键";
                if (!binding.empty() && binding.size() <= 64)
                    message += "“" + std::string(binding) + "”";
                append(message + "无效。" + error.what());
            }
        }
    }
    for (std::size_t i = 0; i < parsed.size(); ++i)
        for (std::size_t j = i + 1; j < parsed.size(); ++j)
            if (parsed[i].key && parsed[i] == parsed[j]) {
                disabled[i] = disabled[j] = true;
                if (edited.empty() || edited == actions[i].id || edited == actions[j].id)
                    append(action_name(i) + "与" + action_name(j) + "均使用 " +
                           display_shortcut(parsed[i]) + "。请为其中一个动作选择不同组合。");
            }
    for (std::size_t i = 0; i < parsed.size(); ++i)
        if (!disabled[i])
            report.bindings.*(actions[i].member) = parsed[i];
    return report;
}
} // namespace

bool Shortcut::matches(std::uint32_t event_key, std::uint32_t event_modifiers) const {
    return key && !is_shift_tap() && key == lower_ascii(event_key) && modifiers == event_modifiers;
}

ShortcutBindings active_shortcuts(const Json &shortcuts) {
    return inspect_shortcuts(shortcuts).bindings;
}

std::string shortcut_diagnostic(const Json &shortcuts, std::string_view action) {
    return inspect_shortcuts(shortcuts, action).diagnostic;
}

void validate_shortcuts(const Json &shortcuts) {
    auto diagnostic = shortcut_diagnostic(shortcuts);
    if (!diagnostic.empty())
        throw ShortcutError(diagnostic);
}
} // namespace rime_ime
