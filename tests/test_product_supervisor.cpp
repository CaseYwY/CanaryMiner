// Supervisor (H-032), CPU only: stats round-trip and aggregation, worker arguments, the dashboard at 80 and 120 columns, the plain
// summary, real child processes over pipes, and supervised runs with fake workers: a graceful stop of two workers, and a worker that
// keeps crashing until its restart budget ends the run (about 30 s, the 10 s restart delay three times).

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "../src/product/fee.h"
#include "cpu_telemetry_fixture.h"
#include "../src/product/supervisor.h"
#include "../src/product/meter_archive_reader.h"
#include "../src/product/manual_market.h"
#include "product_test_util.h"
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
#include "../src/product/console_output_protocol.h"
#include "../src/product/native_dashboard.h"
#include "../src/product/product_cli.h"
#include "../src/product/redact.h"
#endif

using namespace om;

namespace {
volatile sig_atomic_t fixtureSignalStop=0;
void fixtureStopSignal(int){fixtureSignalStop=1;}

const char kFakeChild[] = "--fake-child";
const char kFakeCrash[] = "--fake-crash";
const char kFakeHang[] = "--fake-hang";
const char kFakeLatched[] = "--fake-latched";
const char kHandleProbe[] = "--handle-probe";

/** The fake worker: prints a line on each stream, then either waits for stdin to close and exits 3 (a graceful stop), or crashes. */
int fakeChild(const std::string &mode) {
    if (mode == kFakeLatched) return kExitFaultLatched;
    if (mode == kFakeCrash) {
        printf("crashing now\n");
        fflush(stdout);
        return 9;
    }
    if (mode == kFakeHang) {
        printf("ignoring stop until force-stopped\n");
        fflush(stdout);
        for (;;) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    printf("hello from child\n");
    fflush(stdout);
    fprintf(stderr, "err line\n");
    fflush(stderr);
    char buf[64];
    while (fread(buf, 1, sizeof(buf), stdin) > 0) {
    }
    return 3;
}

bool has(const std::string &text, const char *needle) { return text.find(needle) != std::string::npos; }

int fakeHistoryChild(int argc, char **argv) {
    int port = 0;
    std::filesystem::path transportControl;
    for (int i = 2; i + 1 < argc; ++i) if (std::string(argv[i]) == "--api-port") port = std::atoi(argv[i + 1]);
    for (int i = 2; i + 1 < argc; ++i) if (std::string(argv[i]) == "--fixture-start-count") std::ofstream(std::filesystem::u8path(argv[i+1]),std::ios::app)<<"start\n";
    for (int i = 2; i + 1 < argc; ++i) if (std::string(argv[i]) == "--fixture-pool-transport") transportControl=std::filesystem::u8path(argv[i+1]);
    if (!platformInit() || port <= 0) return 81;
    StatsSnapshot stats;
    stats.state = "running";
    stats.poolState = "mining";
    stats.devices.push_back(StatsDevice{});
    stats.devices[0].outcomes.accepted = 2;
    stats.devices[0].outcomes.rejected = 3;
    stats.devices[0].outcomes.pending = 4;
    stats.fee.outcomes.accepted = 999;
    StatsServer server;
    std::string error;
    std::string lastScenario;uint64_t frozenObservation=0;
    if (!server.start("127.0.0.1", port, [&] {
        if(!transportControl.empty()){
            std::string scenario;std::ifstream input(transportControl);input>>scenario;
            const auto now=poolTransportNowMs();
            if(scenario!=lastScenario){lastScenario=scenario;frozenObservation=now;}
            stats.poolTransport={};
            stats.fee.state="user";stats.fee.windowActive=false;stats.fee.transport={};
            if(scenario=="malformed")return std::string("not a stats document");
            if(scenario.rfind("donation-",0)==0){
                stats.poolTransport.observation={PoolTransportSecurity::Plaintext,PoolTransportError::None,7048,now};
                stats.fee.state="donation";stats.fee.windowActive=true;
                stats.fee.transport.observation=scenario=="donation-error"?
                    PoolTransportObservation{PoolTransportSecurity::Disconnected,PoolTransportError::Verification,0,now}:
                    PoolTransportObservation{PoolTransportSecurity::VerifiedTls,PoolTransportError::None,9443,
                                             scenario=="donation-stale"?frozenObservation:now};
            }
            if(scenario=="verified"||scenario=="stale")stats.poolTransport.observation={PoolTransportSecurity::VerifiedTls,PoolTransportError::None,8048,scenario=="stale"?frozenObservation:now};
            else if(scenario=="plaintext"){
                uint16_t plaintextPort=0;
                if(!(input>>plaintextPort))plaintextPort=7048;
                stats.poolTransport.observation={PoolTransportSecurity::Plaintext,PoolTransportError::None,plaintextPort,now};
            }
            else if(scenario=="disconnected")stats.poolTransport.observation={PoolTransportSecurity::Disconnected,PoolTransportError::Verification,0,now};
            else if(scenario=="connecting")stats.poolTransport.observation={PoolTransportSecurity::Connecting,PoolTransportError::None,0,now};
        }
        return statsToJson(stats);
    }, "{}", &error)) return 82;
    char input[64];
    while (fread(input, 1, sizeof(input), stdin) > 0) {}
    server.stop();
    platformShutdown();
    return 0;
}

WorkerSeed seed(int index) {
    WorkerSeed s;
    s.index = index;
    s.uuid = "GPU-aaaaaaaa-0000-0000-0000-00000000000" + std::to_string(index + 1);
    s.name = "NVIDIA GeForce RTX 5080";
    s.pciBus = "0000:0" + std::to_string(index + 1) + ":00.0";
    s.family = "SM120";
    s.ccMajor = 12;
    s.ccMinor = 0;
    return s;
}

StatsSnapshot workerSnapshot(int index, uint64_t accepted, const std::string &feeState) {
    StatsSnapshot s;
    s.version = "test";
    s.state = "running";
    s.poolState = "mining";
    s.poolEndpoint = "pearl.example:5500";
    StatsDevice d;
    d.index = 0;
    d.uuid = seed(index).uuid;
    d.name = "NVIDIA GeForce RTX 5080";
    d.family = "SM120";
    d.ccMajor = 12;
    d.rateTmacs = 206.1;
    d.rateAvgTmacs = 204.9;
    d.powerWatts = 250.0 + index;
    d.temperatureC = 60 + index;
    d.outcomes.accepted = accepted;
    d.outcomes.rejected = 1;
    d.outcomes.localStale = 2;
    d.outcomes.pending = 3;
    s.devices.push_back(d);
    s.fee.enabled = true;
    s.fee.state = feeState;
    s.fee.destinationConfigured = true;
    s.fee.feeSeconds = 10;
    s.fee.userSeconds = 90;
    s.fee.cycle = 4;
    s.fee.outcomes.accepted = 2;
    s.fee.outcomes.rejected = 1;
    s.fee.pool = "pearl.f2pool.com:5500";
    s.fee.login = "developer";
    return s;
}

SupervisorOptions baseOptions() {
    SupervisorOptions o;
    o.version = "1.0.2-test";
    o.archLabel = "SM120";
    o.poolEndpoint = "pearl.example:5500";
    o.worker = "rig1";
    o.donationOn = true;
    o.donationDestinationConfigured = true;
    o.apiEnabled = false;
    o.displaySampleFactory = cpu_fixture::statsOnly();
    return o;
}

void testFeedLines() {
    std::vector<std::string> got;
    auto sink = [&](const std::string &line) { got.push_back(line); };
    std::string pending;
    feedLines(&pending, "ab\r\ncd", 6, sink);
    CHECK(got.size() == 1 && got[0] == "ab");
    CHECK(pending == "cd");
    feedLines(&pending, "e\n\n", 3, sink);
    CHECK(got.size() == 2 && got[1] == "cde");  // the empty line between is dropped
    CHECK(pending.empty());
}

void testWorkerArgs() {
    const std::vector<std::string> user = {"run", "--pool", "pearl.example:5500", "--wallet", "prl1-example", "--devices", "all",
                                           "--api-port", "8085", "--no-dashboard", "--worker", "rig1", "--work-wait-ms", "200"};
    const std::vector<std::string> args = workerArgs(user, seed(1), 8087);
    CHECK(args.size() >= 4 && args[0] == "run");
    CHECK(args[2] == "pearl.example:5500");
    bool sawAll = false, sawDashboard = false, sawApiPort = false, sawChild = false;
    int devices = 0;
    for (size_t i = 0; i < args.size(); ++i) {
        sawAll = sawAll || args[i] == "all";
        sawDashboard = sawDashboard || args[i] == "--no-dashboard";
        if (args[i] == "--devices") {
            devices++;
            CHECK(i + 1 < args.size() && args[i + 1] == seed(1).uuid);
        }
        if (args[i] == "--api-port") {
            sawApiPort = i + 1 < args.size() && args[i + 1] == "8087";
        }
        if (args[i] == "--worker-child") sawChild = true;
    }
    CHECK(!sawAll);
    CHECK(!sawDashboard);
    CHECK(devices == 1);
    CHECK(sawApiPort);
    CHECK(sawChild);
    const auto wait = std::find(args.begin(), args.end(), "--work-wait-ms");
    CHECK(wait != args.end() && wait + 1 != args.end() && *(wait + 1) == "200");
    const auto frozen = workerArgs(user, seed(1), 8087, 0);
    CHECK(std::count(frozen.begin(), frozen.end(), "--work-wait-ms") == 1);
    const auto frozenWait = std::find(frozen.begin(), frozen.end(), "--work-wait-ms");
    CHECK(frozenWait != frozen.end() && frozenWait + 1 != frozen.end() && *(frozenWait + 1) == "0");
    CHECK(args[args.size() - 2] == "--worker-id" && args[args.size() - 1] == "1");
}

void testStatsRoundTrip() {
    StatsSnapshot a = workerSnapshot(0, 7, "user");
    a.devices[0].powerWatts = -1;  // written as null
    a.devices[0].temperatureC = -1;
    const std::string json = statsToJson(a);
    JsonValue root;
    std::string err;
    CHECK(parseJsonStrict(json, &root, &err));
    StatsSnapshot back;
    CHECK(statsFromJson(root, &back, &err));
    CHECK(back.devices.size() == 1);
    CHECK(back.devices[0].outcomes.accepted == 7);
    CHECK(back.devices[0].outcomes.localStale == 2);
    CHECK(back.devices[0].outcomes.pending == 3);
    CHECK(back.devices[0].powerWatts < 0);
    CHECK(back.devices[0].temperatureC < 0);
    CHECK(back.devices[0].ccMajor == 12 && back.devices[0].ccMinor == 0);
    CHECK(back.fee.feeSeconds == 10 && back.fee.outcomes.accepted == 2);
    CHECK(back.poolState == "mining" && back.poolEndpoint == "pearl.example:5500");
    CHECK(back.fee.login == "developer");
    JsonValue other;
    CHECK(parseJsonStrict("{\"schema\":\"other\"}", &other, &err));
    StatsSnapshot none;
    CHECK(!statsFromJson(other, &none, &err));
}

void testAggregate() {
    SupervisorOptions o = baseOptions();
    std::vector<WorkerView> views(2);
    views[0].seed = seed(0);
    views[0].haveStats = true;
    views[0].stats = workerSnapshot(0, 7, "user");
    views[0].donationWindowObservedMs = views[0].lastSampleMs = poolTransportNowMs();
    views[1].seed = seed(1);  // not reporting yet: listed with zeros, power from NVML
    views[1].telValid = true;
    views[1].tel.powerMilliwatts = 300000;
    views[1].tel.powerValid = true;
    views[1].tel.temperatureC = 70;
    StatsSnapshot agg = aggregateSnapshot(o, views, 12.5, "running");
    CHECK(agg.devices.size() == 2);
    CHECK(agg.devices[0].index == 0 && agg.devices[1].index == 1);
    CHECK(agg.devices[1].outcomes.accepted == 0);
    CHECK(agg.devices[1].powerWatts == 300.0);
    CHECK(statsTotals(agg).accepted == 7);
    CHECK(agg.poolState == "mining");
    CHECK(agg.fee.state == "user");
    CHECK(agg.fee.feeSeconds == 10 && agg.fee.userSeconds == 90);

    // a second worker in a donation window: the donation block sums, and the state reads "donation"
    views[1].haveStats = true;
    views[1].stats = workerSnapshot(1, 3, "donation");
    views[1].stats.fee.windowActive = true;
    views[1].stats.fee.outcomes.accepted = 4;
    views[1].donationWindowObservedMs = views[1].lastSampleMs = views[0].lastSampleMs;
    agg = aggregateSnapshot(o, views, 13.0, "running");
    CHECK(agg.fee.state == "donation");
    CHECK(agg.fee.outcomes.accepted == 6);  // 2 + 4
    CHECK(agg.fee.feeSeconds == 20);
    CHECK(agg.fee.windowActive);
    CHECK(statsTotals(agg).accepted == 10);
    CHECK(agg.fee.login == "developer");

    // a restarted worker: its earlier run's shares stay in the session totals while the new run starts at zero
    views[1].carried.accepted = 5;
    views[1].carried.rejected = 1;
    views[1].carriedFee.accepted = 2;
    views[1].haveStats = false;  // restarting, not reporting yet
    agg = aggregateSnapshot(o, views, 13.0, "running");
    CHECK(agg.devices[1].outcomes.accepted == 5 && agg.devices[1].outcomes.rejected == 1);
    CHECK(statsTotals(agg).accepted == 12);  // 7 (GPU 0) + 5 carried (GPU 1)
    CHECK(agg.fee.outcomes.accepted == 4);   // 2 (GPU 0) + 2 carried (GPU 1)
    views[1].haveStats = true;               // the new run reports 3 more
    agg = aggregateSnapshot(o, views, 13.0, "running");
    CHECK(agg.devices[1].outcomes.accepted == 8);  // 5 carried + 3 new
    views[1].carried = StatsOutcomes{};
    views[1].carriedFee = StatsOutcomes{};

    o.donationOn = false;
    agg = aggregateSnapshot(o, views, 13.0, "running");
    CHECK(agg.fee.state == "off");
    CHECK(!agg.fee.enabled);

    // the public document carries neither the donation account nor the payout destination
    const std::string json = statsToJson(aggregateSnapshot(baseOptions(), views, 1.0, "running"));
    CHECK(!has(json, CANARY_FEE_POOL_ACCOUNT));
    CHECK(!has(json, CANARY_FEE_DESTINATION));
    CHECK(has(json, "\"login\":\"developer\""));
}

DashModel sampleModel() {
    DashModel m;
    m.version = "1.0.2-test";
    m.poolEndpoint = "pearl.example:5500";
    m.worker = "rig1";
    m.connection = "Connected";
    m.sessionSeconds = 3725;
    DashGpu g0;
    g0.index = 0;
    g0.name = "NVIDIA GeForce RTX 5080";
    g0.state = "Mining";
    g0.rate = 206.1;
    g0.rateAvg = 204.9;
    g0.powerW = 305;
    g0.tempC = 68;
    g0.fanPct = 61;
    g0.coreMhz = 2800;
    g0.memMhz = 10501;
    g0.outcomes.accepted = 12;
    g0.outcomes.localStale = 1;
    g0.outcomes.pending = 1;
    g0.detail = "pci 0000:01:00.0";
    DashGpu g1 = g0;
    g1.index = 1;
    g1.state = "Donation";
    g1.powerW = -1;
    g1.tempC = -1;
    g1.outcomes.accepted = 3;
    m.gpus = {g0, g1};
    m.donation.accepted = 2;
    m.donationOn = true;
    m.events = {{"12:00:01", "GPU 0: accepted +1 share(s)"}, {"12:00:09", "GPU 1: donation window start"}};
    m.log = {"GPU 0: worker output line"};
    return m;
}

// ---- dashboard (H-033): synthetic model, golden frames, colour map, keys, the row window, the model's connection and data age

DashGpu synthGpu(int index, const std::string &state) {
    DashGpu g;
    g.index = index;
    g.name = "NVIDIA GeForce RTX 5070";
    g.state = state;
    g.pciBus = "0000:0" + std::to_string(index + 1) + ":00.0";
    g.poolState = "mining";
    g.rate = 112.7 + index * 0.5;
    g.rateAvg = 110.2 + index * 0.25;
    g.powerW = 156.9;
    g.tempC = 56;
    g.fanPct = 80;
    g.coreMhz = 2542;
    g.memMhz = 7001;
    g.sampleAgeS = 9.3 + index * 0.1;
    g.outcomes.submitted = 4122 + index;
    g.outcomes.accepted = 4000 + index;
    g.outcomes.guardRetired = 3;
    g.outcomes.localStale = 1;
    g.outcomes.stale = 2;
    g.outcomes.rejected = 5;
    g.outcomes.pending = 1;
    return g;
}

/** Synthetic rig: one donation window on GPU 1 when there are two or more GPUs, one restarting GPU when there are eight. */
DashModel synthModel(int gpus) {
    DashModel m;
    m.version = "1.0.3";
    m.poolEndpoint = "pool.example:5500";
    m.worker = "rig1";
    m.connection = "Authorized";
    m.sessionSeconds = 3725;
    for (int i = 0; i < gpus; ++i) {
        std::string state = "Mining";
        if (gpus >= 2 && i == 1) state = "Donation";
        if (gpus == 8 && i == 7) state = "Restarting";
        DashGpu g = synthGpu(i, state);
        if (state == "Restarting") {
            g.restarts = 2;
            g.rate = 0;  // no sample while restarting
            g.poolState = "-";
            g.sampleAgeS = 0.4;
            g.detail = "exited with code 9; restart in 10 s (restart 2)";
        }
        m.gpus.push_back(g);
    }
    m.donation.submitted = 28;
    m.donation.accepted = 27;
    m.donation.rejected = 1;
    m.donationOn = true;
    m.events = {{"12:00:01", "GPU 0: worker started"},
                {"12:00:04", "GPU 0: accepted +2 share(s)"},
                {"12:00:09", "GPU 1: donation window start"},
                {"12:03:10", "GPU 1: donation window end (+27 accepted)"},
                {"12:05:00", "GPU 0: pool connection lost, reconnecting"},
                {"12:05:30", "GPU 0: connected to the pool"},
                {"12:06:00", "GPU 0: exited with code 9; restart in 10 s (restart 1)"}};
    m.log = {"GPU 0: worker output line", "GPU 1: donation window start"};
    return m;
}

void checkWidth(const std::string &frame, int columns) {
    size_t start = 0;
    bool fits = true;
    while (start < frame.size()) {
        const size_t nl = frame.find('\n', start);
        const size_t end = nl == std::string::npos ? frame.size() : nl;
        fits = fits && end - start <= static_cast<size_t>(columns);
        start = end + 1;
    }
    CHECK_MSG("every dashboard line fits the width", fits);
}

std::string stripAnsi(const std::string &s) {
    std::string out;
    for (size_t i = 0; i < s.size();) {
        if (s[i] != '\x1b') {
            out += s[i++];
            continue;
        }
        size_t j = i + 1;
        if (j < s.size() && s[j] == '[') {
            ++j;
            while (j < s.size() && !std::isalpha(static_cast<unsigned char>(s[j]))) ++j;
            ++j;
        }
        i = j;
    }
    return out;
}

/** Lines in a frame: every line but the last ends with a newline. */
size_t countLines(const std::string &frame) {
    return static_cast<size_t>(std::count(frame.begin(), frame.end(), '\n')) + 1;
}

DashView plainView(int columns, int rows = 0) {
    DashView v;
    v.columns = columns;
    v.rows = rows;
    v.color = ColorLevel::None;
    return v;
}

std::string goldenPath(int columns, int gpus) {
    return "tests/fixtures/dashboard_" + std::to_string(columns) + "_" + std::to_string(gpus) + "gpu.txt";
}

bool readFile(const std::string &path, std::string *out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream buf;
    buf << in.rdbuf();
    *out = buf.str();
    return true;
}

void testDashboardGoldens() {
    // CANARY_WRITE_GOLDENS=1 rewrites the fixtures from the renderer (run from the repository root); review then reads the diff.
    const bool write = std::getenv("CANARY_WRITE_GOLDENS") != nullptr;
    const std::string secrets[] = {std::string(CANARY_FEE_POOL_ACCOUNT), std::string(CANARY_FEE_DESTINATION)};
    for (int cols : {80, 100, 120}) {
        for (int gpus : {1, 2, 8}) {
            DashModel m = synthModel(gpus);
            DashView v = plainView(cols);
            const std::string frame = renderDashboard(m, v);
            checkWidth(frame, cols);
            CHECK(!has(frame, "\x1b"));
            CHECK(!has(frame, "prl1"));
            for (const std::string &s : secrets) CHECK(!s.empty() && !has(frame, s.c_str()));
            const std::string path = goldenPath(cols, gpus);
            if (write) {
                FILE *f = std::fopen(path.c_str(), "wb");
                CHECK_MSG("golden fixture writable", f != nullptr);
                if (f) {
                    std::fwrite(frame.data(), 1, frame.size(), f);
                    std::fclose(f);
                }
                continue;
            }
            std::string golden;
            const bool same = readFile(path, &golden) && golden == frame;
            if (!same) std::printf("  fixture %s differs from the renderer\n", path.c_str());
            CHECK_MSG("golden frame matches its fixture", same);
        }
    }
}

void testDashboardContent() {
    DashModel m = synthModel(2);
    DashView v = plainView(80);
    const std::string frame = renderDashboard(m, v);
    const std::string title = "(o> CanaryMiner 1.0.3  -  rig1";
    CHECK(has(frame, title.c_str()));  // the title, with the bird mark
    CHECK(has(frame, "mining | PRL | Pool pool.example:5500 | Worker rig1"));
    CHECK(has(frame, "Connection Authorized | Mining session 01:02:05"));
    CHECK(has(frame, "Current 225.90 TH/s"));
    CHECK(has(frame, "HARDWARE"));
    CHECK(has(frame, "RTX 5070 #1"));
    CHECK(has(frame, "112.70"));
    CHECK(has(frame, "156.9 W"));
    CHECK(has(frame, "SESSION SHARES"));
    CHECK(has(frame, "Stale local/pool"));
    CHECK(has(frame, "TOTAL"));
    CHECK(has(frame, "Donation"));
    CHECK(has(frame, "Local stale was not sent. Rejected = pool rejections only."));
    CHECK(has(frame, "RECENT EVENTS - UTC"));
    CHECK(has(frame, "12:03:10  GPU 1: donation window end (+27 accepted)"));
    CHECK(has(frame, "Data age 9.4s"));
    CHECK(has(frame, "[D] Details [L] Log [M]"));
    CHECK(has(frame, "[S] Settings"));
    CHECK(has(frame, "Quit"));
    CHECK(has(frame, "Rows 1-"));
    // the title closes the frame
    CHECK(frame.size() >= title.size() && frame.compare(frame.size() - title.size(), title.size(), title) == 0);

    // 80 columns drops Submitted and Retired; 100 and wider keeps them and the Core/Mem columns
    CHECK(!has(frame, "Retired"));
    CHECK(!has(frame, "Submitted"));
    CHECK(has(frame, "Core MHz"));
    DashView wideView = plainView(100);
    const std::string wide = renderDashboard(m, wideView);
    CHECK(has(wide, "Submitted"));
    CHECK(has(wide, "Retired"));

    // a fixed-width table never spills at any width, even with eight GPUs
    for (int cols : {60, 80, 100, 120}) {
        DashModel eight = synthModel(8);
        DashView vv = plainView(cols);
        checkWidth(renderDashboard(eight, vv), cols);
    }

    // the details page carries the PCI bus, restarts and the last error; the main page does not
    DashModel eight = synthModel(8);
    DashView details = plainView(80);
    details.page = DashPage::Details;
    const std::string det = renderDashboard(eight, details);
    CHECK(has(det, "DETAILS"));
    CHECK(has(det, "pci 0000:08:00.0"));
    CHECK(has(det, "Restarts 2"));
    CHECK(has(det, "Last error: exited with code 9; restart in 10 s (restart 2)"));
    CHECK(!has(frame, "pci 0000:01:00.0"));
    DashView logView = plainView(80);
    logView.page = DashPage::Log;
    const std::string logFrame = renderDashboard(m, logView);
    CHECK(has(logFrame, "WORKER OUTPUT (redacted)"));
    CHECK(has(logFrame, "GPU 0: worker output line"));
}

void testDashboardColours() {
    DashModel m = synthModel(2);
    DashView truecolour = plainView(100);
    truecolour.color = ColorLevel::TrueColor;
    const std::string painted = renderDashboard(m, truecolour);
    CHECK(has(painted, "\x1b[38;2;255;210;31m"));   // canary yellow: the live telemetry numbers
    CHECK(has(painted, "\x1b[38;2;255;243;176m"));  // soft yellow-white: the donation window
    CHECK(has(painted, "\x1b[92m"));                // private-viewer green: Mining, Authorized, accepted events
    CHECK(has(painted, "\xe2\x94\x80"));            // box-drawing rules on a colour terminal
    DashView plain = plainView(100);
    std::string unpainted = stripAnsi(painted);     // colour changes nothing but the paint (and '-' rules become box lines)
    for (size_t at; (at = unpainted.find("\xe2\x94\x80")) != std::string::npos;) unpainted.replace(at, 3, "-");
    CHECK(unpainted == renderDashboard(m, plain));
    dash_detail::g_dashBoxRules = false;            // a console without UTF-8 keeps '-' rules
    CHECK(!has(renderDashboard(m, truecolour), "\xe2\x94\x80"));
    dash_detail::g_dashBoxRules = true;

    DashView palette = plainView(100);
    palette.color = ColorLevel::Palette256;
    CHECK(has(renderDashboard(m, palette), "\x1b[38;5;220m"));
    DashView basic = plainView(100);
    basic.color = ColorLevel::Basic16;
    CHECK(has(renderDashboard(m, basic), "\x1b[93m"));

    // the warm-up note shows for the first 5 minutes of a session only
    DashModel early = synthModel(1);
    early.sessionSeconds = 30;
    DashView v80 = plainView(100);
    CHECK(has(renderDashboard(early, v80), "Allow about 5 minutes for the hashrate to stabilize."));
    early.sessionSeconds = 300;
    CHECK(!has(renderDashboard(early, v80), "Allow about 5 minutes"));

    // the state to tone map: colour is never the only signal, so each state also has its label in the frame
    CHECK(dash_detail::stateTone("Mining") == Tone::Green);  // as in the private viewer
    CHECK(dash_detail::connectionTone("Authorized") == Tone::Green);
    CHECK(dash_detail::eventTone("GPU 0: accepted +1 share(s)") == Tone::Green);
    CHECK(dash_detail::stateTone("Donation") == Tone::Donation);
    CHECK(dash_detail::stateTone("Connecting") == Tone::Amber);
    CHECK(dash_detail::stateTone("Restarting") == Tone::Amber);
    CHECK(dash_detail::stateTone("Error") == Tone::Red);
    CHECK(dash_detail::stateTone("Stopped") == Tone::Red);
    CHECK(dash_detail::birdTone(synthModel(1)) == Tone::Canary);
    DashModel failing = synthModel(2);
    failing.gpus[0].state = "Error";
    CHECK(dash_detail::birdTone(failing) == Tone::Red);
}

void testDashboardKeysAndWindow() {
    DashModel m = synthModel(8);
    DashView v = plainView(80, 20);
    CHECK(handleDashKey(v, 'd') && v.page == DashPage::Details);
    CHECK(handleDashKey(v, 'D') && v.page == DashPage::Main);
    CHECK(handleDashKey(v, 'l') && v.page == DashPage::Log);
    CHECK(handleDashKey(v, 'm') && v.page == DashPage::Main);
    CHECK(!handleDashKey(v, 'x'));

    // a 20-row terminal: the frame is one row short of it, the footer stays at the bottom, the page scrolls
    const std::string first = renderDashboard(m, v);
    CHECK(countLines(first) == 19);
    CHECK(has(first, "Rows 1-"));
    CHECK(has(first, "(o> CanaryMiner"));
    CHECK(handleDashKey(v, kKeyPageDown));
    const std::string paged = renderDashboard(m, v);
    CHECK(v.scroll > 0);
    CHECK(has(paged, ("Rows " + std::to_string(v.scroll + 1) + "-").c_str()));
    CHECK(countLines(paged) == 19);
    CHECK(!has(paged, "HARDWARE\n"));  // the header scrolled off the top

    // scrolling past the end stops at the last page: its row counter ends at the page length
    DashView full = plainView(80, 0);
    const std::string whole = renderDashboard(m, full);
    const size_t pageLength = std::stoul(whole.substr(whole.find('/', whole.find("Rows 1-")) + 1));
    for (int i = 0; i < 200; ++i) handleDashKey(v, kKeyDown);
    const std::string end = renderDashboard(m, v);
    CHECK(has(end, ("-" + std::to_string(pageLength) + "/" + std::to_string(pageLength)).c_str()));
    CHECK(v.scroll < 200);
    CHECK(countLines(end) == 19);
    DashView up = plainView(80, 20);
    up.scroll = -5;
    renderDashboard(m, up);
    CHECK(up.scroll == 0);  // never above the top
    DashView farView = plainView(80, 20);
    farView.scroll = 10000;
    renderDashboard(m, farView);
    CHECK(farView.scroll < 10000);  // clamped to the end of the page
}

void testDashboardModel() {
    SupervisorOptions o = baseOptions();
    std::vector<WorkerView> views(2);
    views[0].seed.index = 0;
    views[1].seed.index = 1;
    views[0].state = "Mining";
    views[1].state = "Connecting";
    views[0].lastSampleMs = 1000;
    StatsSnapshot agg = aggregateSnapshot(o, views, 1.0, "running");
    DashModel m = dashboardModel(o, views, agg, 1.0, 10300, {}, {});
    CHECK(m.connection == "Authorized");
    CHECK(m.gpus[0].sampleAgeS > 9.29 && m.gpus[0].sampleAgeS < 9.31);  // 9.3 s since the last stats sample
    CHECK(m.gpus[1].sampleAgeS < 0);                                    // never sampled
    views[0].lastSampleMs = 10400;  // sampled just after nowMs was read: clamps to 0, never wraps to 1.8e16 s
    m = dashboardModel(o, views, agg, 1.0, 10300, {}, {});
    CHECK(m.gpus[0].sampleAgeS == 0.0);
    views[0].lastSampleMs = 1000;
    views[0].state = "Error";
    views[1].state = "Error";
    m = dashboardModel(o, views, aggregateSnapshot(o, views, 1.0, "running"), 1.0, 10300, {}, {});
    CHECK(m.connection == "Error");
    views[0].state = "Stopped";
    views[1].state = "Stopped";
    m = dashboardModel(o, views, aggregateSnapshot(o, views, 1.0, "running"), 1.0, 10300, {}, {});
    CHECK(m.connection == "Stopped");
    views[0].state = "Connecting";
    views[1].state = "Connecting";
    m = dashboardModel(o, views, aggregateSnapshot(o, views, 1.0, "running"), 1.0, 10300, {}, {});
    CHECK(m.connection == "Connecting");
    // no data at all: the footer says so instead of showing a number
    DashModel none;
    DashView noneView = plainView(80);
    CHECK(has(renderDashboard(none, noneView), "Data age N/A"));
}

void testPlainSummary() {
    const std::string line = renderPlainSummary(sampleModel(), 0);
    CHECK(line.size() > 2 && line[0] == '[');
    CHECK(has(line, "Current 412.2 TH/s"));
    CHECK(has(line, "accepted 15"));
    CHECK(has(line, "GPU0 Mining"));
    CHECK(has(line, "GPU1 Donation"));
    CHECK(!has(line, "prl1"));
}

void testChildPipes() {
    std::mutex mu;
    std::vector<std::string> lines;
    ChildProcess child;
    std::string err;
    const std::string exe = selfExecutablePath();
    CHECK(!exe.empty());
    const bool started = child.start(exe, {kFakeChild}, [&](const std::string &line) {
        std::lock_guard<std::mutex> g(mu);
        lines.push_back(line);
    }, &err);
    CHECK_MSG("child starts", started);
    if (!started) return;
    child.closeStdin();  // the stop request: the child exits 3 after its output
    int code = -1;
    CHECK(child.waitFor(15000, &code));
    CHECK(code == 3);
    child.joinReader();
    std::lock_guard<std::mutex> g(mu);
    bool hello = false, errLine = false;
    for (const std::string &l : lines) {
        hello = hello || l == "hello from child";
        errLine = errLine || l == "err line";
    }
    CHECK(hello);
    CHECK(errLine);

    ChildProcess crasher;
    CHECK(crasher.start(exe, {kFakeCrash}, [](const std::string &) {}, &err));
    int crashCode = -1;
    CHECK(crasher.waitFor(15000, &crashCode));
    CHECK(crashCode == 9);
    crasher.joinReader();
}

/** Stops long-lived fake workers after `stopAfterMs` of observed admission, not helper startup. */
int supervisedRun(const std::vector<std::string> &userArgs, int workers, uint64_t stopAfterMs, SupervisorTuning *tuning = nullptr, EnergyCaptureFactory capture = {}, bool noEnergy = false, EnergyRuntimeFactory runtime = {}, ForecastSinkFactory forecast = {}, BillingReviewAccess billing = {}, MarketReferenceFactory market = {}, bool noMarket = false, bool dashboard = false, MarketReferenceFactory reward = {}) {
    volatile sig_atomic_t stop = 0;
    SupervisorOptions o = baseOptions();
    o.exe = selfExecutablePath();
    o.userArgs = userArgs;
    for (int i = 0; i < workers; ++i) o.seeds.push_back(seed(i));
    o.workerPortBase = 18990;
    o.drainMs = 1000;
    o.stop = &stop;
    o.dashboard = dashboard;
    o.tuning = tuning;
    o.energyCaptureFactory=std::move(capture);o.noEnergy=noEnergy;
    o.energyRuntimeFactory=std::move(runtime);
    o.forecastFactory=std::move(forecast);
    o.billingReviewAccess=std::move(billing);
    o.marketReferenceFactory=std::move(market);o.noMarket=noMarket;
    o.rewardReferenceFactory=std::move(reward);
    std::atomic<bool> finished{false},admitted{false};
    class Reader final:public DisplaySampleReader {public:
        DisplaySampleReading read(size_t,const std::atomic<bool> &)override{
            DisplaySampleReading out;out.statsObserved=out.powerBegan=out.powerFinished=displaySampleTime();return out;
        }
    };
    o.displaySampleFactory=[&](const std::vector<DisplaySampleTarget> &)->std::unique_ptr<DisplaySampleReader>{
        admitted=true;return std::make_unique<Reader>(); // actual post-worker sampling request; no sensor/network I/O
    };
    const bool awaitAdmission=!userArgs.empty()&&(userArgs.front()==kFakeChild||userArgs.front()==kFakeHang);
    bool admissionTimedOut=false;
    std::thread timer([&] {
        const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(10);
        while(awaitAdmission&&!admitted.load()&&!finished.load()&&std::chrono::steady_clock::now()<until)
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        if(awaitAdmission&&!admitted.load()&&!finished.load()){admissionTimedOut=true;stop=1;return;}
        for (uint64_t t = 0; t < stopAfterMs / 20 && !finished.load(); ++t) std::this_thread::sleep_for(std::chrono::milliseconds(20));
        stop = 1;
    });
    Supervisor sup(std::move(o));
    const int rc = sup.run();
    finished = true;
    timer.join();
    CHECK(!admissionTimedOut);
    return rc;
}

#if defined(_WIN32)
/** Try to signal the parent's event. A reused numeric handle in this process is NOT evidence of inheritance. */
int handleProbeChild(const char *value) {
    const HANDLE h = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(strtoull(value, nullptr, 10)));
    SetEvent(h);  // a missing/different handle cannot signal the exact object the parent observes
    return 0;
}

/** A pipe end and an unrelated inheritable event are both inheritable in the parent. Only the pipe ends may reach the worker. */
void testHandleListInheritance() {
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE unrelated = CreateEventA(&sa, TRUE, FALSE, nullptr);
    CHECK(unrelated != nullptr);
    if (!unrelated) return;
    std::string err;
    ChildProcess child;
    const std::string value = std::to_string(static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(unrelated)));
    CHECK(child.start(selfExecutablePath(), {kHandleProbe, value}, [](const std::string &) {}, &err));
    int code = -1;
    CHECK(child.waitFor(15000, &code));
    CHECK(code == 0);
    CHECK_MSG("unrelated event object is not inherited by the worker", WaitForSingleObject(unrelated, 0) == WAIT_TIMEOUT);
    child.joinReader();

