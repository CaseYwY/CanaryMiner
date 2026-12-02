#include "settings.h"

namespace om {
namespace {

using Key = i18n::SettingsMessageKey;

std::string chinese(Key key) {
    return std::string(i18n::settingsMessage("zh-Hans", key).text);
}

} // namespace

std::optional<std::string> SettingsPanel::renderNative(int columns, int rows, ColorLevel color,
                                                       const LanguagePreferences &preferences) const {
    if (columns < 20 || rows == 1) return std::nullopt;
    const NativeSettingsText layout(preferences, columns, color);
    std::vector<std::string> header, body, footer;
    std::string output;
    if (rows > 0 && rows < 12) {
        if (!layout.append(header, chinese(Key::ShortTitle), Tone::Canary) ||
            !layout.append(header, chinese(Key::ShortResize)) ||
            !layout.append(header, chinese(Key::ShortKeys))) return std::nullopt;
        const auto room = static_cast<std::size_t>(rows - 1);
        const auto start = header.size() > room ? header.size() - room : 0;
        for (auto i = start; i < header.size(); ++i) output += header[i] + "\n";
        return output;
    }
    if (!layout.append(header, chinese(Key::Title) + (dirty() ? chinese(Key::UnsavedSuffix) : ""), Tone::Canary))
        return std::nullopt;
    if (page == SettingsPage::Review) {
        if (!layout.appendControls(footer, {{"[Enter/F2]", "保存"}, {"[Esc]", "编辑"}, {"[Q]", "停止"}}))
            return std::nullopt;
    } else if (!layout.appendControls(footer, {
        {"[Up/Down]", "选择"}, {"[Tab]", "切换"}, {"[Space/Enter]", "更改或打开"},
        {"[V/F2]", "审阅"}, {"[Esc]", "返回"}, {"[Q]", "停止"}})) {
        return std::nullopt;
    }
    if (page == SettingsPage::Leave) {
        if (!layout.append(body, chinese(Key::Unsaved), Tone::Canary) ||
            !layout.appendControls(body, {{"[Enter]", "审阅或保存"}, {"[D]", "放弃"}, {"[Esc]", "继续编辑"}}))
            return std::nullopt;
    } else if (page == SettingsPage::Review) {
        const auto diff = changes();
        if (!layout.append(header, "审阅显示设置 / 方向键滚动", Tone::Canary)) return std::nullopt;
        if (diff.empty()) {
            if (!layout.append(body, chinese(Key::NoChanges))) return std::nullopt;
        } else {
            if (!layout.append(header, "以下变更明细使用英文。")) return std::nullopt;
            const auto start = std::min(static_cast<std::size_t>(reviewOffset), diff.size() - 1);
            for (auto i = start; i < diff.size(); ++i) {
                if (!layout.append(body, diff[i])) return std::nullopt;
            }
        }
        if (!layout.append(body, chinese(Key::Untouched))) return std::nullopt;
    } else {
        const auto groupKey = i18n::settingsGroupKeys()[static_cast<std::size_t>(group)];
        if (!layout.append(header, "< " + chinese(groupKey) + " >  左右键选组", Tone::Canary)) return std::nullopt;
        if (group == 7) {
            if (!layout.append(body, std::string(groupsFocused ? "  " : "> ") + "语言 / 格式设置 [Enter]",
                               groupsFocused ? Tone::Plain : Tone::Canary) ||
                !layout.append(body, "下次启动时读取语言设置。")) return std::nullopt;
        } else {
            if (!layout.append(header, "字段和专业设置使用英文。")) return std::nullopt;
            const auto content = fieldsText(static_cast<std::size_t>(std::max(columns - 1, 1)));
            const auto start = groupsFocused ? std::size_t{0} : static_cast<std::size_t>(field);
            for (auto i = start; i < content.size(); ++i) {
                if (!layout.append(body, content[i].text, content[i].tone)) return std::nullopt;
            }
        }
        if (!layout.append(body, chinese(groupsFocused ? Key::FocusGroups : Key::FocusFields))) return std::nullopt;
    }

    if (!layout.append(footer, message.empty() ? "简体中文为机器辅助译稿。" : message)) return std::nullopt;
    const auto maximumRows = rows > 0 ? static_cast<std::size_t>(rows - 1) : std::size_t{1000};
    if (header.size() + footer.size() >= maximumRows) return std::nullopt;
    const auto bodyRows = std::min(body.size(), maximumRows - header.size() - footer.size());
    for (const auto &line : header) output += line + "\n";
    for (std::size_t i = 0; i < bodyRows; ++i) output += body[i] + "\n";
    for (const auto &line : footer) output += line + "\n";
    return output;
}

} // namespace om
