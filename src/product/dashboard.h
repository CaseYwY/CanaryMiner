// Live dashboard for the supervisor (H-032, presentation H-033): a pure renderer (any width and height, testable without a
// terminal) plus the small terminal helpers it needs (TTY size, colour level, ANSI on Windows, a key reader with arrows).
//
// Theme "canary in a coal mine" (H-033 amendment): the structure is dark grey, one canary yellow marks what matters, and every
// state also has its text label, so colour is never the only signal. Nothing forces a background colour.
//
// Nothing here reads the wallet or the donation account: the model only carries what the supervisor aggregates from the
// workers' stats endpoints and NVML, and the worker name the user passed.

#pragma once

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include <algorithm>
#include <initializer_list>
#include <optional>
#include <string>
#include <vector>

#include "../core/platform.h"  // winsock2.h must come before windows.h
#include "stats.h"
#include "pool_transport_display.h"
#include "terminal_keys.h"
#include "terminal_style.h"
#include "ui_preferences.h"
#include "financial_view.h"
#include "market_view.h"
#include "native_dashboard_labels.h"
#include "energy_view.h"
#include "accepted_history_view.h"

#if defined(_WIN32)
#include <io.h>
#include <windows.h>
#else
#include <cerrno>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#endif

namespace om {

enum class DashPage { Main, Details, Log };

struct DashGpu {
    int index = 0;
    std::string name;     // as the driver names it, e.g. "NVIDIA GeForce RTX 5080"
    std::string state = "Connecting";  // Mining | Connecting | Donation | Restarting | Stopped | Error
    std::string detail;   // the worker's last status or error (shown on the Details page)
    std::string pciBus;
    std::string poolState = "-";
    StatsPoolTransport poolTransport;
    unsigned restarts = 0;
    double rate = 0;      // T MAC/s, last report interval (shown as TH/s)
    double rateAvg = 0;   // T MAC/s, since start
    double powerW = -1;   // negative = not available
    int tempC = -1;
    int fanPct = -1;
    unsigned coreMhz = 0, memMhz = 0;  // 0 = not available
    double sampleAgeS = -1;            // seconds since the last stats sample; negative = never sampled
    StatsOutcomes outcomes;
    bool donationWindowActive = false;
    StatsPoolTransport donationTransport;
};

struct DashEvent {
    std::string utc;  // HH:MM:SS, UTC
    std::string text;
};

enum class DashLogSeverity { Unclassified, Info, Warning, Error };
struct DashLogEntry {
    std::string text, utc, isoUtc;
    DashLogSeverity severity = DashLogSeverity::Unclassified;
};

struct DashModel {
    std::string version, poolEndpoint, worker;
    StatsPoolTransport poolTransport;
    std::string connection = "Connecting";  // Authorized | Connecting | Error | Stopped
    uint64_t sessionSeconds = 0;
    std::vector<DashGpu> gpus;
    StatsOutcomes donation;  // all donation shares, summed over the workers
    bool donationOn = true;
    std::vector<DashEvent> events;  // oldest first
    std::vector<std::string> log;   // redacted worker output, oldest first ([L])
    std::vector<DashLogEntry> logEntries;  // structured provenance when available; raw output is unclassified
    FinancialView finances;
    PublicMarketView publicMarket;
    PublicMarketView publicReward;
    EnergyView energy;
    AcceptedHistoryView history;
    bool forceResumeActive = false;      // memory-only user override is currently overriding a known pause
    bool forceResumeAvailable = false;   // a known game/economic pause can be overridden with [R]
    bool donationWindowActive = false;
    StatsPoolTransport donationTransport;
};

/** What the terminal shows: the page, the scroll position, and the terminal size and colour. */
struct DashView {
    DashPage page = DashPage::Main;
    int scroll = 0;           // rows from the top of the page; the renderer clamps it
    int columns = 80;
    int rows = 0;             // 0 = no limit
    ColorLevel color = ColorLevel::None;
    bool showEvents = true;
    bool hideWorker = false;
    UiPreferences options;
    bool logFrozen = false, logScrollHeld = false;
    std::vector<DashLogEntry> frozenLog;
    int localizedPageRows = 0, localizedPreviousRows = 0;
};

inline std::string utcIsoClock(time_t t);

namespace dash_detail {

inline std::string clip(const std::string &s, size_t w) { return s.size() > w ? s.substr(0, w) : s; }
inline std::string padRight(const std::string &s, size_t w) { return s.size() >= w ? clip(s, w) : s + std::string(w - s.size(), ' '); }
inline std::string padLeft(const std::string &s, size_t w) { return s.size() >= w ? clip(s, w) : std::string(w - s.size(), ' ') + s; }
inline std::string fixed(double v, int decimals) {
    char b[48];
    snprintf(b, sizeof(b), "%.*f", decimals, v);
    return b;
}
inline std::string hms(uint64_t seconds) {
    char b[32];
    snprintf(b, sizeof(b), "%02llu:%02llu:%02llu", static_cast<unsigned long long>(seconds / 3600),
             static_cast<unsigned long long>((seconds / 60) % 60), static_cast<unsigned long long>(seconds % 60));
    return b;
}
/** 4122 -> "4,122". */
inline std::string commas(uint64_t v) {
    const std::string d = std::to_string(v);
    std::string out;
    const size_t n = d.size();
    for (size_t i = 0; i < n; ++i) {
        if (i && (n - i) % 3 == 0) out += ',';
        out += d[i];
    }
    return out;
}
/** "NVIDIA GeForce RTX 5080" -> "RTX 5080": the vendor words add nothing on a single-vendor rig. */
inline std::string shortName(const std::string &name) {
    static const char *kPrefixes[] = {"NVIDIA GeForce ", "NVIDIA "};
    for (const char *p : kPrefixes) {
        const std::string prefix = p;
        if (name.compare(0, prefix.size(), prefix) == 0) return name.substr(prefix.size());
    }
    return name;
}
inline bool contains(const std::string &s, const char *part) { return s.find(part) != std::string::npos; }

/** Tone of a GPU state: Mining = the bird is singing; Error and Stopped are red; the text always says the state too. */
inline Tone stateTone(const std::string &state) {
    if (state == "Mining") return Tone::Green;  // as in the private viewer
    if (state == "Donation") return Tone::Donation;
    if (state == "Connecting" || state == "Restarting") return Tone::Amber;
    if (state == "Error" || state == "Stopped") return Tone::Red;
    return Tone::Dark;
}
/** Tone of the connection line. */
inline Tone connectionTone(const std::string &connection) {
    if (connection == "Authorized") return Tone::Green;
    if (connection == "Connecting") return Tone::Amber;
    return Tone::Red;
}
/** The bird mark: yellow while every GPU mines, red when any GPU is in Error. */
inline Tone birdTone(const DashModel &m) {
    bool anyError = false, allMining = !m.gpus.empty();
    for (const DashGpu &g : m.gpus) {
        anyError = anyError || g.state == "Error";
        allMining = allMining && g.state == "Mining";
    }
    return anyError ? Tone::Red : allMining ? Tone::Canary : Tone::Amber;
}
/** Tone of one event line: accepted shares are canary, donation windows soft yellow-white, restarts and reconnects amber. */
inline Tone eventTone(const std::string &text) {
    if (contains(text, "budget spent") || contains(text, "error") || contains(text, "Error") || contains(text, "deadline") ||
        contains(text, "by force"))
        return Tone::Red;
    if (contains(text, "accepted +")) return Tone::Green;
    if (contains(text, "donation")) return Tone::Donation;
    if (contains(text, "lost") || contains(text, "restart") || contains(text, "reconnect")) return Tone::Amber;
    return Tone::Plain;
}

/** One piece of a line, with the tone it is painted in. */
struct Seg {
    std::string text;
    Tone tone = Tone::Plain;
    bool atomic = false;
};
using Line = std::vector<Seg>;

inline Line one(const std::string &text, Tone tone = Tone::Plain) { return Line{Seg{text, tone}}; }

/** The first `w` characters of a line. */
inline Line fitLine(const Line &in, size_t w) {
    Line out;
    size_t used = 0;
    for (const Seg &s : in) {
        if (used >= w) break;
        const size_t take = std::min(s.text.size(), w - used);
        out.push_back(Seg{s.text.substr(0, take), s.tone});
        used += take;
    }
    return out;
}

/** Word wrap at `w` characters; a word longer than the width is split. */
inline std::vector<std::string> wrapText(const std::string &text, size_t w) {
    std::vector<std::string> out;
    std::string cur;
    size_t i = 0;
    while (i <= text.size()) {
        size_t j = text.find(' ', i);
        if (j == std::string::npos) j = text.size();
        std::string word = text.substr(i, j - i);
        i = j + 1;
        while (word.size() > w) {
            if (!cur.empty()) {
                out.push_back(cur);
                cur.clear();
            }
            out.push_back(word.substr(0, w));
            word = word.substr(w);
        }
        if (cur.empty()) {
            cur = word;
        } else if (cur.size() + 1 + word.size() <= w) {
            cur += " " + word;
        } else {
            out.push_back(cur);
            cur = word;
        }
    }
    if (!cur.empty() || out.empty()) out.push_back(cur);
    return out;
}

/** A table cell: padded to its width, right-aligned for numbers. */
inline Seg cell(const std::string &text, size_t w, bool right, Tone tone) {
    return Seg{right ? padLeft(text, w) : padRight(text, w), tone};
}
/** Zero is idle: it is drawn dark so the live numbers stand out. */
inline Tone countTone(uint64_t v, Tone live) { return v ? live : Tone::Plain; }

inline std::string paintLine(const Line &line, ColorLevel level) {
    std::string out;
    for (const Seg &s : line) out += paint(s.text, s.tone, level);
    return out;
}

inline void section(std::vector<Line> &out, const std::string &title, size_t w) {
    out.push_back(one(title, Tone::Canary));
    out.push_back(one(std::string(w - 1, '-'), Tone::Rule));  // one column short: the cursor never wraps at the edge
}

/** The title line: the bird mark, then the version and the worker. */
inline Line titleLine(const DashModel &m, bool chinese = false) {
    if (chinese) return Line{Seg{"(o> ", birdTone(m)}, Seg{"CanaryMiner ", Tone::Canary},
        Seg{m.version, Tone::Canary, true}, Seg{"  -  ", Tone::Canary}, Seg{m.worker, Tone::Canary, true}};
    return Line{Seg{"(o> ", birdTone(m)}, Seg{"CanaryMiner " + m.version + "  -  " + m.worker, Tone::Canary}};
}

inline std::vector<std::string> dashboardWords(const std::string &text, size_t width, bool chinese) {
    if (chinese) return {text}; // ICU wraps the entire styled logical row.
    return wrapText(text, width);
}

inline void appendDonationTransport(std::vector<Line> &out, const StatsPoolTransport &transport,
                                    size_t width, const std::string &indent, bool showError, bool chinese = false) {
    const auto now = poolTransportNowMs();
    for (const auto &line : dashboardWords(indent + dashboardTransportText(chinese, transport, now, true), width, chinese))
        out.push_back(one(line, poolTransportTone(transport, now)));
    const auto error = dashboardTransportErrorText(chinese, transport, now, true);
    if (showError && !error.empty())
        for (const auto &line : dashboardWords(indent + error, width, chinese)) out.push_back(one(line, Tone::Amber));
}

/** Main page: header, HARDWARE, SESSION SHARES, RECENT EVENTS. Widths: 80 drops Submitted and Retired; 100 and wider is full. */
inline std::vector<Line> mainPage(const DashModel &m, size_t w, bool showEvents = true, bool showDonationLink = false,
                                  bool chinese = false) {
    const auto label = [chinese](DashLabel key) { return std::string(dashboardLabel(chinese, key)); };
    const auto wrap = [w,chinese](const std::string &text) { return dashboardWords(text, w, chinese); };
    const bool wide = w >= 100, full = w >= 79;
    std::vector<Line> out;
    double rate = 0, avg = 0, power = 0;
    bool havePower = false;
    for (const DashGpu &g : m.gpus) {
        rate += g.rate;
        avg += g.rateAvg;
        if (g.powerW >= 0) {
            power += g.powerW;
            havePower = true;
        }
    }
    out.push_back(titleLine(m, chinese));
    const auto intro = label(DashLabel::Mining) + " | PRL | " + label(DashLabel::Pool) + " ";
    const auto endpoint = m.poolEndpoint.empty() ? label(DashLabel::None) : m.poolEndpoint;
    const auto workerLabel = " | " + label(DashLabel::Worker) + " ";
    if (chinese) {
        out.push_back(Line{Seg{intro}, Seg{endpoint, Tone::Plain, true}, Seg{workerLabel}, Seg{m.worker, Tone::Plain, true}});
    } else {
        out.push_back(one(intro + endpoint + workerLabel + m.worker));
    }
    // The whole connection line takes the connection's tone, as in the private viewer.
    out.push_back(one(label(DashLabel::Connection) + " " + dashboardState(chinese, m.connection) +
        " | " + label(DashLabel::MiningSession) + " " + hms(m.sessionSeconds), connectionTone(m.connection)));
    for (const auto &line : wrap(dashboardTransportText(chinese, m.poolTransport, poolTransportNowMs())))
        out.push_back(one(line, poolTransportTone(m.poolTransport)));
    const auto transportError = dashboardTransportErrorText(chinese, m.poolTransport, poolTransportNowMs());
    if (!transportError.empty()) for (const auto &line : wrap(transportError)) out.push_back(one(line, Tone::Amber));
    if (m.donationWindowActive) appendDonationTransport(out, m.donationTransport, w, {}, true, chinese);
    if (m.forceResumeActive)
        out.push_back(Line{Seg{label(DashLabel::ForceResumeOn), Tone::Red},
                           Seg{"  " + label(DashLabel::ForceResumeHelp), Tone::Plain}});
    else if (m.forceResumeAvailable)
        out.push_back(Line{Seg{label(DashLabel::Paused), Tone::Amber}, Seg{"  [R] " + label(DashLabel::ForceResume), Tone::Plain}});
    out.push_back(Line{Seg{label(DashLabel::Current) + " ", Tone::Plain}, Seg{fixed(rate, 2) + " TH/s", Tone::Canary},
                       Seg{"    " + label(DashLabel::SessionAverage) + " ", Tone::Plain}, Seg{fixed(avg, 2) + " TH/s", Tone::Canary},
                       Seg{"    " + label(DashLabel::GpuPower) + " ", Tone::Plain},
                       Seg{havePower ? fixed(power, 0) + " W" : label(DashLabel::PowerUnavailable), havePower ? Tone::Plain : Tone::Dark}});
    // The first minutes include connecting and kernel warm-up: say so instead of letting a low average alarm anyone.
    out.push_back(m.sessionSeconds < 300 ? one(label(DashLabel::Warmup), Tone::Dark) : one(""));

    // HARDWARE: fixed-width columns; the state is last, so its colour never shifts a column.
    section(out, label(DashLabel::Hardware), w);
    if (!chinese) {
        Line head{Seg{padRight("GPU", 14), Tone::Plain}, Seg{padLeft("Current TH/s", 12), Tone::Plain},
                  Seg{padLeft("Power", 9), Tone::Plain}, Seg{padLeft("Temp", 7), Tone::Plain}, Seg{padLeft("Fan", 6), Tone::Plain}};
        if (full) {
            head.push_back(Seg{padLeft("Core MHz", 10), Tone::Plain});
            head.push_back(Seg{padLeft("Mem MHz", 10), Tone::Plain});
        }
        head.push_back(Seg{"  State", Tone::Plain});
        out.push_back(head);
    }
    for (const DashGpu &g : m.gpus) {
        const std::string device = shortName(g.name) + " #" + std::to_string(g.index);
        if (chinese) {
            out.push_back(one(device, Tone::Canary));
            out.push_back(one("  " + label(DashLabel::CurrentThs) + " " + fixed(g.rate, 2) +
                " | " + label(DashLabel::Power) + " " + (g.powerW >= 0 ? fixed(g.powerW, 1) + " W" : "-") +
                " | " + label(DashLabel::Temperature) + " " + (g.tempC >= 0 ? std::to_string(g.tempC) + " C" : "-") +
                " | " + label(DashLabel::Fan) + " " + (g.fanPct >= 0 ? std::to_string(g.fanPct) + "%" : "-")));
            out.push_back(Line{Seg{"  " + label(DashLabel::CoreMhz) + " " + (g.coreMhz ? commas(g.coreMhz) : "-") +
                " | " + label(DashLabel::MemoryMhz) + " " + (g.memMhz ? commas(g.memMhz) : "-") +
                " | " + label(DashLabel::State) + " ", Tone::Plain}, Seg{dashboardState(true, g.state), stateTone(g.state)}});
            continue;
        }
        Line row{cell(device, 14, false, Tone::Plain),
                 cell(fixed(g.rate, 2), 12, true, g.rate > 0 ? Tone::Canary : Tone::Dark),
                 cell(g.powerW >= 0 ? fixed(g.powerW, 1) + " W" : std::string("-"), 9, true, g.powerW >= 0 ? Tone::Plain : Tone::Dark),
                 cell(g.tempC >= 0 ? std::to_string(g.tempC) + " C" : std::string("-"), 7, true, g.tempC >= 0 ? Tone::Plain : Tone::Dark),
                 cell(g.fanPct >= 0 ? std::to_string(g.fanPct) + "%" : std::string("-"), 6, true, g.fanPct >= 0 ? Tone::Plain : Tone::Dark)};
        if (full) {
            row.push_back(cell(g.coreMhz ? commas(g.coreMhz) : std::string("-"), 10, true, g.coreMhz ? Tone::Plain : Tone::Dark));
            row.push_back(cell(g.memMhz ? commas(g.memMhz) : std::string("-"), 10, true, g.memMhz ? Tone::Plain : Tone::Dark));
        }
        row.push_back(Seg{"  ", Tone::Plain});
        row.push_back(Seg{g.state, stateTone(g.state)});
        out.push_back(row);
    }
    out.push_back(one(""));

    if (m.history.enabled) {
        section(out, label(DashLabel::AcceptedHistory), w);
        const auto &h = m.history;
        if (!h.ready) {
            for (const auto &part : wrap("N/A: " + (h.error.empty() ? label(DashLabel::LoadingHistory) : h.error)))
                out.push_back(one(part, Tone::Amber));
        } else {
            const std::string history = "24h " + (h.clockAdjusted ? std::string("N/A") : commas(h.day)) +
                " | 7d " + (h.clockAdjusted ? std::string("N/A") : commas(h.week)) +
                " | 30d " + (h.clockAdjusted ? std::string("N/A") : commas(h.month)) + " | " + label(DashLabel::AllLocal) + " " + commas(h.all);
            for (const auto &part : wrap(history)) out.push_back(one(part, Tone::Canary));
            for (const auto &part : wrap(label(DashLabel::CollectedSince) + " " + utcIsoClock(static_cast<time_t>(h.startedUtc)) +
                    label(DashLabel::HistoryResolution))) out.push_back(one(part, Tone::Plain));
            out.push_back(one(label(DashLabel::AsOf) + " " + utcIsoClock(static_cast<time_t>(h.asOfUtc)), Tone::Dark));
            if (h.asOfUtc < h.startedUtc || h.asOfUtc - h.startedUtc < 30 * 86400 || h.gaps || h.clockAdjusted)
                for (const auto &part : wrap(label(DashLabel::CoveragePartial) + (h.gaps ? label(DashLabel::RecoveryGap) : "") +
                        (h.clockAdjusted ? label(DashLabel::ClockAdjusted) : ""))) out.push_back(one(part, Tone::Amber));
            if (h.gapFromUtc)
                for (const auto &part : wrap(label(DashLabel::UncertainInterval) + " " + utcIsoClock(static_cast<time_t>(h.gapFromUtc)) +
                        " " + label(DashLabel::To) + " " + utcIsoClock(static_cast<time_t>(h.gapToUtc)))) out.push_back(one(part, Tone::Amber));
        }
        out.push_back(one(""));
    }

    for (const auto *source : {&m.publicMarket, &m.publicReward}) {
        if (!source->enabled) continue;
        section(out, dashboardMarketHeading(chinese, source->heading), w);
        for (const auto &line : source->lines)
            for (const auto &part : wrap(line)) out.push_back(one(part));
        out.push_back(one(""));
    }

    if (m.energy.enabled) {
        section(out, label(DashLabel::Energy), w);
        for (const auto &line : m.energy.lines) for (const auto &part : wrap(line)) out.push_back(one(part));
        out.push_back(one(""));
    }

    if (m.finances.enabled) {
        section(out, label(DashLabel::Financial), w);
        for (const auto &line : financialViewLines(m.finances))
            for (const auto &part : wrap(line)) out.push_back(one(part));
        out.push_back(one(""));
    }

    // SESSION SHARES: per GPU, a TOTAL, then the donation (kept apart from the shares).
    section(out, label(DashLabel::SessionShares), w);
    auto shareHead = [&]() {
        Line head{cell("GPU", 14, false, Tone::Plain)};
        if (wide) head.push_back(cell("Submitted", 11, true, Tone::Plain));
        head.push_back(cell("Accepted", 10, true, Tone::Plain));
        if (wide) head.push_back(cell("Retired", 9, true, Tone::Plain));
        head.push_back(cell("Stale local/pool", 17, true, Tone::Plain));
        head.push_back(cell("Rejected", 10, true, Tone::Plain));
        head.push_back(cell("Invalid", 9, true, Tone::Plain));
        head.push_back(cell("Pending", 9, true, Tone::Plain));
        return head;
    };
    auto appendShareRow = [&](const std::string &device, Tone labelTone, const StatsOutcomes &o) {
        if (chinese) {
            out.push_back(one(device, labelTone));
            out.push_back(Line{Seg{"  " + label(DashLabel::Submitted) + " " + commas(o.submitted) + " | " +
                label(DashLabel::Accepted) + " ", Tone::Plain}, Seg{commas(o.accepted), countTone(o.accepted, Tone::Canary)},
                Seg{" | " + label(DashLabel::Retired) + " " + commas(o.guardRetired) + " | " +
                    label(DashLabel::Stale) + " " + commas(o.localStale) + "/" + commas(o.stale), Tone::Plain}});
            out.push_back(one("  " + label(DashLabel::Rejected) + " " + commas(o.rejected) + " | " +
                label(DashLabel::Invalid) + " " + commas(o.hostInvalid) + " | " + label(DashLabel::Pending) + " " + commas(o.pending)));
            return;
        }
        Line row{cell(device, 14, false, labelTone)};
        if (wide) row.push_back(cell(commas(o.submitted), 11, true, countTone(o.submitted, Tone::Plain)));
        row.push_back(cell(commas(o.accepted), 10, true, countTone(o.accepted, Tone::Canary)));
        if (wide) row.push_back(cell(commas(o.guardRetired), 9, true, countTone(o.guardRetired, Tone::Plain)));
        row.push_back(cell(commas(o.localStale) + "/" + commas(o.stale), 17, true, countTone(o.localStale + o.stale, Tone::Plain)));
        row.push_back(cell(commas(o.rejected), 10, true, countTone(o.rejected, Tone::Plain)));
        row.push_back(cell(commas(o.hostInvalid), 9, true, countTone(o.hostInvalid, Tone::Plain)));
        row.push_back(cell(commas(o.pending), 9, true, countTone(o.pending, Tone::Plain)));
        out.push_back(std::move(row));
    };
    if (!chinese) out.push_back(shareHead());
    StatsOutcomes total;
    for (const DashGpu &g : m.gpus) {
        const StatsOutcomes &o = g.outcomes;
        total.submitted += o.submitted;
        total.accepted += o.accepted;
        total.guardRetired += o.guardRetired;
        total.localStale += o.localStale;
        total.stale += o.stale;
        total.rejected += o.rejected;
        total.hostInvalid += o.hostInvalid;
        total.pending += o.pending;
        appendShareRow(shortName(g.name) + " #" + std::to_string(g.index), Tone::Plain, o);
    }
    appendShareRow(label(DashLabel::Total), Tone::Plain, total);
    appendShareRow(label(m.donationOn ? DashLabel::Donation : DashLabel::DonationOff), Tone::Donation, m.donation);
    for (const std::string &line : wrap(label(DashLabel::ShareFootnote)))
        out.push_back(one(line, Tone::Dark));
    if (showDonationLink) {
        out.push_back(one(label(DashLabel::DeveloperDonation), Tone::Donation));
        out.push_back(one("https://github.com/CaseYwY/CanaryMiner#developer-donation"));
    }
    out.push_back(one(""));

    if (showEvents) {
        section(out, label(DashLabel::RecentEvents), w);
        if (m.events.empty()) out.push_back(one(label(DashLabel::NoneYet), Tone::Dark));
        for (const DashEvent &e : m.events) out.push_back(Line{Seg{e.utc, Tone::Dark}, Seg{"  ", Tone::Plain}, Seg{e.text, eventTone(e.text)}});
    }
    return out;
}

/** Details page: per GPU, the PCI bus, pool state, restarts and last error. */
inline std::vector<Line> detailsPage(const DashModel &m, size_t w, const UiPreferences &options = UiPreferences{},
                                     bool chinese = false) {
    const auto label = [chinese](DashLabel key) { return std::string(dashboardLabel(chinese, key)); };
    std::vector<Line> out;
    section(out, label(DashLabel::Details), w);
    if (m.gpus.empty()) out.push_back(one(label(DashLabel::NoGpus), Tone::Dark));
    for (const DashGpu &g : m.gpus) {
        if (options.detailsIdentity && chinese) {
            out.push_back(Line{Seg{shortName(g.name) + " #" + std::to_string(g.index), Tone::Canary, true},
                Seg{"  pci ", Tone::Dark}, Seg{g.pciBus.empty() ? "-" : g.pciBus, Tone::Dark, true}});
        } else if (options.detailsIdentity)
            out.push_back(Line{Seg{shortName(g.name) + " #" + std::to_string(g.index), Tone::Canary},
                               Seg{"  pci " + (g.pciBus.empty() ? std::string("-") : g.pciBus), Tone::Dark}});
        else out.push_back(one("GPU " + std::to_string(g.index), Tone::Canary));
        Line state{Seg{"  " + label(DashLabel::State) + " ", Tone::Plain}, Seg{dashboardState(chinese, g.state), stateTone(g.state)}};
        if (options.detailsPool) state.push_back({"  " + label(DashLabel::Pool) + " " + dashboardPoolState(chinese, g.poolState), Tone::Plain});
        if (options.detailsRestarts) state.push_back({"  " + label(DashLabel::Restarts) + " " + std::to_string(g.restarts), Tone::Plain});
        out.push_back(state);
        if (options.detailsPool) for (const auto &line : dashboardWords("  " +
                dashboardTransportText(chinese, g.poolTransport, poolTransportNowMs()), w, chinese))
            out.push_back(one(line,poolTransportTone(g.poolTransport)));
        const auto transportError = dashboardTransportErrorText(chinese, g.poolTransport, poolTransportNowMs());
        if (options.detailsErrors && !transportError.empty())
            for (const auto &line : dashboardWords("  " + transportError, w, chinese)) out.push_back(one(line, Tone::Amber));
        if (options.detailsPool && g.donationWindowActive)
            appendDonationTransport(out, g.donationTransport, w, "  ", options.detailsErrors, chinese);
        const bool faulty = g.state == "Error" || g.state == "Restarting";
        if (options.detailsErrors)
            out.push_back(one("  " + label(DashLabel::LastError) + " " + (faulty && !g.detail.empty() ? g.detail : label(DashLabel::None)),
                faulty ? Tone::Amber : Tone::Dark));
        out.push_back(one(""));
    }
    return out;
}

/** Log page: the redacted worker output, newest last. */
inline std::vector<Line> logPage(const std::vector<DashLogEntry> &entries, size_t w, const UiPreferences &options,
                                 bool chinese = false) {
    const auto label = [chinese](DashLabel key) { return std::string(dashboardLabel(chinese, key)); };
    std::vector<Line> out;
    section(out, label(DashLabel::WorkerOutput), w);
    std::vector<const DashLogEntry *> selected;
    for (const auto &entry : entries) {
        const bool unknown = entry.severity == DashLogSeverity::Unclassified;
        const bool matches = options.logSeverity == 0 || (options.logSeverity == 1 && entry.severity >= DashLogSeverity::Warning) ||
                             (options.logSeverity == 2 && entry.severity == DashLogSeverity::Error);
        if (unknown ? options.logUnclassified : matches) selected.push_back(&entry);
    }
    if (selected.empty()) out.push_back(one(label(entries.empty() ? DashLabel::NoneYet : DashLabel::NoMatchingEntries), Tone::Dark));
    const size_t from = selected.size() > options.logRows ? selected.size() - options.logRows : 0;
    for (size_t i = from; i < selected.size(); ++i) {
        const auto &entry = *selected[i];
        const auto &time = options.logIsoTime ? entry.isoUtc : entry.utc;
        const std::string prefix = options.logTimestamps ? "[" + (time.empty() ? label(DashLabel::TimeUnavailable) : time) + "] " : "";
        const Tone tone = entry.severity == DashLogSeverity::Error ? Tone::Red : entry.severity == DashLogSeverity::Warning ? Tone::Amber : Tone::Plain;
        if (chinese) out.push_back(Line{Seg{prefix, tone, true}, Seg{entry.text, tone}});
        else for (const std::string &part : wrapText(prefix + entry.text, w)) out.push_back(one(part, tone));
    }
    return out;
}

}  // namespace dash_detail

/** One UTC wall-clock time as HH:MM:SS. */
inline std::string utcClock(time_t t) {
    struct tm g {};
#if defined(_WIN32)
    gmtime_s(&g, &t);
#else
    gmtime_r(&t, &g);
#endif
    char b[16];
    snprintf(b, sizeof(b), "%02d:%02d:%02d", g.tm_hour, g.tm_min, g.tm_sec);
    return b;
}

inline std::string utcIsoClock(time_t t) {
    struct tm g {};
#if defined(_WIN32)
    if (gmtime_s(&g, &t) != 0) return "[invalid UTC]";
#else
    if (!gmtime_r(&t, &g)) return "[invalid UTC]";
#endif
    char b[32];
    strftime(b, sizeof(b), "%Y-%m-%dT%H:%M:%SZ", &g);
    return b;
}

namespace dash_detail {

inline DashModel dashboardModelForView(const DashModel &input, DashView &view) {
    DashModel m = input;
    if (view.hideWorker) m.worker = "[hidden]";
    if ((view.page == DashPage::Details && !view.options.detailsEnabled) || (view.page == DashPage::Log && !view.options.logEnabled)) {
        view.page = DashPage::Main;
        view.scroll = 0;
    }
    if (m.logEntries.empty()) for (const auto &text : m.log) m.logEntries.push_back({text, "", "", DashLogSeverity::Unclassified});
    if (view.page != DashPage::Log || view.options.logFollow) {
        view.logFrozen = false;
        view.frozenLog.clear();
    } else if (!view.logFrozen) {
        view.frozenLog = m.logEntries;
        view.logFrozen = true;
    }
    return m;
}

inline std::size_t dashboardFirstRow(DashView &view, std::size_t count, std::size_t budget) {
    const auto maxScroll = static_cast<int>(count > budget ? count - budget : 0);
    if (view.page == DashPage::Log && view.options.logFollow && !view.logScrollHeld) view.scroll = maxScroll;
    view.scroll = std::clamp(view.scroll, 0, maxScroll);
    return static_cast<std::size_t>(view.scroll);
}

} // namespace dash_detail

/**
 * Full-screen frame for `view`. The page scrolls inside the terminal rows; the row counter, the data age and the key list stay
 * at the bottom, and the title closes the frame. `view.scroll` is clamped to the page. Colour follows `view.color`.
 */
inline std::string renderDashboard(const DashModel &input, DashView &view) {
    using namespace dash_detail;
    view.localizedPageRows = 0;
    view.localizedPreviousRows = 0;
    const DashModel m = dashboardModelForView(input, view);
    const size_t W = static_cast<size_t>(view.columns < 60 ? 60 : view.columns);
    const std::vector<Line> body = view.page == DashPage::Details ? detailsPage(m, W, view.options)
                                   : view.page == DashPage::Log    ? logPage(view.logFrozen ? view.frozenLog : m.logEntries, W, view.options)
                                                                    : mainPage(m, W, view.showEvents, view.options.showDonationLink);

    double age = -1;
    for (const DashGpu &g : m.gpus) age = std::max(age, g.sampleAgeS);
    const std::string forceKey = m.forceResumeActive ? " [R] Cancel force resume"
                                 : m.forceResumeAvailable ? " [R] Force resume" : "";
    const std::string dataLine = std::string("Data age ") + (age < 0 ? std::string("N/A") : fixed(age, 1) + "s") +
        " | Current: 10s | Average: mining session |" + (view.options.detailsEnabled ? " [D] Details" : "") +
        (view.options.logEnabled ? " [L] Log" : "") + forceKey + " [M] Main [Q] Quit [S] Settings" +
        (view.page == DashPage::Log ? std::string(" | ") + (view.logFrozen ? "Frozen" : view.logScrollHeld ? "Scroll held [F] Follow" : "Following") : "");
    const std::vector<std::string> dataRows = wrapText(dataLine, W);

    // Footer = row counter + data rows; the title is the last line. The page gets what is left of the rows (one spare row
    // keeps the cursor from scrolling the console).
    const size_t n = body.size();
    const long extra = static_cast<long>(1 + dataRows.size() + 1);
    size_t budget = n;
    if (view.rows > 0) budget = static_cast<size_t>(std::max<long>(1, static_cast<long>(view.rows) - 1 - extra));
    const size_t from = dashboardFirstRow(view, n, budget);
    const size_t to = std::min(n, from + budget);

    std::string out;
    for (size_t i = from; i < to; ++i) out += paintLine(fitLine(body[i], W), view.color) + "\n";
    const std::string rowsLine = "Rows " + std::to_string(n ? from + 1 : 0) + "-" + std::to_string(to) + "/" + std::to_string(n) +
                                 " | Up/Down or PgUp/PgDn scroll";
    out += paint(clip(rowsLine, W), Tone::Dark, view.color) + "\n";
    for (const std::string &row : dataRows) out += paint(clip(row, W), Tone::Dark, view.color) + "\n";
    out += paintLine(fitLine(titleLine(m), W), view.color);
    return out;
}

/** Applies one key to the view. False when the key means nothing here (Q is the caller's: it stops the run). */
inline bool handleDashKey(DashView &view, int key) {
    using namespace dash_detail;
    const int page = view.localizedPageRows > 0 ? view.localizedPageRows
        : view.rows > 0 ? std::max(1, view.rows - 6) : 10;
    switch (key) {
        case 'd':
        case 'D':
            if (!view.options.detailsEnabled) return false;
            view.page = view.page == DashPage::Details ? DashPage::Main : DashPage::Details;
            view.scroll = 0;
            return true;
        case 'l':
        case 'L':
            if (!view.options.logEnabled) return false;
            view.page = view.page == DashPage::Log ? DashPage::Main : DashPage::Log;
            view.scroll = 0;
            view.logFrozen = false;
            view.logScrollHeld = false;
            return true;
        case 'm':
        case 'M':
            view.page = DashPage::Main;
            view.scroll = 0;
            return true;
        case 'f':
        case 'F':
            if (view.page != DashPage::Log || !view.options.logFollow) return false;
            view.logScrollHeld = false;
            return true;
        case kKeyUp:
            if (view.page == DashPage::Log) view.logScrollHeld = true;
            view.scroll = std::max(0, view.scroll - 1); return true;
        case kKeyDown: view.scroll += 1; return true;  // the renderer clamps it to the page
        case kKeyPageUp:
            if (view.page == DashPage::Log) view.logScrollHeld = true;
            view.scroll = std::max(0, view.scroll - (view.localizedPreviousRows > 0 ? view.localizedPreviousRows : page));
            return true;
        case kKeyPageDown: view.scroll += page; return true;
        default: return false;
    }
}

/** One plain, timestamped summary line (the non-TTY fallback). The model holds no wallet or donation account, so none can print. */
inline std::string renderPlainSummary(const DashModel &m, time_t now) {
    using namespace dash_detail;
    double rate = 0, avg = 0;
    uint64_t accepted = 0, rejected = 0;
    std::string states;
    for (const DashGpu &g : m.gpus) {
        rate += g.rate;
        avg += g.rateAvg;
        accepted += g.outcomes.accepted;
        rejected += g.outcomes.rejected;
        states += (states.empty() ? "" : ", ") + std::string("GPU") + std::to_string(g.index) + " " + g.state;
    }
    std::string history;
    if (m.history.enabled) {
        const auto &h = m.history;
        if (!h.ready) history = " | history N/A: " + (h.error.empty() ? std::string("loading") : h.error);
        else history = " | observed user history 24h " + (h.clockAdjusted ? std::string("N/A") : commas(h.day)) +
            ", 7d " + (h.clockAdjusted ? std::string("N/A") : commas(h.week)) +
            ", 30d " + (h.clockAdjusted ? std::string("N/A") : commas(h.month)) + ", all local " + commas(h.all) +
            ", since " + utcIsoClock(static_cast<time_t>(h.startedUtc)) + ", as of " + utcIsoClock(static_cast<time_t>(h.asOfUtc)) +
            ", 1s resolution, donation excluded, observed coverage only" + (h.gaps ? ", gaps" : "") +
            (h.clockAdjusted ? ", clock adjusted" : "");
    }
    std::string donationTransport;
    if (m.donationWindowActive) {
        const auto observed = poolTransportNowMs();
        donationTransport = " | " + donationTransportText(m.donationTransport, observed);
        const auto error = donationTransportErrorText(m.donationTransport, observed);
        if (!error.empty()) donationTransport += " | " + error;
    }
    return "[" + utcClock(now) + "] Current " + fixed(rate, 1) + " TH/s | average " + fixed(avg, 1) + " TH/s | accepted " +
           std::to_string(accepted) + " rejected " + std::to_string(rejected) + " | " + states + " | donation " +
           (m.donationOn ? std::string("on") : std::string("off")) + " | " + poolTransportText(m.poolTransport) +
           (poolTransportErrorText(m.poolTransport).empty()?std::string{}:" | "+poolTransportErrorText(m.poolTransport)) +
           donationTransport + history;
}

// ---- terminal helpers

inline TerminalSize terminalSize(TerminalSize fallback = {}) {
#if defined(_WIN32)
    CONSOLE_SCREEN_BUFFER_INFO info{};
    if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &info)) {
        const int w = info.srWindow.Right - info.srWindow.Left + 1;
        const int h = info.srWindow.Bottom - info.srWindow.Top + 1;
        if (w > 0) fallback.columns = w;
        if (h > 0) fallback.rows = h;
    }
