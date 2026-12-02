#include "product/market_reward_runtime.h"
#include "product/market_reward_sample.h"
#include "product_test_util.h"

#include <condition_variable>
#include <mutex>
#include <thread>

using namespace om;
using namespace std::chrono_literals;
namespace {
constexpr uint64_t epoch = 1767225600;  // 2026-01-01T00:00:00Z
constexpr auto expected = "2139.99326605 PRL | next height 148570";
const std::string tipHash(64, 'a');

struct Clock {
    std::atomic<uint64_t> ms{1000}, skew{0};
    std::atomic<unsigned> reads{0};
    auto current() const {
        const auto now = ms.load();
        return std::make_pair(now, epoch + now / 1000 + skew.load());
    }
    auto read() { ++reads; return current(); }
};

std::string display(const MarketReferenceSink &sink, const Clock &clock) {
    const auto [ms, utc] = clock.current();
    std::string out;
    for (const auto &line : sink.view(utc, ms).lines) out += line + '\n';
    return out;
}

bool until(const std::function<bool()> &predicate) {
    const auto end = std::chrono::steady_clock::now() + 4s;
    while (!predicate()) {
        if (std::chrono::steady_clock::now() >= end) return false;
        std::this_thread::sleep_for(2ms);
    }
    return true;
}

PublicJsonResponse reply(const PublicJsonRequest &request, const std::pair<uint64_t, uint64_t> &observed, const std::string &hash = tipHash) {
    PublicJsonResponse result;
    result.status = PublicHttpsStatus::Ok;
    result.httpStatus = 200;
    result.observedMonoMs = observed.first;
    result.observedUtc = observed.second;
    if (request.feed == PublicFeed::PearlIndexedBlockHash)
        result.body = R"({"blockHash":")" + hash + R"("})";
    else
        result.body = R"({"blockbook":{"coin":"Pearl","network":"PRL","decimals":8,"bestHeight":148569,"inSync":true,)"
            R"("initialSync":false,"lastBlockTime":"2026-01-01T00:00:00Z"},"backend":{"chain":"mainnet",)"
            R"("blocks":148569,"headers":148569,"bestBlockHash":")" + hash + R"("}})";
    return result;
}

void refreshAndMismatch() {
    Clock clock;
    std::atomic<unsigned> calls{0}, badRequests{0};
    std::chrono::steady_clock::time_point deadline;
    auto sink = makeMarketRewardRuntime([&](const auto &q, const auto &, PublicHttpsLimits limits) {
        const auto i = calls++;
        if (i % 3 == 0) deadline = limits.parentDeadline;
        if (limits.dnsServer != "cloudflare-doh" || limits.requestObservationClock != (i % 3 == 2) || limits.bodyBytes != 16384 || limits.totalMs != 15000 ||
            deadline != limits.parentDeadline || deadline <= std::chrono::steady_clock::now() ||
            q.fromUtc || q.toUtc || q.octopus ||
            (i % 3 == 1 ? q.feed != PublicFeed::PearlIndexedBlockHash || q.blockHeight != 148569 :
                          q.feed != PublicFeed::PearlMainnetTip || q.blockHeight.has_value())) ++badRequests;
        return reply(q, clock.current(), i == 4 ? std::string(64, 'b') : tipHash);
    }, 60, defaultMarketObservationAgeSeconds, "cloudflare-doh", [&] { return clock.read(); });
    CHECK(!sink->view(epoch, 1000).enabled && calls == 0);
    CHECK(sink->start(3) && !sink->start(4));
    CHECK(until([&] { return display(*sink, clock).find(expected) != std::string::npos; }));
    const auto good = display(*sink, clock);
    CHECK(good.find("Blockbook Pearl mainnet") != good.npos && good.find("excluding fees") != good.npos);
    CHECK(good.find("Closing observation UTC: 1767225601 | index update UTC: 1767225600") != good.npos);
    CHECK(formatPearlSubsidy(1) == "0.00000001" && formatPearlSubsidy(0) == "0.00000000");
    // View-only expiry. Neither projecting a future time nor painting repeatedly issues a request.
    const auto stale = sink->view(epoch + 122, 122000);
    CHECK(stale.enabled && stale.lines.front().find("N/A (stale Blockbook observation)") != good.npos);
    CHECK(sink->view(epoch, 1000).lines.front().find("N/A") != good.npos);
    CHECK(calls == 3);
    clock.ms = 61000;
    CHECK(until([&] { return display(*sink, clock).find("indexed block hash differs") != good.npos; }));
    CHECK(display(*sink, clock).find(expected) == good.npos && calls == 6 && !badRequests);
    clock.ms = 121000;
    CHECK(until([&] { return display(*sink, clock).find(expected) != good.npos; }));
    CHECK(calls == 9 && !badRequests);
    sink->requestStop();
    CHECK(display(*sink, clock).find("N/A (stopped)") != good.npos && !sink->start(5));
    sink->stop();
    sink->stop();
}

void retryDelay() {
    Clock clock;
    std::atomic<unsigned> calls{0};
    auto sink = makeMarketRewardRuntime([&](const auto &q, const auto &, PublicHttpsLimits) {
        const auto n = ++calls;
        if (n == 2 || n == 4) {
            PublicJsonResponse limited;
            limited.status = PublicHttpsStatus::HttpStatus;
            limited.httpStatus = 429;
            limited.retryAfterSeconds = n == 2 ? 125 : maxPublicRetryAfterSeconds;
            return limited;
        }
        return reply(q, clock.current());
    }, 60, defaultMarketObservationAgeSeconds, "", [&] { return clock.read(); });
    CHECK(sink->start(1));
    CHECK(until([&] { return display(*sink, clock).find("Retry-After: 125 s") != std::string::npos; }));
    CHECK(display(*sink, clock).find("HTTP 429") != std::string::npos && calls == 2);
    clock.ms = 125999;
    auto reads = clock.reads.load();
    CHECK(until([&] { return clock.reads > reads + 1; }) && calls == 2);
    clock.ms = 126000;
    CHECK(until([&] { return display(*sink, clock).find("automatic refresh stopped") != std::string::npos; }));
    CHECK(calls == 4);
    clock.ms += 86400000;
    sink->stop();
}

void configuredObservationAge() {
    for (unsigned age : {0u, 86401u}) {
        Clock clock;
        std::atomic<unsigned> calls{0};
        auto sink = makeMarketRewardRuntime([&](const auto &q, const auto &, PublicHttpsLimits) {
            ++calls;
            return reply(q, clock.current());
        }, 300, age, "", [&] { return clock.read(); });
        CHECK(!sink->start(1) && calls == 0 && clock.reads == 0);
    }

    for (unsigned age : {1u, 5u, 86400u}) {
        Clock clock;
        std::atomic<unsigned> calls{0};
        auto sink = makeMarketRewardRuntime([&](const auto &q, const auto &, PublicHttpsLimits) {
            auto response = reply(q, clock.current());
            if (++calls == 3) clock.ms += 2000;  // The closing observation spends two seconds reaching the parent.
            return response;
        }, 300, age, "", [&] { return clock.read(); });
        CHECK(sink->start(1));
        const auto has = [&](uint64_t utc, uint64_t mono, const char *text) {
            const auto view = sink->view(utc, mono);
            return !view.lines.empty() && view.lines.front().find(text) != std::string::npos;
        };
        const char *stale = "N/A (stale Blockbook observation)";
        CHECK(until([&] { return has(epoch + 3, 3000, age == 1 ? stale : expected); }));
        if (age == 5) {
            CHECK(has(epoch + 6, 6000, expected));  // Inclusive on both clocks.
            CHECK(has(epoch + 7, 6000, stale));     // UTC alone expires the original.
            CHECK(has(epoch + 5, 6001, stale));     // Only three monotonic seconds remained at receipt.
        } else if (age == 86400) {
            CHECK(has(epoch + 301, 301000, expected));  // Longer than the default age and still the original sample.
            CHECK(has(epoch + 1800, 1800000, expected));
            CHECK(has(epoch + 1801, 1800000, "N/A (stale Blockbook index)"));
            CHECK(has(epoch + 1800, 1800001, "N/A (stale Blockbook index)"));
        }
        sink->stop();
        CHECK(calls == 3);
    }
}

void subsecondClosingDelivery() {
    Clock clock;
    clock.ms = 1010;
    std::atomic<unsigned> calls{0};
    auto sink = makeMarketRewardRuntime([&](const auto &q, const auto &, PublicHttpsLimits) {
        auto response = reply(q, clock.current());
        if (++calls == 3) clock.ms = 1900;  // Both ends of delivery report the same UTC second.
        return response;
    }, 300, 1, "", [&] { return clock.read(); });
    CHECK(sink->start(1));
    CHECK(until([&] { return display(*sink, clock).find(expected) != std::string::npos; }));
    CHECK(sink->view(epoch + 2, 2010).lines.front().find(expected) != std::string::npos);
    CHECK(sink->view(epoch + 2, 2011).lines.front().find("N/A (stale Blockbook observation)") != std::string::npos);
    sink->stop();
    CHECK(calls == 3);
}

void closingObservationClock() {
    for (unsigned scenario = 0; scenario < 4; ++scenario) {
        Clock clock;
        std::atomic<unsigned> calls{0};
        auto sink = makeMarketRewardRuntime([&](const auto &q, const auto &, PublicHttpsLimits limits) {
            ++calls;
            if (limits.requestObservationClock) clock.ms += 3000;  // Provider wait precedes observation.
            auto response = reply(q, clock.current());
            if (limits.requestObservationClock) {
                if (scenario == 1) response.observedMonoMs.reset();
                if (scenario == 2) response.observedMonoMs = 999;  // Before dispatch.
                if (scenario == 3) response.observedMonoMs = 4001; // After receipt.
            }
            return response;
        }, 300, 1, "", [&] { return clock.read(); });
        CHECK(sink->start(1));
        const auto reason = scenario == 0 ? expected : scenario == 1 ?
            "missing closing observation clock" : "invalid closing observation clock";
        CHECK(until([&] { return display(*sink, clock).find(reason) != std::string::npos; }));
        sink->stop();
        CHECK(calls == 3);
    }
}

void accessDenialAndBackoff() {
    for (const auto code : {401, 403, 451}) {
        Clock clock;
        std::atomic<unsigned> calls{0};
        std::atomic<bool> markedStop{false};
        auto sink = makeMarketRewardRuntime([&](const auto &, const auto &, PublicHttpsLimits limits) {
            ++calls;
            PublicJsonResponse denied;
            denied.status = PublicHttpsStatus::HttpStatus;
            denied.httpStatus = code;
            if (code == 401) denied.retryAfterSeconds = 10;
            markedStop = limits.isProviderStop && limits.isProviderStop(PublicFeed::PearlMainnetTip, denied);
            return denied;
        }, 60, defaultMarketObservationAgeSeconds, "", [&] { return clock.read(); });
        CHECK(sink->start(1));
        CHECK(until([&] { return display(*sink, clock).find("automatic refresh stopped") != std::string::npos; }));
        CHECK(display(*sink, clock).find("HTTP " + std::to_string(code)) != std::string::npos);
        clock.ms += 86400000;
        std::this_thread::sleep_for(300ms);
        sink->stop();
        CHECK(calls == 1 && markedStop.load());
    }
    Clock clock;
    std::atomic<unsigned> calls{0};
    auto sink = makeMarketRewardRuntime([&](const auto &q, const auto &, PublicHttpsLimits) {
        const auto n = ++calls;
        if (n == 1 || n == 2 || n == 6) {
            PublicJsonResponse limited;
            limited.status = PublicHttpsStatus::HttpStatus;
            limited.httpStatus = 429;
            return limited;
        }
        return reply(q, clock.current());
    }, 60, defaultMarketObservationAgeSeconds, "", [&] { return clock.read(); });
    CHECK(sink->start(1));
    CHECK(until([&] { return display(*sink, clock).find("next refresh in 120 s") != std::string::npos; }));
    clock.ms = 120999;
    auto reads = clock.reads.load();
    CHECK(until([&] { return clock.reads > reads + 1; }) && calls == 1);
    clock.ms = 121000;
    CHECK(until([&] { return display(*sink, clock).find("next refresh in 240 s") != std::string::npos; }));
    clock.ms = 360999;
    reads = clock.reads.load();
    CHECK(until([&] { return clock.reads > reads + 1; }) && calls == 2);
    clock.ms = 361000;
    CHECK(until([&] { return display(*sink, clock).find(expected) != std::string::npos; }) && calls == 5);
    clock.ms = 421000;
    CHECK(until([&] { return display(*sink, clock).find("next refresh in 120 s") != std::string::npos; }) && calls == 6);
    sink->stop();
}

void pauseOnSuccessfulReceipt() {
    for (unsigned pauseAt : {1u, 2u, 3u}) {
        Clock clock;
        std::atomic<unsigned> calls{0};
        auto sink = makeMarketRewardRuntime([&](const auto &q, const auto &, PublicHttpsLimits) {
            auto result = reply(q, clock.current());
            if (++calls == pauseAt) result.retryAfterSeconds = 125;
            return result;
        }, 60, defaultMarketObservationAgeSeconds, "", [&] { return clock.read(); });
        CHECK(sink->start(1));
        CHECK(until([&] { return display(*sink, clock).find("Retry-After: 125 s") != std::string::npos; }));
        CHECK(calls == pauseAt);
        CHECK((display(*sink, clock).find(expected) != std::string::npos) == (pauseAt == 3));
        clock.ms = 125999;
        auto reads = clock.reads.load();
        CHECK(until([&] { return clock.reads > reads + 1; }) && calls == pauseAt);
        clock.ms = 126000;
        CHECK(until([&] { return calls == pauseAt + 3; }));
        sink->stop();
    }
}

void cappedDelayOnClosingReceipt() {
    Clock clock;
    std::atomic<unsigned> calls{0};
    auto sink = makeMarketRewardRuntime([&](const auto &q, const auto &, PublicHttpsLimits) {
        auto result = reply(q, clock.current());
        if (++calls == 3) result.retryAfterSeconds = maxPublicRetryAfterSeconds;
        return result;
    }, 60, defaultMarketObservationAgeSeconds, "", [&] { return clock.read(); });
    CHECK(sink->start(1));
    CHECK(until([&] { return display(*sink, clock).find("automatic refresh stopped") != std::string::npos; }));
    CHECK(display(*sink, clock).find(expected) != std::string::npos && calls == 3);
    clock.ms += 86400000;
    std::this_thread::sleep_for(300ms);
    CHECK(display(*sink, clock).find("stale Blockbook observation") != std::string::npos);
    sink->stop();
    CHECK(calls == 3);
}

void networkRecovery() {
    Clock clock;
    std::atomic<unsigned> calls{0};
    auto sink = makeMarketRewardRuntime([&](const auto &q, const auto &, PublicHttpsLimits) {
        if (++calls == 4) {
            PublicJsonResponse failed;
            failed.status = PublicHttpsStatus::Network;
            return failed;
        }
        return reply(q, clock.current());
    }, 60, defaultMarketObservationAgeSeconds, "", [&] { return clock.read(); });
    CHECK(sink->start(1));
    CHECK(until([&] { return display(*sink, clock).find(expected) != std::string::npos; }));
    clock.ms = 61000;
    CHECK(until([&] { return display(*sink, clock).find("public request network failure") != std::string::npos; }));
    CHECK(display(*sink, clock).find(expected) == std::string::npos && calls == 4);
    clock.ms = 121000;
    CHECK(until([&] { return display(*sink, clock).find(expected) != std::string::npos; }) && calls == 7);
    sink->stop();
}

void clockAndDeadline() {
    for (int kind = 0; kind < 4; ++kind) {
        Clock clock;
        std::atomic<unsigned> calls{0};
        auto sink = makeMarketRewardRuntime([&](const auto &q, const auto &, PublicHttpsLimits) {
            ++calls;
            if (kind == 0) clock.skew = 30;
            if (kind == 1) clock.ms += marketRewardSampleMs;
            if (kind == 2) return reply(q, {clock.current().first, clock.current().second + 1});
            if (kind == 3) {
                PublicJsonResponse r;
                r.status = PublicHttpsStatus::Unreaped;
                return r;
            }
            return reply(q, clock.current());
        }, 300, defaultMarketObservationAgeSeconds, "", [&] { return clock.read(); });
        const char *problems[] = {"local clock changed", "deadline exceeded", "invalid response observation time",
                                  "helper ownership uncertain"};
        CHECK(sink->start(1));
        CHECK(until([&] { return display(*sink, clock).find(problems[kind]) != std::string::npos; }));
        CHECK(display(*sink, clock).find("Next block subsidy: N/A") != std::string::npos && calls == 1);
        sink->stop();
    }
    Clock clock;
    clock.ms = 1799000;
    auto sink = makeMarketRewardRuntime([&](const auto &q, const auto &, PublicHttpsLimits) {
        return reply(q, clock.current());
    }, 300, defaultMarketObservationAgeSeconds, "", [&] { return clock.read(); });
    CHECK(sink->start(1));
    CHECK(until([&] { return display(*sink, clock).find(expected) != std::string::npos; }));
    clock.ms = 1801000;
    CHECK(display(*sink, clock).find("N/A (stale Blockbook index)") != std::string::npos);
    clock.ms = 10;
    CHECK(until([&] { return display(*sink, clock).find("local clock changed") != std::string::npos; }));
    sink->stop();
}

void allocationFailureAfterSuccess() {
    Clock clock;
    unsigned calls = 0;
    auto sink = makeMarketRewardRuntime([&](const auto &q, const auto &, PublicHttpsLimits) {
        if (++calls == 4) throw std::bad_alloc();
        return reply(q, clock.current());
    }, 60, defaultMarketObservationAgeSeconds, "", [&] { return clock.read(); });
    CHECK(sink->start(1));
    CHECK(until([&] { return display(*sink, clock).find(expected) != std::string::npos; }));
    clock.ms += 60000;
    CHECK(until([&] { return display(*sink, clock).find("could not complete the public sample") != std::string::npos; }));
    CHECK(display(*sink, clock).find(expected) == std::string::npos);
    sink->stop();
    CHECK(calls == 4);
}

void cancelInFlight() {
    Clock clock;
    std::mutex mutex;
    std::condition_variable wake;
    bool arrived = false, release = false;
    std::atomic<unsigned> calls{0};
    std::atomic<bool> observedStop{false};
    auto sink = makeMarketRewardRuntime([&](const auto &q, const auto &cancel, PublicHttpsLimits) {
        if (++calls == 3) {
            std::unique_lock<std::mutex> lock(mutex);
            arrived = true;
            wake.notify_all();
            wake.wait_for(lock, 4s, [&] { return release; });
            observedStop = cancel.load();
        }
        return reply(q, clock.current());
    }, 300, defaultMarketObservationAgeSeconds, "", [&] { return clock.read(); });
    CHECK(sink->start(1));
    {
        std::unique_lock<std::mutex> lock(mutex);
        CHECK(wake.wait_for(lock, 4s, [&] { return arrived; }));
    }
    const auto start = std::chrono::steady_clock::now();
    sink->requestStop();
    CHECK(std::chrono::steady_clock::now() - start < 1s);
    CHECK(display(*sink, clock).find("N/A (stopped)") != std::string::npos);
    { std::lock_guard<std::mutex> lock(mutex); release = true; }
    wake.notify_all();
    sink->stop();
    CHECK(observedStop && calls == 3 && display(*sink, clock).find(expected) == std::string::npos);
}
}  // namespace

int main() {
    refreshAndMismatch();
    configuredObservationAge();
    subsecondClosingDelivery();
    closingObservationClock();
    retryDelay();
    accessDenialAndBackoff();
    pauseOnSuccessfulReceipt();
    cappedDelayOnClosingReceipt();
    networkRecovery();
    clockAndDeadline();
    allocationFailureAfterSuccess();
    cancelInFlight();
    return finishTests("offline Pearl subsidy sampling, refresh and revocation");
}
