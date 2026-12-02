// CanaryMiner - CUDA build entry point (NVIDIA).
//
// The run loop lives in run.cpp. This file is the product shell around it: subcommands (run, list-devices, selftest, status,
// version), the config file and CLI, the device allowlist, the redacting log sink, the stats endpoint and the shutdown state
// machine (src/product/). Research and harness options that predate the product CLI are still parsed below.

#include <signal.h>

#include <cstdio>
#include <cstdlib>
#include <atomic>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "run.h"
#include "host_work_wait.h"
#include "pearl_build_profile.h"
#include "pearl_pool.h"
#ifdef CANARY_PEARL_GUARD_RETIREMENT_EXPERIMENT
#include "pearl_guard_control_launch.h"
#endif
#include "pearl_accepted_quota.h"
#include "pearl_sustained_admission.h"
#include "pearl_integrated_pipeline.h"
#include "gpu_identity.h"
#include "../algos/pearl-pow/cuda_preparation_plan.h"
#include "../algos/pearl-pow/attempt_overlap.h"
#include "../algos/pearl-pow/a_root_fusion.h"
#include "../product/log_sink.h"
#include "../product/product_main.h"
#include "../product/diagnostic_export.h"
#include "../product/selftest.h"
#include "../product/restart_budget.h"
#include "../product/fee_session.h"
#include "../product/supervisor.h"
#include "../product/settings_command.h"
#include "../product/meter_archive_reader.h"
#include "../product/prerun_preferences.h"
#include "../product/startup_config.h"
#include "../product/pool_tls_runtime_policy.h"
#include "../product/pool_tls_migration.h"
#if defined(CANARY_ENABLE_POOL_TLS_RUNTIME) && CANARY_ENABLE_POOL_TLS_RUNTIME
#include "../product/pool_tls_runtime_transport.h"
#endif
#include "../product/manual_market.h"
#include "../product/market_ticker_runtime.h"
#include "../product/market_reward_runtime.h"
#include "../product/market_ticker_review.h"
#include "../product/market_native_arguments.h"
#include "../product/native_cli_arguments.h"
#include "../product/octopus_meter_rates.h"
#include "../product/meter_archive_worker.h"
#include "../product/gpu_tuning.h"
#if defined(CANARY_ENABLE_WORKER_CONTROL_RUNTIME) && CANARY_ENABLE_WORKER_CONTROL_RUNTIME
#include "../product/worker_process.h"
#endif
#include <chrono>
#include <thread>

// Defined by the linked CUDA backend, not inferred from this TU's flags.
namespace om { bool pearlCudaExperimentCompiled(const char *) noexcept;
bool pearlCudaShapeExperimentCompiled() noexcept; }

static volatile sig_atomic_t g_stop = 0;
static volatile sig_atomic_t g_closeRequested = 0;  // console close/logoff/shutdown: the drain is skipped
static void onSignal(int) { g_stop = 1; }
#if defined(CANARY_ENABLE_ENERGY_RUNTIME) && CANARY_ENABLE_ENERGY_RUNTIME
static_assert(std::atomic<bool>::is_always_lock_free, "The energy CLI signal flag must be lock-free");
static std::atomic<bool> g_energyPeriodsStopped{false};
static void stopEnergyPeriods(int) { g_energyPeriodsStopped.store(true, std::memory_order_relaxed); }
#endif

#if defined(_WIN32)
static HANDLE g_shutdownDone = nullptr;  // signalled after the shutdown record and state are written
static BOOL WINAPI consoleHandler(DWORD type) {
    if (type == CTRL_CLOSE_EVENT || type == CTRL_LOGOFF_EVENT || type == CTRL_SHUTDOWN_EVENT) {
        // Windows ends the process as soon as this handler returns, so block until the shutdown record and state are
        // written. Hard cap 4.5 s, under the system's 5 s grace period; then return regardless.
        g_closeRequested = 1;
        g_stop = 1;
        if (g_shutdownDone) WaitForSingleObject(g_shutdownDone, 4500);
        return TRUE;
    }
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT) {
        g_stop = 1;
        return TRUE;
    }
    return FALSE;
}
#endif

namespace {

#if defined(CANARY_PUBLIC_TICKER_RUNTIME)
constexpr bool kPublicTickerRuntimeBuilt = true;
#else
constexpr bool kPublicTickerRuntimeBuilt = false;
#endif

// Identity of every CUDA device, as the driver reports it (the runtime API is a thin layer over the driver API).
bool queryDevices(std::vector<om::DeviceIdentity> *out) {
    int n = 0;
    if (cudaGetDeviceCount(&n) != cudaSuccess || n == 0) return false;
    for (int d = 0; d < n; d++) {
        cudaDeviceProp p{};
        if (cudaGetDeviceProperties(&p, d) != cudaSuccess) continue;
        om::DeviceIdentity id;
        id.index = d;
        id.name = p.name;
        id.uuid = om::nvidiaGpuUuid(reinterpret_cast<const unsigned char *>(p.uuid.bytes), sizeof(p.uuid.bytes));
        char pci[32];
        snprintf(pci, sizeof(pci), "%04x:%02x:%02x.0", static_cast<unsigned>(p.pciDomainID), static_cast<unsigned>(p.pciBusID),
                 static_cast<unsigned>(p.pciDeviceID));
        id.pciBus = pci;
        id.ccMajor = p.major;
        id.ccMinor = p.minor;
        id.memBytes = p.totalGlobalMem;
        out->push_back(id);
    }
    return !out->empty();
}

void printDeviceTable(const std::vector<om::DeviceIdentity> &present) {
    for (const auto &d : present) {
        const om::DeviceVerdict v = om::checkDevice(d, om::compiledCc());
        printf("  [%d] %-26s %5.1f GB  cc %d.%d  %s  %s\n      uuid %s  pci %s\n", d.index, d.name.c_str(), d.memBytes / 1e9, d.ccMajor,
               d.ccMinor, v.allowed ? "supported" : "NOT SUPPORTED", v.allowed ? v.family.c_str() : v.reason.c_str(), d.uuid.c_str(),
               d.pciBus.c_str());
    }
}

}  // namespace

