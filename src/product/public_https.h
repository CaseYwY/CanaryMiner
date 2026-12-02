// Bounded, unauthenticated public JSON transport. No wallets, arbitrary URLs, pool I/O or trading.
#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace om {

enum class PublicFeed {
    GatePearlTicker, GatePearlCandles, KrakenUsdtTicker, KrakenUsdtCandles,
    MexcPearlHour, CoinbaseUsdtHour, PearlMainnetTip, GatePearlTrades, KrakenUsdtTrades, PearlIndexedBlockHash,
    OctopusUnitRates, OctopusStandingCharges, GatePearlAsset, MexcPearlPair
};
inline constexpr uint32_t maxPearlRewardTipHeight = INT32_MAX - 1;
inline constexpr size_t maxPublicTradeRows=20;
inline constexpr size_t maxPublicTradeBodyBytes=64*1024;
inline constexpr unsigned maxPublicRetryAfterSeconds = 3600;

constexpr bool publicHttpAccessDenied(long code) noexcept {
    return code == 401 || code == 403 || code == 451;
}
inline constexpr std::string_view octopusRateRegions = "ABCDEFGHJKLMNP";
inline constexpr unsigned octopusRatePageSize = 100, octopusMaxUnitRows = 8192, octopusMaxStandingRows = 256;
inline constexpr unsigned octopusMaxPages(unsigned rows) { return (rows + octopusRatePageSize - 1) / octopusRatePageSize; }
enum class OctopusRateProduct { Unsupported, Agile, Go, Flexible };
OctopusRateProduct octopusRateProduct(std::string_view code);
const char *octopusRateProductName(OctopusRateProduct product);

inline bool validOctopusRateProduct(std::string_view code) {
    return octopusRateProduct(code) != OctopusRateProduct::Unsupported;
}

struct OctopusRatePage {
    std::string product;
    char region = 0;
    unsigned page = 0;

    bool operator==(const OctopusRatePage &other) const {
        return product == other.product && region == other.region && page == other.page;
    }
};

struct PublicJsonRequest {
    PublicFeed feed = PublicFeed::GatePearlTicker;
    int64_t fromUtc = 0, toUtc = 0;  // UTC seconds for candle and Octopus price windows
    std::optional<uint32_t> blockHeight{};  // Pearl indexed block hash only
    std::optional<OctopusRatePage> octopus{};
};
struct PublicJsonResponse;
struct PublicHttpsLimits {
    unsigned connectMs = 5000, totalMs = 15000;
    size_t bodyBytes = 1024 * 1024, headerBytes = 32 * 1024;
    std::string dnsServer{};  // optional resolver address or preset, never a payload destination
    // Parent-only deadline shared across requests. Each helper receives a bounded relative timeout.
    std::chrono::steady_clock::time_point parentDeadline = std::chrono::steady_clock::time_point::max();
    // Parent only. Classifies a verified reply before cancellation or expiry discards its payload.
    bool (*isProviderStop)(PublicFeed,const PublicJsonResponse &) noexcept = nullptr;
    bool requestObservationClock = false;  // Dashboard closing Pearl tip only.
};
enum class PublicHttpsStatus {
    Ok, Unavailable, InvalidRequest, Busy, Cancelled, Timeout, DestinationBlocked,
    TlsVerification, TlsProtocol, Network, HttpStatus, InvalidHeaders, BodyTooLarge, InvalidJson,
    Unreaped,  // parent-only ownership uncertainty; never accepted from CMJSON1 helper input
    AssetIdentity,  // parent-only market metadata contradiction
    AssetObservation,  // parent-only market receipt chronology failure
    InvalidObservationTime  // helper UTC changed during a successful request
};
const char *publicHttpsStatusName(PublicHttpsStatus status);
struct PublicAssetEvidence {
    uint64_t observedUtc = 0;
    std::string body;
};
struct PublicJsonResponse {
    PublicHttpsStatus status = PublicHttpsStatus::Unavailable;
    long httpStatus = 0;
    std::string body;  // published only after complete HTTPS/HTTP/JSON validation, not a financial fact
    uint64_t observedUtc = 0;
    unsigned retryAfterSeconds = 0;
    std::optional<PublicAssetEvidence> assetEvidence{};  // parent-side evidence, outside the helper wire protocol
    bool providerStopObserved = false;  // parent-only fact retained without a canceled or expired payload
    std::optional<uint64_t> observedMonoMs{};  // helper's original validation time, local to this boot
};

inline uint64_t publicObservationMonoMs(std::chrono::steady_clock::time_point time) {
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(time.time_since_epoch()).count();
    return ms < 0 ? 0 : static_cast<uint64_t>(ms);
}

// No DNS, sockets or side effects. Conservative public-address and bounded JSON contracts.
bool publicFeedUrl(const PublicJsonRequest &request, std::string *url);
bool publicIpv4(const uint8_t *bytes);
bool publicIpv6(const uint8_t *bytes);
inline constexpr std::string_view publicCloudflareDoh = "cloudflare-doh";
// One unscoped unicast address on port 53 or the fixed DNS-over-HTTPS preset.
bool validPublicDnsServer(std::string_view selector);
bool boundedPublicJson(const std::string &text, std::size_t byteLimit = 1024 * 1024,
                       std::size_t nodeLimit = 20000);

}  // namespace om
