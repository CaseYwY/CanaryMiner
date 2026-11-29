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
using Status = MarketCaptureStatus;
enum class HourReadMode { Display, Archive, Scheduled };

struct PublicHourRead {
    PublicHourOriginal original;
    HourSample pearl, coinbase;
    std::optional<HourSample> kraken;

    bool providerStopped() const {
        return pearl.batchStop != BatchProviderStop::None || coinbase.batchStop != BatchProviderStop::None ||
               (kraken && kraken->batchStop != BatchProviderStop::None);
    }
};

template<class Fetch, class Interrupt>
std::optional<Status> readPublicHour(PublicHourRead &hour, const MarketClock &clock, MarketSampleClock initial,
                                    MarketSampleClock &previous, const Fetch &fetch, const Interrupt &interrupt,
                                    bool allowFallback, HourReadMode mode) {
    const auto end = hour.original.endUtc;
    const auto start = end - marketHourSeconds;
    const bool scheduled = mode == HourReadMode::Scheduled;
    const auto read = [&](PublicFeed source, HourFeed decoder, HourSample &sample, PublicHourReceipt &receipt)
        -> std::optional<Status> {
        if (const auto stopped = interrupt()) return stopped;
        const auto sent = clock();
        if (!marketSampleClockContinuous(initial, previous, sent)) return Status::ClockFault;
        if (const auto stopped = interrupt()) return stopped;
        auto response = fetch(PublicJsonRequest{source, static_cast<int64_t>(start), static_cast<int64_t>(end)});
        if (response.status == PublicHttpsStatus::Unreaped) return Status::Unreaped;
        const auto stopped = interrupt();
        if (stopped && (!scheduled || *stopped == Status::Revoked)) return stopped;
        if (scheduled && (response.providerStopObserved || publicHourTransportStop(response) != BatchProviderStop::None))
            return Status::ProviderStopped;
        // An in-flight Kraken reply can carry a backoff envelope even after a ticket expires.
        if (stopped && (decoder != HourFeed::KrakenFx || response.status != PublicHttpsStatus::Ok)) return stopped;
        if (mode != HourReadMode::Display && response.status == PublicHttpsStatus::Cancelled) return Status::Cancelled;
        const auto received = clock();
        if (!marketSampleClockContinuous(initial, sent, received)) return stopped.value_or(Status::ClockFault);
        previous = received;
        receipt = {sent.second, received.second, std::move(response)};
        sample = decodePublicHourReply(receipt, decoder, start, end);
        if (scheduled && sample.batchStop != BatchProviderStop::None) return Status::ProviderStopped;
        return stopped;
    };
    auto &original = hour.original;
    if (auto failure = read(PublicFeed::MexcPearlHour, HourFeed::MexcPearl, hour.pearl, original.pearl)) return failure;
    if (auto failure = read(PublicFeed::CoinbaseUsdtHour, HourFeed::CoinbaseFx, hour.coinbase, original.coinbase)) return failure;
    if (allowFallback && canFallbackHourFx(hour.pearl, hour.coinbase))
        return read(PublicFeed::KrakenUsdtCandles, HourFeed::KrakenFx, hour.kraken.emplace(), original.kraken.emplace());
    return {};
}

template<class Interrupt>
void waitBetweenHours(const Interrupt &interrupt) {
    // Leave one second after the last receipt before another round can use any provider.
    const auto next = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while (!interrupt() && std::chrono::steady_clock::now() < next)
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
}

bool appendCaptureEvidence(std::string &report, const PublicHourOriginal &original, uint64_t cutoff) {
    report += publicHourCaptureTime(cutoff);
    if (!appendMarketAssetEvidence(report, "MEXC Pearl spot pair", PublicFeed::MexcPearlPair,
                                   original.pearl.response, original.pearl.sentUtc, original.pearl.receivedUtc)) return false;
    appendMarketDnsEvidence(report, original.dnsSelection);
    return true;
}

int hourError(const char *message, int code = 3) {
    std::fprintf(stderr, "market-hour: %s\n", message);
    return code;
}

int hourCaptureError(Status error) {
    if (error == Status::Unreaped) return hourError("helper ownership uncertain");
    if (error == Status::Cancelled) return hourError("sample cancelled", 130);
    return hourError("local clock changed during sampling");
}

}  // namespace