int main(int argc, char **argv) {
    using namespace om;

    if (argc > 1 && std::string_view(argv[1]) == "--local-task-v1") {
        if (!nativeCliArguments(argc, argv, {{1, "--local-task-v1"}})) return kExitUsage;
        return commandMeterArchiveWorker(argc, argv);
    }

    CliParse cli;
    {
        std::string cliError;
        if (!parseProductCli(argc, argv, &cli, &cliError)) {
            fprintf(stderr, "%s%s", cliError.c_str(), "\n");
            return kExitUsage;
        }
    }
    if (cli.configArg) {
        auto configPath = nativeCliArguments(argc, argv, {{cli.configArg - 1, "--config"}}) ?
            nativeCliPathArgument(argc, argv, cli.configArg) : std::nullopt;
        if (!configPath) {
            std::fputs(cli.command == Command::PoolTlsCheck ?
                "pool-tls-check: invalid config argument. See pool-tls-check --help\n" :
                "--config requires an exact option and a nonempty native path\n", stderr);
            return kExitUsage;
        }
        cli.ov.configPath = std::move(*configPath);
    }
    if(cli.command==Command::Diagnostics){
        signal(SIGINT,onSignal);signal(SIGTERM,onSignal);
        return commandDiagnostics(cli.diagnostics,&g_stop); // before any config, preference, platform or device/runtime setup
    }
    if (cli.command == Command::PoolTlsCheck) {
        if (cli.help) {
            std::puts(poolTlsCheckHelp);
            return kExitOk;
        }
        if ((cli.poolTlsCheckJson &&
             !nativeCliArguments(argc, argv, {{1, "pool-tls-check"}, {2, cli.configArg ? "--config" : "--pool"},
                                               {argc - 1, "--json"}})) ||
            (cli.poolTlsCheckDonation &&
             !nativeCliArguments(argc, argv, {{1, "pool-tls-check"}, {cli.configArg + 1, "--donation"}}))) {
            std::fputs("pool-tls-check: invalid command or option. See pool-tls-check --help\n", stderr);
            return kExitUsage;
        }
        const auto report = [&](int code, const char *reason, const char *text = nullptr) {
            if (cli.poolTlsCheckJson) {
#if defined(SIGPIPE)
                signal(SIGPIPE, SIG_IGN); // Preserve the exit code if the JSON reader closes its pipe.
#endif
                const char *status = "failed";
                if (code == kExitOk) status = "verified";
                else if (code == kExitUsage) status = "invalid";
                else if (code == kExitFaultLatched) status = "cleanup_unconfirmed";
                else if (code == 130) status = "cancelled";
                if (std::printf("{\"schema\":\"canaryminer-pool-tls-check-v1\",\"status\":\"%s\",\"reason\":\"%s\"}\n",
                                status, reason) < 0 || std::fflush(stdout) != 0) {
                    std::fputs("pool-tls-check: could not write JSON result\n", stderr);
                    return code == kExitOk ? kExitRuntime : code;
                }
            } else if (text) {
                std::fputs(text, code == kExitOk ? stdout : stderr);
            }
            return code;
        };
        PoolSecurityEndpoint endpoint;
        const auto &spec = cli.poolTlsCheckSpec;
        if (cli.configArg) {
            if (!nativeCliArguments(argc, argv, {{1, "pool-tls-check"}})) return kExitUsage;
        } else {
            const auto *preset = findPoolTlsPreset(spec);
            if (!nativeCliArguments(argc, argv, {{1, "pool-tls-check"}, {2, "--pool"}, {3, spec}}) ||
                !parsePoolSecurityUrl(preset ? preset->tlsUrl : spec, &endpoint) || !endpoint.tls) {
                return report(kExitUsage, "invalid_endpoint",
                    "pool-tls-check: supply one TLS URL with a DNS name and port or a strict TLS preset. See pool-tls-check --help\n");
            }
        }
#if defined(CANARY_ENABLE_POOL_TLS_RUNTIME) && CANARY_ENABLE_POOL_TLS_RUNTIME
        signal(SIGINT, onSignal);
        signal(SIGTERM, onSignal);
#if defined(SIGBREAK)
        signal(SIGBREAK, onSignal);
#endif
        const auto epoch = nativeProcessAdmissionEpoch();
        NativeProcessScope original(epoch);
        if (cli.configArg) {
            StartupConfig startup;
            std::string configError;
            const auto loaded = inspectStartupConfig(cli.ov.configPath, &g_stop, false, &startup, &configError);
            if (!nativeProcessEpochCurrent(epoch)) return report(kExitFaultLatched, "cleanup_unconfirmed");
            if (loaded == StartupConfigStatus::Stopped || g_stop) return report(130, "cancelled");
            if (loaded != StartupConfigStatus::Ready || !validateConfig(startup.config, false, nullptr))
                return report(kExitConfig, "invalid_config", "pool-tls-check: config unavailable or invalid\n");
            PreRunPreferences saved;
            const auto inspected = inspectPreRunPreferences(startup.config.stateDir, &g_stop,
                                                           PreRunPreferencesMode::PoolOnly, &saved);
            if (!nativeProcessEpochCurrent(epoch)) return report(kExitFaultLatched, "cleanup_unconfirmed");
            if (inspected == PreRunPreferencesStatus::Stopped || g_stop) return report(130, "cancelled");
            if (inspected != PreRunPreferencesStatus::Ready) return report(kExitConfig, "preferences_unavailable");
            auto target = resolvePoolTlsCheckTarget(startup.config, saved.pool, cli.poolTlsCheckDonation,
                                                    poolTlsRuntimeAvailable());
            if (target.reason)
                return report(kExitConfig, target.reason, ("pool-tls-check: " + target.message + "\n").c_str());
            endpoint = std::move(target.endpoint);
        }
        const auto helper = poolTlsRuntimeWorkerPath();
        if (helper.empty())
            return report(kExitConfig, "worker_unavailable", "pool-tls-check: cannot locate the installed TLS worker\n");
        PoolTransportObservation observation;
        {
            PoolTlsCheckRequest request;
            request.enabled = true;
            request.host = endpoint.host;
            request.port = endpoint.port;
            request.totalMs = kPoolTlsRuntimeOpenMs;
            PoolTlsRuntimeTransport transport(helper, std::move(request), &g_stop);
            transport.open(endpoint.host, static_cast<int>(endpoint.port));
            observation = transport.observation();
        }
        if (!nativeProcessEpochCurrent(epoch))
            return report(kExitFaultLatched, "cleanup_unconfirmed", "pool-tls-check: TLS worker cleanup could not be confirmed\n");
        if (g_stop || observation.error == PoolTransportError::Cancelled)
            return report(130, "cancelled", "pool-tls-check: cancelled\n");
        if (observation.security == PoolTransportSecurity::VerifiedTls && observation.error == PoolTransportError::None)
            return report(kExitOk, "none", "Pool TLS check: certificate and hostname verified. Connection closed.\n");
        const auto namedError = poolTransportErrorName(observation.error);
        const char *reason = namedError && observation.error != PoolTransportError::None ? namedError : "unavailable";
        return report(kExitConfig, reason, (std::string("pool-tls-check: ") + reason + "\n").c_str());
#else
        return report(kExitConfig, "runtime_unavailable", "pool-tls-check: the pool TLS runtime is unavailable in this build\n");
#endif
    }
    if (cli.command == Command::MeterRates) {
        if (!nativeOctopusRateInvocation(cli.meterRates, argc, argv)) {
            std::fputs("meter-rates: invalid options. See meter-rates --help\n", stderr);
            return kExitUsage;
        }
        if (cli.help) {
            std::puts(octopusRatesHelp);
            return kExitOk;
        }
        if constexpr (kPublicTickerRuntimeBuilt) {
            signal(SIGINT, onSignal);
            signal(SIGTERM, onSignal);
#if defined(SIGBREAK)
            signal(SIGBREAK, onSignal);
#endif
#if defined(SIGPIPE)
            signal(SIGPIPE, SIG_IGN);
#endif
            return commandPublicOctopusRates(cli.meterRates, std::filesystem::u8path(selfExecutablePath()), argc, argv, &g_stop);
        }
        std::fputs("meter-rates: public HTTPS unavailable in this build\n", stderr);
        return kExitConfig;
    }
    if (cli.command == Command::MeterBill) {
        signal(SIGINT, onSignal);
        signal(SIGTERM, onSignal);
        if (cli.meterBill.watchArg || cli.meterBill.allowPublicRatesArg) {
#if defined(SIGBREAK)
            signal(SIGBREAK, onSignal);
#endif
#if defined(SIGPIPE)
            signal(SIGPIPE, SIG_IGN);
#endif
        }
        if constexpr (kPublicTickerRuntimeBuilt) {
            if (cli.meterBill.allowPublicRatesArg) {
                const OctopusRateCaptureSource publicRates{std::filesystem::u8path(selfExecutablePath()),
                                                           capturePublicOctopusRates};
                return commandMeterBill(cli.meterBill, argc, argv, &g_stop, &publicRates);
            }
        }
        return commandMeterBill(cli.meterBill, argc, argv, &g_stop);
    }
    if (cli.command == Command::WallEnergy) {
#if defined(SIGPIPE)
        signal(SIGPIPE, SIG_IGN);
#endif
        return commandWallEnergy(cli.wallEnergy, argc, argv);
    }
    if (cli.command == Command::EnergyPeriods) {
        if (cli.help) {
            std::puts(energyPeriodsHelp);
            return kExitOk;
        }
#if defined(CANARY_ENABLE_ENERGY_RUNTIME) && CANARY_ENABLE_ENERGY_RUNTIME
        signal(SIGINT, stopEnergyPeriods);
        signal(SIGTERM, stopEnergyPeriods);
#if defined(SIGBREAK)
        signal(SIGBREAK, stopEnergyPeriods);
#endif
        return commandEnergyPeriods(cli.energyPeriods, argc, argv, g_energyPeriodsStopped);
#else
        std::fputs("energy-periods: the energy runtime is unavailable in this build\n", stderr);
        return kExitConfig;
#endif
    }
    if (cli.command == Command::MarketHour) {
        signal(SIGINT, onSignal);
        signal(SIGTERM, onSignal);
#if defined(SIGBREAK)
        signal(SIGBREAK, onSignal);
#endif
        if (!cli.marketHour.samplesPublic())
            return commandMarketHour(cli.marketHour, argc, argv, &g_stop);
        if constexpr (kPublicTickerRuntimeBuilt) {
            return commandPublicMarketHour(cli.marketHour, std::filesystem::u8path(selfExecutablePath()), argc, argv, &g_stop);
        }
        if (!nativePublicMarketHourInvocation(cli.marketHour, argc, argv)) {
            std::fputs("market-hour: exact --allow-public-candles required\n", stderr);
            return kExitUsage;
        }
        std::fputs("market-hour: public HTTPS unavailable in this build\n", stderr);
        return kExitConfig;
    }
    if (cli.command == Command::MarketReward) {
        const bool localReview = cli.marketReward.action == MarketRewardAction::LocalReview ||
                                 cli.marketReward.action == MarketRewardAction::OpenReview;
        if (!localReview && !nativeMarketRewardInvocation(cli.marketReward, argc, argv)) {
            std::fputs("market-reward: invalid options. See market-reward --help\n", stderr);
            return kExitUsage;
        }
        if (cli.help) {
            std::puts(marketRewardHelp);
            return kExitOk;
        }
        signal(SIGINT, onSignal);
        signal(SIGTERM, onSignal);
#if defined(SIGBREAK)
        signal(SIGBREAK, onSignal);
#endif
#if defined(SIGPIPE)
        signal(SIGPIPE, SIG_IGN); // Let the command report stdout failure, including after publication.
#endif
        if (localReview)
            return commandMarketRewardFile(cli.marketReward, argc, argv, &g_stop);
        if constexpr (kPublicTickerRuntimeBuilt) {
            return commandPublicMarketReward(cli.marketReward, std::filesystem::u8path(selfExecutablePath()), &g_stop);
        }
        std::fputs("market-reward: public HTTPS unavailable in this build\n", stderr);
        return kExitConfig;
    }
    if (cli.command == Command::MarketTickers) {
        if (cli.help) {
            std::puts("canary-miner market-tickers --allow-public-tickers [--dns-server IP|cloudflare-doh] [--save-review NAME.cmt | --save-sample NAME.cmt]\n"
                      "canary-miner market-tickers --allow-public-trades [--dns-server IP|cloudflare-doh] [--save-review NAME.cmt | --save-sample NAME.cmt]\n"
                      "canary-miner market-tickers --file FILE\n"
                      "canary-miner market-tickers --open-review FILE\n"
                      "Sample Gate PEARL_USDT and Kraken USDTUSD with the installed HTTPS helper, or review saved JSON offline.\n"
                      "Trade sampling uses public fills and checks their event times separately from receipt.\n"
                      "Save sample also keeps incomplete captures. Open recalculates the original capture offline.\n"
                      "Public sampling requires a public-HTTPS-enabled build.");
            return kExitOk;
        }
        signal(SIGINT, onSignal);
        signal(SIGTERM, onSignal);
#if defined(SIGBREAK)
        signal(SIGBREAK, onSignal);
#endif
#if defined(SIGPIPE)
        if (cli.marketTicker.saveFlag || cli.marketTicker.action == MarketTickerAction::OpenReview)
            signal(SIGPIPE, SIG_IGN);
#endif
        if (!isPublicTickerSample(cli.marketTicker.action))
            return commandTickerFile(cli.marketTicker.action, argc, argv, &g_stop);
        if constexpr (kPublicTickerRuntimeBuilt) {
            return commandPublicTickers(cli.marketTicker, std::filesystem::u8path(selfExecutablePath()), argc, argv, &g_stop);
        }
        if (!market_detail::nativePublicTickerInvocation(cli.marketTicker, argc, argv)) {
            std::fputs("market-tickers: invalid options; use market-tickers --help\n", stderr);
            return kExitUsage;
        }
        std::fputs("market-tickers: public HTTPS unavailable in this build\n", stderr);
        return kExitConfig;
    }
    const bool explicitPresentation=cli.ov.presentation.language.has_value()||cli.ov.presentation.formattingLocale.has_value()||cli.ov.presentation.ascii;
    if (explicitPresentation
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        && (cli.help || (cli.command != Command::Settings && cli.command != Command::Run))
#endif
    ) fprintf(stderr,"Language request: effective UI en / legacy per-field formatting; full native translation/layout integration unavailable. No mining setting changed.\n");
    if (cli.command == Command::Version) {
        constexpr const char *energyCapability =
#if defined(CANARY_ENABLE_ENERGY_RUNTIME) && CANARY_ENABLE_ENERGY_RUNTIME
            "  energy-runtime=opt-in";
#else
            "";
#endif
        printf("%s%s%s\n", versionText().c_str(), kPublicTickerRuntimeBuilt ? "  public-https=opt-in" : "",
               energyCapability);
        return kExitOk;
    }
    signal(SIGINT,onSignal);signal(SIGTERM,onSignal);
    StartupConfig inspectedConfig;
    std::string startupConfigError;
    const auto configAdmission=inspectStartupConfig(cli.ov.configPath,&g_stop,cli.command==Command::Settings&&!cli.help,&inspectedConfig,&startupConfigError);
    if(configAdmission!=StartupConfigStatus::Ready){
        if(configAdmission==StartupConfigStatus::Stopped)return kExitOk;
        fprintf(stderr,"%s\n",startupConfigError.c_str());
        return configAdmission==StartupConfigStatus::RequiresTerminal?kExitUsage:kExitConfig;
    }
    NativeProcessScope originalStartup(inspectedConfig.nativeEpoch);
    if(g_stop)return kExitOk;
    if(!nativeProcessEpochCurrent(inspectedConfig.nativeEpoch))return kExitFaultLatched;
    ProductConfig cfg=std::move(inspectedConfig.config);
    {
        std::string cfgError;
        if (!applyOverrides(cli.ov, &cfg, &cfgError) ||
            !validateConfig(cfg, false, &cfgError) || (cli.command == Command::Run && !checkPoolLogin(cfg, &cfgError))) {
            fprintf(stderr, "%s%s", cfgError.c_str(), "\n");
            return kExitConfig;
        }
    }
    // Capture the configured source after CLI overrides, before the session applies an effective TLS endpoint.
    const auto migrationCandidate=poolTlsMigrationCandidate(cfg);
    LanguageSettingsContext languageContext;
    languageContext.cliOverrides=explicitPresentation;
    const auto loadLanguageContext=[&](const LanguagePreferences &saved,bool available){
        std::string error;
        if(!available)fprintf(stderr,"Language preferences unavailable; legacy English presentation retained; original file preserved.\n");
        if(!applyLanguageOverrides(saved,cli.ov.presentation,&languageContext.requested,&error))languageContext.requested=LanguagePreferences{};
#if !defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        if(!explicitPresentation&&languageContext.requested!=LanguagePreferences{})fprintf(stderr,"Language request: effective UI en / legacy per-field formatting; full native translation/layout integration unavailable. No mining setting changed.\n");
#endif
    };
    GpuTuningPlatform tuningPlatform = currentGpuTuningPlatform();
    if (cli.command == Command::Status) return commandStatus(cfg, cli.ov.json);
    if (cli.command == Command::Settings) {
        if (cli.help) {
            std::puts("canary-miner settings [--config FILE] [--meter-review FILE [--previous-cycle FILE]] [--language ID] [--format-locale ID] [--ascii-ui]\n"
                "Edit display/runtime/game/presentation requests without starting mining.\n"
                "Select a saved .cmr bill with --meter-review. Add --previous-cycle to check its link to the previous bill. Press Enter in Settings to read the selected files.\n"
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
                "On UTF-8 terminals, save zh-Hans and logical text order and reopen for Chinese Settings navigation. --ascii-ui uses English.");
#else
                "Effective legacy English remains until all-domain native integration is available.");
#endif
            return kExitOk;
        }
        meter_archive::Selection meterArchiveSelection;
        const auto selectPath = [&](int index, const char *option, std::string &path) {
            if (!index) return true;
            if (!nativeCliArguments(argc, argv, {{1, "settings"}, {index - 1, option}})) return false;
            auto selected = nativeCliPathArgument(argc, argv, index);
            if (!selected || !meter_archive::validPathText(*selected)) return false;
            path = std::move(*selected);
            return true;
        };
        if (!selectPath(cli.meterReviewArg, "--meter-review", meterArchiveSelection.current) ||
            !selectPath(cli.previousCycleArg, "--previous-cycle", meterArchiveSelection.previous)) {
            std::fputs("settings: invalid meter archive path\n", stderr);
            return kExitUsage;
        }
        if (!cli.rest.empty()) { fprintf(stderr, "settings: unsupported option; no mining was started\n"); return kExitUsage; }
        signal(SIGINT, onSignal);
        signal(SIGTERM, onSignal);
        PreRunPreferences inspected;
        const auto admission=inspectPreRunPreferences(cfg.stateDir,&g_stop,PreRunPreferencesMode::IdleLanguage,&inspected);
        if(admission!=PreRunPreferencesStatus::Ready)return admission==PreRunPreferencesStatus::Stopped?kExitOk:admission==PreRunPreferencesStatus::RequiresTerminal?kExitUsage:kExitConfig;
        NativeProcessScope originalPreRun(inspected.nativeEpoch);
        if(g_stop)return kExitOk;
        if(!nativeProcessEpochCurrent(inspected.nativeEpoch))return kExitFaultLatched;
        loadLanguageContext(inspected.language,inspected.languageAvailable);
        configureBundledCivilTimeData();
        if(g_stop)return kExitOk;
        PoolSecuritySettingsContext poolContext;
        poolContext.migrationCandidate=migrationCandidate;
        poolContext.migrationRuntimeAvailable=poolTlsRuntimeAvailable();
        poolContext.migrationDonationEnabled=cfg.donation;
        auto meterArchiveRead = makeMeterArchiveRead(std::filesystem::u8path(selfExecutablePath()));
#if defined(CANARY_ENABLE_ENERGY_RUNTIME) && CANARY_ENABLE_ENERGY_RUNTIME
        const auto factory=[state=cfg.stateDir](bool mining,bool disabled){return makeNativeEnergyRuntime(state,mining,disabled);};
        return runSettingsCommand(cfg.stateDir, &g_stop, cli.ov.noMarket, cli.ov.noEnergy, {}, {}, {}, factory, cfg.devices,{},languageContext,poolContext,kPublicTickerRuntimeBuilt,std::move(meterArchiveRead),std::move(meterArchiveSelection));
#else
        return runSettingsCommand(cfg.stateDir, &g_stop, cli.ov.noMarket, cli.ov.noEnergy,{},{},{},{},{},{},languageContext,poolContext,kPublicTickerRuntimeBuilt,std::move(meterArchiveRead),std::move(meterArchiveSelection));
#endif
    }

    std::string algoName = defaultAlgorithmName;
    RunOptions opt;
    opt.backendLabel = "CUDA";
    bool pearlNetworkSeen = false, pearlSemanticsSeen = false, pearlAuthorizationSeen = false;
    int deviceIndex = 0;  // which CUDA GPU; one process per GPU for a rig
    bool formalSeen = false, formalNonceSeen = false;
    bool formalShapeSeen = false, formalKernelSeen = false;
    bool formalTileSeen = false;
    unsigned batchCount = 0, intervalCount = 0, plainCount = 0;
    unsigned benchHeightCount = 0, benchEpochSecondsCount = 0;
    unsigned mclkCount = 0, memOcCount = 0;
    std::string batchText, intervalText, benchHeightText;
    // H-032: a worker child is one GPU of a supervised run (the supervisor passes these; they are not in --help).
    bool workerChild = false, noDashboard = false;
    int publicTickerPermissionArg = 0, publicTradePermissionArg = 0, publicHourPermissionArg = 0, publicDnsArg = 0;
    int publicKrakenFallbackArg = 0, publicHourOnlyArg = 0, publicRewardArg = 0;
    std::string publicDnsServer;
    bool workerPoolTlsSeen=false;
    std::string workerPoolTlsUrl;
    bool workerPoolFallbackSeen=false;
    std::string workerDonationTlsUrl;
    std::string workerPoolFallbackUrl;
