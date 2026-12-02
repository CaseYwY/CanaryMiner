// Public feed readiness messages and legacy economic-mode messages.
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
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
    if (locale == "zh-Hans") {
        std::string_view translated;
        using Key = MarketReadinessMessageKey;
        switch (key) {
            case Key::Entry: translated = u8"\u516c\u5f00\u884c\u60c5\u6e90\u5c31\u7eea\u72b6\u6001 [Enter]"; break;
            case Key::Title: translated = u8"\u516c\u5f00\u884c\u60c5\u6e90\u5c31\u7eea\u72b6\u6001 {page}/{total}"; break;
            case Key::Resize: translated = u8"\u8bf7\u5c06\u7ec8\u7aef\u8c03\u6574\u81f3\u81f3\u5c11 30 \u5217\u300112 \u884c\u3002"; break;
            case Key::Back: translated = u8"[Esc] \u8fd4\u56de [Q] \u505c\u6b62"; break;
            case Key::PearlLatest: translated = u8"Pearl \u6700\u65b0\u4ef7\u683c"; break;
            case Key::FxLatest: translated = u8"\u6700\u65b0\u7f8e\u5143\u6c47\u7387"; break;
            case Key::PearlHour: translated = u8"Pearl \u4e00\u5c0f\u65f6\u5206\u949f\u6536\u76d8\u4ef7"; break;
            case Key::FxHour: translated = u8"\u7f8e\u5143\u6c47\u7387\u4e00\u5c0f\u65f6\u5206\u949f\u6536\u76d8\u4ef7"; break;
            case Key::FxFallback: translated = u8"\u7f8e\u5143\u6c47\u7387\u4e00\u5c0f\u65f6\u5907\u7528\u6765\u6e90"; break;
            case Key::LatestTiming: translated = u8"\u62a5\u4ef7\u4f7f\u7528\u63a5\u6536\u65f6\u95f4\uff1b\u6210\u4ea4\u663e\u793a\u6700\u65b0\u4e8b\u4ef6\u65f6\u95f4\u548c\u63a5\u6536\u65f6\u95f4\u3002"; break;
            case Key::PearlHourTiming: translated = u8"\u5019\u9009\u5c0f\u65f6\u9700\u8981 Pearl \u7684 60 \u4e2a\u5206\u949f\u6536\u76d8\u4ef7\u3002"; break;
            case Key::FxHourTiming: translated = u8"\u6362\u7b97\u7f8e\u5143\u8981\u6c42 60 \u4e2a\u6c47\u7387\u6536\u76d8\u4ef7\u5168\u90e8\u4e0e Pearl \u5bf9\u9f50\u3002"; break;
            case Key::FallbackTiming: translated = u8"\u4ec5\u7528\u4e8e\u5df2\u6838\u5b9e\u7684 Coinbase \u7f3a\u53e3\uff0c\u4e14 Pearl \u6570\u636e\u5fc5\u987b\u5b8c\u6574\u3002\u6392\u9664 Kraken \u5c1a\u672a\u6700\u7ec8\u786e\u5b9a\u7684\u6700\u540e\u4e00\u884c\u3002"; break;
            case Key::LatestFlags: translated = u8"\u4fdd\u5b58\u516c\u5f00\u62a5\u4ef7\u8bf7\u6c42\uff1b\u542f\u52a8\u65f6\u7528 {tickers} \u6216 {trades}\u3002"; break;
            case Key::HourFlags: translated = u8"\u7528 {hour_only} \u542f\u52a8\uff0c\u6216\u5c06 {candles} \u52a0\u5230\u6700\u65b0\u4ef7\u542f\u52a8\u547d\u4ee4\u3002"; break;
            case Key::FallbackFlags: translated = u8"\u5728\u516c\u5f00\u5c0f\u65f6\u884c\u60c5\u542f\u52a8\u547d\u4ee4\u540e\u52a0 {fallback}\u3002"; break;
            case Key::BuildOn: translated = u8"\u6b64\u7248\u672c\u5305\u542b HTTPS \u652f\u6301"; break;
            case Key::BuildOff: translated = u8"\u6b64\u7248\u672c\u672a\u5305\u542b HTTPS \u652f\u6301"; break;
            case Key::CliBlocked: translated = u8"{no_market} \u7981\u7528\u672c\u6b21\u542f\u52a8\u7684\u884c\u60c5"; break;
            case Key::Approval: translated = u8"\u6570\u636e\u6e90\u4f7f\u7528\u4e0e\u90e8\u7f72\u4ecd\u5f85\u5ba1\u6279\u3002"; break;
            case Key::Credit: translated = u8"\u5165\u8d26\u8d44\u683c\u672a\u9a8c\u8bc1\u3002\u8865\u8d34\u9700\u5355\u72ec\u5ba1\u67e5\u3002"; break;
            case Key::Subsidy: translated = u8"\u4e0b\u4e00\u5757\u7684\u5171\u8bc6\u8865\u8d34"; break;
            case Key::SubsidyTiming: translated = u8"\u68c0\u67e5\u94fe\u5c16\u3001\u7d22\u5f15\u4e2d\u7684\u94fe\u5c16\u54c8\u5e0c\uff0c\u518d\u6b21\u68c0\u67e5\u94fe\u5c16\u3002"; break;
            case Key::SubsidyFlags: translated = u8"\u4fdd\u5b58\u8865\u8d34\u8bf7\u6c42\uff0c\u542f\u52a8\u65f6\u52a0 {reward}\u3002"; break;
            default: break;
        }
        if (!translated.empty()) return {translated, "zh-Hans", ReviewStatus::MachineAssisted, false, false};
    }
#endif
    return {messages[index], "en", ReviewStatus::Source, locale != "en", false};
}

inline std::string marketReadinessEnglish(MarketReadinessMessageKey key, const MessageArguments &args = {}) {
    std::string result;
    formatMessageTemplate(marketReadinessMessage("en", key).text, args, &result);
    return result;
}
} }  // namespace om::i18n
