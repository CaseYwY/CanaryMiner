#include "market_reward.h"

#include "market_public_sample.h"
#include "market_reward_sample.h"
#include "market_reward_runtime.h"
#include "market_ticker_runtime.h"

#include <cstdio>
#if defined(_WIN32)
#include <io.h>
#else
#include <unistd.h>
#endif

namespace om {
namespace {

bool interactiveRewardTerminal() {
#if defined(_WIN32)
    // The Dashboard starts sources only after the inherited-terminal helper handshake.
    // Keep potentially blocking console queries on that owned helper's thread.
    return _isatty(_fileno(stdin)) && _isatty(_fileno(stdout));
#else
    return isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);
#endif
}

int sampleError(const char *message, int code = 3) {
    std::fprintf(stderr, "market-reward: %s\n", message);
    return code;
}

}  // namespace

MarketReferenceFactory installedMarketRewardFactory(const std::filesystem::path &module, unsigned refreshSeconds,
        unsigned maxObservationAgeSeconds, std::string dnsServer) {
    if (!interactiveRewardTerminal() || !validRewardRefreshSeconds(refreshSeconds) ||
        !validMarketObservationAgeSeconds(maxObservationAgeSeconds) ||
        (!dnsServer.empty() && !validPublicDnsServer(dnsServer))) return {};
    const auto helper = installedPublicTickerHelper(module);
    if (helper.empty()) return {};
    return [helper, refreshSeconds, maxObservationAgeSeconds, dnsServer = std::move(dnsServer)] {
        return makeMarketRewardRuntime(marketProcessFetch(helper), refreshSeconds, maxObservationAgeSeconds, dnsServer);
    };
}

const char *collectMarketReward(const MarketRewardRequest &request, const MarketClock &clock,
                                const NativeProcessLifetime &lifetime, const std::function<bool()> &stopped,
                                PublicHttpsLimits limits, MarketRewardCapture &capture) {
    using namespace market_detail;
    limits.bodyBytes = marketRewardBodyBytes;
    limits.totalMs = marketRewardSampleMs;
    limits.parentDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(marketRewardSampleMs);
    const auto initial = clock();
    if (!initial.second || initial.second > rewardUtcLimit) return "local UTC clock unavailable";
    capture = {};
    capture.startedUtc = initial.second;
    capture.dnsSelection = selectedMarketDns(limits.dnsServer);
    auto previous = initial;
    const auto take = [&](const PublicJsonRequest &query) -> const char * {
        if (!lifetime.permitted()) return "helper ownership uncertain";
        if (stopped()) return "sample cancelled";
        const auto sent = clock();
        if (!marketSampleClockContinuous(initial, previous, sent)) return "local clock changed during the sample";
        auto requestLimits = limits;
        requestLimits.requestObservationClock = limits.requestObservationClock && capture.count == 2;
        auto response = sent.first - initial.first >= marketRewardSampleMs ||
            std::chrono::steady_clock::now() >= limits.parentDeadline ? marketSampleFailure(PublicHttpsStatus::Timeout) :
            request(query, requestLimits);
        const auto received = clock();
        if (response.status == PublicHttpsStatus::Unreaped || !lifetime.permitted()) return "helper ownership uncertain";
        if (stopped()) return "sample cancelled";
        if (!marketSampleClockContinuous(initial, sent, received))
            return response.status == PublicHttpsStatus::Timeout ? publicHttpsStatusName(response.status) :
                "local clock changed during the sample";
        if (response.status == PublicHttpsStatus::Cancelled || response.status == PublicHttpsStatus::InvalidObservationTime)
            return publicHttpsStatusName(response.status);
        if (response.status == PublicHttpsStatus::Ok && (response.observedUtc < sent.second ||
            response.observedUtc > received.second || response.httpStatus != 200))
            return "invalid response observation time or HTTP status";
        if (response.status == PublicHttpsStatus::Ok && requestLimits.requestObservationClock) {
            if (!response.observedMonoMs) return "missing closing observation clock";
            const MarketSampleClock observation{*response.observedMonoMs, response.observedUtc};
            if (!marketSampleClockContinuous(sent, sent, observation) || !marketSampleClockContinuous(sent, observation, received))
                return "invalid closing observation clock";
        }
        const auto elapsed = received.first - initial.first;
        if (elapsed >= marketRewardSampleMs || std::chrono::steady_clock::now() >= limits.parentDeadline)
            response = marketSampleFailure(PublicHttpsStatus::Timeout);
        previous = received;
        capture.receipts[capture.count++] = {sent.second, received.second, elapsed, std::move(response)};
        return nullptr;
    };

    const auto canContinue = [&](PublicFeed feed, const PublicJsonResponse &response) {
        return response.status == PublicHttpsStatus::Ok &&
               !(limits.isProviderStop && limits.isProviderStop(feed, response));
    };
    if (const auto *problem = take({PublicFeed::PearlMainnetTip})) return problem;
    const auto &opening = capture.receipts[0].response;
    if (!canContinue(PublicFeed::PearlMainnetTip, opening)) return nullptr;
    const auto tip = parsePearlBlockbookTip(opening.body, opening.observedUtc, PearlRewardCutoff::WholeObservationSecond);
    if (!tip.value) return nullptr;
    if (const auto *problem = take({PublicFeed::PearlIndexedBlockHash, 0, 0, tip.value->tipHeight})) return problem;
    if (!canContinue(PublicFeed::PearlIndexedBlockHash, capture.receipts[1].response)) return nullptr;
    return take({PublicFeed::PearlMainnetTip});
}

int commandPublicMarketReward(const MarketRewardOptions &options, const std::filesystem::path &module,
                              const volatile sig_atomic_t *stop) {
    using namespace market_detail;
    if (marketSampleStopped(stop)) return sampleError("sample cancelled", 130);
    NativeProcessLifetime lifetime;
    if (!lifetime.begin()) return sampleError("helper ownership uncertain");
    try {
        const auto helper = installedPublicTickerHelper(module);
        if (helper.empty()) return sampleError("installed helper path unavailable");
        const auto fetch = marketProcessFetch(helper);
        PublicHttpsLimits limits;
        limits.dnsServer = options.dnsServer;
        MarketRewardCapture capture;
        const auto stopped = [&] { return marketSampleStopped(stop); };
        const auto request = [&](const PublicJsonRequest &query, const PublicHttpsLimits &budget) {
            return awaitPublicMarketReply(fetch, query, budget, lifetime, stop);
        };
        if (const auto *problem = collectMarketReward(request, marketSystemClock, lifetime, stopped, limits, capture))
            return sampleError(problem, stopped() && lifetime.permitted() ? 130 : 3);
        return reportPublicMarketReward(options, capture, lifetime, stop);
    } catch (...) {
        if (!lifetime.permitted()) return sampleError("helper ownership uncertain");
        if (marketSampleStopped(stop)) return sampleError("sample cancelled", 130);
        return sampleError("could not complete the public sample");
    }
}

}  // namespace om