#else
    struct winsize ws {};
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0) {
        if (ws.ws_col > 0) fallback.columns = ws.ws_col;
        if (ws.ws_row > 0) fallback.rows = ws.ws_row;
    }
#endif
    return fallback;
}

inline int terminalColumns(int fallback = 80) { return terminalSize({fallback, 24}).columns; }
inline int terminalRows(int fallback = 24) { return terminalSize({80, fallback}).rows; }

/** An environment variable's value; empty when unset or unreadable. */
inline std::string envValue(const char *name) {
#if defined(_WIN32)
    char *buf = nullptr;
    size_t len = 0;
    if (_dupenv_s(&buf, &len, name) != 0 || !buf) return std::string();
    const std::string v(buf);
    free(buf);
    return v;
#else
    const char *v = getenv(name);
    return v ? std::string(v) : std::string();
#endif
}

/** Colour depth: NO_COLOR gives none; truecolor with COLORTERM=truecolor|24bit or Windows Terminal; 256 with a 256color TERM; else 16. */
inline ColorLevel detectColorLevel() {
    if (!envValue("NO_COLOR").empty()) return ColorLevel::None;
    const std::string colorterm = envValue("COLORTERM");
    if (colorterm == "truecolor" || colorterm == "24bit" || !envValue("WT_SESSION").empty()) return ColorLevel::TrueColor;
    if (envValue("TERM").find("256color") != std::string::npos) return ColorLevel::Palette256;
    return ColorLevel::Basic16;
}

