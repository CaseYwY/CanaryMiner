#include "market_reward.h"

#include "market_public_sample.h"
#include "market_ticker_runtime.h"

#include <cstdio>

namespace om {
namespace {

int sampleError(const char *message, int code = 3) {
    std::fprintf(stderr, "market-reward: %s\n", message);
    return code;
}

}  // namespace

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
        limits.bodyBytes = marketRewardBodyBytes;
        limits.dnsServer = options.dnsServer;
        limits.totalMs = marketRewardSampleMs;
        limits.parentDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(marketRewardSampleMs);
        const auto initial = marketSystemClock();
        if (!initial.second || initial.second > rewardUtcLimit) return sampleError("local UTC clock unavailable");
        MarketRewardCapture capture;
        capture.startedUtc = initial.second;
        capture.dnsSelection = selectedMarketDns(options.dnsServer);
        auto previous = initial;
        const auto take = [&](const PublicJsonRequest &request) {
            if (!lifetime.permitted()) return sampleError("helper ownership uncertain");
            if (marketSampleStopped(stop)) return sampleError("sample cancelled", 130);
            const auto sent = marketSystemClock();
            if (!marketSampleClockContinuous(initial, previous, sent))
                return sampleError("local clock changed during the sample");
            auto response = awaitPublicMarketReply(fetch, request, limits, lifetime, stop);
            const auto received = marketSystemClock();
            if (response.status == PublicHttpsStatus::Unreaped || !lifetime.permitted())
                return sampleError("helper ownership uncertain");
            if (marketSampleStopped(stop)) return sampleError("sample cancelled", 130);
            if (!marketSampleClockContinuous(initial, sent, received)) {
                const auto *problem = response.status == PublicHttpsStatus::Timeout ?
                    publicHttpsStatusName(response.status) : "local clock changed during the sample";
                return sampleError(problem);
            }
            if (response.status == PublicHttpsStatus::Cancelled || response.status == PublicHttpsStatus::InvalidObservationTime)
                return sampleError(publicHttpsStatusName(response.status));
            if (response.status == PublicHttpsStatus::Ok && (response.observedUtc < sent.second ||
                response.observedUtc > received.second || response.httpStatus != 200))
                return sampleError("invalid response observation time or HTTP status");
            const auto elapsed = received.first - initial.first;
            if (elapsed >= marketRewardSampleMs || std::chrono::steady_clock::now() >= limits.parentDeadline)
                response = marketSampleFailure(PublicHttpsStatus::Timeout);
            previous = received;
            capture.receipts[capture.count++] = {sent.second, received.second, elapsed, std::move(response)};
            return 0;
        };

        if (const int error = take({PublicFeed::PearlMainnetTip})) return error;
        const auto &opening = capture.receipts[0].response;
        if (opening.status == PublicHttpsStatus::Ok) {
            const auto tip = parsePearlBlockbookTip(opening.body, opening.observedUtc, PearlRewardCutoff::WholeObservationSecond);
            if (tip.value) {
                if (const int error = take({PublicFeed::PearlIndexedBlockHash, 0, 0, tip.value->tipHeight})) return error;
                if (capture.receipts[1].response.status == PublicHttpsStatus::Ok) {
                    if (const int error = take({PublicFeed::PearlMainnetTip})) return error;
                }
            }
        }
        return reportPublicMarketReward(options, capture, lifetime, stop);
    } catch (...) {
        if (!lifetime.permitted()) return sampleError("helper ownership uncertain");
        if (marketSampleStopped(stop)) return sampleError("sample cancelled", 130);
        return sampleError("could not complete the public sample");
    }
}

}  // namespace om
