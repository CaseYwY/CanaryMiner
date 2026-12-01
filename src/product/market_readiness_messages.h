// English source for public data readiness and the economic-mode request.
#pragma once
#include "localization.h"

namespace om { namespace i18n {
enum class MarketReadinessMessageKey {
    Entry, Title, Resize, Back, Footer, Gate, Kraken, Mexc, Coinbase,
    PearlLatest, FxLatest, PearlHour, FxHour, FxFallback,
    LatestTiming, PearlHourTiming, FxHourTiming, FallbackTiming, LatestShort, HourShort, FallbackShort,
    LatestFlags, HourFlags, FallbackFlags, LatestFlagsShort, HourFlagsShort, FallbackFlagsShort,
    BuildOn, BuildOff, CliBlocked, Approval, ApprovalShort,
    Credit, CreditShort,
    Economy, EconomyChange, EconomyChangeCompact, EconomyOff, EconomyOffCompact, EconomySaved,
    Blockbook, Subsidy, SubsidyTiming, SubsidyShort, SubsidyFlags
};

inline LocalizedMessage marketReadinessMessage(std::string_view locale, MarketReadinessMessageKey key) {
    static constexpr std::string_view messages[] = {
        "Public feed readiness [Enter]", "Public feeds {page}/{total}", "Resize to 20 x 12",
        "[Esc] Back [Q] Stop", "Tab/Arrows Esc Q",
        "Gate PEARL_USDT", "Kraken USDTUSD", "MEXC PEARLUSDT", "Coinbase USDT-USD",
        "Latest Pearl price", "Latest USD FX", "1h Pearl closes", "1h USD FX closes", "1h USD FX fallback",
        "Ticker uses receipt time. Trades show the latest reported event and receipt times.",
        "The candidate hour requires 60 Pearl minute closes.",
        "USD conversion requires all 60 FX closes aligned with Pearl.",
        "For a verified Coinbase gap with complete Pearl coverage. Excludes Kraken's provisional last row.",
        "Ticker / trades", "60 aligned minutes", "Coinbase gap only",
        "Save Public ticker request and launch with --allow-public-tickers or --allow-public-trades.",
        "Launch with --allow-public-hour-only or add --allow-public-candles to a latest-price launch.",
        "Requires the public hour launch plus --kraken-fallback.",
        "Request + flag", "Hour only / paired", "Hour + fallback",
        "HTTPS build on", "HTTPS build off", "CLI: --no-market", "Provider use and deployment approvals pending.",
        "Approval pending", "Credits are unqualified. Subsidy review is separate.", "Credits unqualified",
        "Economy req [{request}]", "Economic mode request: {before} -> {after}", "Econ req {before} -> {after}",
        "Economic mode is inactive. Requests require qualified price and cost inputs.",
        "Economy inactive", "Request saved. Economic mode is inactive.",
        "Pearl Blockbook", "Next block subsidy", "Check the tip, its indexed hash, then the tip again.",
        "Tip, index, tip", "Save the subsidy request and launch with --allow-public-reward."
    };
    const auto index = static_cast<size_t>(key);
    if (index >= sizeof(messages) / sizeof(*messages)) return {};
    return {messages[index], "en", ReviewStatus::Source, locale != "en", false};
}

inline std::string marketReadinessEnglish(MarketReadinessMessageKey key, const MessageArguments &args = {}) {
    std::string result;
    formatMessageTemplate(marketReadinessMessage("en", key).text, args, &result);
    return result;
}
} }  // namespace om::i18n