#if defined(CANARY_ENABLE_WORKER_CONTROL_RUNTIME) && CANARY_ENABLE_WORKER_CONTROL_RUNTIME
    bool workerControlSeen=false;
    WorkerChannelHandles workerChannel;
    std::unique_ptr<WorkerControlClient> workerControl;
#endif
    bool workWaitSeen = false;
    std::string workerIdText;
#ifdef CANARY_PEARL_GUARD_RETIREMENT_EXPERIMENT
    std::string guardControlText;
    PearlGuardControlLaunch guardControl;
#endif

    // --pool/--wallet/--worker/--device(s)/--config/--api-*/--log-dir were consumed by the product parser above.
    opt.remoteOptionsSpecified = !cli.ov.pools.empty() || cli.ov.walletSet || cli.ov.workerSet;
    for (size_t i = 0; i < cli.rest.size(); i++) {
        const std::string a = cli.rest[i];
        if (a == "--pass") opt.remoteOptionsSpecified = true;
        auto next = [&]() -> std::string {
            return (i + 1 < cli.rest.size()) ? cli.rest[++i] : std::string();
        };
        if (a == "--allow-public-reward" || a.rfind("--allow-public-reward=", 0) == 0) {
            if (a != "--allow-public-reward" || cli.command != Command::Run || publicRewardArg) {
                fprintf(stderr, "--allow-public-reward is accepted once without a value, for run only\n");
                return kExitUsage;
            }
            publicRewardArg = cli.restArgIndices[i];
        }
        else if (a == "--allow-public-tickers") {
            // This pass also consumes legacy values, so an identical password/path is never permission.
            if (cli.command != Command::Run || publicTickerPermissionArg) {
                fprintf(stderr, "--allow-public-tickers is accepted once, for run only\n");
                return kExitUsage;
            }
            publicTickerPermissionArg = cli.restArgIndices[i];
        }
        else if (a.rfind("--allow-public-tickers=", 0) == 0) {
            fprintf(stderr, "--allow-public-tickers takes no value\n");
            return kExitUsage;
        }
        else if (a == "--allow-public-trades") {
            if (cli.command != Command::Run || publicTradePermissionArg) {
                fprintf(stderr, "--allow-public-trades is accepted once, for run only\n");
                return kExitUsage;
            }
            publicTradePermissionArg = cli.restArgIndices[i];
        }
        else if (a.rfind("--allow-public-trades=", 0) == 0) {
            fprintf(stderr, "--allow-public-trades takes no value\n");
            return kExitUsage;
        }
        else if (a == "--allow-public-candles") {
            if (cli.command != Command::Run || publicHourPermissionArg) {
                fprintf(stderr, "--allow-public-candles is accepted once, for run only\n");
                return kExitUsage;
            }
            publicHourPermissionArg = cli.restArgIndices[i];
        }
        else if (a.rfind("--allow-public-candles=", 0) == 0) {
            fprintf(stderr, "--allow-public-candles takes no value\n");
            return kExitUsage;
        }
        else if (a == "--allow-public-hour-only" || a.rfind("--allow-public-hour-only=", 0) == 0) {
            if (a != "--allow-public-hour-only" || cli.command != Command::Run || publicHourOnlyArg) {
                fprintf(stderr, "--allow-public-hour-only is accepted once without a value, for run only\n");
                return kExitUsage;
            }
            publicHourOnlyArg = cli.restArgIndices[i];
        }
        else if (a == "--kraken-fallback" || a.rfind("--kraken-fallback=", 0) == 0) {
            if (a != "--kraken-fallback" || cli.command != Command::Run || publicKrakenFallbackArg) {
                fprintf(stderr, "--kraken-fallback is accepted once without a value, for run only\n");
                return kExitUsage;
            }
            publicKrakenFallbackArg = cli.restArgIndices[i];
        }
        else if (a == "--market-dns-server" || a.rfind("--market-dns-server=", 0) == 0) {
            const int flagIndex = cli.restArgIndices[i];
            if (a != "--market-dns-server" || cli.command != Command::Run || publicDnsArg ||
                i + 1 >= cli.rest.size() || cli.restArgIndices[i + 1] != flagIndex + 1 ||
                !market_detail::validDashboardMarketDnsServer(cli.rest[i + 1])) {
                fprintf(stderr, "--market-dns-server requires one unicast IPv4 or unscoped IPv6 address for run, or system or cloudflare-doh\n");
                return kExitUsage;
            }
            publicDnsArg = flagIndex;
            publicDnsServer = next();
        }
        else if (a == "--algo") algoName = next();
        else if (a == "--work-wait-ms") {
            if (workWaitSeen || !parseWorkWaitMs(next(), &opt.workWaitMs)) {
                fprintf(stderr, "--work-wait-ms requires one integer from 0 to 1000 milliseconds\n");
                return kExitUsage;
            }
            workWaitSeen = true;
        }
#ifdef CANARY_PEARL_GUARD_RETIREMENT_EXPERIMENT
        else if (a == "--pearl-guard-control") {
#if defined(_WIN32)
            fprintf(stderr, "--pearl-guard-control is not supported on Windows\n");
            return 1;
#endif
            if(!guardControlText.empty()) return 1;
            guardControlText=next();
            if(guardControlText.empty()) return 1;
        }
#endif
        else if (a == "--pearl-authorization-mode") {
            if (pearlAuthorizationSeen || !parsePearlAuthorizationModeOption(next(), &opt.pearlSoloAuthorization)) {
                fprintf(stderr, "--pearl-authorization-mode requires one standard|solo value\n");
                return 1;
            }
            pearlAuthorizationSeen = true;
        }
        else if (a == "--pearl-work-range") {
            if (opt.pearlWorkRange.enabled || !parsePearlWorkRange(next(), &opt.pearlWorkRange)) {
                fprintf(stderr, "--pearl-work-range requires one finite 0xFIRST:0xLAST (16 lowercase hex digits each)\n");
                return 1;
            }
        }
        else if (a == "--pearl-transcript") opt.pearlTranscript = next();
        else if (a == "--pearl-network") {
            if (pearlNetworkSeen || !parsePearlNetworkOption(next(), &opt.pearlPolicy.network)) {
                fprintf(stderr, "--pearl-network requires one mainnet|testnet|testnet2|regtest value\n");
                return 1;
            }
            pearlNetworkSeen = true;
        }
        else if (a == "--pearl-target-semantics") {
            if (pearlSemanticsSeen || !parsePearlTargetSemanticsOption(next(), &opt.pearlPolicy.targetSemantics)) {
                fprintf(stderr, "--pearl-target-semantics requires one base-before-penalty|final-adjusted-bound value\n");
                return 1;
            }
            pearlSemanticsSeen = true;
        }
        else if (a == "--pass") opt.password = next();
        else if (a == "--batch") {
            // The grid launches 256 threads per block and advances the nonce
            // counter by exactly this many, so it must be a multiple of 256
            // and non-zero, or batches overlap, skip, or retest forever.
            batchCount++;
            batchText = next();
            uint64_t b = strtoull(batchText.c_str(), nullptr, 10);
            if (b < 256) b = 256;
            opt.batch = b & ~UINT64_C(255);
        }
        else if (a == "--bench") opt.bench = true;
        else if (a == "--autotune") opt.autotune = true;
        else if (a == "--bench-formal") {
            if (formalSeen) {
                fprintf(stderr, "duplicate --bench-formal option\n");
                return 1;
            }
            formalSeen = true;
            opt.formalBenchmark.enabled = true;
        }
        else if (a == "--bench-start-nonce") {
            if (formalNonceSeen) {
                fprintf(stderr, "duplicate --bench-start-nonce option\n");
                return 1;
            }
            formalNonceSeen = true;
            const std::string value = next();
            if (!parseBenchmarkStartingNonce(
                    value, &opt.formalBenchmark.startingNonce)) {
                fprintf(stderr,
                        "--bench-start-nonce requires 0x followed by exactly "
                        "16 hexadecimal digits\n");
                return 1;
            }
        }
        else if (a == "--pearl-shape-id") {
            if (formalShapeSeen) {
                fprintf(stderr, "duplicate --pearl-shape-id option\n");
                return 1;
            }
            formalShapeSeen = true;
            opt.formalBenchmark.shapeId = next();
        }
        else if (a == "--pearl-kernel-id") {
            if (formalKernelSeen) {
                fprintf(stderr, "duplicate --pearl-kernel-id option\n");
                return 1;
            }
            formalKernelSeen = true;
            opt.formalBenchmark.kernelId = next();
        }
        else if (a == "--pearl-tile-id") {
            if (formalTileSeen) {
                fprintf(stderr, "duplicate --pearl-tile-id option\n");
                return 1;
            }
            formalTileSeen = true;
            opt.formalBenchmark.tileId = next();
        }
        else if (a == "--bench-height") {
            benchHeightCount++;
            benchHeightText = next();
            opt.benchEpoch = strtoull(benchHeightText.c_str(), nullptr, 10);
        }
        else if (a == "--bench-epoch-secs") {
            benchEpochSecondsCount++;
            opt.benchEpochSeconds = atoi(next().c_str());
        }
        else if (a == "--mclk-offset") {
            mclkCount++;
            opt.memOffsetMhz = atoi(next().c_str());
        }
        else if (a == "--mem-oc") {
            memOcCount++;
            opt.memOc = true;
        }
        else if (a == "--plain") {
            plainCount++;
            opt.plain = true;
        }
        else if (a == "--ascii") om::g_asciiOnly = true;
        else if (a == "--no-dashboard") noDashboard = true;
        else if (a == "--worker-control-v1") {
#if defined(CANARY_ENABLE_WORKER_CONTROL_RUNTIME) && CANARY_ENABLE_WORKER_CONTROL_RUNTIME
            if(workerControlSeen||i+3>=cli.rest.size()||!parseWorkerChannelHandles(cli.rest[i+1].c_str(),cli.rest[i+2].c_str(),cli.rest[i+3].c_str(),&workerChannel)){
                fprintf(stderr,"invalid private worker channel\n");return kExitUsage;
            }
            workerControlSeen=true;i+=3;
#else
            fprintf(stderr,"private worker control unavailable in this build\n");return kExitUsage;
#endif
        }
        else if (a == "--worker-child") workerChild = true;
        else if (a == "--worker-pool-tls") {
            if(workerPoolTlsSeen){fprintf(stderr,"duplicate private worker TLS policy\n");return kExitUsage;}
            workerPoolTlsSeen=true;workerPoolTlsUrl=next();
            if(workerPoolTlsUrl.empty()){fprintf(stderr,"invalid private worker TLS policy\n");return kExitUsage;}
        }
        else if (a == "--worker-donation-tls") {
            if(!workerDonationTlsUrl.empty()){fprintf(stderr,"duplicate private worker donation TLS policy\n");return kExitUsage;}
            workerDonationTlsUrl=next();
            if(workerDonationTlsUrl.empty()){fprintf(stderr,"invalid private worker donation TLS policy\n");return kExitUsage;}
        }
        else if (a == "--worker-pool-fallback") {
            if(workerPoolFallbackSeen){fprintf(stderr,"duplicate private worker fallback policy\n");return kExitUsage;}
            workerPoolFallbackSeen=true;workerPoolFallbackUrl=next();
            if(workerPoolFallbackUrl.empty()){fprintf(stderr,"invalid private worker fallback policy\n");return kExitUsage;}
        }
        else if (a == "--worker-id") workerIdText = next();
        else if (a == "--interval") {
            intervalCount++;
            intervalText = next();
            opt.reportSeconds = atoi(intervalText.c_str());
        }
        else if (a == "--list-algos") {
            for (const auto &n : availableAlgorithms()) printf("%s\n", n.c_str());
            return 0;
        } else if (a == "--help" || a == "-h") {
            printf("%s", productHelpText().c_str());
            return 0;
        } else if (a == "--help-all") {
            printf(
                "CanaryMiner " CANARY_MINER_VERSION " (CUDA, NVIDIA Blackwell) - all options\n\n"
                "usage: canary-miner [run] [options]    mine (default)\n"
                "       canary-miner list-devices       GPU identity and whether it is supported\n"
                "       canary-miner selftest           offline kernel + proof self-test per device\n"
                "       canary-miner status [--json]    read the stats endpoint of a running miner\n"
                "       canary-miner version\n"
                "       canary-miner settings          edit local display/runtime defaults\n"
                "       canary-miner diagnostics       build-only preview/export; see diagnostics --help\n"
                "       canary-miner meter-bill        review imported meter intervals; see meter-bill --help\n"
                "       canary-miner meter-rates       capture public Octopus prices; see meter-rates --help\n"
                "       canary-miner market-hour      review local minute closes or sample a public hour; see market-hour --help\n"
                "       canary-miner market-tickers   review saved tickers or take a public sample; see market-tickers --help\n"
                "       canary-miner market-reward    review the next Pearl mainnet block subsidy; see market-reward --help\n"
                "       canary-miner pool-tls-check   check one TLS endpoint without mining; see pool-tls-check --help\n\n"
                "  --config FILE     config-v1 JSON file (options below override it)\n"
                "  --algo NAME       pearl-pow only (default pearl-pow)\n"
                "  --list-algos      list compiled-in algorithms and exit\n"
                "  --devices LIST    all | index | GPU-uuid | pci id, comma separated; one\n"
                "                    worker per selected GPU, supervised (alias --device)\n"
                "  --pool HOST:PORT  Pearl pool endpoint; requires --wallet and\n"
                "                    both explicit policy options below (a preset name such as\n"
                "                    kryptex or herominers carries them; --pool is repeatable)\n"
                "  --api-bind ADDR   stats endpoint address, loopback only (default 127.0.0.1)\n"
                "  --api-port N      stats endpoint port (default 8085; 0 disables)\n"
                "  --log-dir DIR     rotating redacted log files\n"
                "  --no-dashboard    plain timestamped lines instead of the live dashboard\n"
                "  --no-history      disable local accepted history this run; existing data stays\n"
                "  --no-market       suppress manual and public references for this run\n"
                "  --allow-public-tickers  allow public tickers for a saved Dashboard market request\n"
                "  --allow-public-trades   allow trade-time references for a saved Dashboard market request\n"
                "  --allow-public-candles  also allow public hourly candles for this dashboard run\n"
                "  --allow-public-hour-only  allow hourly candles without latest prices for this run\n"
                "  --allow-public-reward   allow a saved Pearl block subsidy request for this Dashboard run\n"
                "  --kraken-fallback       allow Kraken FX candles for an incomplete Coinbase hour\n"
                "  --market-dns-server IP|system|cloudflare-doh  override DNS for authorized Dashboard feeds\n"
                "  --no-energy       disable optional session board-energy recording this run\n"
                "  --work-wait-ms N  0..1000 ms between complete work batches (default 0);\n"
                "                    not duty cycle; runtime defaults can be edited in Settings\n"
                "  --no-donation     turn the optional 1%% developer donation off (on by default;\n"
                "                    config key: donation)\n"
                "  --pearl-network mainnet\n"
                "                    other parsed networks are unsupported live\n"
                "  --pearl-target-semantics base-before-penalty|final-adjusted-bound\n"
                "  --pearl-authorization-mode standard|solo (default standard)\n"
                "                    use the semantics verified for the pool\n"
                "  --wallet ADDR     public PRL payout address (alias --user)\n"
                "  --worker NAME     worker name (default canary)\n"
                "  --pearl-work-range 0xFIRST:0xLAST\n"
                "                    finite production Pearl range; 16 hex digits each\n"
                "  --pass P          pool protocol password field (default x);\n"
                "                    not wallet secrets or account credentials\n"
                "  --pearl-transcript FILE  test-only Pearl pool metadata log;\n"
                "                    redacts PRL addresses and never logs wallet/auth\n"
                "  --batch N         logical work-unit budget (default 4194304);\n"
                "                    not a nonce count or an accepted-share count\n"
                "  --interval N      seconds between readouts (default 5)\n"
                "  --plain           one-line JSON output, for logs/systemd\n"
                "  --ascii           plain ASCII frame (no box-drawing glyphs)\n"
                "  --mclk-offset N   optional memory transfer-rate offset in MHz;\n"
                "                    0 leaves it unchanged; may require privileges\n"
                "  --mem-oc          optional device-specific memory tuning\n"
                "                    Tuning changes device state and is unqualified;\n"
                "                    formal/qualification runs reject these controls\n"
                "  --bench           synthetic benchmark, no pool connection;\n"
                "                    does not establish accepted shares or earnings\n"
                "  --autotune        explicitly opt in to the Pearl startup tuner\n"
                "  --bench-formal    reproducible synthetic Pearl CUDA benchmark\n"
                "  --bench-start-nonce 0xNNNNNNNNNNNNNNNN\n"
                "  --pearl-shape-id ID --pearl-kernel-id ID --pearl-tile-id ID\n"
                "                    also requires --plain --batch 4194304\n"
                "                    --interval 5; rejects tuning/OC controls\n"
                "  --bench-height H  fixed synthetic fixture height 1851444 only\n"
                "\nSupported devices are listed by 'list-devices'.\n"
            );
            return 0;
        }
        else {
            // AN UNKNOWN ARGUMENT IS AN ERROR, NOT A SHRUG.
            //
            // This loop used to fall off the end and ignore anything it did
            // not recognise. A typo, a renamed flag, or a probe like
            // `--version` (which this miner does not have) therefore did not
            // fail - it started mining, on whatever GPU was there, with
            // whatever defaults the rest of the line implied. That is how a
            // one-line check turned into an unclaimed run on a card another
            // lane could have been measuring on.
            //
            // The same mistake is already documented ten lines above for
            // --algo, where swallowing an unknown algorithm silently mined
            // Ergo instead of Pearl. Fixing it there and not here left the
            // hole open for every other flag.
            fprintf(stderr, "unknown option. Run with --help for the list; rejected original omitted.\n");
            return 1;
        }
    }

    if (publicRewardArg && workerChild) {
        fprintf(stderr, "--allow-public-reward requires the Dashboard parent\n");
        return kExitUsage;
    }
    if (publicTradePermissionArg && (publicTickerPermissionArg || workerChild)) {
        fprintf(stderr, "--allow-public-trades requires the Dashboard parent and cannot be combined with --allow-public-tickers\n");
        return kExitUsage;
    }
    const int publicLatestArg=publicTradePermissionArg ? publicTradePermissionArg : publicTickerPermissionArg;
    if (publicHourOnlyArg && (publicLatestArg || publicHourPermissionArg || workerChild)) {
        fprintf(stderr, "--allow-public-hour-only requires the Dashboard parent and cannot be combined with ticker, trade or combined candle flags\n");
        return kExitUsage;
    }
    if (publicHourPermissionArg && !publicLatestArg) {
        fprintf(stderr, "Dashboard candles require --allow-public-tickers as well, or --allow-public-trades\n");
        return kExitUsage;
    }
    if (publicKrakenFallbackArg && ((!publicHourPermissionArg && !publicHourOnlyArg) || workerChild)) {
        fprintf(stderr, "--kraken-fallback requires --allow-public-candles at the Dashboard parent, or --allow-public-hour-only\n");
        return kExitUsage;
    }
    if (publicDnsArg && ((!publicLatestArg && !publicHourOnlyArg && !publicRewardArg) || workerChild)) {
        fprintf(stderr, "--market-dns-server requires --allow-public-tickers at the Dashboard parent, --allow-public-trades, --allow-public-hour-only or --allow-public-reward\n");
        return kExitUsage;
    }
    if ((publicLatestArg || publicHourOnlyArg || publicRewardArg) && !market_detail::validDashboardMarketArguments(argc, argv, publicLatestArg,
            publicTradePermissionArg!=0, publicHourPermissionArg, publicKrakenFallbackArg, publicDnsArg,
            publicDnsServer, publicHourOnlyArg, publicRewardArg)) {
        fprintf(stderr, "Dashboard market access requires the exact public-feed arguments\n");
        return kExitUsage;
    }

    RuntimePreferences runtimeDefaults;
    GamePreferences gameDefaults;
    RuntimeContext runtimeContext;
    runtimeContext.publicTickerRuntimeAvailable = kPublicTickerRuntimeBuilt;
    const bool ordinaryRuntime = cli.command == Command::Run && !workerChild && !opt.bench && !opt.formalBenchmark.enabled &&
        !opt.pearlProduction && !opt.pearlAcceptedQuota && !opt.pearlSustainedSeconds &&
        !pearlPrivateEnabled(opt.pearlPrivateExecution) && !pearlPublicEnabled(opt.pearlPublicExecution)
