#include "wall_energy.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <limits>
#include <optional>
#include <string_view>
#include <vector>

namespace om {
namespace {

using Status = WallEnergyStatus;
constexpr std::uint64_t maxUtcMs = 253402300799999ULL;
constexpr std::uint64_t dayMs = 86400000;
constexpr std::uint64_t maxDurationMs = 31 * dayMs;
constexpr std::uint64_t maxMilliwatts = 1000000000;  // 1 MW
constexpr std::size_t maxSamples = 100000;

struct Segment {
    std::uint64_t begin, end, milliwatts;  // offset from this recording's first monotonic observation
};

struct Recording {
    std::array<std::string_view,3> identity;  // meter, setup and workload; never included in the output
    std::uint64_t maxGapMs = 0, startUtc = 0, endUtc = 0, duration = 0, covered = 0;
    std::int64_t energy = 0;
    std::vector<Segment> segments;
};

bool nextLine(std::string_view &rest, std::string_view &line) {
    if (rest.empty()) return false;
    const auto newline = rest.find('\n');
    line = rest.substr(0, newline);
    if (newline == rest.npos) rest = {};
    else {
        rest.remove_prefix(newline + 1);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    }
    return true;
}

template<std::size_t N>
bool fields(std::string_view line, std::array<std::string_view,N> &out) {
    for (std::size_t i = 0; i < N; ++i) {
        const auto comma = line.find(',');
        if ((comma == line.npos) != (i + 1 == N)) return false;
        out[i] = line.substr(0, comma);
        if (out[i].empty()) return false;
        if (comma != line.npos) line.remove_prefix(comma + 1);
    }
    return true;
}

bool identifier(std::string_view value) {
    return !value.empty() && value.size() <= 64 &&
        std::all_of(value.begin(), value.end(), [](char ch) {
            return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                   (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.';
        });
}

bool whole(std::string_view text, std::uint64_t &value) {
    if (text.empty() || (text.size() > 1 && text.front() == '0')) return false;
    const auto end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, value);
    return parsed.ec == std::errc{} && parsed.ptr == end;
}

Status power(std::string_view text, bool watts, std::optional<std::uint64_t> &value) {
    if (text == "NA") {
        value.reset();
        return Status::Ok;
    }
    const auto dot = text.find('.');
    std::uint64_t integer = 0, fraction = 0;
    if (!whole(text.substr(0, dot), integer)) return Status::Format;
    if (dot != text.npos) {
        const auto digits = text.substr(dot + 1);
        if (!watts || digits.empty() || digits.size() > 3) return Status::Format;
        std::uint64_t place = 100;
        for (const char ch : digits) {
            if (ch < '0' || ch > '9') return Status::Format;
            fraction += static_cast<unsigned>(ch - '0') * place;
            place /= 10;
        }
    }
    const std::uint64_t scale = watts ? 1000 : 1;
    if (integer > (maxMilliwatts - fraction) / scale) return Status::Capacity;
    value = integer * scale + fraction;
    return Status::Ok;
}

bool addEnergy(std::int64_t &sum, std::uint64_t elapsed, std::uint64_t milliwatts) {
    const auto remaining = static_cast<std::uint64_t>((std::numeric_limits<std::int64_t>::max)() - sum);
    if (milliwatts && elapsed > remaining / milliwatts) return false;
    sum += static_cast<std::int64_t>(elapsed * milliwatts);
    return true;
}

Status recording(std::string_view rest, std::string_view expectedRole, Recording &record) {
    if (rest.size() > maxWallEnergyFileBytes) return Status::Capacity;
    std::string_view line;
    std::array<std::string_view,6> meta;
    if (!nextLine(rest,line) || line != "CANARY-WALL-ENERGY-1" ||
        !nextLine(rest,line) || line != "role,meter,setup,workload,unit,max_gap_ms" ||
        !nextLine(rest,line) || !fields(line,meta)) return Status::Format;
    if (meta[0] != "load" && meta[0] != "baseline") return Status::Format;
    if (meta[0] != expectedRole) return Status::Role;
    for (std::size_t i = 0; i < record.identity.size(); ++i) {
        if (!identifier(meta[i + 1])) return Status::Format;
        record.identity[i] = meta[i + 1];
    }
    const bool watts = meta[4] == "W";
    if ((!watts && meta[4] != "mW") || !whole(meta[5],record.maxGapMs) ||
        !record.maxGapMs || record.maxGapMs > dayMs ||
        !nextLine(rest,line) || line != "utc_ms,monotonic_ms,power") return Status::Format;

    std::size_t count = 0;
    std::uint64_t firstMono = 0, previousMono = 0;
    std::optional<std::uint64_t> previousPower;
    while (nextLine(rest,line)) {
        if (++count > maxSamples) return Status::Capacity;
        std::array<std::string_view,3> row;
        std::uint64_t utc = 0, mono = 0;
        if (!fields(line,row) || !whole(row[0],utc) || !utc || utc > maxUtcMs || !whole(row[1],mono))
            return Status::Format;
        std::optional<std::uint64_t> reading;
        const auto parsed = power(row[2],watts,reading);
        if (parsed != Status::Ok) return parsed;
        if (count == 1) {
            record.startUtc = utc;
            firstMono = mono;
        } else {
            if (utc <= record.endUtc || mono <= previousMono) return Status::Clock;
            const auto utcElapsed = utc - record.startUtc;
            const auto elapsed = mono - firstMono;
            const auto drift = utcElapsed >= elapsed ? utcElapsed - elapsed : elapsed - utcElapsed;
            if (drift > 2) return Status::Clock;
            if (elapsed > maxDurationMs) return Status::Capacity;
            const auto gap = mono - previousMono;
            if (previousPower && gap <= record.maxGapMs) {
                if (!addEnergy(record.energy,gap,*previousPower)) return Status::Capacity;
                record.covered += gap;
                record.segments.push_back({record.duration,elapsed,*previousPower});
            }
            record.duration = elapsed;
        }
        record.endUtc = utc;
        previousMono = mono;
        previousPower = reading;
    }
    return count >= 2 ? Status::Ok : Status::Format;
}

Status compare(const Recording &load, const Recording &baseline, WallEnergyReport &report) {
    if (load.identity != baseline.identity || load.maxGapMs != baseline.maxGapMs ||
        load.duration != baseline.duration ||
        (load.startUtc < baseline.endUtc && baseline.startUtc < load.endUtc)) return Status::PairMismatch;
    report.paired = true;
    report.baselineStartUtcMs = baseline.startUtc;
    report.baselineEndUtcMs = baseline.endUtc;
    report.baselineCoveredMs = baseline.covered;
    report.baselineMilliwattMs = baseline.energy;
    std::size_t i = 0, j = 0;
    while (i < load.segments.size() && j < baseline.segments.size()) {
        const auto &a = load.segments[i], &b = baseline.segments[j];
        const auto begin = (std::max)(a.begin,b.begin), end = (std::min)(a.end,b.end);
        if (begin < end) {
            const auto elapsed = end - begin;
            if (!addEnergy(report.commonLoadMilliwattMs,elapsed,a.milliwatts) ||
                !addEnergy(report.commonBaselineMilliwattMs,elapsed,b.milliwatts)) return Status::Capacity;
            report.commonCoveredMs += elapsed;
        }
        if (a.end <= b.end) ++i;
        if (b.end <= a.end) ++j;
    }
    report.deltaMilliwattMs = report.commonLoadMilliwattMs - report.commonBaselineMilliwattMs;
    return Status::Ok;
}

}  // namespace

const char *wallEnergyStatusName(WallEnergyStatus status) {
    switch (status) {
        case Status::Ok: return "ok";
        case Status::Format: return "invalid wall-energy file format";
        case Status::Capacity: return "wall-energy recording exceeds a supported limit";
        case Status::Clock: return "recording timestamps violate the dual-clock timing rule";
        case Status::Role: return "recording role does not match its input position";
        case Status::PairMismatch: return "recordings do not meet the comparison requirements";
    }
    return "unknown wall-energy status";
}

WallEnergyStatus reviewWallEnergy(std::string_view load, std::optional<std::string_view> baseline, WallEnergyReport &out) {
    Recording active;
    auto status = recording(load,"load",active);
    if (status != Status::Ok) return status;
    WallEnergyReport report;
    report.durationMs = active.duration;
    report.loadStartUtcMs = active.startUtc;
    report.loadEndUtcMs = active.endUtc;
    report.loadCoveredMs = active.covered;
    report.loadMilliwattMs = active.energy;
    if (baseline) {
        Recording idle;
        status = recording(*baseline,"baseline",idle);
        if (status != Status::Ok) return status;
        status = compare(active,idle,report);
        if (status != Status::Ok) return status;
    }
    out = report;
    return Status::Ok;
}

}  // namespace om
