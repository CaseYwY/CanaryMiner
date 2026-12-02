#pragma once

#include <initializer_list>
#include <string>
#include <string_view>

#include "pool_transport_display.h"

namespace om::dash_detail {

// Keep literals portable across native and CUDA compilers with different source encodings.
enum class DashLabel {
    Mining, Pool, Worker, None, Connection, MiningSession, Current, SessionAverage, GpuPower, Unavailable, PowerUnavailable,
    Warmup, Hardware, CurrentThs, Power, Temperature, Fan, CoreMhz, MemoryMhz, State,
    ForceResumeOn, ForceResumeHelp, Paused, ForceResume, CancelForceResume,
    AcceptedHistory, LoadingHistory, AllLocal, CollectedSince, HistoryResolution, AsOf,
    CoveragePartial, RecoveryGap, ClockAdjusted, UncertainInterval, To,
    PoolReferences, ManualReferences, RewardReferences, Energy, Financial,
    SessionShares, Submitted, Accepted, Retired, Stale, Rejected, Invalid, Pending, Total,
    Donation, DonationOff, ShareFootnote, DeveloperDonation, RecentEvents, NoneYet,
    Details, NoGpus, Restarts, LastError, WorkerOutput, NoMatchingEntries, TimeUnavailable,
    DataAge, DataIntervals, DetailsKey, LogKey, MainKey, QuitKey, SettingsKey, Frozen, ScrollHeld, FollowKey, Following,
    Rows, ScrollHint,
};

inline const char *dashboardLabel(bool chinese, DashLabel key) {
    switch (key) {
    case DashLabel::Mining: return chinese ? u8"\u6316\u77ff" : "mining";
    case DashLabel::Pool: return chinese ? u8"\u77ff\u6c60" : "Pool";
    case DashLabel::Worker: return chinese ? u8"\u77ff\u5de5" : "Worker";
    case DashLabel::None: return chinese ? u8"\u65e0" : "none";
    case DashLabel::Connection: return chinese ? u8"\u8fde\u63a5" : "Connection";
    case DashLabel::MiningSession: return chinese ? u8"\u4f1a\u8bdd\u65f6\u957f" : "Mining session";
    case DashLabel::Current: return chinese ? u8"\u5f53\u524d\u7b97\u529b" : "Current";
    case DashLabel::SessionAverage: return chinese ? u8"\u4f1a\u8bdd\u5e73\u5747" : "Session average";
    case DashLabel::GpuPower: return chinese ? u8"GPU \u529f\u8017" : "GPU power";
    case DashLabel::Unavailable: return chinese ? u8"\u65e0\u6570\u636e" : "N/A";
    case DashLabel::PowerUnavailable: return chinese ? u8"\u65e0\u6570\u636e" : "n/a";
    case DashLabel::Warmup: return chinese ? u8"\u7b97\u529b\u7ea6\u9700 5 \u5206\u949f\u8d8b\u4e8e\u7a33\u5b9a\u3002" : "Allow about 5 minutes for the hashrate to stabilize.";
    case DashLabel::Hardware: return chinese ? u8"\u786c\u4ef6" : "HARDWARE";
    case DashLabel::CurrentThs: return chinese ? u8"\u7b97\u529b TH/s" : "Current TH/s";
    case DashLabel::Power: return chinese ? u8"\u529f\u8017" : "Power";
    case DashLabel::Temperature: return chinese ? u8"\u6e29\u5ea6" : "Temp";
    case DashLabel::Fan: return chinese ? u8"\u98ce\u6247" : "Fan";
    case DashLabel::CoreMhz: return chinese ? u8"\u6838\u5fc3 MHz" : "Core MHz";
    case DashLabel::MemoryMhz: return chinese ? u8"\u663e\u5b58 MHz" : "Mem MHz";
    case DashLabel::State: return chinese ? u8"\u72b6\u6001" : "State";
    case DashLabel::ForceResumeOn: return chinese ? u8"\u5f3a\u5236\u6062\u590d\u5df2\u542f\u7528" : "FORCE RESUME ON";
    case DashLabel::ForceResumeHelp:
        return chinese ? u8"\u5df2\u8df3\u8fc7\u6e38\u620f\u6216\u6536\u76ca\u6682\u505c\u3002\u5b89\u5168\u3001\u51b7\u5374\u3001\u6545\u969c\u548c\u505c\u6b62\u6761\u4ef6\u4ecd\u7136\u751f\u6548\u3002"
                       : "game/economic pause overridden; safety, cooling, fault and stop still win";
    case DashLabel::Paused: return chinese ? u8"\u56e0\u6e38\u620f\u6216\u6536\u76ca\u6761\u4ef6\u6682\u505c\u3002" : "Paused by game or economics.";
    case DashLabel::ForceResume: return chinese ? u8"\u5f3a\u5236\u6062\u590d" : "Force resume";
    case DashLabel::CancelForceResume: return chinese ? u8"\u53d6\u6d88\u5f3a\u5236\u6062\u590d" : "Cancel force resume";
    case DashLabel::AcceptedHistory: return chinese ? u8"\u5df2\u63a5\u53d7\u4efd\u989d\u5386\u53f2\uff08\u672c\u673a\u89c2\u6d4b\uff09" : "ACCEPTED HISTORY (observed user shares)";
    case DashLabel::LoadingHistory: return chinese ? u8"\u6b63\u5728\u52a0\u8f7d\u672c\u5730\u5386\u53f2" : "loading local history";
    case DashLabel::AllLocal: return chinese ? u8"\u672c\u673a\u7d2f\u8ba1" : "all local";
    case DashLabel::CollectedSince: return chinese ? u8"\u91c7\u96c6\u8d77\u70b9" : "Collected since";
    case DashLabel::HistoryResolution:
        return chinese ? u8"\uff1b\u6bcf\u79d2\u89c2\u6d4b\u4e00\u6b21\uff0c\u4ec5\u7edf\u8ba1\u7528\u6237\u4efd\u989d\u3002" : "; 1s observation resolution; donor shares excluded.";
    case DashLabel::AsOf: return chinese ? u8"\u622a\u81f3" : "As of";
    case DashLabel::CoveragePartial: return chinese ? u8"\u8986\u76d6\u8303\u56f4\uff1a\u4ec5\u5305\u542b\u5df2\u89c2\u6d4b\u7684\u90e8\u5206\u65f6\u6bb5" : "Coverage: partial span/known observations";
    case DashLabel::RecoveryGap: return chinese ? u8"\uff1b\u5b58\u5728\u6062\u590d\u6216\u6570\u636e\u7f3a\u53e3" : "; recovery/gap warning";
    case DashLabel::ClockAdjusted: return chinese ? u8"\uff1b\u65f6\u949f\u5df2\u8c03\u6574\uff0c\u6eda\u52a8\u7edf\u8ba1\u4e0d\u53ef\u7528" : "; clock adjusted, rolling totals unavailable";
    case DashLabel::UncertainInterval: return chinese ? u8"\u6700\u8fd1\u7684\u4e0d\u786e\u5b9a\u65f6\u6bb5\uff1a" : "Latest uncertain interval:";
    case DashLabel::To: return chinese ? u8"\u81f3" : "to";
    case DashLabel::PoolReferences: return chinese ? u8"\u516c\u5f00\u5e02\u573a\u53c2\u8003" : "PUBLIC MARKET REFERENCES";
    case DashLabel::ManualReferences: return chinese ? u8"\u624b\u52a8\u6216\u79bb\u7ebf\u4ef7\u683c\u53c2\u8003" : "MANUAL/OFFLINE PRICE REFERENCES";
    case DashLabel::RewardReferences: return chinese ? u8"Pearl \u4e3b\u7f51\u533a\u5757\u8865\u8d34" : "PEARL MAINNET BLOCK SUBSIDY";
    case DashLabel::Energy:
        return chinese ? u8"\u4f1a\u8bdd GPU \u677f\u5361\u8017\u7535\u91cf\u4e0e\u7533\u62a5\u7535\u8d39\u53c2\u8003" : "SESSION GPU-BOARD ENERGY / DECLARED ENERGY-ONLY COST";
    case DashLabel::Financial: return chinese ? u8"\u4ea7\u91cf\u4e0e\u53c2\u8003\u4f30\u503c" : "PRODUCTION AND REFERENCE VALUATION";
    case DashLabel::SessionShares: return chinese ? u8"\u4f1a\u8bdd\u4efd\u989d" : "SESSION SHARES";
    case DashLabel::Submitted: return chinese ? u8"\u5df2\u63d0\u4ea4" : "Submitted";
    case DashLabel::Accepted: return chinese ? u8"\u5df2\u63a5\u53d7" : "Accepted";
    case DashLabel::Retired: return chinese ? u8"\u5df2\u64a4\u4e0b" : "Retired";
    case DashLabel::Stale: return chinese ? u8"\u8fc7\u671f \u672c\u5730/\u77ff\u6c60" : "Stale local/pool";
    case DashLabel::Rejected: return chinese ? u8"\u88ab\u62d2\u7edd" : "Rejected";
    case DashLabel::Invalid: return chinese ? u8"\u65e0\u6548" : "Invalid";
    case DashLabel::Pending: return chinese ? u8"\u5f85\u786e\u8ba4" : "Pending";
    case DashLabel::Total: return chinese ? u8"\u5408\u8ba1" : "TOTAL";
    case DashLabel::Donation: return chinese ? u8"\u6350\u8d60" : "Donation";
    case DashLabel::DonationOff: return chinese ? u8"\u6350\u8d60\uff08\u5173\u95ed\uff09" : "Donation (off)";
    case DashLabel::ShareFootnote:
        return chinese ? u8"\u672c\u5730\u8fc7\u671f\u4efd\u989d\u672a\u63d0\u4ea4\u3002\u62d2\u7edd\u6570\u4ec5\u7edf\u8ba1\u77ff\u6c60\u62d2\u7edd\u3002\u5f00\u53d1\u8005\u6350\u8d60\u5355\u72ec\u7edf\u8ba1\u3002"
                       : "Local stale was not sent. Rejected = pool rejections only. Donation = the developer donation, separate from your shares.";
    case DashLabel::DeveloperDonation: return chinese ? u8"\u5f00\u53d1\u8005\u6350\u8d60" : "Developer donation";
    case DashLabel::RecentEvents: return chinese ? u8"\u8fd1\u671f\u4e8b\u4ef6 - UTC" : "RECENT EVENTS - UTC";
    case DashLabel::NoneYet: return chinese ? u8"\u6682\u65e0\u8bb0\u5f55" : "none yet";
    case DashLabel::Details: return chinese ? u8"\u8be6\u60c5" : "DETAILS";
    case DashLabel::NoGpus: return chinese ? u8"\u65e0 GPU" : "no GPUs";
    case DashLabel::Restarts: return chinese ? u8"\u91cd\u542f\u6b21\u6570" : "Restarts";
    case DashLabel::LastError: return chinese ? u8"\u6700\u8fd1\u9519\u8bef\uff1a" : "Last error:";
    case DashLabel::WorkerOutput: return chinese ? u8"\u77ff\u5de5\u8f93\u51fa\uff08\u5df2\u8131\u654f\uff09" : "WORKER OUTPUT (redacted)";
    case DashLabel::NoMatchingEntries:
        return chinese ? u8"\u65e0\u5339\u914d\u65e5\u5fd7\uff08\u539f\u59cb\u8f93\u51fa\u672a\u5206\u7c7b\uff09" : "no matching entries (raw lines are unclassified)";
    case DashLabel::TimeUnavailable: return chinese ? u8"\u65f6\u95f4\u672a\u77e5" : "time unavailable";
    case DashLabel::DataAge: return chinese ? u8"\u6570\u636e\u5ef6\u8fdf" : "Data age";
    case DashLabel::DataIntervals:
        return chinese ? u8"\u5f53\u524d\u7b97\u529b\uff1a10s | \u5e73\u5747\u7b97\u529b\uff1a\u672c\u6b21\u4f1a\u8bdd" : "Current: 10s | Average: mining session";
    case DashLabel::DetailsKey: return chinese ? u8"\u8be6\u60c5" : "Details";
    case DashLabel::LogKey: return chinese ? u8"\u65e5\u5fd7" : "Log";
    case DashLabel::MainKey: return chinese ? u8"\u4e3b\u9875" : "Main";
    case DashLabel::QuitKey: return chinese ? u8"\u505c\u6b62" : "Quit";
    case DashLabel::SettingsKey: return chinese ? u8"\u8bbe\u7f6e" : "Settings";
    case DashLabel::Frozen: return chinese ? u8"\u5df2\u51bb\u7ed3" : "Frozen";
    case DashLabel::ScrollHeld: return chinese ? u8"\u5df2\u6682\u505c\u6eda\u52a8" : "Scroll held";
    case DashLabel::FollowKey: return chinese ? u8"\u8ddf\u968f" : "Follow";
    case DashLabel::Following: return chinese ? u8"\u8ddf\u968f\u4e2d" : "Following";
    case DashLabel::Rows: return chinese ? u8"\u884c" : "Rows";
    case DashLabel::ScrollHint: return chinese ? u8"Up/Down \u6216 PgUp/PgDn \u6eda\u52a8" : "Up/Down or PgUp/PgDn scroll";
    }
    return "";
}

// Apply only to the supervisor's state fields. Unknown values keep their source text.
inline std::string dashboardState(bool chinese, std::string_view value) {
    if (chinese) {
        if (value == "Mining") return u8"\u6316\u77ff\u4e2d";
        if (value == "Connecting") return u8"\u8fde\u63a5\u4e2d";
        if (value == "Donation") return u8"\u6350\u8d60\u4e2d";
        if (value == "Restarting") return u8"\u91cd\u542f\u4e2d";
        if (value == "Stopped") return u8"\u5df2\u505c\u6b62";
        if (value == "Error") return u8"\u51fa\u9519";
        if (value == "Authorized") return u8"\u5df2\u6388\u6743";
        if (value == "Pausing") return u8"\u6682\u505c\u4e2d";
        if (value == "Paused") return u8"\u5df2\u6682\u505c";
    }
    return std::string(value);
}

inline std::string dashboardPoolState(bool chinese, std::string_view value) {
    if (chinese) {
        if (value == "mining") return u8"\u6316\u77ff\u4e2d";
        if (value == "connecting") return u8"\u8fde\u63a5\u4e2d";
        if (value == "none") return u8"\u65e0";
    }
    return std::string(value);
}

inline std::string dashboardMarketHeading(bool chinese, std::string_view heading) {
    if (chinese) {
        for (const auto key : {DashLabel::PoolReferences, DashLabel::ManualReferences, DashLabel::RewardReferences})
            if (heading == dashboardLabel(false, key)) return dashboardLabel(true, key);
    }
    return std::string(heading);
}

inline std::string dashboardTransportText(bool chinese, StatsPoolTransport transport, uint64_t now, bool donation = false) {
    if (!chinese) return donation ? donationTransportText(transport, now) : poolTransportText(transport, now);
    const auto value = currentPoolTransport(transport, now);
    const std::string label = donation ? u8"\u6350\u8d60\u77ff\u6c60\u4f20\u8f93\uff1a" : u8"\u9996\u4e2a\u7528\u6237\u77ff\u6c60\u4f20\u8f93\uff1a";
    if (value.mixed) return label + u8"\u6df7\u5408";
    switch (value.observation.security) {
    case PoolTransportSecurity::Disconnected: return label + u8"\u5df2\u65ad\u5f00";
    case PoolTransportSecurity::Connecting: return label + u8"\u8fde\u63a5\u4e2d";
    case PoolTransportSecurity::VerifiedTls:
        return label + u8"\u5df2\u9a8c\u8bc1 TLS\uff08\u7aef\u53e3 " + std::to_string(value.observation.effectivePort) + u8"\uff09";
    case PoolTransportSecurity::Plaintext:
        return label + u8"\u660e\u6587\uff08\u7aef\u53e3 " + std::to_string(value.observation.effectivePort) + u8"\uff09";
    default: return label + u8"\u672a\u77e5";
    }
}

inline std::string dashboardTransportErrorText(bool chinese, StatsPoolTransport transport, uint64_t now, bool donation = false) {
    if (!chinese) return donation ? donationTransportErrorText(transport, now) : poolTransportErrorText(transport, now);
    const auto error = currentPoolTransport(transport, now).observation.error;
    if (error == PoolTransportError::None) return {};
    return std::string(donation ? u8"\u6350\u8d60\u77ff\u6c60\u4f20\u8f93\u9519\u8bef\uff1a" : u8"\u4f20\u8f93\u9519\u8bef\uff1a") + poolTransportErrorName(error);
}

} // namespace om::dash_detail
