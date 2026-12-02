#pragma once
#include <cstdint>

namespace om {
inline constexpr unsigned minMarketRefreshSeconds = 1;
inline constexpr unsigned maxMarketRefreshSeconds = 86400;
inline constexpr unsigned defaultMarketRefreshSeconds = 60;
inline constexpr unsigned minRewardRefreshSeconds = 60;
inline constexpr unsigned defaultRewardRefreshSeconds = 300;
inline constexpr unsigned defaultMarketObservationAgeSeconds = 120;
inline constexpr unsigned minMarketObservationAgeSeconds = 1;
inline constexpr unsigned maxMarketObservationAgeSeconds = 86400;
inline constexpr unsigned minMarketAttempts = 1;
inline constexpr unsigned maxMarketAttempts = 5;
inline constexpr unsigned defaultMarketAttempts = 3;

constexpr bool validMarketRefreshSeconds(uint64_t seconds) {
    return seconds >= minMarketRefreshSeconds && seconds <= maxMarketRefreshSeconds;
}

constexpr bool validMarketAttempts(uint64_t attempts) {
    return attempts >= minMarketAttempts && attempts <= maxMarketAttempts;
}

constexpr bool validRewardRefreshSeconds(uint64_t seconds) {
    return seconds >= minRewardRefreshSeconds && seconds <= maxMarketRefreshSeconds;
}

constexpr bool validMarketObservationAgeSeconds(unsigned seconds) {
    return seconds >= minMarketObservationAgeSeconds && seconds <= maxMarketObservationAgeSeconds;
}

struct MarketRefresh {
    unsigned latestSeconds = defaultMarketRefreshSeconds;
    unsigned hourSeconds = defaultMarketRefreshSeconds;
    unsigned maxAttempts = defaultMarketAttempts;  // Includes the initial request in each feed's polling cycle.
    unsigned maxObservationAgeSeconds = defaultMarketObservationAgeSeconds;
    bool valid() const {
        return validMarketRefreshSeconds(latestSeconds) && validMarketRefreshSeconds(hourSeconds) &&
               validMarketAttempts(maxAttempts) && validMarketObservationAgeSeconds(maxObservationAgeSeconds);
    }
    bool operator==(const MarketRefresh &other) const {
        return latestSeconds == other.latestSeconds && hourSeconds == other.hourSeconds && maxAttempts == other.maxAttempts &&
               maxObservationAgeSeconds == other.maxObservationAgeSeconds;
    }
};
}  // namespace om
