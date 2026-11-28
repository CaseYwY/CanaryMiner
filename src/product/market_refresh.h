#pragma once
#include <cstdint>

namespace om {
inline constexpr unsigned minMarketRefreshSeconds = 1;
inline constexpr unsigned maxMarketRefreshSeconds = 86400;
inline constexpr unsigned defaultMarketRefreshSeconds = 60;

constexpr bool validMarketRefreshSeconds(uint64_t seconds) {
    return seconds >= minMarketRefreshSeconds && seconds <= maxMarketRefreshSeconds;
}

struct MarketRefresh {
    unsigned latestSeconds = defaultMarketRefreshSeconds;
    unsigned hourSeconds = defaultMarketRefreshSeconds;
    bool valid() const {
        return validMarketRefreshSeconds(latestSeconds) && validMarketRefreshSeconds(hourSeconds);
    }
    bool operator==(const MarketRefresh &other) const {
        return latestSeconds == other.latestSeconds && hourSeconds == other.hourSeconds;
    }
};
}  // namespace om