#ifdef CANARY_PEARL_GUARD_RETIREMENT_EXPERIMENT
        && guardControlText.empty()
#endif
        ;
    const bool poolPreferenceGuard=cli.command==Command::Run&&!workerChild&&!cli.help&&!opt.bench&&!opt.formalBenchmark.enabled;
    const bool workerDonationTls=!workerDonationTlsUrl.empty();
    const bool verifyWorkerDonation=workerChild && cli.command==Command::Run && DonationTlsRoute::forQualifiedPeer(qualifiedDonationTlsPeer) &&
        (cfg.donation || workerDonationTls);
    PoolSecurityPreferences poolDefaults;
    uint64_t preRunNativeEpoch=0;
    std::optional<NativeProcessScope> preRunScope;
    if((ordinaryRuntime||poolPreferenceGuard||verifyWorkerDonation)&&!cli.help){
        signal(SIGINT,onSignal);signal(SIGTERM,onSignal);
        PreRunPreferences inspected;
        const auto admission=inspectPreRunPreferences(cfg.stateDir,&g_stop,ordinaryRuntime?PreRunPreferencesMode::Ordinary:PreRunPreferencesMode::PoolOnly,&inspected);
        if(admission!=PreRunPreferencesStatus::Ready)return admission==PreRunPreferencesStatus::Stopped?kExitOk:kExitConfig;
        preRunNativeEpoch=inspected.nativeEpoch;
        preRunScope.emplace(preRunNativeEpoch);
        if(verifyWorkerDonation){
            if((inspected.pool.donation.mode!=PoolSecurityMode::Unchanged)!=workerDonationTls){
                fprintf(stderr,"private worker donation policy does not match the saved declaration; no mining was started\n");
                return kExitConfig;
            }
            poolDefaults.donation=std::move(inspected.pool.donation);
        }else{
            runtimeDefaults=std::move(inspected.runtime);gameDefaults=std::move(inspected.game);poolDefaults=std::move(inspected.pool);
        }
        if(ordinaryRuntime)loadLanguageContext(inspected.language,inspected.languageAvailable);
    }
    if (ordinaryRuntime && !cli.help) {
        runtimeContext.running = true;
        if (workWaitSeen) runtimeContext.cliWorkWait = opt.workWaitMs;
        runtimeContext.cliNoHistory = cli.ov.noHistory;
        runtimeContext.effective = effectiveRuntimePreferences(runtimeDefaults, runtimeContext);
        opt.workWaitMs = runtimeContext.effective.workWaitMs;
        if(gameDefaults.mode!=GameIntent::Off){
            fprintf(stderr,"configured game mode requires qualified native safety/worker binding, unavailable in this build; select off in Games settings before an ordinary start; no mining was started\n");
            return kExitConfig;
        }
    }
    if(workerPoolFallbackSeen&&(!workerChild||!workerPoolTlsSeen)){
        fprintf(stderr,"private worker fallback requires its parent's frozen TLS peer; no mining was started\n");return kExitConfig;
    }
    if(workerDonationTls&&!workerChild){
        fprintf(stderr,"private donation TLS policy requires a worker launch\n");return kExitConfig;
    }
    if(workerPoolTlsSeen&&(!workerChild||!applyFrozenPoolTlsEndpoint(workerPoolTlsUrl,&cfg,workerPoolFallbackUrl,workerDonationTls))){
        fprintf(stderr,"private worker TLS policy does not match its frozen user peer and donation policy; no mining was started\n");return kExitConfig;
    }
    if(workerChild&&!workerPoolTlsSeen&&!cfg.pools.empty()&&cfg.pools[0].tls){
        fprintf(stderr,"strict TLS worker requires its parent's frozen peer policy; no mining was started\n");return kExitConfig;
    }
    const bool ordinaryTlsMode=cli.command==Command::Run&&!opt.bench&&!opt.formalBenchmark.enabled&&!opt.autotune&&
        !opt.pearlProduction&&!opt.pearlAcceptedQuota&&!opt.pearlSustainedSeconds&&
        !opt.pearlSoloAuthorization&&!opt.pearlWorkRange.enabled&&opt.pearlTranscript.empty()&&
        !pearlPrivateEnabled(opt.pearlPrivateExecution)&&!pearlPublicEnabled(opt.pearlPublicExecution)&&
        !opt.memOc&&!opt.memOffsetMhz&&!cfg.tuning.requested()
