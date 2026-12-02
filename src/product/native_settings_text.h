#pragma once

#include "language_preferences.h"
#include "terminal_segments.h"
#include <initializer_list>

namespace om {

// Only called from an admitted interactive terminal.
bool nativeSettingsTerminalUsable();
bool canRenderChineseSettings(const LanguagePreferences &preferences);
std::optional<std::string> renderNativeLanguagePending(const LanguagePreferences &preferences,
                                                       int columns, int rows, ColorLevel color);

class NativeSettingsText {
public:
    NativeSettingsText(const LanguagePreferences &preferences, int columns, ColorLevel color);

    bool append(std::vector<std::string> &rows, std::vector<TerminalSegment> text) const;
    bool append(std::vector<std::string> &rows, std::string text, Tone tone = Tone::Plain) const;
    bool appendControls(std::vector<std::string> &rows,
                        std::initializer_list<std::pair<std::string_view, std::string_view>> controls) const;

private:
    TerminalTextPolicy policy_;
    ColorLevel color_;
};

} // namespace om
