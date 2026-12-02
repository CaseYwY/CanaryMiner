#pragma once
#include "localization.h"

namespace om { namespace i18n {
enum class MarketTickerSettingsKey {
    Entry, Title, Request, Change, Scope, Conflict, Unavailable, Current, CliBlocked, SaveNotice, NextStart, Footer,
    ReviewFooter, CompactTitle, CompactRequest, CompactReview, CompactChange, CompactScope, CompactConflict,
    CompactUnavailable, CompactCurrent, CompactCliBlocked, CompactNextStart, CompactGate, CompactKraken, CompactFooter, CompactReviewFooter,
    LaunchPermission, CompactLaunchPermission, RefreshEntry, RefreshTitle, RefreshSaved, RefreshLatest, RefreshHour,
    RefreshLatestChange, RefreshHourChange, RefreshSession, RefreshPrompt, RefreshInvalid, RefreshFooter,
    RefreshCompactTitle, RefreshCompactReview, RefreshCompactLatestChange, RefreshCompactHourChange,
    RefreshCompactSession, RefreshCompactFooter, EconomicTimingEntry, EconomicTimingTitle, EconomicTimingCompact,
    EconomicTimingReview, EconomicTimingSaved, EconomicRefresh, EconomicLookback,
    EconomicRefreshChange, EconomicLookbackChange, EconomicRefreshShortChange, EconomicLookbackShortChange,
    EconomicRefreshRange, EconomicLookbackRange, EconomicTimingNext, EconomicTimingNextCompact,
    DnsEntry, DnsTitle, DnsTitleCompact, DnsSystem, DnsCloudflare, DnsChange, DnsSaved, DnsNext,
    RefreshAttempts, RefreshCompactAttempts, RefreshAttemptsChange, RefreshCompactAttemptsChange,
    RefreshSessionAttempts, RefreshCompactSessionAttempts, RefreshAttemptsPrompt, RefreshAttemptsRange,
    RewardEntry, RewardTitle, RewardCompactTitle, RewardRequest, RewardChange, RewardSaved,
    RewardPermission, RewardBlocked, RewardRefreshChange, ObservationAge, CompactObservationAge, ObservationAgeChange, CompactObservationAgeChange,
    RunObservationAge, CompactRunObservationAge, ObservationAgePrompt, RewardObservationAgePrompt,
    RewardCompactPermission, RewardCompactBlocked, Count
};

inline LocalizedMessage marketTickerSettingsMessage(std::string_view locale, MarketTickerSettingsKey key) {
    static constexpr std::array<std::string_view,static_cast<size_t>(MarketTickerSettingsKey::Count)> messages = {{
        "Public ticker request [Enter]", "CanaryMiner / Public ticker request", "Public tickers [{request}]",
        "Public tickers: {before} -> {after}", "Latest only: Gate PEARL_USDT and Kraken USDT/USD.",
        "If manual references are enabled too, both sources are withheld.",
        "Polling unavailable. Source-use and deployment approval pending.",
        "Current session request: {request}", "This launch: --no-market withholds both sources.",
        "Request saved.", "Applies to the next explicit mining session.",
        "[Space] Change [V/F2] Review [Esc] Back [Q] Stop",
        "[Arrows] Scroll [Enter] Save [Esc] Edit [Q] Stop",
        "Public tickers", "Tickers [{request}]", "Review tickers",
        "Ticker: {before} -> {after}", "Latest refs only", "Manual+public clash", "Polling unavailable",
        "Session req: {request}", "CLI: --no-market", "Next explicit run", "Gate PEARL_USDT", "Kraken USDT/USD",
        "Space V Esc Q", "Arrows Enter Esc Q",
        "Launch with --allow-public-tickers or --allow-public-trades.", "Launch opt-in",
        "Market refresh [Enter]", "CanaryMiner / Market refresh", "Refresh saved.",
        "Latest {seconds} s", "1h feeds {seconds} s",
        "Latest refresh {before} -> {after} s", "1h refresh {before} -> {after} s",
        "Session intervals | Latest {latest} s | 1h {hour} s",
        "Enter 1 to 86400 whole seconds.", "Enter 1 to 86400 s.",
        "[Arrows] Field [Enter] Edit [V/F2] Review [Esc] Back [Q] Stop",
        "Market refresh", "Review refresh", "Latest {before}>{after}s", "1h {before}>{after}s",
        "Run {latest}/{hour}s", "Tab Enter V Esc Q",
        "Economic market timing [Enter]", "CanaryMiner / Economic market timing", "Economic timing",
        "Review econ timing", "Timing saved.", "Refresh {seconds} s", "Lookback {minutes} min",
        "Economic refresh {before} -> {after} s", "Economic lookback {before} -> {after} min",
        "Refresh {before}>{after}s", "Lookback {before}>{after}m",
        "Enter 60 to 86400 s.", "Enter 1 to 719 min.",
        "Requires a configured economic session.", "Setup required",
        "Market DNS [Enter]", "CanaryMiner / Market DNS", "Market DNS", "System DNS", "Cloudflare DoH",
        "{before} -> {after}", "Market DNS saved.", "Applies to the next authorized Dashboard market launch.",
        "Attempts per cycle {attempts}", "Attempts/cycle {attempts}",
        "Attempts per cycle {before} -> {after}", "Attempts {before}>{after}",
        "Session attempts per cycle {attempts}", "Run attempts {attempts}",
        "1 to 5 per feed, including the first attempt. Default 3.", "Enter 1 to 5.",
        "Pearl block subsidy [Enter]", "CanaryMiner / Pearl block subsidy", "Pearl subsidy",
        "Request [{request}]", "Request {before} -> {after}", "Subsidy saved.",
        "Next run requires --allow-public-reward.", "--no-market blocks subsidy polling.",
        "Refresh {before} -> {after} s",
        "Maximum observation age {seconds} s", "Max age {seconds}s",
        "Maximum observation age {before} -> {after} s", "Age {before}>{after}s",
        "Session maximum observation age {seconds} s", "Run age {seconds}s",
        "1 to 86400 seconds since observation. Trade event and hourly window limits still apply.",
        "1 to 86400 seconds since observation. The index update must be within 30 minutes.",
        "--allow-public-reward", "--no-market blocks"
    }};
    const auto index=static_cast<size_t>(key);
    if(index>=messages.size())return {};
    return {messages[index],"en",ReviewStatus::Source,locale!="en",false};
}

inline std::string marketTickerSettingsEnglish(MarketTickerSettingsKey key, const MessageArguments &args = {}) {
    std::string result;
    formatMessageTemplate(marketTickerSettingsMessage("en",key).text,args,&result);
    return result;
}
} } // namespace om::i18n
