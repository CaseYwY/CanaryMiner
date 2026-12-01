#include "market_ticker_runtime.h"
#include "market_reference_runtime.h"
#include <utility>

namespace om {

std::filesystem::path installedPublicTickerHelper(const std::filesystem::path &module) {
    if (!module.is_absolute() || !module.has_filename()) return {};
#if defined(_WIN32)
    return module.parent_path() / "canary_public_json_worker.exe";
#else
    return module.parent_path() / "canary_public_json_worker";
#endif
}

MarketReferenceFactory installedPublicTickerFactory(const std::filesystem::path &module, PublicTickerLaunch launch) {
    if (!launch.available || (!launch.requested && !launch.hourOnly) || !launch.permitted ||
        !launch.dashboard || launch.suppressed ||
        (launch.krakenHourPermitted && !launch.hourPermitted) ||
        (launch.hourOnly && (!launch.hourPermitted || launch.tradesPermitted)) ||
        !launch.refresh.valid() ||
        (!launch.dnsServer.empty() && !validPublicDnsServer(launch.dnsServer))) return {};
    const auto helper = installedPublicTickerHelper(module);
    if (helper.empty()) return {};
    MarketPollingPolicy policy;
    policy.scheduleEconomicRequests = false;
    policy.publicHour = launch.hourPermitted;
    policy.publicTrades = launch.tradesPermitted;
    policy.publicHourKrakenFallback = launch.krakenHourPermitted;
    policy.publicHourOnly = launch.hourOnly;
    policy.quoteRefreshMs = launch.refresh.latestSeconds * uint64_t{1000};
    policy.candleRefreshMs = launch.refresh.hourSeconds * uint64_t{1000};
    policy.maxAttempts = launch.refresh.maxAttempts;
    policy.freshness.maxObservationAgeMs = launch.refresh.maxObservationAgeSeconds * uint64_t{1000};
    policy.https.dnsServer = std::move(launch.dnsServer);
    // Freeze the policy now. Only the owned background worker launches the helper.
    return [helper, policy = std::move(policy)] {
        return makeMarketReferenceRuntime(marketProcessFetch(helper), policy);
    };
}

}  // namespace om
