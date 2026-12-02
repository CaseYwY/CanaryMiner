// Deliberately misbehaving child for IPC/lifecycle tests. No DNS or TLS calls.
#include "product/public_json_process.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <thread>
#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#else
#include <fcntl.h>
#endif

int main(int argc, char **argv) {
    const bool reward = argc >= 8 && std::string_view(argv[1]) == "6";
    const bool requestClock = reward && argc == 9 && argv[8] == om::publicObservationClockArg;
    if (argc != 8 && !requestClock) return 2;
#if defined(_WIN32)
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    if (std::getenv("CANARY_SYNTHETIC_SECRET") || std::getenv("SSLKEYLOGFILE") || std::getenv("HTTPS_PROXY")) return 3;
#if !defined(_WIN32)
    for (int fd = 3; fd < 1024; ++fd) if (fcntl(fd, F_GETFD) != -1) return 4;
#endif
    const unsigned scenario = static_cast<unsigned>(std::stoul(argv[2]) / 60);
    if (scenario == 2) { std::this_thread::sleep_for(std::chrono::seconds(10)); return 1; }
    if (scenario == 3) { const std::string text(16384, 'x'); std::fwrite(text.data(), 1, text.size(), stdout); return 0; }
    if (scenario == 4) { std::fputs("CMJSON1 0 200 1 0 2\n{}extra", stdout); return 0; }
    if (scenario == 5) { std::fputs("CMJSON1 0 200 1 0 2\n{", stdout); return 0; }
    if (scenario == 7) { std::fputs("CMJSON1 15 200 0 0 0\n", stdout); return 0; }
    if (scenario == 8) { std::fputs("CMJSON1 16 0 0 0 0\n", stdout); return 0; }
    om::PublicJsonResponse response;
    response.status = om::PublicHttpsStatus::Ok; response.httpStatus = 200; response.observedUtc = 1; response.body = "{\"fixture\":true}";
    if (reward) {
        // Select test replies by the caller's header budget. No external clock or network dependency.
        const auto budget = std::string_view(argv[7]);
        const bool stamp = requestClock && budget != "2049";
        if (stamp) {
            response.observedMonoMs = om::publicObservationMonoMs(std::chrono::steady_clock::now());
            if (budget == "2050") response.observedMonoMs = 0;
            if (budget == "2051") response.observedMonoMs = UINT64_MAX;
        }
        response.observedUtc = static_cast<uint64_t>(std::time(nullptr));
        response.retryAfterSeconds = 17;
        if (budget == "2052") {
            response = {};
            response.status = om::PublicHttpsStatus::HttpStatus;
            response.httpStatus = 429;
            response.retryAfterSeconds = 19;
        }
        std::string wire;
        if (!om::encodePublicJsonResponse(response, &wire, stamp)) return 5;
        return std::fwrite(wire.data(), 1, wire.size(), stdout) == wire.size() ? 0 : 5;
    }
    if (std::strcmp(argv[2], "0") == 0 && std::strcmp(argv[3], "0") == 0) {
        response.observedUtc = static_cast<uint64_t>(std::time(nullptr));
        if (std::strcmp(argv[1], "12") == 0)
            response.body = R"({"currency":"PEARL","name":"Pearl","chain":"PEARL","delisted":false,"trade_disabled":false,"chains":[{"name":"PEARL","addr":""}]})";
        else if (std::strcmp(argv[1], "0") == 0)
            response.body = "[{\"currency_pair\":\"PEARL_USDT\",\"last\":\"2.50\"}]";
        else if (std::strcmp(argv[1], "2") == 0)
            response.body = "{\"error\":[],\"result\":{\"USDTZUSD\":{\"c\":[\"0.98\",\"1\"]}}}";
        else return 5;
    }
    std::string wire;
    if (!om::encodePublicJsonResponse(response, &wire)) return 5;
    std::fwrite(wire.data(), 1, wire.size(), stdout);
    return scenario == 6 ? 1 : 0;
}
