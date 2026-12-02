#include "market_reward_runtime.h"

#include "market_public_sample.h"
#include "market_reward_sample.h"

#include <condition_variable>
#include <mutex>
#include <thread>

namespace om {
namespace {
using market_detail::MarketSampleClock;
using market_detail::marketSampleClockContinuous;

struct RewardSnapshot {
    std::optional<PearlSubsidyObservation> sample;
    MarketSampleClock completed{};
    MarketSampleClock observed{};
    std::string problem = "awaiting Blockbook sample";
    std::string providerDelay;
};

bool providerPause(PublicFeed, const PublicJsonResponse &reply) noexcept {
    return publicHttpAccessDenied(reply.httpStatus) || reply.httpStatus == 429 || reply.retryAfterSeconds;
}

struct RewardClockFault {};

bool rewardTimestampExpired(uint64_t timestampUtc, uint64_t limitSeconds, const MarketSampleClock &observed,
                            const MarketSampleClock &now) {
    const auto ageAtObservation = observed.second - timestampUtc;
    return now.second - timestampUtc > limitSeconds ||
           now.first - observed.first > (limitSeconds - ageAtObservation) * 1000;
}

class RewardRuntime final : public MarketReferenceSink {
public:
    RewardRuntime(MarketFetch fetch, unsigned refreshSeconds, unsigned maxObservationAgeSeconds, std::string dnsServer,
                  MarketClock clock)
        : fetch_(std::move(fetch)), refreshSeconds_(refreshSeconds), maxObservationAgeSeconds_(maxObservationAgeSeconds),
          dnsServer_(std::move(dnsServer)), clock_(std::move(clock)) {}

    ~RewardRuntime() override { stop(); }

    bool start(uint64_t generation) override {
        if (attempted_) return false;
        attempted_ = true;
        if (cancel_ || !generation || !fetch_ || !clock_ || !validRewardRefreshSeconds(refreshSeconds_) ||
            !validMarketObservationAgeSeconds(maxObservationAgeSeconds_) ||
            (!dnsServer_.empty() && !validPublicDnsServer(dnsServer_)) || !lifetime_.begin()) return false;
        try {
            const auto initial = clock_();
            if (!initial.second || initial.second > rewardUtcLimit) return false;
            worker_ = std::thread([this, initial] { run(initial); });
            started_ = true;
            return true;
        } catch (...) { return false; }
    }

    PublicMarketView view(uint64_t utc, uint64_t mono) const override {
        if (!started_) return {};
        RewardSnapshot snapshot;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            snapshot = snapshot_;
        }
        PublicMarketView view{true, {}, "PEARL MAINNET BLOCK SUBSIDY"};
        const auto &sample = snapshot.sample;
        std::string problem = snapshot.problem;
        const auto *terminalError = terminalError_.load();
        if (cancel_) problem = "stopped";
        else if (terminalError) problem = terminalError;
        else if (!lifetime_.current()) problem = "helper ownership uncertain";
        else if (sample) {
            const MarketSampleClock now{mono, utc};
            if (!marketSampleClockContinuous(snapshot.completed, snapshot.completed, now))
                problem = "invalid observation clock";
            else if (rewardTimestampExpired(snapshot.observed.second, maxObservationAgeSeconds_, snapshot.observed, now))
                problem = "stale Blockbook observation";
            else if (rewardTimestampExpired(sample->indexUpdateUtc, maxRewardIndexAgeSeconds, snapshot.observed, now))
                problem = "stale Blockbook index";
        }
        if (!problem.empty()) {
            view.lines.push_back("Next block subsidy: N/A (" + problem + ")");
        } else {
            view.lines.push_back("Next block subsidy: " + formatPearlSubsidy(sample->nextBlockGrains) +
                                 " PRL | next height " + std::to_string(sample->tipHeight + 1));
            view.lines.emplace_back("Blockbook Pearl mainnet | tip/hash/tip verified | excluding fees");
            view.lines.push_back("Closing observation UTC: " + std::to_string(snapshot.observed.second) +
                                 " | index update UTC: " + std::to_string(sample->indexUpdateUtc));
        }
        if (!cancel_ && !terminalError && !snapshot.providerDelay.empty()) view.lines.push_back(std::move(snapshot.providerDelay));
        return view;
    }

    void requestStop() override {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            cancel_ = true;
        }
        wake_.notify_all();
    }

