// Product command line: subcommands, the standard miner options, and the options that override the config file.
//
//   canary-miner [run] [options]      mine (default: no subcommand needed)
//   canary-miner list-devices         identity of every CUDA device and whether it is supported
//   canary-miner selftest             offline kernel + proof self-test on each selected device (no pool, no network)
//   canary-miner status [--json]      read the local stats endpoint of a running miner
//   canary-miner version              version, build architecture, donation policy
//
//   -o, --pool SPEC       HOST:PORT | stratum+tcp://HOST:PORT | kryptex | herominers | f2pool (repeatable; replaces the config's pools)
//   -u, --wallet ADDR     prl1 payout address, optionally ADDR.WORKER (alias --user); F2Pool also takes ACCOUNT.WORKER
//       --worker NAME     rig name; overrides the WORKER part of --wallet
//   -p, --password P      pool password field (default x; passed to the pool protocol)
//       --gpu-id LIST     GPUs to use (alias of --devices)
//       --devices LIST    comma separated: all | index | GPU-uuid | PCI bus id   (alias --device N)
//       --api-enable      turn the stats endpoint on (port 21550 unless --api-port is given)
//       --api-port N      stats endpoint port (0 disables the endpoint)
//       --api-bind ADDR   loopback only
//       --no-donation     turn the 1% developer donation off
//       --config FILE     config-v1 JSON file
//       --log-dir DIR     rotating redacted log files
//       --json            (status) print the raw JSON
//   -h, --help            the grouped help text (productHelpText); the legacy option loop in miner.cu also answers it
//
// Accepted and ignored, for harnesses written for other miners: --algorithm pearl|pearlhash, --disable-cpu.
// GPU tuning flags are consumed here; this release ignores them with a notice (kGpuTuningShipped in gpu_tuning.h).
//
// Everything this parser does not recognise is returned in `rest` untouched for the legacy option loop in miner.cu
// (policy flags such as --pearl-network, benchmark flags, ...), so existing harness command lines keep working.
// CLI values override the config file; nothing here reads a file or the network.

#pragma once

#include <algorithm>
#include <climits>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

#include "config.h"
#include "diagnostic_cli.h"
#include "language_preferences.h"
#include "market_hour.h"
#include "market_reward.h"
#include "market_sample_options.h"
#include "meter_bill.h"
#include "octopus_rate_cli.h"
#include "energy_periods_cli.h"
#include "wall_energy_cli.h"

