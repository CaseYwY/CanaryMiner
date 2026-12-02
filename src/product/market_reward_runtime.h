#pragma once

#include "market_owner.h"
#include "market_reference_sink.h"

namespace om {

// The clock returns monotonic milliseconds and UTC seconds for both sampling and expiry.
std::unique_ptr<MarketReferenceSink> makeMarketRewardRuntime(MarketFetch fetch, unsigned refreshSeconds,
    unsigned maxObservationAgeSeconds, std::string dnsServer, MarketClock clock = marketSystemClock);
MarketReferenceFactory installedMarketRewardFactory(const std::filesystem::path &module, unsigned refreshSeconds,
    unsigned maxObservationAgeSeconds, std::string dnsServer);

}  // namespace om
