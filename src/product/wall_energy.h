#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace om {

inline constexpr std::size_t maxWallEnergyFileBytes = 4 * 1024 * 1024;

enum class WallEnergyStatus { Ok, Format, Capacity, Clock, Role, PairMismatch };
const char *wallEnergyStatusName(WallEnergyStatus status);

// Numerators are exact mW.ms. Coverage distinguishes observed zero from no observations.
struct WallEnergyReport {
    bool paired = false;
    std::uint64_t durationMs = 0;
    std::uint64_t loadStartUtcMs = 0, loadEndUtcMs = 0;
    std::uint64_t baselineStartUtcMs = 0, baselineEndUtcMs = 0;
    std::uint64_t loadCoveredMs = 0, baselineCoveredMs = 0, commonCoveredMs = 0;
    std::int64_t loadMilliwattMs = 0, baselineMilliwattMs = 0;
    std::int64_t commonLoadMilliwattMs = 0, commonBaselineMilliwattMs = 0, deltaMilliwattMs = 0;
};

// Parse bounded original documents. Failure leaves the caller's report untouched.
WallEnergyStatus reviewWallEnergy(std::string_view load, std::optional<std::string_view> baseline, WallEnergyReport &out);

}  // namespace om
