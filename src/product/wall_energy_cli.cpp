#include "wall_energy_cli.h"

#include "hash.h"
#include "local_review_input.h"
#include "native_cli_arguments.h"
#include "wall_energy.h"

#include <cstdio>
#include <sstream>

namespace om {
namespace {

constexpr char help[] =
    "canary-miner wall-energy --file RUN [--baseline FILE]\n"
    "Read a local CANARY-WALL-ENERGY-1 trace and report whole-system energy as JSON.\n"
    "An optional matched, separate baseline gives a signed difference over common coverage.\n"
    "\nExample load file (copy the next six lines):\n"
    "CANARY-WALL-ENERGY-1\n"
    "role,meter,setup,workload,unit,max_gap_ms\n"
    "load,plug-a,desk-a,background,W,5000\n"
    "utc_ms,monotonic_ms,power\n"
    "1800000000000,100,360\n"
    "1800000005000,5100,360\n"
    "\nUse W (up to three decimal places), integer mW, or NA for a missing reading.\n"
    "Supply 2 to 100000 readings, at most 4 MiB and 31 days, with power from 0 to 1 MW.\n"
    "UTC Unix ms and monotonic ms must increase and their elapsed times agree within 2 ms.\n"
    "An interval longer than max_gap_ms (1 to 86400000) is uncovered.\n"
    "For a baseline, use role baseline with the same meter, setup, workload and gap.\n"
    "Record a separate UTC window of equal monotonic duration with the activity idle.\n";

bool readTrace(int argc, const char *const *argv, int index, std::string &bytes) {
    const auto name = nativeCliPathArgument(argc, argv, index);
    return name && readLocalReviewInput(std::filesystem::u8path(*name), maxWallEnergyFileBytes, bytes);
}

// One billionth of a kWh is 3600 mW*ms. Round for display only.
std::string approximateKwh(int64_t energy) {
    const uint64_t magnitude = energy < 0 ? uint64_t(0) - static_cast<uint64_t>(energy)
                                          : static_cast<uint64_t>(energy);
    const uint64_t nanoKwh = magnitude / 3600 + (magnitude % 3600 >= 1800);
    const auto fraction = std::to_string(nanoKwh % 1000000000);
    return std::string(energy < 0 && nanoKwh ? "-" : "") + std::to_string(nanoKwh / 1000000000) +
        "." + std::string(9 - fraction.size(), '0') + fraction;
}

std::string energyValue(int64_t value, uint64_t coverage, bool kwh = false) {
    if (coverage == 0) return "null";
    return "\"" + (kwh ? approximateKwh(value) : std::to_string(value)) + "\"";
}

void writeTrace(std::ostream &out, const std::string &source, uint64_t start, uint64_t end, uint64_t coverage, int64_t energy) {
    out << "{\"source_sha256\":\"" << sha256Hex(source) << "\",\"start_utc_ms\":" << start
        << ",\"end_utc_ms\":" << end << ",\"covered_ms\":" << coverage
        << ",\"energy_mW_ms\":" << energyValue(energy, coverage)
        << ",\"energy_kWh_approx\":" << energyValue(energy, coverage, true) << "}";
}

} // namespace

int commandWallEnergy(const WallEnergyOptions &options, int argc, const char *const *argv) {
    if (!nativeCliArguments(argc, argv, {{1, "wall-energy"}}) ||
        (options.help && !nativeCliArguments(argc, argv, {{2, "--help"}}) && !nativeCliArguments(argc, argv, {{2, "-h"}})) ||
        (!options.help && !nativeCliArguments(argc, argv, {{options.fileArg - 1, "--file"}})) ||
        (options.baselineArg && !nativeCliArguments(argc, argv, {{options.baselineArg - 1, "--baseline"}}))) {
        std::fputs("wall-energy: invalid options. See wall-energy --help\n", stderr);
        return 2;
    }
    if (options.help) return std::fputs(help, stdout) < 0 || std::fflush(stdout) != 0 ? 1 : 0;

    std::string load, baseline;
    if (!readTrace(argc, argv, options.fileArg, load) ||
        (options.baselineArg && !readTrace(argc, argv, options.baselineArg, baseline))) {
        std::fputs("wall-energy: cannot read a bounded local trace file\n", stderr);
        return 3;
    }
    WallEnergyReport report{};
    const auto status = reviewWallEnergy(load, options.baselineArg ? std::optional<std::string_view>(baseline) : std::nullopt, report);
    if (status != WallEnergyStatus::Ok) {
        std::fprintf(stderr, "wall-energy: %s\n", wallEnergyStatusName(status));
        return 3;
    }

    std::ostringstream out;
    out << "{\"schema\":1,\"adapter\":\"CANARY-WALL-ENERGY-1\",\"basis\":\"whole_system_wall\",\"mW_ms_per_kWh\":\"3600000000000\",\"duration_ms\":"
        << report.durationMs << ",\"load\":";
    writeTrace(out, load, report.loadStartUtcMs, report.loadEndUtcMs, report.loadCoveredMs, report.loadMilliwattMs);
    out << ",\"baseline\":";
    if (report.paired)
        writeTrace(out, baseline, report.baselineStartUtcMs, report.baselineEndUtcMs, report.baselineCoveredMs, report.baselineMilliwattMs);
    else out << "null";
    out << ",\"paired_difference\":";
    if (report.paired) {
        const auto covered = report.commonCoveredMs;
        out << "{\"covered_ms\":" << covered << ",\"load_mW_ms\":" << energyValue(report.commonLoadMilliwattMs, covered)
            << ",\"baseline_mW_ms\":" << energyValue(report.commonBaselineMilliwattMs, covered)
            << ",\"delta_mW_ms\":" << energyValue(report.deltaMilliwattMs, covered)
            << ",\"delta_kWh_approx\":" << energyValue(report.deltaMilliwattMs, covered, true) << "}";
    } else out << "null";
    out << "}\n";
    return std::fputs(out.str().c_str(), stdout) < 0 || std::fflush(stdout) != 0 ? 1 : 0;
}

} // namespace om