#ifdef CANARY_PEARL_GUARD_RETIREMENT_EXPERIMENT
        &&guardControlText.empty()
#endif
        ;
    PoolTlsRuntimePolicy poolTlsPolicy;
    if(cli.command==Command::Run&&!cli.help){
        std::string error;
        if(!resolvePoolTlsRuntimePolicy(cfg,poolDefaults,ordinaryTlsMode,poolTlsRuntimeAvailable(),&poolTlsPolicy,&error,workerDonationTlsUrl)){
            fprintf(stderr,"%s\n",error.c_str());return kExitConfig;
        }
        if(poolTlsPolicy.tls){
            // The private URL already passed source-intent and exact-peer checks before TLS was applied.
            if(workerPoolFallbackSeen)poolTlsPolicy.fallbackUrl=workerPoolFallbackUrl;
            cfg.pools[0].host=poolTlsPolicy.host;cfg.pools[0].port=static_cast<int>(poolTlsPolicy.port);cfg.pools[0].tls=true;
            if(!workerChild){
                if(poolTlsPolicy.fallbackUrl.empty())fprintf(stderr,"Strict user-pool TLS: system trust and DNS verification; no plaintext fallback.\n");
                else fprintf(stderr,"Prefer TLS: plaintext fallback is authorized for a qualifying pre-TLS connection failure. Plaintext exposes login/proof data, and a network attacker can trigger fallback.\n");
            }
        }else if(ordinaryRuntime)fprintf(stderr,"Legacy TCP compatibility is unencrypted; no automatic TLS migration or downgrade is performed.\n");
        if(!workerChild && poolTlsPolicy.donationTls)
            fprintf(stderr,"Strict donation TLS requires system trust and the fixed donation peer.\n");
    }
    if (!workWaitEnvironmentCompatible(opt.workWaitMs)) {
        fprintf(stderr, "--work-wait-ms cannot be combined with research/pipeline/evidence selectors\n");
        return kExitUsage;
    }
#if defined(CANARY_ENABLE_WORKER_CONTROL_RUNTIME) && CANARY_ENABLE_WORKER_CONTROL_RUNTIME
    if(workerControlSeen&&(!workerChild||cli.command!=Command::Run||opt.bench||opt.formalBenchmark.enabled||opt.autotune||
        opt.pearlAcceptedQuota||opt.pearlSustainedSeconds||opt.pearlProduction||opt.pearlWorkRange.enabled||
        pearlPrivateEnabled(opt.pearlPrivateExecution)||pearlPublicEnabled(opt.pearlPublicExecution)||opt.memOffsetMhz||opt.memOc||
        cfg.tuning.requested()||!workWaitEnvironmentCompatible(1)
#ifdef CANARY_PEARL_GUARD_RETIREMENT_EXPERIMENT
        ||!guardControlText.empty()
#endif
        )){fprintf(stderr,"private worker control requires an ordinary untuned worker run\n");return kExitUsage;}
#endif
    if(g_stop)return kExitOk;
    if(preRunNativeEpoch&&!nativeProcessEpochCurrent(preRunNativeEpoch))return kExitFaultLatched;
    if(!nativeProcessEpochCurrent(inspectedConfig.nativeEpoch))return kExitFaultLatched;
    if (workerChild) {
        // Each GPU worker keeps its own donation state, shutdown record and log files under gpu-<index>.
        if (workerIdText.empty() || workerIdText.size() > 3 || workerIdText.find_first_not_of("0123456789") != std::string::npos) return 1;
        const std::filesystem::path sub = "gpu-" + workerIdText;
        cfg.stateDir = (std::filesystem::path(cfg.stateDir) / sub).string();
        if (!cfg.log.dir.empty()) cfg.log.dir = (std::filesystem::path(cfg.log.dir) / sub).string();
    }

    if (cli.command == Command::Run && !workerChild && cfg.tuning.ocResetOnly && !kGpuTuningShipped) {
        fprintf(stderr, "%s\n", gpuTuningUnsupportedMessage());
        return kExitOk;  // reset-only never starts mining
    }
    if (kGpuTuningShipped && cli.command == Command::Run && !workerChild && cfg.tuning.ocResetOnly && !tuningPlatform.windows && !tuningPlatform.wsl) {
        std::vector<DeviceIdentity> present;
        if (!queryDevices(&present)) {
            fprintf(stderr, "no CUDA device found\n");
            return kExitDeviceRefused;
        }
        DeviceSelection selection;
        if (!selectDevices(cfg.devices, present, compiledCc(), &selection)) {
            for (const auto &r : selection.refusals) fprintf(stderr, "device refused: %s\n", r.c_str());
            return kExitDeviceRefused;
        }
        std::vector<GpuTuningDevice> selected;
        for (const DeviceIdentity &d : selection.chosen) selected.push_back({d.index, d.uuid});
        GpuTuning reset(cfg.tuning, std::move(selected), cfg.stateDir, nullptr, tuningPlatform);
        std::vector<std::string> events;
        if (reset.resetOnly(&events)) {
            for (const std::string &line : events) fprintf(stderr, "%s\n", line.c_str());
            return kExitOk;
        }
        for (const std::string &line : events) fprintf(stderr, "%s\n", line.c_str());
        return kExitRuntime;  // reset-only must never fall through into a mining run when restoration fails
    }

    // ---- product layer -> run options (CLI already overrode the config file)
    if (cli.command == Command::Run && !opt.bench) {
        if (!cfg.pools.empty()) {
            opt.poolHost = cfg.pools[0].host;
            opt.poolPort = cfg.pools[0].port;
            opt.poolTls = cfg.pools[0].tls;
            opt.poolPlaintextFallbackUrl = poolTlsPolicy.fallbackUrl;
            opt.poolProofCompression = cfg.pools[0].compression == "auto" && poolPresetSpeaksV2(cfg.pools[0].preset);
            opt.poolAccount = cfg.pools[0].account;
            // explicit policy flags (research/harness) win over the pool entry's own
            if (!pearlNetworkSeen && cfg.pools[0].policyKnown &&
                !parsePearlNetworkOption(cfg.pools[0].network, &opt.pearlPolicy.network)) {
                fprintf(stderr, "pool network '%s' is not supported\n", cfg.pools[0].network.c_str());
                return kExitConfig;
            }
            if (!pearlSemanticsSeen && cfg.pools[0].policyKnown &&
                !parsePearlTargetSemanticsOption(cfg.pools[0].targetSemantics, &opt.pearlPolicy.targetSemantics)) {
                fprintf(stderr, "pool target_semantics '%s' is not supported\n", cfg.pools[0].targetSemantics.c_str());
                return kExitConfig;
            }
        }
        opt.wallet = cfg.wallet;
        opt.worker = cfg.worker;
    }

    if (cli.command == Command::ListDevices) {
        std::vector<DeviceIdentity> present;
        if (!queryDevices(&present)) {
            printf("no CUDA device found\n");
            return kExitDeviceRefused;
        }
        printf("%zu CUDA device(s); this build contains %s kernels\n", present.size(), buildArchLabel().c_str());
        printDeviceTable(present);
        return kExitOk;
    }

    if (cli.command == Command::Selftest) {
        std::vector<DeviceIdentity> present;
        if (!queryDevices(&present)) {
            fprintf(stderr, "no CUDA device found\n");
            return kExitDeviceRefused;
        }
        DeviceSelection sel;
        if (!selectDevices(cfg.devices, present, compiledCc(), &sel)) {
            for (const auto &r : sel.refusals) fprintf(stderr, "device refused: %s\n", r.c_str());
            return kExitDeviceRefused;
        }
        bool allPass = true;
        for (const DeviceIdentity &d : sel.chosen) {
            cudaSetDevice(d.index);
            applyProductFixedSelection();
            const SelftestReport report = runSelftest(d, compiledCc(), [] { return std::unique_ptr<Algorithm>(createAlgorithm("pearl-pow")); });
            printf("%s", report.text(d).c_str());
            if (cli.ov.json) printf("%s\n", report.json(d).c_str());
            allPass = allPass && report.ok();
            fflush(stdout);
        }
        return allPass ? kExitOk : kExitSelftestFailed;
    }

    if (!buildAllowsAlgorithm(algoName)) {
        fprintf(stderr, "this CanaryMiner build supports only pearl-pow\n");
        return 1;
    }

    if (!pearlWorkRangePolicy(opt.pearlWorkRange, algoName=="pearl-pow",
                              opt.bench || opt.formalBenchmark.enabled, !opt.poolHost.empty())) {
        fprintf(stderr, "--pearl-work-range requires production Pearl pool mode\n"); return 1;
    }
    const bool anyFormalOption = formalSeen || formalNonceSeen ||
                                 formalShapeSeen || formalKernelSeen ||
                                 formalTileSeen;
    if (anyFormalOption && !formalSeen) {
        fprintf(stderr,
                "formal benchmark identity options require --bench-formal\n");
        return 1;
    }
    if (formalSeen) {
        if (!opt.bench || algoName != "pearl-pow") {
            fprintf(stderr,
                    "--bench-formal requires CUDA --bench --algo pearl-pow\n");
            return 1;
        }
        if (!formalNonceSeen || !formalShapeSeen || !formalKernelSeen ||
            !formalTileSeen) {
            fprintf(stderr,
                    "--bench-formal requires --bench-start-nonce, "
                    "--pearl-shape-id, --pearl-kernel-id, and --pearl-tile-id\n");
            return 1;
        }
        if (!validFormalBenchmarkRequest(opt.formalBenchmark)) {
            fprintf(stderr,
                    "formal shape/kernel/tile IDs must match "
                    "[a-z0-9][a-z0-9._-]*\n");
            return 1;
        }
        uint64_t formalBatch = 0, formalInterval = 0, formalHeight = 0;
        if (plainCount != 1 || batchCount != 1 || intervalCount != 1) {
            fprintf(stderr,
                    "--bench-formal requires exactly one each of --plain, "
                    "--batch 4194304, and --interval 5\n");
            return 1;
        }
        if (batchText != "4194304" || intervalText != "5" ||
            !parseFormalUnsignedDecimal(batchText, &formalBatch) ||
            formalBatch != kPearlFormalBenchmarkBatch ||
            !parseFormalUnsignedDecimal(intervalText, &formalInterval) ||
            formalInterval != kPearlFormalBenchmarkReportSeconds) {
            fprintf(stderr,
                    "--bench-formal requires canonical --batch 4194304 and "
                    "--interval 5 decimal tokens\n");
            return 1;
        }
        if (benchHeightCount > 1 ||
            (benchHeightCount == 1 &&
             (benchHeightText != "1851444" ||
              !parseFormalUnsignedDecimal(benchHeightText, &formalHeight) ||
              formalHeight != kPearlBenchmarkEpoch))) {
            fprintf(stderr,
                    "--bench-formal accepts only the exact decimal fixture "
                    "height 1851444\n");
            return 1;
        }
        if (opt.benchEpoch != kPearlBenchmarkEpoch) {
            fprintf(stderr,
                    "--bench-formal uses the fixed pearl-synthetic-v1 epoch %llu\n",
                    static_cast<unsigned long long>(kPearlBenchmarkEpoch));
            return 1;
        }
        if (benchEpochSecondsCount != 0) {
            fprintf(stderr,
                    "--bench-formal rejects any explicit --bench-epoch-secs "
                    "because the "
                    "pearl-synthetic-v1 fixture has one fixed epoch\n");
            return 1;
        }
        if (mclkCount || memOcCount) {
            fprintf(stderr,
                    "--bench-formal rejects --mclk-offset and --mem-oc "
                    "even when their explicit value would match a default\n");
            return 1;
        }
        const char *forbidden[] = {
            "CANARY_PEARL_SHAPE", "CANARY_PEARL_TILE",
            "CANARY_PEARL_BENCH_ALL_HIT", "CANARY_PEARL_HARD_TARGET",
            "CANARY_PEARL_PROFILE_INTERVAL"};
        for (const char *name : forbidden) {
            if (getenv(name)) {
                fprintf(stderr,
                        "--bench-formal rejects inherited environment variable %s\n",
                        name);
                return 1;
            }
        }
    }

    // `--pool` with an empty value swallows whatever follows it, so a launcher
    // that expands a variable to nothing quietly mines to a host called
    // "--worker". Refuse it rather than spend a connection finding out.
    if (!opt.poolHost.empty() &&
        (opt.poolHost[0] == '-' || opt.poolPort <= 0 ||
         opt.poolPort > 65535)) {
        fprintf(stderr,
                "--pool needs HOST:PORT, got '%s:%d'. An empty value in a "
                "launcher script is the usual cause.\n",
                opt.poolHost.c_str(), opt.poolPort);
        return 1;
    }

    if (!opt.pearlTranscript.empty() &&
        (algoName != "pearl-pow" || opt.poolHost.empty())) {
        fprintf(stderr, "--pearl-transcript requires --algo pearl-pow with --pool.\n");
        return 1;
    }

    const char *productionMode=getenv("CANARY_PEARL_PRODUCTION_MODE");
    if (productionMode && !pearlProductionValue(productionMode)) return 1;
    opt.pearlProduction=productionMode!=nullptr;
    const char *staleContinuation=getenv("CANARY_PEARL_STALE_CONTINUATION");
    const bool personalStale=staleContinuation &&
        !std::strcmp(staleContinuation,"canary-personal-stale-continuation-v1");
    if (staleContinuation && (!personalStale || !opt.pearlProduction)) return 1;
    PearlSustainedPolicy sustainedPolicy;
    const char *sustainedMode = getenv("CANARY_PEARL_SUSTAINED_MODE");
    const char *sustainedSeconds = getenv("CANARY_PEARL_SUSTAINED_SECONDS");
    if (!pearlParseSustained(sustainedMode, sustainedSeconds, &sustainedPolicy)) {
        fprintf(stderr,"invalid sustained duration controls; refusing before device/source setup\n"); return 1;
    }
    opt.pearlSustainedSeconds = sustainedPolicy.seconds;
    opt.pearlSustainedPublic = sustainedPolicy.publicRun;
    const char *acceptedQuota = getenv("CANARY_PEARL_ACCEPTED_QUOTA");
    if (pearlAuthorizationSeen && algoName != "pearl-pow") {
        fprintf(stderr, "--pearl-authorization-mode requires --algo pearl-pow\n");
        return 1;
    }
    // Guarded/private research owns its existing authorization rewrite. Never
    // combine it with normal native SOLO decoration or alter its default path.
    bool authorizationResearch = getenv("CANARY_PEARL_NATIVE_EVIDENCE") != nullptr ||
        getenv("CANARY_PEARL_PRIVATE_EXECUTION") != nullptr ||
        getenv("CANARY_PEARL_PUBLIC_EXECUTION") != nullptr ||
        getenv("CANARY_PEARL_LOCAL_RETIREMENTS") != nullptr ||
        getenv("CANARY_PEARL_ACCEPTED_QUOTA") != nullptr ||
        getenv("CANARY_PEARL_SUSTAINED_MODE") != nullptr;
