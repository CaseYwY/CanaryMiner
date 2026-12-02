// Read-only view of the reviewed public data contracts. No source is started here.
#pragma once

#include <array>

#include "dashboard.h"
#include "market_readiness_messages.h"
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
#include "language_preferences.h"
#endif

namespace om {
class MarketReadinessSettings {
   public:
    bool visible = false;

    void setContext(bool httpsAvailable, bool cliNoMarket) {
        httpsAvailable_ = httpsAvailable;
        cliNoMarket_ = cliNoMarket;
    }

    void open() {
        visible = true;
        selected_ = 0;
        resetNativeScroll();
    }

    void key(int key, [[maybe_unused]] bool native = false) {
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        if (native && (key == kKeyPageUp || key == kKeyPageDown)) {
            nativeOffset_ = key == kKeyPageUp ? nativeOffset_ - (std::min)(nativeOffset_, nativePageStep_) :
                (std::min)(nativeMaximum_, nativeOffset_ + nativePageStep_);
            return;
        }
#endif
        if (key == 27) visible = false;
        else if (key == kKeyBackTab || key == kKeyLeft || key == kKeyUp) {
            selected_ = (selected_ + feeds_.size() - 1) % feeds_.size();
            resetNativeScroll();
        } else if (key == '\t' || key == kKeyRight || key == kKeyDown) {
            selected_ = (selected_ + 1) % feeds_.size();
            resetNativeScroll();
        }
    }

#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
    std::optional<std::string> renderNative(int columns, int rows, ColorLevel color,
                                            const LanguagePreferences &preferences) const;
#endif

    std::string render(int columns, int rows, ColorLevel color) const {
        using namespace dash_detail;
        using i18n::marketReadinessEnglish;
        const auto width = static_cast<size_t>(std::max(2, columns) - 1);
        const auto title = clip(marketReadinessEnglish(Key::Title,
            {{"page",std::to_string(selected_ + 1)},{"total",std::to_string(feeds_.size())}}), width);
        if (columns < 20 || (rows > 0 && rows < 12))
            return title + "\n" + clip(marketReadinessEnglish(Key::Resize), width) +
                "\n" + clip(marketReadinessEnglish(Key::Back), width);

        const bool compact = columns < 60;
        const auto &feed = feeds_[selected_];
        std::string frame = paint(title, Tone::Canary, color) + "\n";
        const auto append = [&](Key key) {
            for (const auto &row : wrapText(marketReadinessEnglish(key), width)) frame += row + "\n";
        };
        append(feed.pair);
        append(feed.role);
        append(compact ? feed.shortTiming : feed.timing);
        append(compact ? feed.shortFlags : feed.flags);
        append(httpsAvailable_ ? Key::BuildOn : Key::BuildOff);
        if (cliNoMarket_) append(Key::CliBlocked);
        append(compact ? Key::ApprovalShort : Key::Approval);
        append(compact ? Key::CreditShort : Key::Credit);
        return frame + marketReadinessEnglish(Key::Footer);
    }

   private:
    using Key = i18n::MarketReadinessMessageKey;
    struct Feed {
        Key pair, role, timing, shortTiming, flags, shortFlags;
    };
    static constexpr std::array<Feed, 6> feeds_ = {{
        {Key::Gate, Key::PearlLatest, Key::LatestTiming, Key::LatestShort, Key::LatestFlags, Key::LatestFlagsShort},
        {Key::Kraken, Key::FxLatest, Key::LatestTiming, Key::LatestShort, Key::LatestFlags, Key::LatestFlagsShort},
        {Key::Mexc, Key::PearlHour, Key::PearlHourTiming, Key::HourShort, Key::HourFlags, Key::HourFlagsShort},
        {Key::Coinbase, Key::FxHour, Key::FxHourTiming, Key::HourShort, Key::HourFlags, Key::HourFlagsShort},
        {Key::Kraken, Key::FxFallback, Key::FallbackTiming, Key::FallbackShort, Key::FallbackFlags, Key::FallbackFlagsShort},
        {Key::Blockbook, Key::Subsidy, Key::SubsidyTiming, Key::SubsidyShort, Key::SubsidyFlags, Key::LatestFlagsShort}
    }};
    size_t selected_ = 0;
    bool httpsAvailable_ = false, cliNoMarket_ = false;
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
    mutable std::size_t nativeOffset_ = 0;
    mutable std::size_t nativeMaximum_ = 0;
    mutable std::size_t nativePageStep_ = 1;
#endif

    void resetNativeScroll() {
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        nativeOffset_ = 0;
        nativeMaximum_ = 0;
        nativePageStep_ = 1;
#endif
    }
};
}  // namespace om
