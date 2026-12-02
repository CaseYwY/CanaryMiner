#include "language_settings.h"
#include "native_settings_text.h"

#include <initializer_list>

namespace om {
namespace {
constexpr std::string_view chinese = "zh-Hans";
using PanelKey = i18n::LanguagePanelMessageKey;
using FieldKey = i18n::LanguageFieldMessageKey;

std::string fieldText(FieldKey key) {
    return std::string(i18n::languageFieldMessage(chinese, key).text);
}

std::string panelText(PanelKey key) {
    return std::string(i18n::languagePanelMessage(chinese, key).text);
}

std::string languageValue(const LanguagePreferences &prefs, FieldKey field) {
    switch (field) {
        case FieldKey::LanguageId:
            if (knownMessageLanguage(prefs.language)) return prefs.language;
            break;
        case FieldKey::FormatLocale:
            if (knownPresentationFormattingLocale(prefs.formattingLocale)) return prefs.formattingLocale;
            break;
        case FieldKey::DigitStyle:
            switch (prefs.digits) {
                case PresentationDigits::Latin: return u8"拉丁数字 (latin)";
                case PresentationDigits::Locale: return u8"跟随格式区域 (locale_default)";
            }
            break;
        case FieldKey::TextOrder:
            switch (prefs.textOrder) {
                case TerminalTextOrder::Ascii: return "ASCII";
                case TerminalTextOrder::Logical: return u8"逻辑顺序 (logical)";
                case TerminalTextOrder::Visual: return u8"视觉顺序 (visual)";
            }
            break;
        case FieldKey::Direction:
            switch (prefs.direction) {
                case TerminalTextDirection::Auto: return u8"自动 (auto)";
                case TerminalTextDirection::LeftToRight: return u8"从左到右 (ltr)";
                case TerminalTextDirection::RightToLeft: return u8"从右到左 (rtl)";
            }
            break;
        case FieldKey::AmbiguousCells: return std::to_string(prefs.ambiguousCells);
        case FieldKey::EmojiCells: return std::to_string(prefs.emojiCells);
        case FieldKey::Grouping:
            return std::string(i18n::uiFieldMessage(chinese, prefs.grouping ? i18n::UiFieldMessageKey::On : i18n::UiFieldMessageKey::Off).text);
        default: break;
    }
    return fieldText(FieldKey::Invalid);
}

const char *languageStatus(LanguageSettingsNotice notice, bool hasMessage) {
    switch (notice) {
        case LanguageSettingsNotice::Draft: return u8"已修改草稿。审阅后可保存。";
        case LanguageSettingsNotice::Invalid: return u8"语言设置无效。请修改草稿后再保存。";
        case LanguageSettingsNotice::Saved: return u8"语言设置已保存。下次启动时读取。";
        case LanguageSettingsNotice::SaveFailed: return u8"保存失败。草稿已保留。";
        case LanguageSettingsNotice::Queued: return u8"语言设置正在保存，等待确认。";
        case LanguageSettingsNotice::Refused: return u8"语言设置操作被拒绝。草稿已保留。";
        case LanguageSettingsNotice::Unknown: return u8"保存结果未知。请检查当前设置文件。";
        case LanguageSettingsNotice::Unavailable: return u8"语言设置暂无法操作。";
        case LanguageSettingsNotice::Reopened: return u8"已读取当前设置。此前的保存结果仍未知。";
        case LanguageSettingsNotice::None:
            return hasMessage ? u8"语言设置操作未获确认。" : u8"保存的设置在下次启动时读取。";
    }
    return u8"语言设置操作未获确认。";
}
} // namespace

std::optional<std::string> LanguageSettingsPanel::renderNative(int columns, int rows, ColorLevel color) const {
    const auto &requested = context.requested;
    if (!context.nativeTerminal || columns < 20 || rows < 2 || !canRenderChineseSettings(requested)) return std::nullopt;

    const NativeSettingsText layout(requested, columns, color);
    std::vector<std::string> header, body, footer;
    const auto title = page == LanguageSettingsPage::Review ? u8"审阅语言设置" : u8"语言 / 格式设置";
    if (!layout.append(header, std::string(title) + (dirty() ? panelText(PanelKey::UnsavedSuffix) : ""), Tone::Canary) ||
        !layout.append(header, u8"本次会话界面语言：zh-Hans") ||
        !layout.append(footer, languageStatus(notice, !message.empty()))) return std::nullopt;

    const auto messageRow = [&](PanelKey key, const i18n::MessageArguments &arguments, const char *prefix = "") {
        std::string text;
        return i18n::formatMessageTemplate(i18n::languagePanelMessage(chinese, key).text, arguments, &text) &&
            layout.append(body, prefix + text);
    };
    const auto &fields = i18n::languageFieldKeys();
    const auto translationReview = fieldText(draft.language == "en" ? FieldKey::SourceReview : FieldKey::DraftReview);
    std::size_t focus = 0, focusEnd = 0;

    switch (page) {
        case LanguageSettingsPage::Leave:
            if (!layout.append(body, panelText(PanelKey::LeaveTitle), Tone::Amber) ||
                !layout.appendControls(footer, {{"[Enter/F2]", u8"审阅"}, {"[D]", u8"放弃"}, {"[Esc]", u8"继续编辑"}}))
                return std::nullopt;
            break;
        case LanguageSettingsPage::Review:
            if (!layout.appendControls(footer, {{u8"[↑↓/PgUp/PgDn]", u8"滚动"}, {"[Enter/F2]", u8"保存"}, {"[Esc]", u8"编辑"}}))
                return std::nullopt;
            for (const auto key : fields) {
                if (!layout.append(body, fieldText(key), Tone::Canary) ||
                    !messageRow(PanelKey::Before, {{"value", languageValue(active, key)}}) ||
                    !messageRow(PanelKey::After, {{"value", languageValue(draft, key)}}) ||
                    !messageRow(PanelKey::Current, {{"value", languageValue(requested, key)}})) return std::nullopt;
            }
            if (!messageRow(PanelKey::TranslationReview, {{"review", translationReview}}) ||
                !layout.append(body, u8"简体中文适用于已支持的设置页面。") ||
                (context.cliOverrides && !layout.append(body, u8"命令行覆盖在本次会话中持续有效。保存仅写入草稿设置。")) ||
                !layout.append(body, panelText(PanelKey::FormatIndependent)) ||
                !layout.append(body, u8"本版本继续按各字段原有格式显示数字。") ||
                !layout.append(body, u8"可通过 --ascii-ui 恢复英文界面。") ||
                !layout.append(body, u8"保存语言设置不会改变本次会话或正在运行的矿工。") ||
                !layout.append(body, u8"[语言设置结束]")) return std::nullopt;
            break;
        case LanguageSettingsPage::Browse:
            if (!layout.appendControls(footer, {{u8"[↑↓/Tab]", u8"选择"}, {u8"[←→/空格/Enter]", u8"更改"}, {"[V/F2]", u8"审阅"}}))
                return std::nullopt;
            for (std::size_t i = 0; i < fields.size(); ++i) {
                if (i == field) focus = body.size();
                const auto key = fields[i];
                if (!messageRow(PanelKey::FieldValue, {{"field", fieldText(key)}, {"value", languageValue(draft, key)}},
                        i == field ? "> " : "  ")) return std::nullopt;
                if (i == field) focusEnd = body.size();
            }
            if (!messageRow(PanelKey::RequestedReview, {{"review", translationReview}})) return std::nullopt;
            break;
    }
    if (page == LanguageSettingsPage::Browse) {
        if (!layout.appendControls(footer, {{"[Esc]", u8"返回"}, {"[Q/Ctrl+C]", u8"停止"}})) return std::nullopt;
    } else if (!layout.appendControls(footer, {{"[Q/Ctrl+C]", u8"停止"}})) return std::nullopt;

    const auto available = static_cast<std::size_t>(rows - 1);
    if (header.size() + footer.size() >= available) return std::nullopt;
    const auto budget = available - header.size() - footer.size();
    std::size_t start = 0;
    if (page == LanguageSettingsPage::Leave && body.size() > budget) return std::nullopt;
    if (page == LanguageSettingsPage::Browse) {
        if (focusEnd - focus > budget) return std::nullopt;
        if (focusEnd > budget) start = focusEnd - budget;
    }
    if (page == LanguageSettingsPage::Review && body.size() > budget)
        start = std::min(static_cast<std::size_t>(reviewOffset), body.size() - budget);

    std::string frame;
    for (const auto &line : header) frame += line + '\n';
    for (auto i = start; i < std::min(body.size(), start + budget); ++i) frame += body[i] + '\n';
    for (const auto &line : footer) frame += line + '\n';
    return frame;
}
} // namespace om