#ifdef CANARY_PEARL_GUARD_RETIREMENT_EXPERIMENT
    authorizationResearch = authorizationResearch || !guardControlText.empty();
#endif
    if (!pearlSoloAuthorizationAllowed(opt.pearlSoloAuthorization, algoName.c_str(),
            opt.bench, !opt.poolHost.empty(), authorizationResearch)) {
        fprintf(stderr, "SOLO authorization requires a normal Pearl pool run without research guards\n");
        return 1;
    }
    const char *nativeMode = getenv("CANARY_PEARL_NATIVE_EVIDENCE");
    if (!pearlParseAcceptedQuota(acceptedQuota, &opt.pearlAcceptedQuota)) {
        fprintf(stderr, "invalid accepted quota; refusing before device/source setup\n");
        return 1;
    }
    opt.pearlPublicExecution=pearlParsePublicExecution(getenv("CANARY_PEARL_NATIVE_EVIDENCE"),getenv("CANARY_PEARL_PUBLIC_EXECUTION"));
    const bool publicExecution=pearlPublicEnabled(opt.pearlPublicExecution);
    if(!pearlPublicEnvironment(opt.pearlPublicExecution))return 1;
    opt.pearlPrivateExecution=pearlParsePrivateExecution(getenv("CANARY_PEARL_PRIVATE_EXECUTION"),getenv("CANARY_PEARL_PRIVATE_EXECUTION_MODE"));
    const bool privateExecution=pearlPrivateEnabled(opt.pearlPrivateExecution);
    if (!pearlPrivateEnvironment(opt.pearlPrivateExecution)) return 1;
    opt.pearlShapeExperiment = pearlParseShapeExperiment(
        getenv("CANARY_PEARL_SHAPE_EXPERIMENT"), getenv("CANARY_PEARL_SHAPE"), getenv("CANARY_PEARL_TILE"));
    const bool shapeExperiment = pearlShapeExperimentEnabled(opt.pearlShapeExperiment);
    if (opt.pearlShapeExperiment == PearlShapeExperiment::Invalid ||
        (shapeExperiment && (!pearlShapeExperimentCompiled() || !pearlCudaShapeExperimentCompiled() ||
         !pearlGenericNativeEvidenceMode(nativeMode) ||
         (!opt.pearlAcceptedQuota && !opt.pearlSustainedSeconds && !opt.pearlProduction)))) {
        fprintf(stderr,"invalid shape experiment; refusing before device/source setup\n"); return 1;
    }
    const char *evidenceBatch = (pearlGenericNativeEvidenceMode(nativeMode) || pearlPrivateGeneric(opt.pearlPrivateExecution)) ? "256" : "1048576";
    if (((sustainedPolicy.seconds || opt.pearlProduction) && (batchCount != 1 || batchText != evidenceBatch)) ||
        !pearlSustainedAdmission(opt, algoName.c_str(), sustainedMode, sustainedSeconds,
            getenv("CANARY_PEARL_ACCEPTED_QUOTA"), getenv("CANARY_PEARL_LOCAL_RETIREMENTS"),
            getenv("CANARY_PEARL_EVIDENCE_RUN_ID"), getenv("CANARY_PEARL_EXPERIMENT"),
            (getenv("CANARY_PEARL_SHAPE") && !shapeExperiment) || !pearlShapeExperimentTileAllowed(opt.pearlShapeExperiment,getenv("CANARY_PEARL_TILE")) ||
            getenv("CANARY_PEARL_PROFILE_INTERVAL") || getenv("CANARY_PEARL_A_ROOT_FUSION") ||
            (getenv("CANARY_PEARL_ATTEMPT_OVERLAP") && !privateExecution && !publicExecution) || getenv("CANARY_PEARL_HARD_TARGET") ||
            getenv("CANARY_PEARL_BENCH_ALL_HIT"), nativeMode)) {
        fprintf(stderr,"invalid sustained admission; refusing before device/source setup\n"); return 1;
    }
    if ((acceptedQuota && (batchCount != 1 || batchText != evidenceBatch)) ||
        !pearlAcceptedQuotaAdmission(opt, algoName.c_str(), acceptedQuota,
            getenv("CANARY_PEARL_LOCAL_RETIREMENTS"), getenv("CANARY_PEARL_EVIDENCE_RUN_ID"),
            getenv("CANARY_PEARL_EXPERIMENT"),
            (getenv("CANARY_PEARL_SHAPE") && !shapeExperiment) || !pearlShapeExperimentTileAllowed(opt.pearlShapeExperiment,getenv("CANARY_PEARL_TILE")) ||
            getenv("CANARY_PEARL_PROFILE_INTERVAL") || getenv("CANARY_PEARL_A_ROOT_FUSION") ||
            (getenv("CANARY_PEARL_ATTEMPT_OVERLAP") && !privateExecution && !publicExecution) || getenv("CANARY_PEARL_HARD_TARGET") ||
            getenv("CANARY_PEARL_BENCH_ALL_HIT"), nativeMode)) {
        fprintf(stderr, "invalid accepted quota; refusing before device/source setup\n");
        return 1;
    }
#ifdef CANARY_PEARL_GUARD_RETIREMENT_EXPERIMENT
    if(!guardControlText.empty()) {
        PearlPoolSteadyClock guardClock;
        if(algoName!="pearl-pow" || opt.bench || opt.poolHost!="127.0.0.1" ||
           (!opt.pearlAcceptedQuota && !opt.pearlSustainedSeconds && !opt.pearlProduction) ||
           !guardControl.admit(guardControlText,getenv("CANARY_PEARL_EVIDENCE_RUN_ID"),
                               opt.pearlTranscript,guardClock.nowMs(),personalStale ? guard_retirement_v2::Profile::PersonalProduction : opt.pearlProduction ? guard_retirement_v2::Profile::Production : sustainedPolicy.public24h ?
                                   guard_retirement_v2::Profile::Public24h : guard_retirement_v2::Profile::Legacy)) {
            fprintf(stderr,"invalid explicit guard control admission\n"); return 1;
        }
        opt.pearlGuardRetirementSession=guardControl.session();
    }
#endif
    bool shapeOwnedGuard = false;
#ifdef CANARY_PEARL_GUARD_RETIREMENT_EXPERIMENT
    shapeOwnedGuard = opt.pearlGuardRetirementSession != nullptr;
#endif
    if (opt.pearlProduction && !shapeOwnedGuard) return 1;
    if(publicExecution) {
#ifdef CANARY_PEARL_GUARD_RETIREMENT_EXPERIMENT
        if(!pearlPublicPolicy(opt.pearlPublicExecution,shapeOwnedGuard && opt.poolHost=="127.0.0.1",
            shapeOwnedGuard?opt.pearlGuardRetirementSession->cap():0,opt.batch,opt.pearlAcceptedQuota,opt.pearlSustainedSeconds,opt.pearlSustainedPublic))return 1;
#else
        return 1;
#endif
    }
    if (privateExecution && (!shapeOwnedGuard || opt.pearlSustainedPublic ||
            (!opt.pearlAcceptedQuota && !opt.pearlSustainedSeconds && !opt.pearlProduction))) return 1;
#ifdef CANARY_PEARL_GUARD_RETIREMENT_EXPERIMENT
    if (privateExecution && opt.pearlGuardRetirementSession->cap()!=20) return 1;
#endif
    if (shapeExperiment && !pearlShapeExperimentAdmission(opt.pearlShapeExperiment,
            pearlGenericNativeEvidenceMode(nativeMode),
            opt.pearlAcceptedQuota || opt.pearlSustainedSeconds || opt.pearlProduction, shapeOwnedGuard, false)) {
        fprintf(stderr,"shape experiment requires an owned bounded guard\n"); return 1;
    }
    const char *integratedPipeline = getenv("CANARY_PEARL_INTEGRATED_PIPELINE");
    if (!pearlIntegratedPipelineAdmission(pearlParseIntegratedPipeline(integratedPipeline),
            pearlIntegratedPipelineContext(opt, algoName.c_str(),
                pearlCudaIntegratedPipelineCompiled(), shapeOwnedGuard))) {
        fprintf(stderr,"invalid or non-isolated integrated Pearl pipeline; refusing before device/source setup\n");
        return 1;
    }
    const char *rootFusion = getenv("CANARY_PEARL_A_ROOT_FUSION");
    if (rootFusion && (algoName != "pearl-pow" ||
        !pearl::aRootFusionAdmission(pearl::parseARootFusion(rootFusion),
            pearlCudaARootFusionCompiled(), opt.formalBenchmark.enabled,
            getenv("CANARY_PEARL_PROFILE_INTERVAL") != nullptr, opt.bench,
            opt.poolHost, opt.poolPort,
            pearl::parseCudaFixedExperiment(getenv("CANARY_PEARL_EXPERIMENT")) ==
                pearl::CudaFixedExperimentSelection::Wm8Runtime))) {
        fprintf(stderr, "invalid or non-isolated A root fusion; refusing before device/source setup\n");
        return 1;
    }
    const char *overlap = getenv("CANARY_PEARL_ATTEMPT_OVERLAP");
    if (overlap && (algoName != "pearl-pow" ||
        !pearl::attemptOverlapAdmission(pearl::parseAttemptOverlap(overlap),
            pearlCudaAttemptOverlapCompiled(), opt.formalBenchmark.enabled,
            getenv("CANARY_PEARL_PROFILE_INTERVAL") != nullptr, opt.bench,
            opt.poolHost, opt.poolPort))) {
        fprintf(stderr, "invalid or non-isolated Pearl overlap; refusing before device/source setup\n");
        return 1;
    }
    const char *experiment = getenv("CANARY_PEARL_EXPERIMENT");
    // Includes default-off TMA WM8: capability comes from the linked backend,
    // not this CLI TU's defines. Its exact selector remains loopback-only and
    // rejects overlap/root/profiling through the shared typed admission below.
    if (experiment && (algoName != "pearl-pow" ||
        !pearl::cudaFixedExperimentConfigurationValid(
            pearl::parseCudaFixedExperiment(experiment), pearlCudaExperimentCompiled(experiment),
            opt.formalBenchmark.enabled, opt.bench, opt.poolHost, opt.poolPort,
            getenv("CANARY_PEARL_SHAPE") != nullptr, getenv("CANARY_PEARL_TILE") != nullptr,
            getenv("CANARY_PEARL_ATTEMPT_OVERLAP") != nullptr,
            getenv("CANARY_PEARL_A_ROOT_FUSION") != nullptr,
            getenv("CANARY_PEARL_PROFILE_INTERVAL") != nullptr))) {
        fprintf(stderr, "invalid or non-isolated Pearl experiment; refusing before device/source setup\n");
        return 1;
    }
    // Environment-selected evidence modes are resolved after product preferences. Recheck before any device/source setup.
    if(opt.poolTls&&(opt.pearlProduction||opt.pearlAcceptedQuota||opt.pearlSustainedSeconds||
        pearlPrivateEnabled(opt.pearlPrivateExecution)||pearlPublicEnabled(opt.pearlPublicExecution)||
        opt.pearlShapeExperiment!=PearlShapeExperiment::Disabled||!workWaitEnvironmentCompatible(1))){
        fprintf(stderr,"strict pool TLS is supported only for ordinary user-pool mining; research environment refused before device setup\n");return kExitConfig;
    }
    const char *admission = pearlRuntimeAdmissionProblem(
        opt, algoName.c_str(), PearlRuntimeCapability::CanonicalCudaPoolV1,
        getenv("CANARY_PEARL_BENCH_ALL_HIT") != nullptr,
        getenv("CANARY_PEARL_HARD_TARGET") != nullptr);
    if (admission) {
        fprintf(stderr, "%s; refusing before device/source setup\n", admission);
        return 1;
    }
    if (algoName == "pearl-pow" && !opt.bench && !pearlLoginByAccount(opt)) {
        const std::string problem = pearlWalletProblem(opt.wallet);
        if (!problem.empty()) {
            fprintf(stderr, "invalid Pearl wallet: %s; refusing before device/source setup\n", problem.c_str());
            return 1;
        }
    }
    // A plain mining run is supervised: one worker process per selected GPU (H-032). Research, benchmark and evidence modes are not.
    bool supervised = cli.command == Command::Run && !opt.bench && !opt.formalBenchmark.enabled && !opt.pearlProduction &&
                      !opt.pearlAcceptedQuota && !opt.pearlSustainedSeconds && !privateExecution && !publicExecution && !workerChild;
