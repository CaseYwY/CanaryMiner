#pragma once

#include "dashboard.h"
#include "language_preferences.h"
#include <map>
#include <optional>

namespace om {

// Per-dashboard cache. Only shaped records from the most recent rendered Log page
// are kept, so ongoing output can reuse the surviving tail of its retained window.
class NativeDashboardLogLayout {
    using RecordRows = std::map<std::pair<Tone, std::string>, std::vector<std::string>>;
    RecordRows records_;
    int columns_ = 0;
    unsigned ambiguousCells_ = 0, emojiCells_ = 0;
    ColorLevel color_ = ColorLevel::None;

    friend std::optional<std::string> renderChineseDashboard(const DashModel &, DashView &,
                                                               const LanguagePreferences &, NativeDashboardLogLayout *);
};

std::optional<std::string> renderChineseDashboard(const DashModel &model, DashView &view,
                                                  const LanguagePreferences &preferences,
                                                  NativeDashboardLogLayout *logLayout = nullptr);

} // namespace om