    // Positive control: unrestricted inheritance really must signal this exact parent event.
    // This proves the oracle would detect removing the production handle allow-list.
    const std::string command = "\"" + selfExecutablePath() + "\" " + kHandleProbe + " " + value;
    std::vector<char> mutableCommand(command.begin(), command.end());
    mutableCommand.push_back('\0');
    STARTUPINFOA startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    const BOOL created = CreateProcessA(nullptr, mutableCommand.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &process);
    CHECK_MSG("positive control starts with unrestricted inheritance", created != FALSE);
    if (created) {
        CHECK(WaitForSingleObject(process.hProcess, 15000) == WAIT_OBJECT_0);
        CHECK_MSG("inherited event is observable in the parent", WaitForSingleObject(unrelated, 0) == WAIT_OBJECT_0);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
    CloseHandle(unrelated);
}
#endif

void testSupervisedStop() {
    // two workers mine; a stop request closes both stdins; both drain (exit 3) and the run ends cleanly
    unsigned stops=0,reads=0;BillingReviewAccess billing;
    billing.requestStop=[&]{++stops;};billing.snapshot=[&](){++reads;return std::shared_ptr<const BillingOwnerSnapshot>{};};
    CHECK(supervisedRun({kFakeChild}, 2, 1500,nullptr,{},false,{},{},billing) == kExitOk);
    CHECK(stops==1&&reads==0);
}

struct TuningHookProbe final : SupervisorTuning {
    std::vector<std::string> calls;
    void start(uint64_t, std::vector<std::string> *events) override {
        calls.push_back("start");
        events->push_back("tuning hook started");
    }
    void tick(uint64_t, std::vector<std::string> *) override { calls.push_back("tick"); }
    void stop(std::vector<std::string> *events) override {
        calls.push_back("stop");
        events->push_back("tuning hook stopped");
    }
};

void testTuningHookOnForcedStop() {
    TuningHookProbe probe;
    CHECK(supervisedRun({kFakeHang}, 1, 500, &probe) == kExitShutdownForced);
    CHECK(probe.calls.size() >= 3 && probe.calls.front() == "start" && probe.calls.back() == "stop");
    bool sawTick = false;
    for (const std::string &call : probe.calls) sawTick = sawTick || call == "tick";
    CHECK(sawTick);
}

void testSupervisedRestartBudget() {
    // a worker that crashes at once is restarted after 10 s, three times within the hour; the fourth crash ends the run with an error
    CHECK(supervisedRun({kFakeCrash}, 1, 120000) == kExitFaultLatched);
}

void testStopAlreadyRequested() {
    volatile sig_atomic_t stop = 1;
    auto options = baseOptions();
    options.dashboard = true;
    options.exe = "must-not-be-executed";
    options.seeds = {seed(0)};
    options.stop = &stop;
    TuningHookProbe probe;
    options.tuning = &probe;
    unsigned factories=0;options.energyCaptureFactory=[&]()->std::unique_ptr<EnergyCaptureSink>{++factories;return {};};
    options.energyRuntimeFactory=[&](bool,bool)->std::unique_ptr<EnergyRuntime>{++factories;return {};};
    options.forecastFactory=[&](bool,bool)->std::unique_ptr<ForecastSink>{++factories;return {};};
    options.marketReferenceFactory=[&]()->std::unique_ptr<MarketReferenceSink>{++factories;return {};};
    options.rewardReferenceFactory=[&]()->std::unique_ptr<MarketReferenceSink>{++factories;return {};};
    unsigned billingStops=0;options.billingReviewAccess.requestStop=[&]{++billingStops;};
    Supervisor supervisor(std::move(options));
    CHECK(supervisor.run() == kExitOk);
    CHECK(probe.calls.empty());
    CHECK(factories==0);
    CHECK(billingStops==1);
}

struct CaptureProbeState {unsigned factories=0,starts=0,samples=0,ticks=0,stops=0;bool revoked=false,late=false;std::vector<std::string> devices;};
class CaptureProbe final:public EnergyRuntime {
    CaptureProbeState &state_;
   public:
    explicit CaptureProbe(CaptureProbeState &s):state_(s){}
    bool start(uint64_t g,const std::vector<std::string> &ids)override{CHECK(g>0);++state_.starts;state_.devices=ids;return true;}
    EnergyCaptureAdmission submit(uint64_t,const SessionPowerInput &in)override{
        ++state_.samples;state_.late=state_.late||state_.revoked;CHECK(in.channel<state_.devices.size()&&in.utcMs>0);return EnergyCaptureAdmission::Buffered;
    }
    void tick(int64_t,uint64_t)override{++state_.ticks;state_.late=state_.late||state_.revoked;}
    void markGap(uint64_t)override{}
    EnergyHistoryAdmission inspect(uint64_t,uint64_t)override{return EnergyHistoryAdmission::NotReady;}
    EnergyHistoryAdmission retryReviewed(uint64_t,uint64_t)override{return EnergyHistoryAdmission::NotReady;}
    void requestStop()override{state_.revoked=true;}
    void stop()override{CHECK(state_.revoked);++state_.stops;}
    std::shared_ptr<const EnergyCaptureSnapshot> snapshot()const override{return std::make_shared<const EnergyCaptureSnapshot>();}
    std::shared_ptr<const EnergyAuthorizationSnapshot> authorizationSnapshot()const override{return std::make_shared<const EnergyAuthorizationSnapshot>();}
    EnergyHistoryAdmission authorize(uint64_t,uint64_t,const EnergyAuthorizationCommand &)override{return EnergyHistoryAdmission::NotReady;}
    EnergyHistoryAdmission acknowledge(uint64_t,uint64_t)override{return EnergyHistoryAdmission::NotReady;}
    std::vector<std::string> selectedDevices()const override{return state_.devices;}
};
void testCaptureBridge(){
    CaptureProbeState s;auto factory=[&]()->std::unique_ptr<EnergyCaptureSink>{++s.factories;return std::make_unique<CaptureProbe>(s);};
    CHECK(supervisedRun({kFakeChild},2,1200,nullptr,factory)==kExitOk);
    CHECK(s.factories==1&&s.starts==1&&s.samples>=2&&s.ticks>=1&&s.stops==1&&s.revoked&&!s.late);
    CHECK(s.devices==std::vector<std::string>({seed(0).uuid,seed(1).uuid}));
    CaptureProbeState disabled;auto no=[&]()->std::unique_ptr<EnergyCaptureSink>{++disabled.factories;return std::make_unique<CaptureProbe>(disabled);};
    CHECK(supervisedRun({kFakeChild},1,500,nullptr,no,true)==kExitOk);CHECK(disabled.factories==0);
    for(bool cli:{false,true}){
        CaptureProbeState runtime;auto native=[&](bool mining,bool disabled)->std::unique_ptr<EnergyRuntime>{CHECK(mining&&disabled==cli);++runtime.factories;return std::make_unique<CaptureProbe>(runtime);};
        CHECK(supervisedRun({kFakeChild},1,500,nullptr,{},cli,native)==kExitOk);
        CHECK(runtime.factories==1&&runtime.starts==1&&runtime.ticks>0&&runtime.stops==1&&runtime.revoked&&!runtime.late);
    }
    volatile sig_atomic_t stop=0;CaptureProbeState late;auto options=baseOptions();options.exe="must-not-be-executed";options.stop=&stop;
    options.energyRuntimeFactory=[&](bool,bool)->std::unique_ptr<EnergyRuntime>{++late.factories;stop=1;return std::make_unique<CaptureProbe>(late);};
    Supervisor supervisor(std::move(options));CHECK(supervisor.run()==kExitOk&&late.factories==1&&late.starts==0&&late.revoked);
}

class ForecastProbe final:public ForecastSink {
    CaptureProbeState &state_;
   public:
    explicit ForecastProbe(CaptureProbeState &s):state_(s){}
    bool start(uint64_t g)override{CHECK(g>0);++state_.starts;return true;}
    void requestStop()override{state_.revoked=true;}
    void stop()override{CHECK(state_.revoked);++state_.stops;}
    std::shared_ptr<const ForecastOwnerSnapshot> snapshot()const override{++state_.samples;return std::make_shared<const ForecastOwnerSnapshot>();}
};
void testForecastBridge(){
    for(bool noEnergy:{false,true}){CaptureProbeState state;
        auto factory=[&](bool market,bool energy)->std::unique_ptr<ForecastSink>{CHECK(!market&&energy==noEnergy);++state.factories;return std::make_unique<ForecastProbe>(state);};
        CHECK(supervisedRun({kFakeChild},1,500,nullptr,{},noEnergy,{},factory)==kExitOk);
        CHECK(state.factories==1&&state.starts==1&&state.samples>0&&state.stops==1&&state.revoked);}
    volatile sig_atomic_t stop=0;CaptureProbeState state;auto options=baseOptions();options.exe="must-not-be-executed";options.stop=&stop;
    options.forecastFactory=[&](bool,bool)->std::unique_ptr<ForecastSink>{++state.factories;stop=1;return std::make_unique<ForecastProbe>(state);};
    Supervisor supervisor(std::move(options));CHECK(supervisor.run()==kExitOk&&state.factories==1&&state.starts==0&&state.revoked);
}
class MarketProbe final:public MarketReferenceSink {
    CaptureProbeState &state_;bool admit_;volatile sig_atomic_t *signal_;const bool *fleetJoined_;
   public:
    explicit MarketProbe(CaptureProbeState &s,bool admit=true,volatile sig_atomic_t *signal=nullptr,const bool *fleetJoined=nullptr):state_(s),admit_(admit),signal_(signal),fleetJoined_(fleetJoined){}
    bool start(uint64_t generation)override{CHECK(generation>0);++state_.starts;if(signal_)*signal_=1;return admit_;}
    PublicMarketView view(uint64_t utc,uint64_t mono)const override{CHECK(utc>0&&mono>0);++state_.samples;state_.late=state_.late||state_.revoked;
        PublicMarketView view;view.enabled=true;view.lines={"SYNTHETIC REFERENCE SINK - NOT LIVE; not income or mining authority"};return view;}
    void requestStop()override{state_.revoked=true;}
    void stop()override{CHECK(state_.revoked&&(!fleetJoined_||*fleetJoined_));++state_.stops;}
};
MarketReferenceFactory rewardProbeFactory(CaptureProbeState &state,const bool *fleetJoined=nullptr) {
    return [&state,fleetJoined] {
        ++state.factories;
        return std::make_unique<MarketProbe>(state,true,nullptr,fleetJoined);
    };
}
class MarketJoinOrderFleet final:public WorkerFleet {
    bool &joined_,revoked_=false;
   public:
    explicit MarketJoinOrderFleet(bool &joined):joined_(joined){}
    bool start(unsigned slots,GameGuardTime)override{return slots==1;}
    bool launch(unsigned,std::filesystem::path,std::vector<std::string>,unsigned,GameGuardTime)override{return true;}
    void tick(GameGuardTime,const WorkerFleetEvidence &)override{}
    WorkerFleetState state()const override{return WorkerFleetState::Active;}
    WorkerFleetSnapshot snapshot(unsigned)const override{WorkerFleetSnapshot view;view.requested=view.done=true;view.reaped=joined_;view.exitCode=0;return view;}
    std::vector<std::string> takeLines(unsigned)override{return {};}
    void requestStop()override{revoked_=true;}
    void stop()override{CHECK(revoked_);joined_=true;}
};
void testMarketReferenceBridge(){
    {CaptureProbeState state,reward;bool fleetJoined=false;auto options=baseOptions();options.dashboard=true;options.seeds={seed(0)};options.exe="must-not-be-executed";
        options.workerFleetFactory=[&](const SessionIntent &,SessionToken)->std::unique_ptr<WorkerFleet>{return std::make_unique<MarketJoinOrderFleet>(fleetJoined);};
        options.marketReferenceFactory=[&]()->std::unique_ptr<MarketReferenceSink>{++state.factories;return std::make_unique<MarketProbe>(state,true,nullptr,&fleetJoined);};
        options.rewardReferenceFactory=rewardProbeFactory(reward,&fleetJoined);
        Supervisor supervisor(std::move(options));CHECK(supervisor.run()==kExitOk&&fleetJoined&&state.factories==1&&state.starts==1&&state.stops==1&&state.revoked&&!state.late);
        CHECK(reward.factories==1&&reward.starts==1&&reward.stops==1&&reward.revoked&&!reward.late);}
    {CaptureProbeState state;auto options=baseOptions();options.dashboard=true;
        options.marketReferenceFactory=[&]()->std::unique_ptr<MarketReferenceSink>{++state.factories;return std::make_unique<MarketProbe>(state);};
        Supervisor supervisor(std::move(options));CHECK(supervisor.run()==kExitOk&&state.factories==1&&state.starts==1&&state.samples==0&&state.stops==1&&state.revoked&&!state.late);}
    for(bool dashboard:{false,true})for(bool disabled:{false,true}){CaptureProbeState state,reward;
        auto factory=[&]()->std::unique_ptr<MarketReferenceSink>{++state.factories;return std::make_unique<MarketProbe>(state);};
        CHECK(supervisedRun({kFakeChild},2,500,nullptr,{},false,{},{},{},factory,disabled,dashboard,rewardProbeFactory(reward))==kExitOk);
        const bool active=dashboard&&!disabled;CHECK(state.factories==(active?1u:0u)&&state.starts==(active?1u:0u)&&state.stops==(active?1u:0u)&&!state.late);
        CHECK(reward.factories==state.factories&&reward.starts==state.starts&&reward.stops==state.stops&&!reward.late);
        CHECK(active?(reward.samples>0&&reward.revoked):reward.samples==0);
        CHECK(active?(state.samples>0&&state.revoked):state.samples==0);}
    {volatile sig_atomic_t stop=0;CaptureProbeState state;auto options=baseOptions();options.exe="must-not-be-executed";options.stop=&stop;options.dashboard=true;
        options.marketReferenceFactory=[&]()->std::unique_ptr<MarketReferenceSink>{++state.factories;stop=1;return std::make_unique<MarketProbe>(state);};
        Supervisor supervisor(std::move(options));CHECK(supervisor.run()==kExitOk&&state.factories==1&&state.starts==0&&state.samples==0&&state.revoked&&state.stops==1);}
    {volatile sig_atomic_t stop=0;CaptureProbeState state;auto options=baseOptions();options.exe="must-not-be-executed";options.stop=&stop;options.dashboard=true;
        options.marketReferenceFactory=[&]()->std::unique_ptr<MarketReferenceSink>{++state.factories;return std::make_unique<MarketProbe>(state,true,&stop);};
        Supervisor supervisor(std::move(options));CHECK(supervisor.run()==kExitOk&&state.factories==1&&state.starts==1&&state.samples==0&&state.revoked&&state.stops==1);}
    {CaptureProbeState state;auto failed=[&]()->std::unique_ptr<MarketReferenceSink>{++state.factories;return std::make_unique<MarketProbe>(state,false);};
        CHECK(supervisedRun({kFakeChild},1,500,nullptr,{},false,{},{},{},failed,false,true)==kExitOk);
        CHECK(state.factories==1&&state.starts==1&&state.samples==0&&state.revoked&&state.stops==1);}
    {unsigned factories=0;auto missing=[&]()->std::unique_ptr<MarketReferenceSink>{++factories;return {};};
        CHECK(supervisedRun({kFakeChild},1,500,nullptr,{},false,{},{},{},missing,false,true)==kExitOk&&factories==1);}
    {unsigned factories=0;auto throwing=[&]()->std::unique_ptr<MarketReferenceSink>{++factories;throw std::runtime_error("synthetic private exception text must not enter events");};
        CHECK(supervisedRun({kFakeChild},1,500,nullptr,{},false,{},{},{},throwing,false,true)==kExitOk&&factories==1);}
    {const auto dir=std::filesystem::path(makeScratchDir("market-source-conflict"));const auto path=dir/"manual-market.json";
        ManualMarketPreferences manual;manual.enabled=true;manual.prlUsdt="2.5";manual.prlAsOfUtc=manual.confirmedUtc=1800000000;
        std::ofstream(path,std::ios::binary)<<manualMarketJson(manual);unsigned factories=0;auto options=baseOptions();options.dashboard=true;
        options.manualMarketPreferencesPath=path.u8string();options.manualMarketFactory=makeManualMarketProjector;
        options.marketReferenceFactory=[&]()->std::unique_ptr<MarketReferenceSink>{++factories;return {};};
        Supervisor supervisor(std::move(options));CHECK(supervisor.run()==kExitOk&&factories==0);
        std::ifstream original(path,std::ios::binary);const std::string bytes{std::istreambuf_iterator<char>(original),{}};original.close();CHECK(bytes==manualMarketJson(manual));std::filesystem::remove_all(dir);}
}
}  // namespace