#ifdef CANARY_PEARL_GUARD_RETIREMENT_EXPERIMENT
    supervised = supervised && opt.pearlGuardRetirementSession == nullptr;
#endif
#if defined(CANARY_ENABLE_WORKER_CONTROL_RUNTIME) && CANARY_ENABLE_WORKER_CONTROL_RUNTIME
    if(workerControlSeen){
        signal(SIGINT,onSignal);signal(SIGTERM,onSignal);
        workerControl.reset(new WorkerControlClient);
        if(!workerControl->adopt(workerChannel)){fprintf(stderr,"private worker parent/channel binding failed\n");return kExitFaultLatched;}
        // No device/source has been constructed: this is a real empty/drained initial boundary.
        const auto ready=pauseAtWorkBoundary(*workerControl,[]{return g_stop!=0;},[]{return true;},[](bool){},workerControlNowMs,
            [](unsigned ms){std::this_thread::sleep_for(std::chrono::milliseconds(ms));});
        if(ready!=WorkPauseResult::Ready)return ready==WorkPauseResult::Stopped?kExitOk:kExitFaultLatched;
        opt.workPause=workerControl.get();
    }
#endif
    // ---- devices: identity, allowlist, one device per process (nothing has touched a kernel yet)
    if(g_stop)return kExitOk;
    if(preRunNativeEpoch&&!nativeProcessEpochCurrent(preRunNativeEpoch))return kExitFaultLatched;
    if(!nativeProcessEpochCurrent(inspectedConfig.nativeEpoch))return kExitFaultLatched;
    DeviceIdentity chosenDevice;
    std::vector<DeviceIdentity> chosenAll;
    {
        std::vector<DeviceIdentity> present;
        if (!queryDevices(&present)) {
            fprintf(stderr, "no CUDA device found\n");
            return kExitDeviceRefused;
        }
        DeviceSelection sel;
        if (!selectDevices(cfg.devices, present, compiledCc(), &sel)) {
            for (const auto &r : sel.refusals) fprintf(stderr, "device refused: %s\n", r.c_str());
            fprintf(stderr, "no usable supported device; run 'list-devices' for the identity of each GPU\n");
            return kExitDeviceRefused;
        }
        if (sel.chosen.size() != 1 && !supervised) {
            fprintf(stderr, "%zu supported devices selected; this mode drives one device per process. Pass --devices N\n", sel.chosen.size());
            return kExitUsage;
        }
        chosenAll = sel.chosen;
        chosenDevice = sel.chosen[0];
        deviceIndex = chosenDevice.index;
    }

    if (!workerChild && cfg.tuning.requested() && (!kGpuTuningShipped || tuningPlatform.windows || tuningPlatform.wsl))
        fprintf(stderr, "%s\n", gpuTuningUnsupportedMessage());
    else if (!workerChild && cfg.tuning.requested() && !supervised && !cfg.tuning.ocResetOnly)
        fprintf(stderr, "GPU tuning requires a standard supervised mining run; mining continues untuned\n");

    if (!platformInit()) {
        fprintf(stderr, "network init failed\n");
        return 1;
    }
    signal(SIGINT, onSignal);
#if defined(SIGTERM)
    signal(SIGTERM, onSignal);
#endif
#if defined(SIGPIPE)
    signal(SIGPIPE, SIG_IGN);  // a pool disconnecting mid-send must not kill us
#endif
#if defined(_WIN32)
    g_shutdownDone = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    SetConsoleCtrlHandler(consoleHandler, TRUE);
#endif

    if (supervised) {
        // The supervisor creates no CUDA context: it starts one worker per GPU (each a copy of this program) and watches them.
        SupervisorOptions so;
        std::unique_ptr<GpuTuning> gpuTuning;
        so.exe = selfExecutablePath();
        if (so.exe.empty()) {
            fprintf(stderr, "cannot locate this program to start the GPU workers\n");
            return kExitRuntime;
        }
        so.meterArchiveRead = makeMeterArchiveRead(std::filesystem::u8path(so.exe));
        so.userArgs = supervisorUserArguments(argc, argv, cli,
            {publicLatestArg, publicHourPermissionArg, publicHourOnlyArg, publicKrakenFallbackArg, publicDnsArg,
             publicDnsArg ? publicDnsArg + 1 : 0, publicRewardArg});
        for (const DeviceIdentity &d : chosenAll) {
            WorkerSeed seed;
            seed.index = d.index;
            seed.uuid = d.uuid;
            seed.name = d.name;
            seed.pciBus = d.pciBus;
            seed.family = checkDevice(d, compiledCc()).family;
            seed.ccMajor = d.ccMajor;
            seed.ccMinor = d.ccMinor;
            so.seeds.push_back(seed);
        }
        so.version = CANARY_MINER_VERSION;
        so.archLabel = buildArchLabel();
        so.poolEndpoint = cfg.pools.empty() ? std::string() : cfg.pools[0].endpoint();
        so.poolPreset = cfg.pools.empty() ? std::string() : cfg.pools[0].preset;
        so.worker = cfg.worker;
        so.apiBind = cfg.api.bind;
        so.apiEnabled = cfg.api.enabled;
        so.apiPort = cfg.api.port;
        // Worker i serves its stats on the loopback port after the public one (or after 8085 when the public endpoint is off).
        int base = (cfg.api.enabled ? cfg.api.port : 8085) + 1;
        if (base + static_cast<int>(chosenAll.size()) > 65535) base = 18085;
        so.workerPortBase = base;
        so.donationOn = donationActive(cfg);
        so.donationDestinationConfigured = feeDestinationConfigured();
        so.drainMs = static_cast<uint64_t>(cfg.drainSeconds) * 1000u;
        // Never printed: the wallet, the donation account and its payout destination (H-031 Amendment 2).
        so.secrets = {cfg.wallet, std::string(CANARY_FEE_POOL_ACCOUNT), feeDestination()};
        so.dashboard = stdoutIsTty() && !noDashboard;
        if (so.dashboard && !opt.plain && !g_stop) configureBundledCivilTimeData();
        so.uiPreferencesPath = (std::filesystem::u8path(cfg.stateDir) / "ui-preferences.json").u8string();
        if (runtimeContext.effective.historyEnabled && !cli.ov.noHistory)
            so.historyPath = (std::filesystem::u8path(cfg.stateDir) / "accepted-history.sqlite3").u8string();
        so.runtimePreferencesPath = (std::filesystem::u8path(cfg.stateDir) / "runtime-preferences.json").u8string();
        so.runtimeContext = runtimeContext;
        so.gamePreferencesPath = (std::filesystem::u8path(cfg.stateDir) / "game-preferences.json").u8string();
        so.poolSecurityPreferencesPath=(std::filesystem::u8path(cfg.stateDir)/"pool-security-preferences.json").u8string();
        so.poolMigrationCandidate=migrationCandidate;
        so.poolMigrationRuntimeAvailable=poolTlsRuntimeAvailable();
        so.poolMigrationDonationEnabled=cfg.donation;
        so.languagePreferencesPath=(std::filesystem::u8path(cfg.stateDir)/"language-preferences.json").u8string();
        so.languageContext=languageContext;so.languageContext.running=true;
        so.gameContext.running=true;so.gameContext.effective=gameDefaults;
        so.manualMarketPreferencesPath = (std::filesystem::u8path(cfg.stateDir) / "manual-market-preferences.json").u8string();
        so.manualMarketFactory = makeManualMarketProjector;
        so.noMarket = cli.ov.noMarket;
        so.publicHourOnlyRequested = publicHourOnlyArg != 0;
        if constexpr (kPublicTickerRuntimeBuilt) {
            const PublicTickerLaunch launch{kPublicTickerRuntimeBuilt, so.runtimeContext.effective.publicTickersRequested,
                publicLatestArg != 0 || so.publicHourOnlyRequested,
                ordinaryRuntime && so.dashboard && !opt.plain && !opt.autotune, so.noMarket,
                publicHourPermissionArg != 0 || so.publicHourOnlyRequested,
                market_detail::dashboardMarketDnsServer(publicDnsServer, so.runtimeContext.effective.publicMarketCloudflareDoh),
                publicTradePermissionArg != 0,
                publicKrakenFallbackArg != 0, so.runtimeContext.effective.marketRefresh, so.publicHourOnlyRequested};
            const auto module = std::filesystem::u8path(so.exe);
            so.marketReferenceFactory = installedPublicTickerFactory(module, launch);
            if (launch.dashboard && !launch.suppressed && so.runtimeContext.effective.publicRewardRequested && publicRewardArg)
                so.rewardReferenceFactory = installedMarketRewardFactory(module, so.runtimeContext.effective.rewardRefreshSeconds,
                    so.runtimeContext.effective.rewardMaxObservationAgeSeconds, launch.dnsServer);
        }
        so.electricityPreferencesPath = (std::filesystem::u8path(cfg.stateDir) / "electricity-preferences.json").u8string();
        so.energyFactory = makeSessionEnergyOwner;
#if defined(CANARY_ENABLE_ENERGY_RUNTIME) && CANARY_ENABLE_ENERGY_RUNTIME
        so.energyRuntimeFactory=[state=cfg.stateDir](bool mining,bool disabled){return makeNativeEnergyRuntime(state,mining,disabled);};
#endif
        so.noEnergy = cli.ov.noEnergy;
        so.resolvedWorkWait = opt.workWaitMs;
        so.resolvedPoolTlsUrl = poolTlsPolicy.frozenUrl;
        so.resolvedPoolFallbackUrl = poolTlsPolicy.fallbackUrl;
        if(poolTlsPolicy.donationTls)
            so.resolvedDonationTlsUrl=poolSecurityUrl({DonationTlsRoute::host(),poolTlsPolicy.donationTls->port(),true});
        so.stop = &g_stop;
        std::vector<GpuTuningDevice> tuningDevices;
        for (const DeviceIdentity &d : chosenAll) tuningDevices.push_back({d.index, d.uuid});
        if (kGpuTuningShipped && gpuTuningNeedsSupervisor(cfg.tuning, cfg.stateDir, tuningPlatform)) {
            gpuTuning.reset(new GpuTuning(cfg.tuning, std::move(tuningDevices), cfg.stateDir, nullptr, tuningPlatform));
            so.tuning = gpuTuning.get();
        }
        if (!so.dashboard) {
            so.startupNotice=std::string("CanaryMiner ")+CANARY_MINER_VERSION+": "+std::to_string(so.seeds.size())+
                " GPU worker(s), pool "+(so.poolEndpoint.empty()?"none":so.poolEndpoint)+", worker "+so.worker+", donation "+
                (donationActive(cfg)?"on (1% developer donation, mined to the developer's pool)":"off")+
                "\nAllow about 5 minutes for the hashrate to stabilize.\n";
        }
        Supervisor supervisor(std::move(so));
        const int rc = supervisor.run();
        platformShutdown();
        return rc;
    }

    // Pick the GPU before anything allocates on it. Run one process per GPU
    // (each with its own --device and --mem-oc) to drive a multi-GPU rig.
    int devCount = 0;
    cudaGetDeviceCount(&devCount);
    if (devCount == 0) {
        fprintf(stderr, "no CUDA device found\n");
        return 1;
    }
    if (deviceIndex < 0 || deviceIndex >= devCount) {
        fprintf(stderr, "--device %d out of range (%d CUDA GPU%s, 0-%d)\n",
                deviceIndex, devCount, devCount == 1 ? "" : "s", devCount - 1);
        return 1;
    }
    cudaSetDevice(deviceIndex);
    if (workerChild
#if defined(CANARY_ENABLE_WORKER_CONTROL_RUNTIME) && CANARY_ENABLE_WORKER_CONTROL_RUNTIME
        && !workerControl
#endif
        ) {
        // The supervisor asks this worker to stop by closing its stdin: end-of-file sets the same flag as a signal.
        std::thread([] {
            char buf[256];
            while (fread(buf, 1, sizeof(buf), stdin) > 0) {
            }
            g_stop = 1;
        }).detach();
    }

    // An ordinary product run uses the live miner's fixed qualified selection instead of the auto-tuner (research modes keep theirs).
    if (cli.command == Command::Run && !opt.bench && !opt.autotune && !opt.formalBenchmark.enabled && !opt.pearlProduction && !opt.pearlAcceptedQuota &&
        !opt.pearlSustainedSeconds && !privateExecution && !publicExecution) {
        applyProductFixedSelection();
        opt.productFixedSelection = true;
    }
    std::unique_ptr<Algorithm> algo(createAlgorithm(algoName));
    if (!algo) {
        fprintf(stderr, "unknown algorithm '%s' (try --list-algos)\n", algoName.c_str());
        return 1;
    }

    cudaDeviceProp prop{};
    if (cudaGetDeviceProperties(&prop, deviceIndex) != cudaSuccess) {
        fprintf(stderr, "no CUDA device found\n");
        return 1;
    }

    // After the device is chosen, because an algorithm may compile for the
    // card it is actually going to run on.
    char arch[32];
    snprintf(arch, sizeof(arch), "sm_%d%d", prop.major, prop.minor);

    const std::string gpuUuid = nvidiaGpuUuid(
        reinterpret_cast<const unsigned char *>(prop.uuid.bytes),
        sizeof(prop.uuid.bytes));
    if (gpuUuid.empty()) {
        fprintf(stderr, "cannot format selected CUDA device UUID\n");
        return 1;
    }