#if defined(_WIN32)
namespace dash_detail {
inline int windowsConsoleKey(const KEY_EVENT_RECORD &event) {
    if (!event.bKeyDown) return 0;
    const auto character = event.uChar.UnicodeChar;
    // Narrow console reads can change or discard Unicode, including ordinary keyboard input.
    if (character > 127) return kKeyNonAscii;
    const auto modifiers = event.dwControlKeyState;
    const bool shift = (modifiers & SHIFT_PRESSED) != 0;
    const bool ctrl = (modifiers & (LEFT_CTRL_PRESSED | RIGHT_CTRL_PRESSED)) != 0;
    const bool alt = (modifiers & (LEFT_ALT_PRESSED | RIGHT_ALT_PRESSED)) != 0;
    if (event.wVirtualKeyCode == VK_TAB && shift && !ctrl && !alt) return kKeyBackTab;
    if (character) return character;
    if (ctrl || alt) return 0;
    switch (event.wVirtualKeyCode) {
        case VK_UP: return kKeyUp;
        case VK_DOWN: return kKeyDown;
        case VK_PRIOR: return kKeyPageUp;
        case VK_NEXT: return kKeyPageDown;
        case VK_LEFT: return kKeyLeft;
        case VK_RIGHT: return kKeyRight;
        case VK_F2: return shift ? 0 : kKeyF2;
        default: return 0;
    }
}
} // namespace dash_detail
#endif

