#pragma once

#include "market_owner.h"
#include "market_reward.h"
#include "native_process_admission.h"

namespace om {

// One fixed tip / indexed hash / tip sequence. The caller supplies its own cancellation mechanism.
using MarketRewardRequest = std::function<PublicJsonResponse(const PublicJsonRequest &, const PublicHttpsLimits &)>;
const char *collectMarketReward(const MarketRewardRequest &request, const MarketClock &clock,
                                const NativeProcessLifetime &lifetime, const std::function<bool()> &stopped,
                                PublicHttpsLimits limits, MarketRewardCapture &capture);
const char *assessMarketReward(const MarketRewardCapture &capture, uint64_t nowUtc, PearlSubsidyObservation &sample);
std::string formatPearlSubsidy(uint64_t grains);
inline constexpr uint64_t maxRewardIndexAgeSeconds = 30 * 60;

}  // namespace om