#ifdef CANARY_PEARL_GUARD_RETIREMENT_EXPERIMENT
    if(opt.pearlGuardRetirementSession) {
        std::printf("{\"schema\":\"pearl-native-device-v1\",\"event\":\"pearl_native_device\","
                    "\"run_id\":\"%s\",\"device_index\":%u,\"gpu_uuid\":\"%s\"}\n",
                    getenv("CANARY_PEARL_EVIDENCE_RUN_ID"),static_cast<unsigned>(deviceIndex),gpuUuid.c_str());
        if(std::fflush(stdout)!=0 || std::ferror(stdout)) return 1;
    }
#endif

    // ---- product services: only for an ordinary mining run (never for the research/evidence modes, whose stdout is a
    // machine-readable protocol of its own, nor for benchmarks)
    bool plainRun = cli.command == Command::Run && !opt.bench && !opt.formalBenchmark.enabled && !opt.pearlProduction &&
                    !opt.pearlAcceptedQuota && !opt.pearlSustainedSeconds && !privateExecution && !publicExecution;
#ifdef CANARY_PEARL_GUARD_RETIREMENT_EXPERIMENT
    plainRun = plainRun && opt.pearlGuardRetirementSession == nullptr;
#endif
    Redactor redactor;
    StatsPublisher statsPublisher;
    StatsServer statsServer;
    std::unique_ptr<LogSink> logSink;
    std::unique_ptr<OutputTee> outputTee;
    std::unique_ptr<StatsObserver> statsObserver;
    std::unique_ptr<ShutdownDriver> shutdownDriver;
    std::atomic<bool> runLoopDone{false};
    std::atomic<om::FeeSession *> feeForShutdown{nullptr};  // set once the fee session exists; the shutdown persist step flushes it
    if (plainRun) {
        redactor.addSecret(cfg.wallet, true);
        redactor.addSecret(CANARY_FEE_POOL_ACCOUNT);  // H-031 Amendment 2: the donation account and payout never reach a log
        redactor.addSecret(feeDestination());
        if (cfg.log.redactWorker) redactor.addSecret(cfg.worker);
        if (!cfg.log.dir.empty()) {
            LogSinkConfig lc;
            lc.dir = cfg.log.dir;
            lc.maxFileBytes = cfg.log.maxFileBytes;
            lc.maxFiles = cfg.log.maxFiles;
            logSink.reset(new LogSink(lc, &redactor));
            std::string logError;
            if (!logSink->open(&logError)) {
                fprintf(stderr, "log: %s\n", logError.c_str());
                return kExitConfig;
            }
            outputTee.reset(new OutputTee(logSink.get(), &redactor));
            if (!outputTee->start()) {
                fprintf(stderr, "log: cannot route output through the log sink\n");
                return kExitRuntime;
            }
        }
        if (!workerChild) {
            printf("%s", effectiveConfigText(cfg, cli.ov.configPath.empty() ? "command line" : "config file, command line overrides").c_str());
            fflush(stdout);
        }

        StatsDevice base;
        base.index = chosenDevice.index;
        base.uuid = chosenDevice.uuid;
        base.pciBus = chosenDevice.pciBus;
        base.name = chosenDevice.name;
        base.family = checkDevice(chosenDevice, compiledCc()).family;
        base.ccMajor = chosenDevice.ccMajor;
        base.ccMinor = chosenDevice.ccMinor;
        const std::string poolEndpoint = cfg.pools.empty() ? std::string() : cfg.pools[0].endpoint();
        const std::string poolPreset = cfg.pools.empty() ? std::string() : cfg.pools[0].preset;
        statsPublisher.update([&](StatsSnapshot *snap) {
            snap->version = CANARY_MINER_VERSION;
            snap->poolEndpoint = poolEndpoint;
            snap->poolPreset = poolPreset;
            snap->poolState = "connecting";
            snap->devices.assign(1, base);
            snap->fee.destinationConfigured = feeDestinationConfigured();
            snap->fee.enabled = cfg.donation;
            if (!cfg.donation) { snap->fee.state = "off"; snap->fee.note = "developer donation is off (--no-donation or donation: false)"; }
        });
        statsObserver.reset(new StatsObserver(&statsPublisher, base, poolEndpoint, poolPreset));
        opt.observer = statsObserver.get();
        if (cfg.api.enabled) {
            std::string apiError;
            if (!statsServer.start(cfg.api.bind, cfg.api.port, [&statsPublisher] { return statsToJson(statsPublisher.snapshot()); },
                                   versionToJson(CANARY_MINER_VERSION, buildArchLabel()), &apiError))
                fprintf(stderr, "stats endpoint disabled: %s\n", apiError.c_str());
        }

        ShutdownHooks hooks;
        hooks.inFlight = [&statsPublisher]() -> uint64_t {
            const StatsSnapshot s = statsPublisher.snapshot();
            return statsTotals(s).pending;
        };
        hooks.markUnknown = [&statsPublisher](uint64_t n) {
            statsPublisher.update([n](StatsSnapshot *s) {
                if (s->devices.empty()) return;
                StatsOutcomes &o = s->devices[0].outcomes;
                o.unknown = saturatingCounterAdd(o.unknown, n);
                o.pending = o.pending > n ? o.pending - n : 0;
            });
        };
        hooks.persist = [&cfg, &statsPublisher, &feeForShutdown](bool forced, uint64_t unknown, const std::string &reason) {
            // The donation state goes first: forced exits (console close, a drain timeout) never reach the fee session's finish().
            if (om::FeeSession *fee = feeForShutdown.load()) fee->flushForShutdown();
            if (cfg.stateDir.empty()) return true;
            std::string writeError;
            return writeFileAtomic((std::filesystem::path(cfg.stateDir) / "shutdown-record.json").string(),
                                   shutdownRecordJson(forced, unknown, reason, statsPublisher.snapshot()), &writeError);
        };
        hooks.close = [&statsServer]() { statsServer.stop(); return true; };
        hooks.release = [&]() {
            if (!runLoopDone.load()) return true;  // forced path: the process exits and the OS releases the device
            cudaSetDevice(deviceIndex);
            algo.reset();
            return true;
        };
        shutdownDriver.reset(new ShutdownDriver(static_cast<uint64_t>(cfg.drainSeconds) * 1000u, std::move(hooks), &g_stop, &runLoopDone,
                                                [&statsPublisher](const char *state) {
                                                    statsPublisher.update([state](StatsSnapshot *s) { s->state = state; });
                                                }, &g_closeRequested));
        shutdownDriver->start();
    }

    // H-019 D3 (live v28u): a guard stop restarts this GPU in a fresh run after 10 s, at most 3 per rolling hour.
    // Transport losses reconnect inside runMiner and never reach this budget. An operator stop is a clean exit.
    // H-022: the donation scheduler also lives in this outer loop. A donation window ends the user's runMiner at a loop top, a second runMiner
    // mines the donation destination, then the user run resumes; none of that touches the D3 budget.
    om::GuardRestartBudget guardBudget;
    om::FeeLoopDeps feeDeps;
    feeDeps.nowMs = [] { return steadyNowMs(); };
    feeDeps.run = [&](const RunOptions &o) {
        return runMiner(algo.get(), o, prop.name, prop.totalGlobalMem / 1e9, arch, &g_stop, gpuUuid.c_str(), static_cast<unsigned>(deviceIndex));
    };
    feeDeps.stopped = [] { return g_stop != 0; };
    feeDeps.sleepMs = [](uint64_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); };
    feeDeps.log = [](const std::string &line) { fprintf(stderr, "%s\n", line.c_str()); };
    std::unique_ptr<FeeStatsObserver> feeObserver;
    std::unique_ptr<om::FeeRandom> feeRandom;
    std::unique_ptr<om::FeeSession> feeSession;
    if (plainRun && donationActive(cfg)) {
        feeObserver.reset(new FeeStatsObserver(&statsPublisher));
        feeDeps.feeObserver = feeObserver.get();
        feeDeps.feeWindowBoundary = [&](bool opening) { feeObserver->boundary(opening); };
        feeDeps.userRunSuspended = [&] { if (statsObserver) statsObserver->foldRun(); };
        feeDeps.publish = [&](const om::FeeStatus &f) {
            statsPublisher.update([&](StatsSnapshot *snap) {
                snap->fee.state = f.windowActive ? "donation" : "user";
                snap->fee.windowActive = f.windowActive;
                if (!f.windowActive) snap->fee.transport = {};
                snap->fee.cycle = f.cycle;
                snap->fee.userSeconds = f.userMs / 1000;
                snap->fee.feeSeconds = f.feeMs / 1000;
                snap->fee.debtSeconds = f.debtMs / 1000;
                snap->fee.poolFailures = f.poolFailures;
                snap->fee.windowsCompleted = f.windowsCompleted;
                snap->fee.pool = poolTlsPolicy.donationTls
                    ? std::string(DonationTlsRoute::host()) + ":" + std::to_string(poolTlsPolicy.donationTls->port())
                    : feePoolEndpoint();
                snap->fee.login = "developer";  // H-031 Amendment 2: the donation account is never presented
                snap->fee.note = "developer donation: 1% (99:1 per 100 productive minutes)";
            });
        };
        feeRandom.reset(new om::SystemFeeRandom());
        feeSession.reset(new om::FeeSession(om::productFeePolicy(), feeRandom.get(),
                                            om::FeeStateFile(!cfg.log.dir.empty() ? cfg.log.dir : cfg.stateDir), feeDestination(), feeDeps, poolTlsPolicy.donationTls));
        feeSession->load();
        feeForShutdown.store(feeSession.get());
        fprintf(stderr, "donation-policy: %s\n", feePolicyBuildLabel());
        fprintf(stderr, "developer donation: 1%% (99:1 per 100 productive minutes), mined to the developer's pool; disable with --no-donation\n");
    } else if (plainRun) {
        fprintf(stderr, "developer donation: off\n");
    }
    int rc = om::runOuterLoop(opt, feeSession.get(), feeDeps, &guardBudget, kExitOk, kExitFaultLatched);
    bool forcedShutdown = false;
    if (shutdownDriver) {
        shutdownDriver->runLoopFinished();
        if (!shutdownDriver->machine().stopRequested()) shutdownDriver->requestStop(rc == 0 ? "run-complete" : "run-error");
        shutdownDriver->join();
        forcedShutdown = shutdownDriver->machine().forced();
        if (outputTee) outputTee->stop();
#if defined(_WIN32)
        if (g_shutdownDone) SetEvent(g_shutdownDone);  // release a console-close handler that is waiting
#endif
    }
    if (opt.pearlSustainedSeconds || opt.pearlProduction) algo.reset();
    platformShutdown();
#ifdef CANARY_PEARL_GUARD_RETIREMENT_EXPERIMENT
    if(!guardControl.close()) return 1;
#endif
    if (forcedShutdown) return kExitShutdownForced;
    return opt.pearlSustainedSeconds && g_stop ? 1 : rc;
}