/**
 * Reads keys without blocking. Unix: the terminal is put in no-echo, no-canonical mode until destruction. Arrow and paging keys
 * come back as kKeyUp / kKeyDown / kKeyPageUp / kKeyPageDown; any other key that is not one character reads as 0.
 */
class KeyReader {
   public:
    KeyReader() {
#if !defined(_WIN32)
        if (isatty(STDIN_FILENO) && tcgetattr(STDIN_FILENO, &saved_) == 0) {
            termios raw = saved_;
            raw.c_lflag &= static_cast<tcflag_t>(~(ICANON | ECHO));
            raw.c_cc[VMIN] = 0;
            raw.c_cc[VTIME] = 0;
            active_ = tcsetattr(STDIN_FILENO, TCSANOW, &raw) == 0;
        }
#endif
    }
    ~KeyReader() {
#if defined(_WIN32)
        if (input_ != INVALID_HANDLE_VALUE) CloseHandle(input_);
#else
        if (active_) tcsetattr(STDIN_FILENO, TCSANOW, &saved_);
#endif
    }
    KeyReader(const KeyReader &) = delete;
    KeyReader &operator=(const KeyReader &) = delete;

    /** The next key, or 0 when none is waiting. */
    int poll() {
#if defined(_WIN32)
        if (!openConsoleInput()) return 0;
        for (int n = 0; n < 64; ++n) {
            INPUT_RECORD record{};
            DWORD count = 0;
            if (!PeekConsoleInputW(input_, &record, 1, &count) || !count ||
                !ReadConsoleInputW(input_, &record, 1, &count) || !count) return 0;
            if (record.EventType == KEY_EVENT) {
                if (const auto key = dash_detail::windowsConsoleKey(record.Event.KeyEvent)) return key;
            }
        }
        return 0;
#else
        return pollWithContext(0, {}).key;
#endif
    }

#if defined(_WIN32)
    // Called by the terminal helper after writing a protected frame, before acknowledging it.
    std::optional<int> drainScreenInput() {
        if (!openConsoleInput()) return std::nullopt;
        constexpr DWORD maximum = 1024;
        for (DWORD consumed = 0;;) {
            INPUT_RECORD pending[64];
            DWORD count = 0;
            if (!PeekConsoleInputW(input_, pending, 64, &count) || count > maximum - consumed)
                return std::nullopt;
            if (!count) return 0;
            DWORD read = 0;
            if (!ReadConsoleInputW(input_, pending, count, &read) || !read || read > count)
                return std::nullopt;
            consumed += read;
            for (DWORD index = 0; index < read; ++index) {
                if (pending[index].EventType != KEY_EVENT) continue;
                const int key = dash_detail::windowsConsoleKey(pending[index].Event.KeyEvent);
                if (stopKey(key)) return key;
            }
        }
    }
#else
    ConsoleInputKey pollWithContext(uint64_t screenMarker, TerminalSize size) {
        if (!active_) return {};
        const auto now = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
        const auto pendingInput = decoder_.pollWithContext(now);
        if (pendingInput.key) return pendingInput;
        unsigned char c = 0;
        // Bound input work so paste/key-repeat cannot starve worker/safety polling.
        for (int n = 0; n < 256 && read(STDIN_FILENO, &c, 1) == 1; ++n) {
            decoder_.feed(c, now, screenMarker, size);
        }
        return decoder_.pollWithContext(now);
    }

