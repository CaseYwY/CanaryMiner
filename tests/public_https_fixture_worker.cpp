// Test-only helper: numeric scenario -> explicit loopback fixture. Never linked into the shipping helper.
#include "product/public_https_client.h"
#include "product/public_json_process.h"
#include <cstdio>
#include <filesystem>
#include <fstream>
#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#endif

int main(int argc, char **argv) {
    if (argc != 8 && argc != 9) return 2;
#if defined(_WIN32)
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    const auto from = std::stoull(argv[2]), to = std::stoull(argv[3]);
    const auto directory = std::filesystem::absolute(argv[0]).parent_path();
    const bool rewardClock = argc == 9 && std::string_view(argv[8]) == om::publicObservationClockArg;
    unsigned port = 0;
    unsigned long long scenario = 0;
    if (rewardClock) {
        // Pearl tip requests have no numeric selectors. The test records its loopback port beside the helper.
        if (std::string_view(argv[1]) != "6" || from || to ||
            !(std::ifstream(directory / "reward-clock-scenario") >> port >> scenario) || !port || port > 65535 ||
            (scenario != 1 && scenario != 4)) return 2;
    } else {
        if (to <= from || from % 60 || to % 60 || from / 60 > 65535) return 2;
        port = static_cast<unsigned>(from / 60);
        scenario = (to - from) / 60;
    }
    const bool dnsOverHttps = scenario >= 21 && scenario <= 26;
    if (dnsOverHttps != (argc == 9 && !rewardClock) || (dnsOverHttps && argv[8] != om::publicCloudflareDoh)) return 2;
    const char *paths[] = {"/ok", "/chunked", "/redirect", "/http-error", "/html", "/compressed", "/conflict-header", "/large-header",
        "/large-body", "/chunked-large", "/bad-json", "/invalid-utf8", "/deep-json", "/truncated", "/slow-header", "/slow-body", "/rate-limit"};
    std::string path = scenario >= 1 && scenario <= 17 ? paths[scenario - 1] : "/ok";
    if (scenario >= 27 && scenario <= 38) path = "/retry-" + std::to_string(scenario - 26);
    const char *dohPaths[] = {"/doh-ok", "/doh-refused", "/doh-redirect", "/doh-reserved", "/doh-ok", "/doh-slow"};
    const auto ca = directory / ((scenario == 20 || scenario == 25) ? "untrusted.pem" : "root.pem");
    auto client = om::PublicHttpsTestPeer::create(port, path, ca.string(),
                                                 scenario == 18, scenario != 19, dnsOverHttps ? dohPaths[scenario - 21] : "");
    std::atomic<bool> cancel{false};
    om::PublicHttpsLimits limits{500, 800, 8192, 2048, dnsOverHttps ? argv[8] : ""};
    limits.requestObservationClock = rewardClock;
    om::PublicJsonRequest request;
    if (rewardClock) request.feed = om::PublicFeed::PearlMainnetTip;
    const auto response = client->get(request, cancel, limits);
    std::string wire;
    if (!om::encodePublicJsonResponse(response, &wire, rewardClock)) return 2;
    return std::fwrite(wire.data(), 1, wire.size(), stdout) == wire.size() && std::fflush(stdout) == 0 ? 0 : 2;
}
