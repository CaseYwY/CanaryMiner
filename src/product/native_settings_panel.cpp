#include "settings.h"
#include "terminal_settings_message.h"
#include <iterator>

namespace om {
namespace {

using Key = i18n::SettingsMessageKey;

std::string chinese(Key key) {
    return std::string(i18n::settingsMessage("zh-Hans", key).text);
}

TerminalSegment fieldValue(i18n::UiFieldMessageKey key, Tone tone) {
    return {{std::string(i18n::uiFieldMessage("zh-Hans", key).text), i18n::uiFieldEnglish(key)}, tone};
}

const char *displaySaveText(DisplaySaveNotice status, bool compact = false) {
    switch (status) {
        case DisplaySaveNotice::NotAdmitted:
            return compact ? "保存未受理。" : "显示设置保存未受理。草稿保留。";
        case DisplaySaveNotice::Rejected:
            return compact ? "保存被拒绝。" : "显示设置保存被拒绝。草稿保留，请重新打开后再保存。";
        case DisplaySaveNotice::Unconfirmed:
            return compact ? "保存未确认。" : "显示设置的保存结果未确认。请检查后再操作。";
        default:
            return nullptr;
    }
}

} // namespace

std::optional<std::string> SettingsPanel::renderNative(int columns, int rows, ColorLevel color,
                                                       const LanguagePreferences &preferences) const {
    if (columns < 20 || rows == 1) return std::nullopt;
    const NativeSettingsText layout(preferences, columns, color);
    std::vector<std::string> header, body, footer;
    std::vector<std::size_t> reviewEnds;
    std::size_t essentialRows = 1;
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
    const auto titleRows = header.size();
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
        essentialRows = body.size();
    } else if (page == SettingsPage::Review) {
        const auto diff = displayChanges();
        if (!layout.append(header, "审阅显示设置 / 方向键滚动", Tone::Canary)) return std::nullopt;
        if (diff.empty()) {
            if (!layout.append(body, chinese(Key::NoChanges))) return std::nullopt;
        } else {
            const auto start = std::min(static_cast<std::size_t>(reviewOffset), diff.size() - 1);
            for (auto i = start; i < diff.size(); ++i) {
                using ChangeKey = i18n::SettingsChangeMessageKey;
                using FieldKey = i18n::UiFieldMessageKey;
                const auto &change = diff[i];
                const auto value = [&](unsigned number) -> TerminalSegment {
                    if (change.key == ChangeKey::Refresh || change.key == ChangeKey::LogRecords) {
                        const auto text = std::to_string(number) + (change.key == ChangeKey::Refresh ? " ms" : "");
                        return {{text, {}, false, TerminalTextAtom::LeftToRight}, Tone::Plain};
                    }
                    return fieldValue(change.key == ChangeKey::LogLevel
                        ? severityKey(number) : number ? FieldKey::On : FieldKey::Off, Tone::Plain);
                };
                const TerminalSettingsChangeMessageRequest request{"zh-Hans", change.key, Tone::Plain,
                    {{"before", value(change.before)}, {"after", value(change.after)}}};
                TerminalMessageRows prepared;
                if (!wrapTerminalSettingsChangeMessage(request, layout.policy(), 128, &prepared)) return std::nullopt;
                if (i == start) essentialRows = prepared.rows.size();
                layout.appendMessage(body, prepared);
                reviewEnds.push_back(body.size());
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
        } else if (group == 5) {
            using ActionKey = i18n::SettingsActionMessageKey;
            using PanelKey = i18n::GamePanelMessageKey;
            const auto entry = i18n::settingsActionMessage("zh-Hans", ActionKey::GameDefaults).text;
            if (!layout.append(body, std::string(groupsFocused ? "  " : "> ") + std::string(entry),
                               groupsFocused ? Tone::Plain : Tone::Canary) ||
                !layout.append(body, std::string(i18n::gamePanelMessage("zh-Hans", PanelKey::ConfiguredOnly).text)) ||
                !layout.append(body, std::string(i18n::gamePanelMessage("zh-Hans", PanelKey::NextParentStart).text)))
                return std::nullopt;
        } else if (const auto fields = displayFields(); !fields.empty()) {
            using FieldKey = i18n::UiFieldMessageKey;
            using ActionKey = i18n::SettingsActionMessageKey;
            const auto start = groupsFocused ? std::size_t{0} : static_cast<std::size_t>(field);
            for (auto i = start; i < fields.size(); ++i) {
                const auto &item = fields[i];
                const auto tone = !groupsFocused && field == item.index ? Tone::Canary : Tone::Plain;
                auto policy = layout.policy();
                if (item.index >= 0) policy.columns -= 2;
                TerminalMessageRows prepared;
                if (const auto *key = std::get_if<FieldKey>(&item.key)) {
                    TerminalUiFieldMessageRequest request{"zh-Hans", *key, tone, {}};
                    if (*key == FieldKey::Severity) {
                        request.arguments.push_back({"value", fieldValue(severityKey(draft.logSeverity), tone)});
                    } else if (!item.value.empty()) {
                        const bool state = item.value == " " || item.value == "x";
                        const bool invariant = state || *key == FieldKey::TimeFormat;
                        request.arguments.push_back({state ? "state" : "value",
                            {{item.value, {}, invariant, TerminalTextAtom::LeftToRight}, tone}});
                    }
                    if (!wrapTerminalUiFieldMessage(request, policy, 128, &prepared)) return std::nullopt;
                } else if (const auto *key = std::get_if<ActionKey>(&item.key)) {
                    TerminalSettingsActionMessageRequest request{"zh-Hans", *key, tone, {}};
                    if (!item.value.empty()) request.arguments.push_back({"state", {{item.value, {}, true}, tone}});
                    if (!wrapTerminalSettingsActionMessage(request, policy, 128, &prepared)) return std::nullopt;
                } else {
                    body.emplace_back();
                    continue;
                }
                if (i == start) essentialRows = prepared.rows.size();
                const auto marker = item.index < 0 ? "" : tone == Tone::Canary ? "> " : "  ";
                layout.appendMessage(body, prepared, marker, tone);
            }
        } else {
            if (!layout.append(header, "字段和专业设置使用英文。")) return std::nullopt;
            const auto content = fieldsText(static_cast<std::size_t>(columns - 1));
            const auto start = groupsFocused ? std::size_t{0} : static_cast<std::size_t>(field);
            for (auto i = start; i < content.size(); ++i) {
                if (!layout.append(body, content[i].text, content[i].tone)) return std::nullopt;
            }
        }
        if (!layout.append(body, chinese(groupsFocused ? Key::FocusGroups : Key::FocusFields))) return std::nullopt;
    }

    const auto notice = [&]() -> std::string {
        if (message.empty()) return "简体中文为机器辅助译稿。";
        if (group == 5 && gameLoadUnavailable) return "无法读取游戏设置。原有文件保留。";
        if (const auto *text = displaySaveText(displaySaveNotice)) return text;
        for (const auto key : {Key::Saved, Key::SaveFailed})
            if (message == i18n::settingsEnglish(key)) return chinese(key);
        using ActionKey = i18n::SettingsActionMessageKey;
        for (const auto key : {ActionKey::RawDrain, ActionKey::NotChanged})
            if (message == i18n::settingsActionEnglish(key))
                return std::string(i18n::settingsActionMessage("zh-Hans", key).text);
        return message;
    }();
    const auto maximumRows = rows > 0 ? static_cast<std::size_t>(rows - 1) : std::size_t{1000};
    std::vector<std::string> noticeRows;
    if (!layout.append(noticeRows, notice)) return std::nullopt;
    if (header.size() + footer.size() + essentialRows + noticeRows.size() > maximumRows) {
        footer.clear();
        if (page == SettingsPage::Review) {
            if (!layout.appendControls(footer, {{"[Enter/F2]", "保存"}, {"[Esc]", "编辑"}, {"[Q]", "停止"}})) return std::nullopt;
        } else if (!layout.appendControls(footer, {{"[Enter]", "选择"}, {"[V]", "审阅"}, {"[Esc]", "返回"}, {"[Q]", "停止"}})) {
            return std::nullopt;
        }
    }
    if (header.size() + footer.size() + essentialRows > maximumRows) return std::nullopt;
    if (!message.empty() && header.size() + footer.size() + essentialRows + noticeRows.size() > maximumRows) {
        noticeRows.clear();
        const auto *summary = displaySaveText(displaySaveNotice, true);
        if (!summary) summary = message == i18n::settingsEnglish(Key::Saved) ? "已保存。" :
            message == i18n::settingsEnglish(Key::SaveFailed) ? "保存失败。" :
            page == SettingsPage::Review ? "保存未确认。" : "请放大查看状态。";
        if (!layout.append(noticeRows, summary)) return std::nullopt;
        if (header.size() + footer.size() + essentialRows + noticeRows.size() > maximumRows)
            header.erase(header.begin(), header.begin() + titleRows);
    }
    if (header.size() + footer.size() + essentialRows + noticeRows.size() <= maximumRows)
        footer.insert(footer.end(), noticeRows.begin(), noticeRows.end());
    auto bodyRows = std::min(body.size(), maximumRows - header.size() - footer.size());
    if (!reviewEnds.empty() && bodyRows < reviewEnds.back())
        bodyRows = *std::prev(std::upper_bound(reviewEnds.begin(), reviewEnds.end(), bodyRows));
    for (const auto &line : header) output += line + "\n";
    for (std::size_t i = 0; i < bodyRows; ++i) output += body[i] + "\n";
    for (const auto &line : footer) output += line + "\n";
    return output;
}

} // namespace om