static void testTransportAggregation() {
    auto options=baseOptions();options.seeds={seed(0),seed(1)};
    const uint64_t now=20000;
    std::vector<WorkerView> views(2);
    for(std::size_t i=0;i<views.size();++i){auto &v=views[i];v.seed=seed(static_cast<int>(i));v.haveStats=true;v.state="Mining";
        v.lastSampleMs=now-10;v.stats.state="running";v.stats.poolTransport={{PoolTransportSecurity::VerifiedTls,PoolTransportError::None,8048,now-20},false};}
    auto observe=[&](uint64_t at=20000,const std::string &state="running"){return aggregateSnapshot(options,views,1,state,at).poolTransport;};
    CHECK(observe().observation.security==PoolTransportSecurity::VerifiedTls&&!observe().mixed);
    views[1].stats.poolTransport.observation={PoolTransportSecurity::Plaintext,PoolTransportError::None,7048,now-20};
    CHECK(observe().mixed);
    auto mixed=aggregateSnapshot(options,views,1,"running",now);JsonValue root;std::string error;StatsSnapshot roundtrip;
    CHECK(parseJsonStrict(statsToJson(mixed,now),&root,&error)&&statsFromJson(root,&roundtrip,&error,now)&&roundtrip.poolTransport.mixed);
    views[1].haveStats=false;CHECK(!observe().mixed&&observe().observation.security==PoolTransportSecurity::Unknown);
    views[1]=views[0];views[1].stats.poolTransport.observation.effectivePort=8049;CHECK(observe().mixed);
    views[1]=views[0];views[1].stats.poolTransport.observation.observedMonoMs=now-5000;CHECK(observe().observation.security==PoolTransportSecurity::Unknown);
    views[1]=views[0];views[1].lastSampleMs=now+1;CHECK(observe().observation.security==PoolTransportSecurity::Unknown);
    for(const auto *state:{"Stopped","Error","Restarting"}){views[1]=views[0];views[1].state=state;CHECK(observe().observation.security==PoolTransportSecurity::Unknown);}
    views[1]=views[0];CHECK(observe(now,"draining").observation.security==PoolTransportSecurity::Unknown);
    CHECK(observe(now,"stopped").observation.security==PoolTransportSecurity::Unknown);
    CHECK(observe(now+5000).observation.security==PoolTransportSecurity::Unknown);
    const auto active = [&](WorkerView &view, PoolTransportSecurity security, uint16_t port) {
        view.stats.fee.enabled = true;
        view.stats.fee.state = "donation";
        view.stats.fee.windowActive = true;
        view.stats.fee.transport = {{security, PoolTransportError::None, port, now-20}, false};
    };
    for (auto &view : views) view.donationWindowObservedMs = now-10;
    auto donation = [&](const std::string &state="running") { return aggregateSnapshot(options, views, 1, state, now).fee.transport; };
    CHECK(donation().observation.security == PoolTransportSecurity::Unknown);
    active(views[0], PoolTransportSecurity::VerifiedTls, 9443);
    CHECK(donation().observation.effectivePort == 9443 && observe().observation.effectivePort == 8048);
    active(views[1], PoolTransportSecurity::Plaintext, 3333);
    CHECK(donation().mixed && !observe().mixed);
    views[1].stats.fee.transport.observation.observedMonoMs = now-5000;
    CHECK(donation().observation.security == PoolTransportSecurity::Unknown && !donation().mixed);
    views[1].stats.fee.windowActive = false; views[1].stats.fee.state = "user";
    CHECK(donation().observation.effectivePort == 9443);
    views[1].donationWindowObservedMs = now-4999;
    CHECK(donation().observation.observedMonoMs == now-4999 &&
          currentPoolTransport(donation(), now+1).observation.effectivePort == 0);
    views[1].donationWindowObservedMs = now-5000;  // a slow response can complete now with older window evidence
    CHECK(donation().observation.effectivePort == 0 && observe().observation.effectivePort == 8048);
    views[1].donationWindowObservedMs = now-10;
    CHECK(donation("draining").observation.effectivePort == 0);
    views[1].stats.fee.windowStatusKnown = false;
    CHECK(donation().observation.effectivePort == 0);
    const auto withCurrentActive = aggregateSnapshot(options, views, 1, "running", now);
    auto looksActive = [&](const StatsSnapshot &snapshot, uint64_t at) {
        JsonValue payload;
        StatsSnapshot status;
        CHECK(parseJsonStrict(statsToJson(snapshot, at), &payload, &error) &&
              statsFromJson(payload, &status, &error, at));
        return donationWindowObserved(status.fee, at);
    };
    CHECK(looksActive(withCurrentActive, now + 4989));
    CHECK(!looksActive(withCurrentActive, now + 4990));  // HTTP can outlive the last supervisor tick
    views[0].stats.fee.outcomes.accepted = 5;
    views[0].stats.fee.windowStatusKnown = false;  // failed poll retains counters but revokes window data
    auto revoked = aggregateSnapshot(options, views, 1, "running", now);
    CHECK(!looksActive(revoked, now) && revoked.fee.outcomes.accepted == 5);
    views[0].stats.fee.windowStatusKnown = true;
    views[0].donationWindowObservedMs = now - 5000;
    CHECK(!looksActive(aggregateSnapshot(options, views, 1, "running", now), now));
    views.pop_back();CHECK(observe().observation.security==PoolTransportSecurity::Unknown);
}

