#include "native_settings_text.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <unicode/uclean.h>
#include <unicode/udata.h>
#include <unicode/putil.h>
#if defined(_WIN32)
#include <windows.h>
#else
#include <langinfo.h>
#include <locale.h>
#endif

namespace om {

bool nativeSettingsTerminalUsable() {
#if defined(_WIN32)
    DWORD mode = 0;
    return GetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE), &mode) &&
        (mode & ENABLE_VIRTUAL_TERMINAL_PROCESSING) && GetConsoleOutputCP() == CP_UTF8;
#else
    // Check the session's encoding without changing the process C locale or numeric formatting.
    const locale_t locale = newlocale(LC_CTYPE_MASK, "", nullptr);
    if (!locale) return false;
    const char *encoding = nl_langinfo_l(CODESET, locale);
    const bool utf8 = encoding && (std::strcmp(encoding, "UTF-8") == 0 || std::strcmp(encoding, "UTF8") == 0);
    freelocale(locale);
    return utf8;
#endif
}

bool canRenderChineseSettings(const LanguagePreferences &preferences) {
    if (preferences.language != "zh-Hans" || preferences.textOrder != TerminalTextOrder::Logical ||
        preferences.direction == TerminalTextDirection::RightToLeft) return false;
    // This is the only ICU owner in the native executable. Initialize it before the first layout.
    static const bool ready = [] {
        // ICU's common-package extension can still consult ICU_DATA for a missing item.
        u_setDataDirectory("");
        UErrorCode status = U_ZERO_ERROR;
        udata_setFileAccess(UDATA_NO_FILES, &status);
        if (U_FAILURE(status)) return false;
        u_init(&status);
        return U_SUCCESS(status) != 0;
    }();
    return ready;
}

NativeSettingsText::NativeSettingsText(const LanguagePreferences &preferences, int columns, ColorLevel color)
    : color_(color) {
    policy_.order = TerminalTextOrder::Logical;
    policy_.direction = TerminalTextDirection::Auto;
    policy_.ambiguousCells = preferences.ambiguousCells;
    policy_.emojiCells = preferences.emojiCells;
    policy_.columns = static_cast<std::size_t>(std::clamp(columns, 2, 4097) - 1);
}

bool NativeSettingsText::append(std::vector<std::string> &rows, std::vector<TerminalSegment> text) const {
    std::vector<ColoredTerminalLine> wrapped;
    if (!wrapTerminalSegments(text, policy_, 128, &wrapped)) return false;

    std::vector<std::string> lines;
    std::size_t bytes = 0;
    for (const auto &line : wrapped) {
        std::string painted;
        for (const auto &run : line.runs) {
            // These panels contain only LTR content. Some consoles advance the cursor for bidi
            // isolates. Preserve the atomic wrap decisions without writing the generated controls.
            if (run.content.control) continue;
            const auto part = dash_detail::paintLiteral(run.content.text, run.tone, color_);
            if (part.size() > 262144 - bytes) return false;
            bytes += part.size();
            painted += part;
        }
        lines.push_back(std::move(painted));
    }
    rows.insert(rows.end(), std::make_move_iterator(lines.begin()), std::make_move_iterator(lines.end()));
    return true;
}

bool NativeSettingsText::append(std::vector<std::string> &rows, std::string text, Tone tone) const {
    return append(rows, {TerminalSegment(TerminalTextSpan(std::move(text), {}, false,
        TerminalTextAtom::None, TerminalTextRecovery::UnicodeOnly), tone)});
}

bool NativeSettingsText::appendControls(std::vector<std::string> &rows,
    std::initializer_list<std::pair<std::string_view, std::string_view>> controls) const {
    std::vector<TerminalSegment> segments;
    for (const auto &[key, action] : controls) {
        if (!segments.empty()) segments.back().content.text += ' ';
        segments.emplace_back(TerminalTextSpan(std::string(key), {}, false,
            TerminalTextAtom::LeftToRight, TerminalTextRecovery::UnicodeOnly));
        segments.emplace_back(TerminalTextSpan(" " + std::string(action), {}, false,
            TerminalTextAtom::None, TerminalTextRecovery::UnicodeOnly));
    }
    return append(rows, std::move(segments));
}

std::optional<std::string> renderNativeSettingsPending(const LanguagePreferences &preferences,
                                                       int columns, int rows, ColorLevel color, bool language) {
    const NativeSettingsText layout(preferences, columns, color);
    std::vector<std::string> parts;
    const char *caption = language ? u8"等待确认语言设置。尚未保存。" : u8"正在等待显示设置的保存回执。结果尚未确认。";
    const char *cancel = language ? u8"取消" : u8"停止等待";
    if (!layout.append(parts, caption, Tone::Canary) ||
        !layout.appendControls(parts, {{"[Q]", u8"停止"}, {"[Esc]", cancel}}) ||
        (rows > 0 && parts.size() >= static_cast<std::size_t>(rows))) return std::nullopt;
    std::string frame;
    for (const auto &line : parts) frame += line + "\n";
    return frame;
}

std::optional<std::string> renderNativeSettingsConflict(const LanguagePreferences &preferences,
                                                        int columns, int rows, ColorLevel color) {
    const NativeSettingsText layout(preferences, columns, color);
    std::vector<std::string> parts;
    if (!layout.append(parts, u8"保存未确认。", Tone::Amber) ||
        !layout.append(parts, u8"请放大窗口以检查。") ||
        !layout.appendControls(parts, {{"[Q]", u8"停止"}, {"[Esc]", u8"返回"}}) ||
        parts.size() >= static_cast<std::size_t>(rows)) return std::nullopt;
    std::string frame;
    for (const auto &line : parts) frame += line + "\n";
    return frame;
}

} // namespace om
