#pragma once

#include "local_review_archive.h"
#include "market_capture_runtime.h"
#include "market_dns_evidence.h"
#include "market_hour_payload.h"

#include <csignal>
#include <functional>
#include <optional>

namespace om { struct MarketHourOptions; }

namespace om::market_detail {

enum class BatchProviderStop { None, Backoff, AccessRefused };

struct HourSample {
    const char *problem = nullptr;
    uint64_t observedUtc = 0;
    std::vector<ReviewMinute> minutes;
    long httpStatus = 0;
    unsigned retryAfterSeconds = 0;
    BatchProviderStop batchStop = BatchProviderStop::None;
};

struct PublicHourReceipt {
    uint64_t sentUtc = 0, receivedUtc = 0;
    PublicJsonResponse response;
};

struct PublicHourOriginal {
    uint64_t initialUtc = 0, endUtc = 0;
    PublicHourReceipt pearl, coinbase;
    std::optional<PublicHourReceipt> kraken;
    std::optional<bool> captureFallbackAllowed; // present only in a sample archive
    bool withIdentityEvidence = false;
    bool requestedWindow = false;
    MarketDnsSelection dnsSelection = MarketDnsSelection::Unrecorded;
};

inline bool canFallbackHourFx(const HourSample &pearl, const HourSample &coinbase) {
    return !pearl.problem && !coinbase.problem && hourFallbackCoverage(pearl.minutes.size(), coinbase.minutes.size());
}

std::string publicHourCoverage(uint64_t end, uint64_t cutoff, const HourSample &pearl, const HourSample &coinbase,
                               const HourSample *kraken);

HourSample decodePublicHourReply(const PublicHourReceipt &receipt, HourFeed feed, uint64_t start, uint64_t end);
BatchProviderStop publicHourTransportStop(const PublicJsonResponse &reply);
bool isPublicHourProviderStop(PublicFeed feed,const PublicJsonResponse &reply) noexcept;

bool renderPublicHour(uint64_t end, uint64_t cutoff, const HourSample &pearl, const HourSample &coinbase,
                      const HourSample *kraken, std::string &report, bool capture = false, bool requestedWindow = false);

inline std::string publicHourCaptureTime(uint64_t cutoff) {
    return "Capture UTC " + std::to_string(cutoff) + " (ages at capture)\n";
}

std::optional<std::string> encodePublicHourReview(const PublicHourOriginal &original, const std::string &report);
MarketCaptureResult replayCapturedMarketReference(unsigned minutes, uint64_t end, uint64_t cutoff,
                                                  std::vector<std::string> originals);
int finishPublicHourBatch(const MarketHourOptions &options, unsigned minutes, uint64_t end, uint64_t cutoff,
                         std::vector<std::string> originals,
                         const volatile sig_atomic_t *stop, const std::function<bool()> &permitted);

local_review_archive::ReviewSave savePublicHourReview(const std::string &name, const PublicHourOriginal &original,
                                                      const std::string &report,
                                                      const std::function<bool()> &stopped);

}  // namespace om::market_detail