namespace om {

enum class Command { Run, ListDevices, Selftest, Status, Version, Settings, Diagnostics, MeterBill, MarketHour, MarketTickers, EnergyPeriods, MarketReward, PoolTlsCheck, MeterRates, WallEnergy };

inline constexpr char poolTlsCheckHelp[] =
    "canary-miner pool-tls-check --pool stratum+ssl://HOST:PORT [--json]\n"
    "canary-miner pool-tls-check --pool kryptex-hk-tls [--json]\n"
    "canary-miner pool-tls-check --config FILE [--json]\n"
    "canary-miner pool-tls-check --config FILE --donation [--json]\n"
    "Supply one TLS URL, strict TLS preset or config-v1 file.\n"
    "Config mode checks strict TLS for the first user pool. With --donation it checks the separately qualified donation peer.\n"
    "Check one TLS connection with system trust. Requires a TLS-enabled build.\n"
    "Append --json for a single result object without endpoint or config details.\n"
    "The check sends no mining login or share, and closes the connection before reporting.";

/** Process exit codes of the product commands (the research option paths keep their historical 1). */
enum ExitCode : int {
    kExitOk = 0,
    kExitRuntime = 1,         // mining stopped on an error
    kExitUsage = 2,           // bad command line
    kExitConfig = 3,          // config file unreadable, invalid or incomplete
    kExitDeviceRefused = 4,   // no usable supported device, or a requested device is refused
    kExitSelftestFailed = 5,  // a selftest step failed
    kExitStatusDown = 6,      // `status` could not reach a running miner
    kExitShutdownForced = 7,  // the drain deadline passed; shares in flight were recorded as unknown
    kExitFaultLatched = 8,    // supervisor retry budget exhausted; an outer launcher must not retry it
};

/** The stats port `--api-enable` uses when no `--api-port` is given. The config file default stays 8085. */
constexpr int kApiEnablePort = 21550;

struct CliOverrides {
    std::string configPath;
    std::vector<std::string> pools;
    bool walletSet = false;
    std::string wallet;  // as typed: ADDR or ADDR.WORKER; split by applyOverrides
    bool workerSet = false;
    std::string worker;
    bool devicesSet = false;
    std::vector<std::string> devices;
    bool apiEnable = false;
    bool apiBindSet = false;
    std::string apiBind;
    bool apiPortSet = false;
    int apiPort = 0;
    bool logDirSet = false;
    std::string logDir;
    bool json = false;
    bool noDonation = false;  // --no-donation: switch the developer donation off for this run
    bool noHistory = false;   // local accepted history only, never a reward/account setting
    bool noMarket = false;    // suppress manual and public references for this launch
    bool noEnergy = false;    // optional session energy collection override; ordinary safety telemetry is unchanged
    LanguageOverrides presentation; // requested presentation only, never mining/config or implicit persistence
    GpuTuningConfig tuning;
};

struct CliParse {
    Command command = Command::Run;
    bool commandExplicit = false;
    bool help = false;  // -h / --help was given (it is also left in `rest` for the legacy loop)
    CliOverrides ov;
    DiagnosticOptions diagnostics; // isolated parser; never accepts mining/configuration options
    MeterBillOptions meterBill;
    OctopusRateOptions meterRates;
    MarketHourOptions marketHour;
    MarketRewardOptions marketReward;
    MarketTickerOptions marketTicker;
    EnergyPeriodsOptions energyPeriods;
    WallEnergyOptions wallEnergy;
    std::string poolTlsCheckSpec;
    bool poolTlsCheckJson = false;
    bool poolTlsCheckDonation = false;
    int configArg = 0; // original argv index of the explicit config path
    int meterReviewArg = 0; // original argv slots preserve native filenames until confirmation
    int previousCycleArg = 0;
    std::vector<std::string> rest;  // untouched legacy arguments (argv[0] excluded)
    std::vector<int> restArgIndices; // corresponding original argv slots, including translated aliases
    std::vector<int> gpuIdArgIndices; // only consumed --gpu-id option/value pairs, for worker argument forwarding
};

inline std::vector<std::string> splitCommaList(const std::string &s) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (c == ',') {
            if (!cur.empty()) out.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

/** Options of other miners that are refused: overclocking belongs to the vendor tools, not to this miner. */
inline bool isOverclockOption(const std::string &a) {
    static const char *const kPrefixes[] = {"--gpu-cclock", "--gpu-coffset", "--gpu-mclock", "--gpu-moffset", "--gpu-plimit", "--gpu-fan", "--oc-"};
    for (const char *p : kPrefixes)
        if (a.rfind(p, 0) == 0) return true;
    return false;
}

/** Returns false with *error set on a malformed product option. Does not validate values beyond their shape. */
inline bool parseProductCli(int argc, const char *const *argv, CliParse *out, std::string *error) {
    CliParse r;
    int i = 1;
    if (i < argc && argv[i][0] != '-') {
        const std::string c = argv[i];
        if (c == "run") r.command = Command::Run;
        else if (c == "list-devices") r.command = Command::ListDevices;
        else if (c == "selftest") r.command = Command::Selftest;
        else if (c == "status") r.command = Command::Status;
        else if (c == "version") r.command = Command::Version;
        else if (c == "settings") r.command = Command::Settings;
        else if (c == "diagnostics") r.command = Command::Diagnostics;
        else if (c == "meter-bill") r.command = Command::MeterBill;
        else if (c == "meter-rates") r.command = Command::MeterRates;
        else if (c == "market-hour") r.command = Command::MarketHour;
        else if (c == "market-tickers") r.command = Command::MarketTickers;
        else if (c == "market-reward") r.command = Command::MarketReward;
        else if (c == "energy-periods") r.command = Command::EnergyPeriods;
        else if (c == "wall-energy") r.command = Command::WallEnergy;
        else if (c == "pool-tls-check") r.command = Command::PoolTlsCheck;
        else {
            if (error) *error = "unknown command (run, list-devices, selftest, status, version, settings, diagnostics, meter-bill; or start with an option, e.g. --pool); rejected original omitted";
            return false;
        }
        r.commandExplicit = true;
        ++i;
    }
    if(r.command==Command::Diagnostics){
        if(!parseDiagnosticCli(argc,argv,i,&r.diagnostics,error))return false;
        r.help=r.diagnostics.help;*out=std::move(r);return true;
    }
    if (r.command == Command::PoolTlsCheck) {
        const auto option = i < argc ? std::string_view(argv[i]) : std::string_view();
        r.help = argc == i + 1 && (option == "-h" || option == "--help");
        if (!r.help) {
            const auto invalidCheck = [&] {
                if (error) *error = "pool-tls-check: supply one --pool or --config argument and its allowed options. See pool-tls-check --help";
                return false;
            };
            if (i + 1 >= argc || (option != "--pool" && option != "--config") || !argv[i + 1][0])
                return invalidCheck();
            if (option == "--config") {
                r.configArg = i + 1;
                r.ov.configPath = argv[r.configArg];
            } else r.poolTlsCheckSpec = argv[i + 1];
            int next = i + 2;
            if (r.configArg && next < argc && std::string_view(argv[next]) == "--donation") {
                r.poolTlsCheckDonation = true;
                ++next;
            }
            if (next < argc && std::string_view(argv[next]) == "--json") {
                r.poolTlsCheckJson = true;
                ++next;
            }
            if (next != argc) return invalidCheck();
        }
        *out = std::move(r);
        return true;
    }
    if (r.command == Command::MeterRates) {
        if (!parseOctopusRateCli(argc, argv, i, r.meterRates)) {
            if (error) *error = "meter-rates: invalid options. See meter-rates --help";
            return false;
        }
        r.help = r.meterRates.help;
        *out = std::move(r);
        return true;
    }
    if (r.command == Command::MeterBill) {
        if (!parseMeterBillCli(argc, argv, i, &r.meterBill)) {
            if (error) *error = "meter-bill: invalid options; use meter-bill --help";
            return false;
        }
        r.help = r.meterBill.help;
        *out = std::move(r);
        return true;
    }
    if (r.command == Command::WallEnergy) {
        if (!parseWallEnergyCli(argc, argv, i, r.wallEnergy)) {
            if (error) *error = "wall-energy: invalid options. See wall-energy --help";
            return false;
        }
        r.help = r.wallEnergy.help;
        *out = std::move(r);
        return true;
    }
    if (r.command == Command::EnergyPeriods) {
        if (!parseEnergyPeriodsCli(argc, argv, i, r.energyPeriods)) {
            if (error) *error = "energy-periods: invalid options; use energy-periods --help";
            return false;
        }
        r.help = r.energyPeriods.help;
        *out = std::move(r);
        return true;
    }
    if (r.command == Command::MarketHour) {
        if (!parseMarketHourCli(argc, argv, i, r.marketHour)) {
            if (error) *error = "market-hour: invalid options; use market-hour --help";
            return false;
        }
        r.help = r.marketHour.action == MarketHourAction::Help;
        *out = std::move(r);
        return true;
    }
    if (r.command == Command::MarketReward) {
        if (!parseMarketRewardCli(argc, argv, i, r.marketReward)) {
            if (error) *error = "market-reward: invalid options. See market-reward --help";
            return false;
        }
        r.help = r.marketReward.action == MarketRewardAction::Help;
        *out = std::move(r);
        return true;
    }
    if (r.command == Command::MarketTickers) {
        if (!parseMarketTickerCli(argc, argv, i, r.marketTicker)) {
            if (error) *error = "market-tickers: invalid options; use market-tickers --help";
            return false;
        }
        r.help = r.marketTicker.action == MarketTickerAction::Help;
        *out = std::move(r);
        return true;
    }
    auto need = [&](int &k, const char *opt, std::string *value) {
        if (k + 1 >= argc) {
            if (error) *error = std::string(opt) + " needs a value";
            return false;
        }
        *value = argv[++k];
        return true;
    };
    const auto keep = [&](const std::string &text, int argvIndex) {
        r.rest.push_back(text);
        r.restArgIndices.push_back(argvIndex);
    };
    bool dashboardDnsOption = false, dashboardHourOnlyOption = false, dashboardRewardOption = false;
    for (; i < argc; ++i) {
        const std::string a = argv[i];
        std::string v;
        auto tuningValue = [&](const char *name, std::string *value) {
            const std::string option(name);
            if (a == option) {
                if (!need(i, name, value)) return false;
                if (value->empty()) { if (error) *error = option + " needs a value"; return false; }
                return true;
            }
            const std::string equals = option + "=";
            if (a.rfind(equals, 0) != 0) return false;
            *value = a.substr(equals.size());
            if (value->empty()) {
                if (error) *error = option + " needs a value";
                return false;
            }
            return true;
        };
        if(a=="--language"||a.rfind("--language=",0)==0){
            if(r.ov.presentation.language){if(error)*error="--language given twice";return false;}
            if(!tuningValue("--language",&v))return false;
            if(!knownMessageLanguage(v)){if(error)*error="--language requires one supported exact locale ID; rejected value not applied.";return false;}
            r.ov.presentation.language=v;
        }else if(a=="--format-locale"||a.rfind("--format-locale=",0)==0){
            if(r.ov.presentation.formattingLocale){if(error)*error="--format-locale given twice";return false;}
            if(!tuningValue("--format-locale",&v))return false;
            if(!knownPresentationFormattingLocale(v)){if(error)*error="--format-locale requires one supported exact formatting ID; rejected value not applied.";return false;}
            r.ov.presentation.formattingLocale=v;
        }else if(a=="--ascii-ui"){
            if(r.ov.presentation.ascii){if(error)*error="--ascii-ui given twice";return false;}
            r.ov.presentation.ascii=true;
        }else if(a.rfind("--ascii-ui=",0)==0){
            if(error)*error="--ascii-ui takes no value; rejected value not applied.";
            return false;
        }else if (a == "--no-energy") {
            r.ov.noEnergy = true;
        } else if (a == "--no-market") {
            r.ov.noMarket = true;
        } else if (a == "--no-history") {
            r.ov.noHistory = true;
        } else if (a == "--meter-review" || a.rfind("--meter-review=", 0) == 0 ||
                   a == "--previous-cycle" || a.rfind("--previous-cycle=", 0) == 0) {
            const bool current = a == "--meter-review" || a.rfind("--meter-review=", 0) == 0;
            const char *option = current ? "--meter-review" : "--previous-cycle";
            int &slot = current ? r.meterReviewArg : r.previousCycleArg;
            if (a != option || r.command != Command::Settings || slot ||
                !need(i, option, &v) || v.empty() || v.front() == '-') {
                if (error) *error = std::string("settings accepts one ") + option + " FILE";
                return false;
            }
            slot = i;
        } else if (a == "--config") {
            if (!need(i, "--config", &v)) return false;
            if (r.configArg) {
                if (error) *error = "--config given twice";
                return false;
            }
            r.configArg = i;
            r.ov.configPath = v;
        } else if (a == "--pool" || a == "-o") {
            if (!need(i, a.c_str(), &v)) return false;
            if (v.empty()) {
                if (error) *error = "--pool needs a preset name or HOST:PORT; an empty value in a launcher script is the usual cause";
                return false;
            }
            r.ov.pools.push_back(v);
        } else if (a == "--wallet" || a == "--user" || a == "-u") {
            if (!need(i, a.c_str(), &v)) return false;
            if (v.empty()) {
                if (error) *error = a + " needs your PRL address (prl1...), optionally followed by .WORKER";
                return false;
            }
            r.ov.walletSet = true;
            r.ov.wallet = v;
        } else if (a == "--worker") {
            if (!need(i, "--worker", &v)) return false;
            r.ov.workerSet = true;
            r.ov.worker = v;
        } else if (a == "--password" || a == "-p") {
            // The legacy loop in miner.cu owns --pass; the value travels there unchanged.
            if (!need(i, a.c_str(), &v)) return false;
            keep("--pass", i - 1);
            keep(v, i);
        } else if (a == "--devices" || a == "--device" || a == "--gpu-id") {
            if (!need(i, a.c_str(), &v)) return false;
            for (const auto &d : splitCommaList(v)) r.ov.devices.push_back(d);
            if (r.ov.devices.empty()) {
                if (error) *error = a + " needs at least one device";
                return false;
            }
            r.ov.devicesSet = true;
            if (a == "--gpu-id") {
                r.gpuIdArgIndices.push_back(i - 1);
                r.gpuIdArgIndices.push_back(i);
            }
        } else if (a == "--api-enable") {
            r.ov.apiEnable = true;
        } else if (a == "--api-bind") {
            if (!need(i, "--api-bind", &v)) return false;
            r.ov.apiBindSet = true;
            r.ov.apiBind = v;
        } else if (a == "--api-port") {
            if (!need(i, "--api-port", &v)) return false;
            if (v.empty() || v.size() > 5) {
                if (error) *error = "--api-port needs a port number (0 disables the endpoint)";
                return false;
            }
            int p = 0;
            for (char c : v) {
                if (c < '0' || c > '9') {
                    if (error) *error = "--api-port needs a port number (0 disables the endpoint)";
                    return false;
                }
                p = p * 10 + (c - '0');
            }
            if (p > 65535) {
                if (error) *error = "--api-port must be 0..65535";
                return false;
            }
            r.ov.apiPortSet = true;
            r.ov.apiPort = p;
        } else if (a == "--log-dir") {
            if (!need(i, "--log-dir", &v)) return false;
            r.ov.logDirSet = true;
            r.ov.logDir = v;
        } else if (a == "--json") {
            r.ov.json = true;
        } else if (a == "--no-donation") {
            r.ov.noDonation = true;
        } else if (a == "--gpu-cclock" || a.rfind("--gpu-cclock=", 0) == 0) {
            if (r.ov.tuning.gpuCclockSet) { if (error) *error = "--gpu-cclock given twice"; return false; }
            if (!tuningValue("--gpu-cclock", &v)) return false;
            r.ov.tuning.gpuCclockSet = true;
            r.ov.tuning.gpuCclock = v;
        } else if (a == "--gpu-mclock" || a.rfind("--gpu-mclock=", 0) == 0) {
            if (r.ov.tuning.gpuMclockSet) { if (error) *error = "--gpu-mclock given twice"; return false; }
            if (!tuningValue("--gpu-mclock", &v)) return false;
            r.ov.tuning.gpuMclockSet = true;
            r.ov.tuning.gpuMclock = v;
        } else if (a == "--gpu-coffset" || a.rfind("--gpu-coffset=", 0) == 0) {
            if (r.ov.tuning.gpuCoffsetSet) { if (error) *error = "--gpu-coffset given twice"; return false; }
            if (!tuningValue("--gpu-coffset", &v)) return false;
            r.ov.tuning.gpuCoffsetSet = true;
            r.ov.tuning.gpuCoffset = v;
        } else if (a == "--gpu-moffset" || a.rfind("--gpu-moffset=", 0) == 0) {
            if (r.ov.tuning.gpuMoffsetSet) { if (error) *error = "--gpu-moffset given twice"; return false; }
            if (!tuningValue("--gpu-moffset", &v)) return false;
            r.ov.tuning.gpuMoffsetSet = true;
            r.ov.tuning.gpuMoffset = v;
        } else if (a == "--gpu-plimit" || a.rfind("--gpu-plimit=", 0) == 0) {
            if (r.ov.tuning.gpuPlimitSet) { if (error) *error = "--gpu-plimit given twice"; return false; }
            if (!tuningValue("--gpu-plimit", &v)) return false;
            r.ov.tuning.gpuPlimitSet = true;
            r.ov.tuning.gpuPlimit = v;
        } else if (a == "--gpu-fan" || a.rfind("--gpu-fan=", 0) == 0) {
            if (r.ov.tuning.gpuFanSet) { if (error) *error = "--gpu-fan given twice"; return false; }
            if (!tuningValue("--gpu-fan", &v)) return false;
            r.ov.tuning.gpuFanSet = true;
            r.ov.tuning.gpuFan = v;
        } else if (a == "--oc-delay" || a.rfind("--oc-delay=", 0) == 0) {
            if (r.ov.tuning.ocDelaySet) { if (error) *error = "--oc-delay given twice"; return false; }
            if (!tuningValue("--oc-delay", &v)) return false;
            uint64_t seconds = 0;
            for (char c : v) {
                if (c < '0' || c > '9') { if (error) *error = "--oc-delay needs whole seconds (0..4294967295)"; return false; }
                const unsigned digit = static_cast<unsigned>(c - '0');
                if (seconds > (static_cast<uint64_t>(UINT_MAX) - digit) / 10u) {
                    if (error) *error = "--oc-delay needs whole seconds (0..4294967295)";
                    return false;
                }
                seconds = seconds * 10u + digit;
            }
            r.ov.tuning.ocDelaySet = true;
            r.ov.tuning.ocDelaySeconds = seconds;
        } else if (a == "--oc-reset-only") {
            if (r.ov.tuning.ocResetOnly) { if (error) *error = "--oc-reset-only given twice"; return false; }
            r.ov.tuning.ocResetOnly = true;
        } else if (a == "--algorithm") {
            // Accepted for harnesses written for other miners; this build mines Pearl only.
            if (!need(i, "--algorithm", &v)) return false;
            if (v != "pearl" && v != "pearlhash") {
                if (error) *error = "--algorithm supports pearl (or pearlhash, the same algorithm); this build mines Pearl only";
                return false;
            }
        } else if (a == "--disable-cpu") {
            // Accepted and ignored: this miner is GPU only.
        } else if (isOverclockOption(a)) {
            if (error) *error = "unknown GPU tuning flag; rejected original omitted";
            return false;
        } else if (a == "--list-devices" && !r.commandExplicit) {
            r.command = Command::ListDevices;
            r.commandExplicit = true;
        } else if (a == "--version" && !r.commandExplicit) {
            r.command = Command::Version;
            r.commandExplicit = true;
        } else {
            if (a == "--help" || a == "-h") r.help = true;
            if (a == "--market-dns-server" || a.rfind("--market-dns-server=", 0) == 0)
                dashboardDnsOption = true;
            if (a == "--allow-public-hour-only" || a.rfind("--allow-public-hour-only=", 0) == 0)
                dashboardHourOnlyOption = true;
            if (a == "--allow-public-reward" || a.rfind("--allow-public-reward=", 0) == 0)
                dashboardRewardOption = true;
            keep(a, i);  // --help too: the legacy loop in miner.cu calls productHelpText()
        }
    }
    if (r.previousCycleArg && !r.meterReviewArg) {
        if (error) *error = "settings --previous-cycle requires --meter-review FILE";
        return false;
    }
    if (r.meterReviewArg && std::any_of(r.rest.begin(), r.rest.end(), [](const std::string &arg) {
            return arg != "--help" && arg != "-h";
        })) {
        if (error) *error = "unsupported option for saved meter bill settings";
        return false;
    }
    if (dashboardDnsOption && r.command != Command::Run) {
        if (error) *error = "--market-dns-server is for run only";
        return false;
    }
    if (dashboardRewardOption && r.command != Command::Run) {
        if (error) *error = "--allow-public-reward is for run only";
        return false;
    }
    if (dashboardHourOnlyOption && r.command != Command::Run) {
        if (error) *error = "--allow-public-hour-only is for run only";
        return false;
    }
    *out = r;
    return true;
}

inline std::vector<std::string> supervisorUserArguments(int argc, const char *const *argv, const CliParse &cli,
                                                        std::initializer_list<int> parentOnlyIndices) {
    std::vector<std::string> result;
    for (int i = 1; i < argc; ++i) {
        if (std::find(parentOnlyIndices.begin(), parentOnlyIndices.end(), i) != parentOnlyIndices.end() ||
            std::find(cli.gpuIdArgIndices.begin(), cli.gpuIdArgIndices.end(), i) != cli.gpuIdArgIndices.end())
            continue;
        if (i == cli.configArg) {
            // Keep an option-shaped relative filename distinct from worker options.
            const auto &path = cli.ov.configPath;
            result.push_back(path.rfind("--", 0) == 0 ? "./" + path : path);
        } else result.emplace_back(argv[i]);
    }
    return result;
}

/** Account name accepted by F2Pool's login: letters, digits and '_', at most 64 (the same rule as a config pool entry). */
inline bool validAccountName(const std::string &s) {
    if (s.empty() || s.size() > 64) return false;
    for (char c : s)
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_') return false;
    return true;
}

/** A Pearl payout address (mainnet or testnet prefix); anything else before a dot is treated as an F2Pool account. */
inline bool looksLikePrlAddress(const std::string &s) { return s.rfind("prl1", 0) == 0 || s.rfind("tprl1", 0) == 0; }

/**
 * Layer the CLI over a config (file or defaults). Pool refusal diagnostics omit the private original.
 * --wallet ADDR.WORKER: the split happens on the first dot; --worker wins over the split part. On an F2Pool pool, a
 * name that is not a prl1 address is the F2Pool account (the login becomes ACCOUNT.WORKER, as on every other miner).
 */
inline bool applyOverrides(const CliOverrides &ov, ProductConfig *cfg, std::string *error) {
    if (!ov.pools.empty()) {
        std::vector<PoolEntry> pools;
        for (const auto &spec : ov.pools) {
            PoolEntry e;
            if (!parsePoolSpec(spec, &e, error)) return false;
            pools.push_back(e);
        }
        cfg->pools = pools;
    }
    if (ov.walletSet) {
        const size_t dot = ov.wallet.find('.');
        const std::string head = dot == std::string::npos ? ov.wallet : ov.wallet.substr(0, dot);
        if (dot != std::string::npos) {
            const std::string tail = ov.wallet.substr(dot + 1);
            if (head.empty() || tail.empty() || tail.find('.') != std::string::npos) {
                if (error) *error = "--wallet must be ADDRESS or ADDRESS.WORKER (one dot)";
                return false;
            }
            if (!ov.workerSet) cfg->worker = tail;
        }
        const bool f2pool = !cfg->pools.empty() && cfg->pools[0].preset == "f2pool";
        if (!looksLikePrlAddress(head) && f2pool) {
            if (!validAccountName(head)) {
                if (error) *error = "the F2Pool account may contain only letters, digits and '_' (max 64); a Pearl address starts with prl1";
                return false;
            }
            cfg->pools[0].account = head;
            cfg->wallet.clear();
        } else {
            // Any other value is passed through unchanged: miner.cu's own address check (after the policy checks) reports it.
            cfg->wallet = head;
            if (!cfg->pools.empty()) cfg->pools[0].account.clear();
        }
    }
    if (ov.workerSet) cfg->worker = ov.worker;
    if (ov.devicesSet) cfg->devices = ov.devices;
    if (ov.apiEnable) {
        if (ov.apiPortSet && ov.apiPort == 0) {
            if (error) *error = "--api-enable conflicts with --api-port 0";
            return false;
        }
        cfg->api.enabled = true;
        if (!ov.apiPortSet) cfg->api.port = kApiEnablePort;
    }
    if (ov.apiBindSet) cfg->api.bind = ov.apiBind;
    if (ov.apiPortSet) {
        cfg->api.enabled = ov.apiPort != 0;
        if (ov.apiPort != 0) cfg->api.port = ov.apiPort;
    }
    if (ov.logDirSet) cfg->log.dir = ov.logDir;
    if (ov.noDonation) cfg->donation = false;  // the flag only ever turns it off; it wins over "donation": true
    if (ov.tuning.gpuCclockSet) { cfg->tuning.gpuCclockSet = true; cfg->tuning.gpuCclock = ov.tuning.gpuCclock; }
    if (ov.tuning.gpuMclockSet) { cfg->tuning.gpuMclockSet = true; cfg->tuning.gpuMclock = ov.tuning.gpuMclock; }
    if (ov.tuning.gpuCoffsetSet) { cfg->tuning.gpuCoffsetSet = true; cfg->tuning.gpuCoffset = ov.tuning.gpuCoffset; }
    if (ov.tuning.gpuMoffsetSet) { cfg->tuning.gpuMoffsetSet = true; cfg->tuning.gpuMoffset = ov.tuning.gpuMoffset; }
    if (ov.tuning.gpuPlimitSet) { cfg->tuning.gpuPlimitSet = true; cfg->tuning.gpuPlimit = ov.tuning.gpuPlimit; }
    if (ov.tuning.gpuFanSet) { cfg->tuning.gpuFanSet = true; cfg->tuning.gpuFan = ov.tuning.gpuFan; }
    if (ov.tuning.ocDelaySet) { cfg->tuning.ocDelaySet = true; cfg->tuning.ocDelaySeconds = ov.tuning.ocDelaySeconds; }
    if (ov.tuning.ocResetOnly) cfg->tuning.ocResetOnly = true;
    return true;
}

/**
 * The grouped help text. Names no developer account and no payout address: the donation is described only as
 * "mined on F2Pool to the developer".
 */
inline std::string productHelpText() {
    return
        "CanaryMiner: GPU miner for Pearl (PRL), NVIDIA Blackwell (RTX 50-series) only\n"
        "\n"
        "usage: canary-miner [run] [options]    mine (no subcommand needed)\n"
        "       canary-miner list-devices       GPU identity and whether it is supported\n"
        "       canary-miner selftest           offline kernel + proof self-test per device\n"
        "       canary-miner status [--json]    read the stats endpoint of a running miner\n"
        "       canary-miner version\n"
        "       canary-miner settings          edit display/runtime defaults or review saved bills (see settings --help)\n"
        "       canary-miner diagnostics       build-only JSON preview; --help for explicit new-file export\n"
        "       canary-miner meter-bill        review a tariff and imported meter intervals; see meter-bill --help\n"
        "       canary-miner meter-rates       capture public Octopus prices; see meter-rates --help\n"
        "       canary-miner energy-periods   review local GPU-board energy by billing period; see energy-periods --help\n"
        "       canary-miner wall-energy      review local whole-system meter readings and an optional baseline\n"
        "       canary-miner market-hour      review local minute closes or sample a public hour; see market-hour --help\n"
        "       canary-miner market-tickers   take one public ticker sample; see market-tickers --help\n"
        "       canary-miner market-reward    review the next Pearl mainnet subsidy (see market-reward --help)\n"
        "       canary-miner pool-tls-check   check one TLS endpoint without mining (see pool-tls-check --help)\n"
        "       --no-history                  disable local accepted-share history for this run\n"
        "       --no-market                   suppress manual and public references for this run\n"
        "       --allow-public-tickers        allow a saved public ticker request for this run in an opt-in build\n"
        "       --allow-public-trades         allow timestamped public trades instead of tickers for this run\n"
        "       --allow-public-candles        also allow hourly Dashboard candles with either quote flag\n"
        "       --allow-public-hour-only      allow hourly Dashboard candles for this launch\n"
        "       --allow-public-reward         allow the saved Pearl block subsidy source for this Dashboard launch\n"
        "       --kraken-fallback             also allow Kraken FX candles for an incomplete Coinbase hour\n"
        "       --market-dns-server IP|system|cloudflare-doh  override the resolver for this run's authorized Dashboard feeds\n"
        "       --no-energy                   disable optional session energy recording; safety telemetry stays\n"
        "       --language ID                 requested message language; never infers format/currency/timezone\n"
        "       --format-locale ID            independent requested number/date style; no implicit Save\n"
        "       --ascii-ui                    explicit ASCII recovery request; effective UI remains legacy English\n"
        "\n"
        "Pool\n"
        "  -o, --pool SPEC       HOST:PORT, stratum+tcp://HOST:PORT, or a preset: f2pool, kryptex,\n"
        "                        herominers. Known pool hosts are recognised automatically.\n"
        "                        kryptex-tls selects strict TLS at prl-us.kryptex.network:8048.\n"
        "                        kryptex-hk-tls selects strict TLS at prl-hk.kryptex.network:8048.\n"
        "                        Other Kryptex strict presets on port 8048:\n"
        "                        kryptex-global-tls, kryptex-eu-tls, kryptex-br-tls,\n"
        "                        kryptex-sg-tls, kryptex-ru-tls, kryptex-ae-tls.\n"
        "                        herominers-tls selects strict TLS at us2.pearl.herominers.com:1200.\n"
        "                        Other HeroMiners strict presets on port 1200:\n"
        "                        herominers-de-tls, herominers-fr-tls, herominers-fi-tls, herominers-ru-tls,\n"
        "                        herominers-us-west-tls, herominers-us-south-tls, herominers-br-tls,\n"
        "                        herominers-hk-tls, herominers-jp-tls, herominers-sg-tls.\n"
        "                        stratum+ssl://DNS:PORT also requests strict user-pool TLS.\n"
        "                        Strict TLS requires --no-donation and a compiled native runtime.\n"
        "                        No IP identity or TCP fallback; legacy presets keep their TCP endpoints.\n"
        "  -u, --wallet ADDR     your PRL payout address (prl1...). Add .WORKER to name the rig:\n"
        "                        ADDR.rig1 (the part after the first dot is the worker).\n"
        "                        F2Pool needs ACCOUNT.WORKER: your F2Pool account name, not a prl1 address.\n"
        "      --worker NAME     rig name; overrides the WORKER part of --wallet (default canary)\n"
        "  -p, --password P      pool password field (default x)\n"
        "\n"
        "Devices\n"
         "      --gpu-id LIST     GPUs to use: all | index | GPU-uuid | PCI bus id, comma separated\n"
         "                        (alias --devices)\n"
         "\n"
         "GPU tuning: not supported in this release. These flags are accepted and ignored with a notice:\n"
         "      --gpu-cclock --gpu-mclock --gpu-coffset --gpu-moffset --gpu-plimit --gpu-fan --oc-delay --oc-reset-only\n"
         "                        Config keys tuning.gpu_cclock and the rest are ignored the same way.\n"
         "                        Set clocks, power and fans with nvidia-smi, MSI Afterburner or a similar tool.\n"
         "\n"
        "API (stats endpoint, loopback only)\n"
        "      --api-enable      turn the stats endpoint on (port 21550 unless --api-port is given)\n"
        "      --api-port N      stats endpoint port (default 8085 from the config; 0 disables)\n"
        "      --api-bind ADDR   address to listen on (default 127.0.0.1; loopback only)\n"
        "\n"
        "Donation\n"
        "      --no-donation     turn off the 1% developer donation (mined on F2Pool to the developer).\n"
        "                        Config key: \"donation\": false. The flag wins over the config.\n"
        "\n"
        "Other\n"
        "      --work-wait-ms N  wait 0..1000 ms between complete work batches (default 0; not a duty cycle)\n"
        "      --config FILE     config-v1 JSON file; command-line options override it\n"
        "      --log-dir DIR     rotating redacted log files\n"
        "      --json            (status) raw JSON\n"
        "  -h, --help            this text\n"
        "      --help-all        every option, including research and benchmark modes\n"
        "  Accepted and ignored: --algorithm pearl, --disable-cpu.\n"
        "\n"
        "Examples\n"
        "  TLS-enabled local build, strict user pool with donation off:\n"
        "    canary-miner --pool kryptex-tls --no-donation --wallet YOUR_PRL_ADDRESS.rig1\n"
        "    Or copy config/config.tls.example.json from the source tree.\n"
        "    The default build refuses TLS without starting mining.\n"
        "  Legacy TCP compatibility (login and proofs are sent in plaintext):\n"
        "  Windows:  canary-miner.exe --pool stratum+tcp://prl-us.kryptex.network:7048 --wallet YOUR_PRL_ADDRESS.rig1\n"
        "  F2Pool:   canary-miner.exe --pool f2pool --wallet YOUR_F2POOL_ACCOUNT.rig1\n"
        "  Linux:    ./canary-miner --pool stratum+tcp://prl-us.kryptex.network:7048 --wallet YOUR_PRL_ADDRESS.rig1\n";
}

}  // namespace om
