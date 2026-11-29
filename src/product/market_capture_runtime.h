#pragma once

#include "market_owner.h"
#include "native_process_admission.h"

namespace om {

enum class MarketCaptureStatus {
    Complete, Incomplete, Invalid, ClockFault, Cancelled, Timeout, Revoked, Unreaped, ProviderStopped
};

// Historical candidate only. Provider finality and financial use require separate qualification.
struct CapturedMarketReference {
    MarketWindow prices;
    PublicFeed usdFx = PublicFeed::CoinbaseUsdtHour;
    uint64_t capturedUtc = 0;
};

struct MarketCaptureResult {
    MarketCaptureStatus status = MarketCaptureStatus::Invalid;
    std::optional<CapturedMarketReference> reference;
};

// Run in an already-owned task under the original native lifetime. No settings, files or user session reads.
MarketCaptureResult captureMarketReference(const MarketCaptureWindow &window, const MarketFetch &fetch,
                                           const MarketClock &clock, const NativeProcessLifetime &lifetime,
                                           const std::atomic<bool> &cancel, PublicHttpsLimits limits, bool krakenFallback);

}  // namespace om