    std::optional<int> drainScreenInput(uint64_t screenMarker) {
        if (!active_ || !screenMarker) return std::nullopt;
        if (screenMarker == drainedScreenMarker_) return 0;
        const auto now = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
        const auto pendingStop = [&] {
            for (int key; (key = decoder_.poll(now)) != 0;)
                if (stopKey(key)) return key;
            return 0;
        };
        if (const int key = pendingStop()) return key;
        constexpr std::size_t maximum = 1024;
        for (std::size_t consumed = 0;;) {
            unsigned char pending[256];
            const auto length = (std::min)(sizeof(pending), maximum - consumed + 1);
            const auto readSize = read(STDIN_FILENO, pending, length);
            if (readSize < 0 && errno != EAGAIN && errno != EWOULDBLOCK) return std::nullopt;
            if (readSize <= 0) break;
            consumed += static_cast<std::size_t>(readSize);
            if (consumed > maximum) return std::nullopt;
            for (std::size_t index = 0; index < static_cast<std::size_t>(readSize); ++index)
                decoder_.feed(pending[index], now);
            if (const int key = pendingStop()) return key;
        }
        decoder_ = {};
        drainedScreenMarker_ = screenMarker;
        return 0;
    }
#endif

   private:
    static bool stopKey(int key) { return key == 3 || key == 'q' || key == 'Q'; }
#if !defined(_WIN32)
    termios saved_{};
    bool active_ = false;
    TerminalKeyDecoder decoder_;
    uint64_t drainedScreenMarker_ = 0;
#else
    bool openConsoleInput() {
        if (!attempted_) {
            // The display helper's stdin is an IPC pipe, separate from console input.
            attempted_ = true;
            input_ = CreateFileW(L"CONIN$", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                 nullptr, OPEN_EXISTING, 0, nullptr);
        }
        return input_ != INVALID_HANDLE_VALUE;
    }
    HANDLE input_ = INVALID_HANDLE_VALUE;
    bool attempted_ = false;
#endif
};

}  // namespace om