#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
namespace {
int testNativeDashboardLogLayout() {
    LanguagePreferences preferences;
    preferences.language = "zh-Hans";
    preferences.textOrder = TerminalTextOrder::Logical;

    const auto retainsLine = [&](const std::string &line, int columns) {
        DashModel model;
        model.logEntries.push_back({line, {}, {}, DashLogSeverity::Unclassified});
        DashView view;
        view.page = DashPage::Log;
        view.columns = columns;
        view.rows = 256;
        auto frame = renderChineseDashboard(model, view, preferences);
        if (!frame) return false;
        frame->erase(std::remove(frame->begin(), frame->end(), '\n'), frame->end());
        return frame->find(line) != std::string::npos;
    };

    std::string narrowLine;
    for (int word = 0; word < 138; ++word) narrowLine += "abcdefghijkl ";
    CHECK_MSG("20-column log retains the full 1794-byte printable line", retainsLine(narrowLine, 20));

    const std::string tail = u8" 终端 end-of-8192-byte-log";
    const std::string maximumLine = std::string(8192 - tail.size(), 'x') + tail;
    CHECK_MSG("dashboard retains the full 8192-byte worker log including its tail", retainsLine(maximumLine, 120));

    std::string redactable;
    for (int option = 0; option < 910; ++option) redactable += "--pass x ";
    redactable += "OK";
    const Redactor redactor;
    const auto expanded = "GPU 0: " + redactor.apply(redactable);
    CHECK(redactable.size() == 8192 && expanded.size() > 16384);
    CHECK_MSG("dashboard retains the complete redacted record after expansion", retainsLine(expanded, 120));

    DashModel malformed;
    std::string malformedLine = u8"raw\x1b[31m 登录";
    malformedLine.push_back(static_cast<char>(0xff));
    malformedLine += u8"\u202e 结束";
    malformed.logEntries.push_back({malformedLine, {}, {}, DashLogSeverity::Unclassified});
    DashView safeView;
    safeView.page = DashPage::Log;
    const auto safeFrame = renderChineseDashboard(malformed, safeView, preferences);
    CHECK_MSG("worker log replaces controls and malformed bytes while keeping printable UTF-8",
              safeFrame && safeFrame->find(u8"raw?[31m 登录?? 结束") != safeFrame->npos &&
              safeFrame->find('\x1b') == safeFrame->npos && safeFrame->find('\xff') == safeFrame->npos &&
              safeFrame->find(u8"\u202e") == safeFrame->npos);

    std::string combiningLine;
    for (int cell = 0; cell < 160; ++cell) combiningLine += u8"a\u0301\u0301\u0301\u0301\u0301";
    DashModel model;
    const std::string newest = " newest-200";
    const auto padding = std::string(1800 - combiningLine.size() - newest.size(), 'x');
    for (int index = 0; index < 200; ++index) {
        const auto suffix = index == 199 ? newest : std::string(newest.size(), 'x');
        model.logEntries.push_back({combiningLine + padding + suffix, {}, {}, DashLogSeverity::Unclassified});
    }

    DashView view;
    view.page = DashPage::Log;
    view.columns = 240;
    view.rows = 256;
    const auto following = renderChineseDashboard(model, view, preferences);
    CHECK_MSG("byte-limited following frame shows the newest log line", following && following->find(newest) != following->npos);
    view.logScrollHeld = true;
    view.scroll = 0;
    const auto first = renderChineseDashboard(model, view, preferences);
    CHECK_MSG("manual scroll starts above the newest log line", first && first->find(newest) == first->npos);
    CHECK(handleDashKey(view, kKeyPageDown));
    const auto later = renderChineseDashboard(model, view, preferences);
    CHECK_MSG("Page Down can reach newest log line in a byte-limited frame", later && later->find(newest) != later->npos);
    if (following && first && later) {
        for (const auto *frame : {&*following, &*first, &*later}) {
            const auto rows = std::count(frame->begin(), frame->end(), '\n');
            CHECK(frame->size() + 3 * static_cast<std::size_t>(rows) + 9 <= consoleOutputLimit);
        }
    }

    const auto recordTag = [](int index) { return "[page-record-" + std::to_string(index) + "]"; };
    const auto checkAdjacentPages = [&](const DashModel &records, int columns, int rows, const std::string &scenario) {
        DashView pageView;
        pageView.page = DashPage::Log;
        pageView.columns = columns;
        pageView.rows = rows;
        NativeDashboardLogLayout cache;
        const auto visible = [&] {
            const auto frame = renderChineseDashboard(records, pageView, preferences, &cache);
            std::vector<int> indices;
            if (frame) for (int index = 0; index < 200; ++index)
                if (frame->find(recordTag(index)) != frame->npos) indices.push_back(index);
            return indices;
        };

        const auto tailPage = visible();
        CHECK_MSG((scenario + ": following shows the end of the log").c_str(),
                  !tailPage.empty() && tailPage.front() > 0 && tailPage.back() == 199);
        CHECK(handleDashKey(pageView, kKeyPageUp));
        const auto previousPage = visible();
        CHECK_MSG((scenario + ": Page Up shows the immediately preceding record").c_str(),
                  !tailPage.empty() && !previousPage.empty() && previousPage.front() < tailPage.front() &&
                  std::find(previousPage.begin(), previousPage.end(), tailPage.front() - 1) != previousPage.end());
        CHECK(handleDashKey(pageView, kKeyPageDown));
        const auto nextPage = visible();
        CHECK_MSG((scenario + ": Page Down advances with no gap").c_str(),
                  !previousPage.empty() && !nextPage.empty() && nextPage.front() > previousPage.front() &&
                  nextPage.front() <= previousPage.back() + 1);
        if (!nextPage.empty() && nextPage.back() < 199) {
            CHECK(handleDashKey(pageView, kKeyPageDown));
            const auto lastPage = visible();
            CHECK_MSG((scenario + ": Page Down reaches the bottom while follow is held").c_str(),
                      !lastPage.empty() && lastPage.front() > nextPage.front() &&
                      lastPage.front() <= nextPage.back() + 1 && lastPage.back() == 199);
        }
    };

    std::string denseCell = "a";
    for (int mark = 0; mark < 19; ++mark) denseCell += u8"\u0301";
    std::string denseRecord;
    for (int cell = 0; cell < 200; ++cell) denseRecord += denseCell;
    DashModel mixedPages, shortPages;
    for (int index = 0; index < 200; ++index) {
        const auto tag = recordTag(index);
        shortPages.logEntries.push_back({tag, {}, {}, DashLogSeverity::Unclassified});
        mixedPages.logEntries.push_back({index < 150 ? tag + " " + denseRecord : tag, {}, {}, DashLogSeverity::Unclassified});
    }
    checkAdjacentPages(mixedPages, 240, 256, "mixed byte-limited log");
    checkAdjacentPages(shortPages, 240, 15, "row-limited log with follow control");
    checkAdjacentPages(shortPages, 28, 24, "narrow log with wrapped held status");

    DashModel ring;
    const std::string evicted = "evicted-log-record";
    const std::string repeated = "A repeated record wraps at the narrow width";
    ring.logEntries.assign(200, {repeated, {}, {}, DashLogSeverity::Unclassified});
    ring.logEntries.front().text = evicted;
    DashView ringView;
    ringView.page = DashPage::Log;
    ringView.columns = 80;
    ringView.rows = 256;
    NativeDashboardLogLayout cache;
    const auto original = renderChineseDashboard(ring, ringView, preferences, &cache);
    CHECK(original && original->find(evicted) != original->npos);
    if (original) {
        const auto at = original->find(repeated);
        CHECK(at != original->npos && original->find(repeated, at + repeated.size()) != original->npos);
    }
    CHECK(renderChineseDashboard(ring, ringView, preferences, &cache) == original);

    auto coldView = ringView;
    const std::string added = "added-log-record";
    ring.logEntries.erase(ring.logEntries.begin());
    ring.logEntries.push_back({added, {}, {}, DashLogSeverity::Unclassified});
    const auto updated = renderChineseDashboard(ring, ringView, preferences, &cache);
    CHECK(updated && updated->find(added) != updated->npos && updated->find(evicted) == updated->npos);
    CHECK(updated == renderChineseDashboard(ring, coldView, preferences));

    ringView.columns = 20;
    coldView = ringView;
    const auto resized = renderChineseDashboard(ring, ringView, preferences, &cache);
    CHECK(resized && resized != updated);
    CHECK(resized == renderChineseDashboard(ring, coldView, preferences));
    return finishTests("native dashboard log layout");
}

class LanguageDashboardReader final : public DisplaySampleReader {
    bool trackPowerTime_;
public:
    explicit LanguageDashboardReader(bool trackPowerTime) : trackPowerTime_(trackPowerTime) {}
    DisplaySampleReading read(size_t, const std::atomic<bool> &) override {
        DisplaySampleReading reading;
        if (trackPowerTime_) {
            // The session can observe a gap at a real host-clock instant without any GPU reader or wattage.
            reading.powerBegan = reading.powerFinished = displaySampleTime();
        }
        return reading;
    }
};

class LanguageDashboardFleet final : public WorkerFleet {
    unsigned &launches_;
    bool stopped_ = false;
    bool emittedLog_ = false;
public:
    explicit LanguageDashboardFleet(unsigned &launches) : launches_(launches) {}
    bool start(unsigned slots, GameGuardTime) override { return slots == 1; }
    bool launch(unsigned slot, std::filesystem::path, std::vector<std::string>, unsigned, GameGuardTime) override {
        return slot == 0 && ++launches_ == 1;
    }
    void tick(GameGuardTime, const WorkerFleetEvidence &) override {}
    WorkerFleetState state() const override { return stopped_ ? WorkerFleetState::Stopped : WorkerFleetState::Active; }
    WorkerFleetSnapshot snapshot(unsigned) const override {
        WorkerFleetSnapshot view;
        view.requested = launches_ == 1;
        view.done = view.reaped = stopped_;
        view.exitCode = stopped_ ? 0 : -1;
        return view;
    }
    std::vector<std::string> takeLines(unsigned) override {
        if (launches_ == 0 || emittedLog_) return {};
        emittedLog_ = true;
        return {"Accepted +1 / Error"};
    }
    void requestStop() override { stopped_ = true; }
    void stop() override {}
};

enum class ManualReferenceFixture { None, Shown, Suppressed };
enum class ElectricityFixture { None, Active, Suppressed };

int nativeLanguageDashboard(const std::filesystem::path &directory, const LanguageOverrides &overrides,
                            bool unicodeDevice, bool kryptexHongKong, bool runtimeControls,
                            ManualReferenceFixture manualReference, ElectricityFixture electricity) {
    // Exercise the real dashboard and preference owner with a memory-only fleet and reader.
    const auto state = std::filesystem::absolute(directory);
    const auto languagePath = state / "language-preferences.json";
    unsigned launches = 0;
    auto options = baseOptions();
    options.dashboard = options.noEnergy = options.noMarket = true;
    options.donationOn = false;
    options.seeds = {seed(0)};
    if (unicodeDevice) options.seeds.front().name = u8"显卡测试一二三四五六";
    options.exe = "unused synthetic worker";
    options.stop = &fixtureSignalStop;
    options.uiPreferencesPath = (state / "ui-preferences.json").u8string();
    options.languagePreferencesPath = languagePath.u8string();
    options.gamePreferencesPath = (state / "game-preferences.json").u8string();
    options.poolSecurityPreferencesPath = (state / "pool-security-preferences.json").u8string();
    options.gameContext.running = true;
    options.gameContext.effective = GamePreferences{};
    if (manualReference != ManualReferenceFixture::None) {
        options.manualMarketPreferencesPath = (state / "manual-market-preferences.json").u8string();
        options.manualMarketFactory = makeManualMarketProjector;
        options.noMarket = manualReference == ManualReferenceFixture::Suppressed;
    }
    if (electricity != ElectricityFixture::None) {
        options.electricityPreferencesPath = (state / "electricity-preferences.json").u8string();
        options.energyFactory = makeSessionEnergyOwner;
        options.noEnergy = electricity == ElectricityFixture::Suppressed;
    }
    if (runtimeControls) {
        const auto path = state / "runtime-preferences.json";
        RuntimePreferences defaults;
        if (!RuntimePreferencesStore(path).load(&defaults, nullptr)) return 87;
        options.runtimePreferencesPath = path.u8string();
        options.runtimeContext.running = true;
        options.runtimeContext.cliWorkWait = 0;
        options.runtimeContext.cliNoMarket = true;
        options.runtimeContext.effective = effectiveRuntimePreferences(defaults, options.runtimeContext);
        options.resolvedWorkWait = options.runtimeContext.effective.workWaitMs;
    }
    if (kryptexHongKong) {
        std::ifstream input(state.parent_path() / "config.json", std::ios::binary);
        if (!input) return 87;
        const std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        ProductConfig config;
        if (!parseConfig(text, &config, nullptr) || config.pools.empty()) return 87;
        options.poolMigrationCandidate = poolTlsMigrationCandidate(config);
        options.poolMigrationRuntimeAvailable = true; // independent of a TLS or CUDA build
        options.poolMigrationDonationEnabled = config.donation;
        options.poolEndpoint = config.pools.front().endpoint();
        options.poolPreset = config.pools.front().preset;
    }
    LanguagePreferencesStore store(languagePath);
    LanguagePreferences saved;
    if (!store.load(&saved, nullptr) || !applyLanguageOverrides(saved, overrides, &options.languageContext.requested)) return 85;
    options.languageContext.cliOverrides = overrides.ascii || overrides.language || overrides.formattingLocale;
    class PlaintextReader final : public DisplaySampleReader {
    public:
        DisplaySampleReading read(size_t, const std::atomic<bool> &) override {
            DisplaySampleReading reading;
            reading.statsBegan = reading.statsObserved = displaySampleTime();
            auto &stats = reading.stats.emplace();
            stats.state = "running";
            stats.poolState = "mining";
            stats.poolTransport.observation = {
                PoolTransportSecurity::Plaintext, PoolTransportError::None, 7048, reading.statsObserved.monotonicMs,
            };
            return reading;
        }
    };
    options.displaySampleFactory = [kryptexHongKong, electricity](const std::vector<DisplaySampleTarget> &)
        -> std::unique_ptr<DisplaySampleReader> {
        if (kryptexHongKong) return std::make_unique<PlaintextReader>();
        return std::make_unique<LanguageDashboardReader>(electricity != ElectricityFixture::None);
    };
    options.workerFleetFactory = [&launches](const SessionIntent &, SessionToken) {
        return std::make_unique<LanguageDashboardFleet>(launches);
    };
    Supervisor supervisor(std::move(options));
    const int result = supervisor.run();
    return result == kExitOk && launches != 1 ? 86 : result;
}
} // namespace
#endif

