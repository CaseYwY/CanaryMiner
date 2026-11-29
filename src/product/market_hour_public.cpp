#include "market_hour.h"
#include "market_hour_capture.h"
#include "market_asset_evidence.h"
#include "market_public_sample.h"
#include "market_ticker_runtime.h"

#include <chrono>
#include <cstdio>
#include <thread>

namespace om {
namespace {

using namespace market_detail;

int hourError(const char *message, int code = 3) {
    std::fprintf(stderr, "market-hour: %s\n", message);
    return code;
}

}  // namespace

int commandPublicMarketHour(const MarketHourOptions &options, const std::filesystem::path &module,
                            int argc, const char *const *argv,
                            const volatile sig_atomic_t *stop) {
    const bool capture = options.action == MarketHourAction::PublicCapture;
    const bool saving = options.action == MarketHourAction::PublicSave || capture;
    const unsigned minutes = options.publicMinutesFlag ? options.windowMinutes : options.publicHours * marketHourMinutes;
    const unsigned chunks = publicHourChunks(minutes);
    const bool batch = options.publicMinutesFlag || chunks > 1;
    const bool keepOriginal = saving || batch;
    const bool preserveIncomplete = capture || batch;
    const bool allowFallback = options.krakenFallbackFlag != 0;
    if (!nativePublicMarketHourInvocation(options, argc, argv))
        return hourError("exact --allow-public-candles required", 2);
    if (marketSampleStopped(stop)) return hourError("sample cancelled", 130);
    const auto ownershipUncertain = [] { return hourError("helper ownership uncertain"); };
    NativeProcessLifetime lifetime;
    if (!lifetime.begin()) return ownershipUncertain();
    try {
        const auto helper = installedPublicTickerHelper(module);
        if (helper.empty()) return hourError("installed helper path unavailable");
        const auto initial = marketSystemClock();
        const auto latest = publicHourEnd(initial.second);
        if (!latest) return hourError("local UTC clock unavailable");
        const bool requestedWindow = options.publicEndFlag != 0;
        const auto end = requestedWindow ? options.windowEndUtc : latest;
        if ((requestedWindow && !publicHourEndSelectable(initial.second, end)) ||
            end <= chunks * marketHourSeconds)
            return hourError("requested end must be a completed UTC minute boundary with the full preceding window");

        const auto fetch = marketProcessFetch(helper);
        auto limits = MarketPollingPolicy{}.https;
        limits.bodyBytes = marketHourBodyBytes;
        limits.dnsServer = options.dnsServer;
        auto previous = initial;
        const auto sample = [&](PublicFeed source, HourFeed decoder, uint64_t hourEnd,
                                HourSample &result, PublicHourReceipt &receipt) {
            if (!lifetime.permitted()) return ownershipUncertain();
            if (marketSampleStopped(stop)) return hourError("sample cancelled", 130);
            const auto sent = marketSystemClock();
            if (!marketSampleClockContinuous(initial, previous, sent))
                return hourError("local clock changed during sampling");
            const auto start = hourEnd - marketHourSeconds;
            const PublicJsonRequest request{source, static_cast<int64_t>(start), static_cast<int64_t>(hourEnd)};
            auto reply = awaitPublicMarketReply(fetch, request, limits, lifetime, stop);
            if (reply.status == PublicHttpsStatus::Unreaped || !lifetime.permitted()) return ownershipUncertain();
            if (marketSampleStopped(stop) || (preserveIncomplete && reply.status == PublicHttpsStatus::Cancelled))
                return hourError("sample cancelled", 130);
            const auto received = marketSystemClock();
            if (!marketSampleClockContinuous(initial, sent, received))
                return hourError("local clock changed during sampling");
            previous = received;
            PublicHourReceipt observed{sent.second, received.second, std::move(reply)};
            result = decodePublicHourReply(observed, decoder, start, hourEnd);
            if (keepOriginal) receipt = std::move(observed);
            return 0;
        };

        std::vector<std::string> originals;
        if (batch) originals.reserve(chunks);
        const auto stopped = [&] { return marketSampleStopped(stop) || !lifetime.permitted(); };
        for (unsigned remaining = chunks; remaining; --remaining) {
            const auto hourEnd = end - (remaining - 1) * marketHourSeconds;
            HourSample pearl, coinbase;
            PublicHourOriginal original;
            original.initialUtc = initial.second;
            original.endUtc = hourEnd;
            original.requestedWindow = requestedWindow || batch;
            if (preserveIncomplete) original.captureFallbackAllowed = allowFallback;
            if (const int result = sample(PublicFeed::MexcPearlHour, HourFeed::MexcPearl, hourEnd, pearl, original.pearl))
                return result;
            if (const int result = sample(PublicFeed::CoinbaseUsdtHour, HourFeed::CoinbaseFx, hourEnd, coinbase, original.coinbase))
                return result;
            std::optional<HourSample> kraken;
            if (allowFallback && canFallbackHourFx(pearl, coinbase)) {
                if (const int result = sample(PublicFeed::KrakenUsdtCandles, HourFeed::KrakenFx, hourEnd,
                                              kraken.emplace(), original.kraken.emplace()))
                    return result;
            }

            std::string report;
            const auto *fallback = kraken ? &*kraken : nullptr;
            const bool complete = renderPublicHour(hourEnd, previous.second, pearl, coinbase, fallback, report,
                                                   preserveIncomplete, original.requestedWindow);
            if (!lifetime.permitted()) return ownershipUncertain();
            if (marketSampleStopped(stop)) return hourError("sample cancelled", 130);
            if (keepOriginal) {
                if (!complete && !preserveIncomplete) {
                    hourError("could not save public review: complete aligned minute coverage and exact means required");
                    const auto details = publicHourCoverage(hourEnd, previous.second, pearl, coinbase, fallback);
                    std::fputs(details.c_str(), stderr);
                    return 3;
                }
                report += publicHourCaptureTime(previous.second);
                const bool validEvidence = appendMarketAssetEvidence(report, "MEXC Pearl spot pair", PublicFeed::MexcPearlPair,
                    original.pearl.response, original.pearl.sentUtc, original.pearl.receivedUtc);
                if (!lifetime.permitted()) return ownershipUncertain();
                if (marketSampleStopped(stop)) return hourError("sample cancelled", 130);
                if (!validEvidence) return hourError("could not save public hour: invalid MEXC pair metadata evidence");

                if (batch) {
                    auto archive = encodePublicHourReview(original, report);
                    if (!archive) return hourError("could not retain the original public hour");
                    originals.push_back(std::move(*archive));
                } else {
                    using local_review_archive::ReviewSave;
                    const auto state = savePublicHourReview(options.archiveName, original, report, stopped);
                    if (state == ReviewSave::Stopped)
                        return lifetime.permitted() ? hourError("sample cancelled", 130) : ownershipUncertain();
                    if (state == ReviewSave::Uncertain)
                        return hourError("archive publication or cleanup is uncertain; inspect the review and its temporary file");
                    if (state != ReviewSave::Written)
                        return hourError("could not create the new review archive; any existing archive was preserved");
                }
            }
            if (!batch) {
                if (std::fwrite(report.data(), 1, report.size(), stdout) != report.size() || std::fflush(stdout) != 0) return 1;
                return complete ? 0 : 3;
            }

            if (pearl.batchStop != BatchProviderStop::None || coinbase.batchStop != BatchProviderStop::None ||
                (fallback && fallback->batchStop != BatchProviderStop::None)) break;
            if (remaining > 1) {
                // Leave one second after the last receipt before another round can use any provider.
                const auto next = std::chrono::steady_clock::now() + std::chrono::seconds(1);
                while (!stopped() && std::chrono::steady_clock::now() < next)
                    std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
        }
        return finishPublicHourBatch(options, minutes, end, previous.second, std::move(originals), stop,
                                     [&] { return lifetime.permitted(); });
    } catch (...) {
        if (!lifetime.permitted()) return ownershipUncertain();
        if (marketSampleStopped(stop)) return hourError("sample cancelled", 130);
        return hourError("could not complete the public sample");
    }
}

}  // namespace om
