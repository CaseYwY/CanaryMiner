#pragma once

#include "market_refresh.h"
#include "market_window_time.h"

namespace om {

inline constexpr unsigned minEconomicMarketRefreshSeconds = 60;
inline constexpr unsigned defaultEconomicMarketRefreshSeconds = 3600;

struct EconomicMarketTiming {
    unsigned refreshSeconds = defaultEconomicMarketRefreshSeconds;
    unsigned lookbackMinutes = defaultEconomicMarketMinutes;

    bool valid() const {
        return refreshSeconds >= minEconomicMarketRefreshSeconds && refreshSeconds <= maxMarketRefreshSeconds &&
            lookbackMinutes >= 1 && lookbackMinutes <= maxPublicWindowMinutes;
    }
    bool operator==(const EconomicMarketTiming &other) const {
        return refreshSeconds == other.refreshSeconds && lookbackMinutes == other.lookbackMinutes;
    }
};

}  // namespace om
