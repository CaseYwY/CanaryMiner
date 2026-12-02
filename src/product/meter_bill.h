// Explicit review and private archive of a tariff declaration and imported meter intervals.
#pragma once

#include "local_export_name.h"
#include "public_https.h"
#include "tariff_declaration.h"

#include <charconv>
#include <cstddef>
#include <csignal>
#include <cstdint>
#include <string>
#include <utility>

namespace om {

inline constexpr int64_t meterBillMaxUtcMs = 253402300799999LL;
inline constexpr std::size_t maxInvoiceBytes = 16 * 1024;

enum class RecurringMode {
    None, NextReadings, ScheduledReadings, DeclaredPlan, StageDeclaredReadings, History, ReconcileInvoices, StageDeclaredInvoice
};

struct MeterBillOptions {
    int tariffArg = 0, intervalsArg = 0, reviewCutoffArg = 0;
    int withoutMiningArg = 0, withMiningArg = 0;
    int cyclesArg = 0;
    unsigned comparisonCycles = 1;
    int archiveArg = 0, extendArg = 0, saveArg = 0, ratesArg = 0, invoiceArg = 0, prepaidArg = 0;
    int nextCycleArg = 0, previousCycleArg = 0, rollForwardArg = 0, watchArg = 0, quietWatchArg = 0;
    int recurringModeArg = 0, historyInvoicesArg = 0, watchInvoicesArg = 0, cycleEndArg = 0;
    RecurringMode recurringMode = RecurringMode::None;
    unsigned watchSeconds = 0;
    int prepareCycleArg = 0, saveTariffArg = 0, saveRegisterArg = 0;
    int declaredRatesArg = 0;
    int allowPublicRatesArg = 0, dnsServerArg = 0;
    int importPagesArg = 0, confirmImportArg = 0, saveReadingsArg = 0;
    std::string outputName, dnsServer;
    int64_t reviewCutoffUtcMs = 0, cycleEndUtcMs = 0;
    bool help = false;
};

inline bool parseMeterBillCli(int argc, const char *const *argv, int begin, MeterBillOptions *out) {
    if (!out || !argv || begin < 1 || begin > argc) return false;
    MeterBillOptions options;
    if (argc - begin == 1 && (std::string(argv[begin]) == "--help" || std::string(argv[begin]) == "-h")) {
        options.help = true;
    } else {
        const int operands = argc - begin;
        if (operands < 2 || operands > 14) return false;
        for (int i = begin; i < argc;) {
            const std::string name = argv[i];
            if (name == "--allow-public-rates" && !options.allowPublicRatesArg) {
                options.allowPublicRatesArg = i++;
                continue;
            }
            if (name == "--confirm-electricity-import" && !options.confirmImportArg) {
                options.confirmImportArg = i++;
                continue;
            }
            if (name == "--watch-quiet" && !options.quietWatchArg) {
                options.quietWatchArg = i++;
                continue;
            }
            if (name == "--with-invoices" && !options.historyInvoicesArg) {
                options.historyInvoicesArg = i++;
                continue;
            }
            if (name == "--watch-invoices" && !options.watchInvoicesArg) {
                options.watchInvoicesArg = i++;
                continue;
            }
            if (i + 1 >= argc) return false;
            const std::string value = argv[i+1];
            if (value.empty() || value.front() == '-') return false;
            if (name == "--tariff" && !options.tariffArg) options.tariffArg = i+1;
            else if (name == "--intervals" && !options.intervalsArg) options.intervalsArg = i+1;
            else if (name == "--without-mining" && !options.withoutMiningArg) options.withoutMiningArg = i+1;
            else if (name == "--with-mining" && !options.withMiningArg) options.withMiningArg = i+1;
            else if (name == "--cycles" && !options.cyclesArg) {
                const auto *end = value.data() + value.size();
                const auto parsed = std::from_chars(value.data(), end, options.comparisonCycles);
                if (value.front() < '1' || value.front() > '9' || parsed.ec != std::errc{} ||
                    parsed.ptr != end || options.comparisonCycles > maxTariffComparisonCycles) return false;
                options.cyclesArg = i+1;
            } else if (name == "--octopus-rates" && !options.ratesArg) options.ratesArg = i+1;
            else if (name == "--declared-rates" && !options.declaredRatesArg) options.declaredRatesArg = i+1;
            else if (name == "--dns-server" && !options.dnsServerArg && validPublicDnsServer(value)) {
                options.dnsServerArg = i+1;
                options.dnsServer = value;
            } else if (name == "--invoice" && !options.invoiceArg) options.invoiceArg = i+1;
            else if (name == "--prepaid" && !options.prepaidArg) options.prepaidArg = i+1;
            else if (name == "--open-review" && !options.archiveArg) options.archiveArg = i+1;
            else if (name == "--prepare-next-cycle" && !options.prepareCycleArg) options.prepareCycleArg = i+1;
            else if (name == "--next-cycle-review" && !options.nextCycleArg) options.nextCycleArg = i+1;
            else if ((name == "--next-readings-plan" || name == "--scheduled-readings-plan" ||
                      name == "--next-declared-plan" || name == "--stage-declared-readings" || name == "--cycle-history" ||
                      name == "--reconcile-invoices" || name == "--stage-declared-invoice") && !options.recurringModeArg) {
                options.recurringModeArg = i+1;
                options.recurringMode = name == "--reconcile-invoices" ? RecurringMode::ReconcileInvoices :
                    name == "--cycle-history" ? RecurringMode::History :
                    name == "--next-declared-plan" ? RecurringMode::DeclaredPlan :
                    name == "--stage-declared-readings" ? RecurringMode::StageDeclaredReadings :
                    name == "--stage-declared-invoice" ? RecurringMode::StageDeclaredInvoice :
                    name == "--scheduled-readings-plan" ? RecurringMode::ScheduledReadings :
                                                        RecurringMode::NextReadings;
            }
            else if (name == "--roll-forward" && !options.rollForwardArg) options.rollForwardArg = i+1;
            else if (name == "--watch-every-seconds" && !options.watchArg) {
                const auto *end = value.data() + value.size();
                const auto parsed = std::from_chars(value.data(), end, options.watchSeconds);
                if (value.front() < '1' || value.front() > '9' || parsed.ec != std::errc{} ||
                    parsed.ptr != end || options.watchSeconds > 86400) return false;
                options.watchArg = i+1;
            } else if (name == "--import-octopus-pages" && !options.importPagesArg) options.importPagesArg = i+1;
            else if (name == "--previous-cycle" && !options.previousCycleArg) options.previousCycleArg = i+1;
            else if (name == "--extend-review" && !options.extendArg) options.extendArg = i+1;
            else if (options.outputName.empty() &&
                     ((name == "--save-review" && localExportName(value, ".cmr")) ||
                      ((name == "--save-tariff" || name == "--save-register" || name == "--save-readings") &&
                       localExportName(value, ".json")))) {
                if (name == "--save-tariff") options.saveTariffArg = i+1;
                else if (name == "--save-register") options.saveRegisterArg = i+1;
                else if (name == "--save-readings") options.saveReadingsArg = i+1;
                else options.saveArg = i+1;
                options.outputName = value;
            } else if ((name == "--as-of-utc-ms" && !options.reviewCutoffArg) ||
                       (name == "--cycle-end-utc-ms" && !options.cycleEndArg)) {
                const bool isCutoff = name == "--as-of-utc-ms";
                auto &utcMs = isCutoff ? options.reviewCutoffUtcMs : options.cycleEndUtcMs;
                const auto *end = value.data() + value.size();
                const auto parsed = std::from_chars(value.data(), end, utcMs);
                if (value.front() < '1' || value.front() > '9' || parsed.ec != std::errc{} ||
                    parsed.ptr != end || utcMs > meterBillMaxUtcMs) return false;
                (isCutoff ? options.reviewCutoffArg : options.cycleEndArg) = i+1;
            } else return false;
            i += 2;
        }
        const bool stagingInvoice = options.recurringMode == RecurringMode::StageDeclaredInvoice;
        if (options.cycleEndArg && !stagingInvoice) return false;
        if (options.withoutMiningArg || options.withMiningArg || options.cyclesArg) {
            if ((options.ratesArg && options.cyclesArg) ||
                operands != (options.cyclesArg || options.ratesArg ? 10 : 8) || !options.tariffArg || !options.withoutMiningArg ||
                !options.withMiningArg || !options.reviewCutoffArg) return false;
            *out = std::move(options);
            return true;
        }
        if (options.declaredRatesArg &&
            ((!options.nextCycleArg && !(options.prepareCycleArg && options.saveTariffArg)) ||
             options.ratesArg || options.tariffArg || options.allowPublicRatesArg)) return false;
        if (options.importPagesArg) {
            if (operands != 7 || !options.tariffArg || !options.confirmImportArg || !options.saveReadingsArg ||
                options.quietWatchArg) return false;
            *out = std::move(options);
            return true;
        }
        if (options.saveReadingsArg || (options.confirmImportArg && !options.rollForwardArg) ||
            (options.watchArg && (!options.rollForwardArg || options.reviewCutoffArg)) ||
            ((options.quietWatchArg || options.watchInvoicesArg) && !options.watchArg) ||
            (options.historyInvoicesArg && options.recurringMode != RecurringMode::History)) return false;
        if (options.allowPublicRatesArg && ((!options.nextCycleArg && !options.rollForwardArg) ||
                                          options.archiveArg || options.prepareCycleArg ||
                                          options.tariffArg || options.ratesArg || options.reviewCutoffArg)) return false;
        if (options.dnsServerArg && !options.allowPublicRatesArg) return false;
        if (options.recurringModeArg) {
            const bool staging = options.recurringMode == RecurringMode::StageDeclaredReadings;
            const bool cutoff = (staging || stagingInvoice || options.recurringMode == RecurringMode::DeclaredPlan) &&
                                options.reviewCutoffArg;
            if ((staging && !options.intervalsArg) || (stagingInvoice && (!options.cycleEndArg || !options.invoiceArg)) ||
                operands != 2 + (options.historyInvoicesArg ? 1 : 0) + (cutoff ? 2 : 0) +
                            (staging ? 2 : 0) + (stagingInvoice ? 4 : 0)) return false;
        } else if (options.rollForwardArg) {
            if (operands != 2 + (options.reviewCutoffArg ? 2 : 0) + (options.allowPublicRatesArg ? 1 : 0) +
                                (options.dnsServerArg ? 2 : 0) + (options.confirmImportArg ? 1 : 0) +
                                (options.watchArg ? 2 : 0) + (options.quietWatchArg ? 1 : 0) +
                                (options.watchInvoicesArg ? 1 : 0)) return false;
        } else if (options.prepareCycleArg) {
            if (operands != 4 + (options.declaredRatesArg ? 2 : 0) ||
                (!options.saveTariffArg && !options.saveRegisterArg)) return false;
        } else if (options.saveTariffArg || options.saveRegisterArg) return false;
        else if (options.archiveArg) {
            if ((options.saveArg && !options.invoiceArg) ||
                operands != 2 + (options.invoiceArg ? 2 : 0) + (options.previousCycleArg ? 2 : 0) +
                                (options.saveArg ? 2 : 0)) return false;
        } else if (options.previousCycleArg) return false;
        else if (options.nextCycleArg) {
            if (options.extendArg || options.prepaidArg || !options.intervalsArg || !options.saveArg ||
                (options.tariffArg && !options.ratesArg)) return false;
        } else if (options.extendArg) {
            if (options.tariffArg || options.ratesArg || !options.intervalsArg || !options.saveArg) return false;
        } else if (!options.tariffArg || !options.intervalsArg) return false;
    }
    *out = std::move(options);
    return true;
}

struct OctopusRateCaptureSource;

int commandMeterBill(const MeterBillOptions &options, int argc, const char *const *argv,
                     const volatile sig_atomic_t *stop, const OctopusRateCaptureSource *publicRates = nullptr);

}  // namespace om