    void stop() override {
        requestStop();
        if (worker_.joinable()) worker_.join();
    }

private:
    void publish(RewardSnapshot next) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!cancel_) snapshot_ = std::move(next);
    }

    void run(MarketSampleClock initial) noexcept {
        try {
            const NativeProcessScope scope(lifetime_.epoch());
            auto previous = initial;
            const MarketClock readClock = [&] {
                const auto now = clock_();
                if (!marketSampleClockContinuous(initial, previous, now)) throw RewardClockFault{};
                previous = now;
                return now;
            };
            uint64_t nextDue = initial.first;
            unsigned rateLimitDelay = 0;
            while (!cancel_ && lifetime_.permitted()) {
                const auto now = readClock();
                if (now.first < nextDue) {
                    std::unique_lock<std::mutex> lock(mutex_);
                    wake_.wait_for(lock, std::chrono::milliseconds((std::min)(nextDue - now.first, uint64_t{250})),
                                   [&] { return cancel_.load(); });
                    continue;
                }
                PublicHttpsLimits limits;
                limits.dnsServer = dnsServer_;
                limits.isProviderStop = providerPause;
                limits.requestObservationClock = true;
                unsigned retryAfter = 0;
                bool ownershipFault = false, ambiguousDelay = false;
                long httpStatus = 0;
                const auto request = [&](const PublicJsonRequest &query, const PublicHttpsLimits &budget) {
                    auto response = fetch_(query, cancel_, budget);
                    retryAfter = (std::max)(retryAfter, response.retryAfterSeconds);
                    ambiguousDelay = response.providerStopObserved || retryAfter >= maxPublicRetryAfterSeconds;
                    ownershipFault = response.status == PublicHttpsStatus::Unreaped;
                    httpStatus = response.httpStatus;
                    return response;
                };
                const auto stopped = [&] { return cancel_.load(); };
                MarketRewardCapture capture;
                const auto *problem = collectMarketReward(request, readClock, lifetime_, stopped, limits, capture);
                if (cancel_) return;
                RewardSnapshot next;
                next.completed = previous;
                if (ownershipFault || !lifetime_.permitted()) {
                    next.problem = "helper ownership uncertain";
                    publish(std::move(next));
                    return;
                }
                const bool denied = publicHttpAccessDenied(httpStatus);
                const bool limited = httpStatus == 429;
                if (!problem) {
                    if (denied) problem = "Blockbook denied access";
                    else if (limited || ((ambiguousDelay || retryAfter) && capture.count < capture.receipts.size()))
                        problem = "Blockbook requested a pause";
                    else {
                        PearlSubsidyObservation sample;
                        problem = assessMarketReward(capture, next.completed.second, sample);
                        if (!problem) {
                            next.sample = std::move(sample);
                            const auto &closing = capture.receipts.back().response;
                            next.observed = {*closing.observedMonoMs, closing.observedUtc};
                        }
                    }
                }
                next.problem = problem ? problem : "";
                if (denied) next.providerDelay = "Access refused | automatic refresh stopped";
                else if (ambiguousDelay) next.providerDelay = "Provider stop or capped delay | automatic refresh stopped";
                else if (retryAfter) next.providerDelay = "Retry-After: " + std::to_string(retryAfter) + " s";

                if (limited && !ambiguousDelay && !retryAfter) {
                    const auto cap = (std::max)(refreshSeconds_, maxPublicRetryAfterSeconds);
                    rateLimitDelay = (std::min)(cap, 2 * (std::max)(refreshSeconds_, rateLimitDelay));
                    next.providerDelay = "Rate limited | next refresh in " + std::to_string(rateLimitDelay) + " s";
                } else rateLimitDelay = 0;
                if (httpStatus && httpStatus != 200) next.problem += " | HTTP " + std::to_string(httpStatus);
                const auto settled = readClock();
                publish(std::move(next));
                if (ambiguousDelay || denied) return;
                const auto delay = uint64_t{1000} * (std::max)({refreshSeconds_, retryAfter, rateLimitDelay});
                if (UINT64_MAX - settled.first < delay) throw RewardClockFault{};
                nextDue = settled.first + delay;
            }
        } catch (const RewardClockFault &) {
            terminalError_.store("local clock changed");
        } catch (...) {
            // An optional source must be able to report failure even after an allocation fails.
            terminalError_.store("could not complete the public sample");
        }
    }

    const MarketFetch fetch_;
    const unsigned refreshSeconds_;
    const unsigned maxObservationAgeSeconds_;
    const std::string dnsServer_;
    const MarketClock clock_;
    NativeProcessLifetime lifetime_;
    bool attempted_ = false, started_ = false;  // lifecycle and view share the supervisor's control thread
    std::atomic<bool> cancel_{false};
    std::atomic<const char *> terminalError_{nullptr};
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    RewardSnapshot snapshot_;
    std::thread worker_;
};
}  // namespace

std::unique_ptr<MarketReferenceSink> makeMarketRewardRuntime(MarketFetch fetch, unsigned refreshSeconds,
        unsigned maxObservationAgeSeconds, std::string dnsServer, MarketClock clock) {
    return std::make_unique<RewardRuntime>(std::move(fetch), refreshSeconds, maxObservationAgeSeconds,
                                           std::move(dnsServer), std::move(clock));
}

}  // namespace om
