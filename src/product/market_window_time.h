#pragma once

#include <cstdint>
#include <optional>

namespace om {

inline constexpr unsigned defaultEconomicMarketMinutes = 480;
inline constexpr unsigned maxPublicWindowMinutes = 719;

struct MarketCaptureWindow {
    uint64_t startUtc = 0, endUtc = 0;
    bool operator==(const MarketCaptureWindow &other) const {
        return startUtc == other.startUtc && endUtc == other.endUtc;
    }
};

namespace market_detail {

inline constexpr unsigned marketHourMinutes = 60;
inline constexpr uint64_t marketHourSeconds = 3600;
inline constexpr uint64_t marketUtcLimit = 253402300799ULL;

inline uint64_t publicHourEnd(uint64_t initialUtc) {
    constexpr uint64_t settlementGuardSeconds = 5;
    return initialUtc > marketHourSeconds + 60 + settlementGuardSeconds && initialUtc <= marketUtcLimit
        ? (initialUtc - settlementGuardSeconds) / 60 * 60 : 0;
}

inline bool publicHourEndSelectable(uint64_t initialUtc, uint64_t endUtc) {
    return endUtc > marketHourSeconds && endUtc % 60 == 0 && endUtc <= publicHourEnd(initialUtc);
}

inline unsigned publicHourChunks(unsigned minutes) {
    return (minutes + marketHourMinutes - 1) / marketHourMinutes;
}

inline std::optional<MarketCaptureWindow> publicMarketCaptureWindow(uint64_t nowUtc, unsigned minutes,
                                                                    uint64_t endUtc) {
    if (minutes < 1 || minutes > maxPublicWindowMinutes || !publicHourEndSelectable(nowUtc, endUtc) ||
        endUtc <= publicHourChunks(minutes) * marketHourSeconds)
        return std::nullopt;
    return MarketCaptureWindow{endUtc - minutes * 60, endUtc};
}

}  // namespace market_detail
}  // namespace om