MarketCaptureResult captureMarketReference(const MarketCaptureWindow &window, const MarketFetch &fetch,
                                           const MarketClock &clock, const NativeProcessLifetime &lifetime,
                                           const std::atomic<bool> &cancel, PublicHttpsLimits limits, bool krakenFallback) {
    const auto interrupt = [&]() -> std::optional<Status> {
        if (!lifetime.permitted()) return Status::Revoked;
        if (cancel.load()) return Status::Cancelled;
        if (std::chrono::steady_clock::now() >= limits.parentDeadline) return Status::Timeout;
        return {};
    };
    if (auto stopped = interrupt()) return {*stopped, {}};
    if (!clock || !fetch || window.endUtc <= window.startUtc ||
        window.endUtc - window.startUtc > maxPublicWindowMinutes * 60)
        return {};
    const auto initial = clock();
    const auto minutes = static_cast<unsigned>((window.endUtc - window.startUtc) / 60);
    const auto valid = publicMarketCaptureWindow(initial.second, minutes, window.endUtc);
    if (!valid || !(*valid == window)) return {};
    const auto chunks = publicHourChunks(minutes);
    std::vector<std::string> originals;
    originals.reserve(chunks);
    auto previous = initial;
    limits.bodyBytes = (std::min)(limits.bodyBytes, marketHourBodyBytes);
    limits.isProviderStop = isPublicHourProviderStop;
    const auto read = [&](const PublicJsonRequest &request) { return fetch(request, cancel, limits); };
    for (unsigned remaining = chunks; remaining; --remaining) {
        PublicHourRead hour;
        auto &original = hour.original;
        original.initialUtc = initial.second;
        original.endUtc = window.endUtc - (remaining - 1) * marketHourSeconds;
        original.requestedWindow = true;
        original.captureFallbackAllowed = krakenFallback;
        if (auto failure = readPublicHour(hour, clock, initial, previous, read, interrupt, krakenFallback, HourReadMode::Scheduled))
            return {*failure, {}};
        std::string report;
        renderPublicHour(original.endUtc, previous.second, hour.pearl, hour.coinbase,
                         hour.kraken ? &*hour.kraken : nullptr, report, true, true);
        if (!appendCaptureEvidence(report, original, previous.second)) return {};
        auto bytes = encodePublicHourReview(original, report);
        if (!bytes) return {};
        originals.push_back(std::move(*bytes));
        if (remaining > 1) waitBetweenHours(interrupt);
    }
    if (auto stopped = interrupt()) return {*stopped, {}};
    auto result = replayCapturedMarketReference(minutes, window.endUtc, previous.second, std::move(originals));
    if (auto stopped = interrupt()) return {*stopped, {}};
    return result;
}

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
    const auto ownershipUncertain = [] { return hourCaptureError(Status::Unreaped); };
    NativeProcessLifetime lifetime;
    if (!lifetime.begin()) return ownershipUncertain();
    try {
        const auto helper = installedPublicTickerHelper(module);
        if (helper.empty()) return hourError("installed helper path unavailable");
        const MarketClock clock = marketSystemClock;
        const auto initial = clock();
        const auto latest = publicHourEnd(initial.second);
        if (!latest) return hourError("local UTC clock unavailable");
        const bool requestedWindow = options.publicEndFlag != 0;
        const auto end = requestedWindow ? options.windowEndUtc : latest;
        if (!publicMarketCaptureWindow(initial.second, minutes, end))
            return hourError("requested end must be a completed UTC minute boundary with the full preceding window");

        const auto fetch = marketProcessFetch(helper);
        auto limits = MarketPollingPolicy{}.https;
        limits.bodyBytes = marketHourBodyBytes;
        limits.dnsServer = options.dnsServer;
        auto previous = initial;
        const auto sample = [&](const PublicJsonRequest &request) {
            return awaitPublicMarketReply(fetch, request, limits, lifetime, stop);
        };
        const auto interrupt = [&]() -> std::optional<Status> {
            if (!lifetime.permitted()) return Status::Unreaped;
            if (marketSampleStopped(stop)) return Status::Cancelled;
            return {};
        };

        std::vector<std::string> originals;
        if (batch) originals.reserve(chunks);
        const auto stopped = [&] { return interrupt().has_value(); };
        for (unsigned remaining = chunks; remaining; --remaining) {
            const auto hourEnd = end - (remaining - 1) * marketHourSeconds;
            PublicHourRead hour;
            auto &original = hour.original;
            const auto &pearl = hour.pearl;
            const auto &coinbase = hour.coinbase;
            original.initialUtc = initial.second;
            original.endUtc = hourEnd;
            original.requestedWindow = requestedWindow || batch;
            if (keepOriginal) original.dnsSelection = selectedMarketDns(limits.dnsServer);
            if (preserveIncomplete) original.captureFallbackAllowed = allowFallback;
            if (const auto failure = readPublicHour(hour, clock, initial, previous, sample, interrupt,
                                                    allowFallback, preserveIncomplete ? HourReadMode::Archive : HourReadMode::Display))
                return hourCaptureError(*failure);

            std::string report;
            const auto *fallback = hour.kraken ? &*hour.kraken : nullptr;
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
                const bool validEvidence = appendCaptureEvidence(report, original, previous.second);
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

            if (hour.providerStopped()) break;
            if (remaining > 1) waitBetweenHours(interrupt);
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