int main(int argc, char **argv) {
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
    if (argc == 2 && std::string(argv[1]) == "--native-language-dashboard-layout-test")
        return testNativeDashboardLogLayout();
    if (argc >= 3 && std::string(argv[1]) == "--native-language-dashboard-test") {
        CliParse cli;
        if (!parseProductCli(argc - 2, argv + 2, &cli, nullptr)) return 85;
        const bool unicodeDevice = cli.rest == std::vector<std::string>{"--fixture-unicode-device"};
        const bool kryptexHongKong = cli.rest == std::vector<std::string>{"--fixture-kryptex-hk"};
        const bool runtimeControls = cli.rest == std::vector<std::string>{"--fixture-runtime-controls"};
        const auto manualReference = cli.rest == std::vector<std::string>{"--fixture-manual-reference"}
            ? ManualReferenceFixture::Shown
            : cli.rest == std::vector<std::string>{"--fixture-manual-reference-no-market"}
                ? ManualReferenceFixture::Suppressed : ManualReferenceFixture::None;
        const auto electricity = cli.rest == std::vector<std::string>{"--fixture-electricity"}
            ? ElectricityFixture::Active
            : cli.rest == std::vector<std::string>{"--fixture-electricity-no-energy"}
                ? ElectricityFixture::Suppressed : ElectricityFixture::None;
        if (!cli.rest.empty() && !unicodeDevice && !kryptexHongKong && !runtimeControls &&
            manualReference == ManualReferenceFixture::None && electricity == ElectricityFixture::None) return 85;
        return nativeLanguageDashboard(std::filesystem::u8path(argv[2]), cli.ov.presentation,
                                       unicodeDevice, kryptexHongKong, runtimeControls, manualReference, electricity);
    }
#endif
    if(argc==2&&std::string(argv[1])=="--market-reference-bridge-test"){
        if(!platformInit())return 83;
        testStopAlreadyRequested();testMarketReferenceBridge();const auto result=finishTests("native market-reference factory, projection, revocation and actual-fleet-join ordering");platformShutdown();return result;
    }
    if (argc >= 2 && std::string(argv[1]) == "--fake-history-child") return fakeHistoryChild(argc, argv);
#if defined(_WIN32)
    if (argc >= 3 && std::string(argv[1]) == kHandleProbe) return handleProbeChild(argv[2]);
    if (argc == 2 && std::string(argv[1]) == "--handle-isolation-test") {
        testHandleListInheritance();
        return finishTests("handle_isolation");
    }
#endif
    if (argc >= 2 && (std::string(argv[1]) == kFakeChild || std::string(argv[1]) == kFakeCrash || std::string(argv[1]) == kFakeHang || std::string(argv[1]) == kFakeLatched))
        return fakeChild(argv[1]);
    const bool meterArchiveSession = argc == 4 && std::string(argv[1]) == "--meter-archive-session-test";
    if (meterArchiveSession || (argc == 3 && (std::string(argv[1]) == "--dashboard-session-test" || std::string(argv[1]) == "--manual-no-market-session-test" || std::string(argv[1]) == "--no-energy-session-test" || std::string(argv[1]) == "--pool-transport-session-test" || std::string(argv[1]) == "--pool-tls-migration-session-test"
#ifdef CANARY_ENERGY_RUNTIME_SUPERVISOR_TEST
        || std::string(argv[1]) == "--energy-runtime-session-test"
#endif
        ))) {
        if (!platformInit()) return 83;
        StatsServer probe;
        std::string error;
        if (!probe.start("127.0.0.1", 0, [] { return "{}"; }, "{}", &error)) return 84;
        const int port = probe.port();
        probe.stop();
        SupervisorOptions options = baseOptions();
        fixtureSignalStop=0;
        std::signal(SIGINT,fixtureStopSignal);
        std::signal(SIGTERM,fixtureStopSignal);
        options.stop=&fixtureSignalStop;
        options.exe = selfExecutablePath();
        options.userArgs = {"--fake-history-child","--fixture-start-count",(std::filesystem::path(argv[2])/"fixture-worker-starts.txt").u8string()};
        options.seeds = {seed(0)};
        options.dashboard = true;
        options.uiPreferencesPath = (std::filesystem::path(argv[2]) / "ui-preferences.json").string();
        options.runtimePreferencesPath = (std::filesystem::path(argv[2]) / "runtime-preferences.json").u8string();
        options.manualMarketPreferencesPath = (std::filesystem::path(argv[2]) / "manual-market-preferences.json").u8string();
        options.manualMarketFactory = makeManualMarketProjector;
        options.gamePreferencesPath = (std::filesystem::path(argv[2]) / "game-preferences.json").u8string();
        options.poolSecurityPreferencesPath=(std::filesystem::path(argv[2])/"pool-security-preferences.json").u8string();
        options.languagePreferencesPath=(std::filesystem::path(argv[2])/"language-preferences.json").u8string();
        options.gameContext.running=true;options.gameContext.effective=GamePreferences{}; // frozen synthetic running session
        options.noMarket = meterArchiveSession || std::string(argv[1]) == "--manual-no-market-session-test";
        options.electricityPreferencesPath = (std::filesystem::path(argv[2]) / "electricity-preferences.json").u8string();
        options.energyFactory = makeSessionEnergyOwner;
        options.noEnergy = meterArchiveSession || std::string(argv[1]) == "--no-energy-session-test";
        if (meterArchiveSession) options.meterArchiveRead = makeMeterArchiveRead(std::filesystem::u8path(argv[3]));
        if(std::string(argv[1])=="--pool-transport-session-test"){
            options.userArgs.insert(options.userArgs.end(),{"--fixture-pool-transport",(std::filesystem::path(argv[2])/"fixture-pool-transport.txt").u8string()});
            options.poolEndpoint="pool-fixture.test:8048";options.resolvedPoolTlsUrl="stratum+ssl://pool-fixture.test:8048";
            options.donationOn=true;options.noEnergy=true;options.noMarket=true;
        }
        if(std::string(argv[1])=="--pool-tls-migration-session-test"){
            std::ifstream input(std::filesystem::path(argv[2])/"config.json",std::ios::binary);
            if(!input)return 87;
            const std::string text((std::istreambuf_iterator<char>(input)),std::istreambuf_iterator<char>());
            ProductConfig config;
            if(!parseConfig(text,&config,&error)||config.pools.empty())return 88;
            options.poolMigrationCandidate=poolTlsMigrationCandidate(config);
            options.poolMigrationRuntimeAvailable=true;
            options.poolMigrationDonationEnabled=config.donation;
            options.poolEndpoint=config.pools.front().endpoint();options.poolPreset=config.pools.front().preset;
            options.donationOn=config.donation;options.noEnergy=true;options.noMarket=true;
            options.userArgs.insert(options.userArgs.end(),{"--fixture-pool-transport",(std::filesystem::path(argv[2])/"fixture-pool-transport.txt").u8string()});
        }
#ifdef CANARY_ENERGY_RUNTIME_SUPERVISOR_TEST
        options.energyRuntimeFactory=[state=std::string(argv[2])](bool mining,bool disabled){return makeNativeEnergyRuntime(state,mining,disabled);};
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        if(std::string_view(argv[1])=="--energy-runtime-session-test"&&
           !LanguagePreferencesStore(std::filesystem::u8path(options.languagePreferencesPath)).load(&options.languageContext.requested,&error)){
            platformShutdown();
            return 85;
        }
#endif
        if(!probe.start("127.0.0.1",0,[]{return "{}";},"{}",&error))return 86;
        options.apiEnabled=true;options.apiPort=probe.port();probe.stop();
        std::ofstream(std::filesystem::path(argv[2])/"fixture-api-port")<<options.apiPort;
#endif
        RuntimePreferences defaults;
        RuntimePreferencesStore defaultsStore(std::filesystem::u8path(options.runtimePreferencesPath));
        if (!defaultsStore.load(&defaults, &error)) return 85;
        options.runtimeContext.running = true;
        options.runtimeContext.cliWorkWait = 0;
        options.runtimeContext.effective = effectiveRuntimePreferences(defaults, options.runtimeContext);
        options.resolvedWorkWait = options.runtimeContext.effective.workWaitMs;
        if (options.runtimeContext.effective.historyEnabled)
            options.historyPath = (std::filesystem::path(argv[2]) / "accepted-history.sqlite3").u8string();
        options.workerPortBase = port;
        Supervisor supervisor(std::move(options));
        const int result = supervisor.run();
        platformShutdown();
        return result;
    }
    testFeedLines();
    testStopAlreadyRequested();
    testCaptureBridge();
    testForecastBridge();
    testMarketReferenceBridge();
    CHECK(supervisedRun({kFakeLatched}, 1, 120000) == kExitFaultLatched);
    testWorkerArgs();
    testStatsRoundTrip();
    testTransportAggregation();
    testAggregate();
    testDashboardGoldens();
    testDashboardContent();
    testDashboardColours();
    testDashboardKeysAndWindow();
    testDashboardModel();
    testPlainSummary();
    testChildPipes();
#if defined(_WIN32)
    testHandleListInheritance();
#endif
    testSupervisedStop();
    testTuningHookOnForcedStop();
    testSupervisedRestartBudget();
    return finishTests("product_supervisor");
}
