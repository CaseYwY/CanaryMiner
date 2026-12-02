#pragma once

#include "language_preferences.h"
#include "terminal_segments.h"
#include <initializer_list>

namespace om {

struct TerminalMessageRows;

// Only called from an admitted interactive terminal.
bool nativeSettingsTerminalUsable();
bool canRenderChineseSettings(const LanguagePreferences &preferences);
enum class NativeSettingsPending {
    LanguageSave, DisplaySave, RuntimeLoad, RuntimeSave, ManualLoad, ManualSave, GameLoad, GameSave, PoolLoad, PoolSave,
    ElectricityLoad, ElectricitySave, TariffLoad, TariffSave
};
std::optional<std::string> renderNativeSettingsPending(const LanguagePreferences &preferences,
                                                       int columns, int rows, ColorLevel color, NativeSettingsPending pending);
std::optional<std::string> renderNativeSettingsConflict(const LanguagePreferences &preferences,
                                                        int columns, int rows, ColorLevel color);

class NativeSettingsText {
public:
    NativeSettingsText(const LanguagePreferences &preferences, int columns, ColorLevel color);
    const TerminalTextPolicy &policy() const { return policy_; }

    bool append(std::vector<std::string> &rows, std::vector<TerminalSegment> text) const;
    bool append(std::vector<std::string> &rows, std::string text, Tone tone = Tone::Plain) const;
    void appendMessage(std::vector<std::string> &rows, const TerminalMessageRows &message,
                       std::string_view marker = {}, Tone markerTone = Tone::Plain) const;
    bool appendControls(std::vector<std::string> &rows,
                        std::initializer_list<std::pair<std::string_view, std::string_view>> controls) const;

private:
    TerminalTextPolicy policy_;
    ColorLevel color_;
};

} // namespace om
