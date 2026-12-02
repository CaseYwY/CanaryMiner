// Protocol fixture for the actual one-shot CLI. Does not open any sockets.
#include "product/public_json_process.h"
#include "product/executable_path.h"
#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string_view>
#include <thread>
#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#endif

namespace {

bool readTime(std::string_view value, int64_t &time) {
    const auto end = value.data() + value.size();
    const auto result = std::from_chars(value.data(), end, time);
    return result.ec == std::errc() && result.ptr == end && time >= 0;
}

std::string candleBody(bool pearl, int64_t start, unsigned count, bool prefixGap = false) {
    std::string body = pearl ? "[" : "{\"candles\":[";
    // Reverse order, with a possibly open boundary row. The in-window data uses two price levels.
    for (int i = static_cast<int>(count); i >= 0; --i) {
        if (prefixGap && i == 12) continue;
        if (i != static_cast<int>(count)) body += ',';
        const auto at = start + i * 60;
        const std::string quoted = std::string("\"") + (i < 30 ? (pearl ? "2" : "0.5") : (pearl ? "4" : "1.5")) + '"';
        if (pearl) {
            body += '[' + std::to_string(at * 1000) + ',' + quoted + ',' + quoted + ',' + quoted + ',' + quoted +
                ",\"1\"," + std::to_string((at + 60) * 1000) + ",\"2\"]";
        } else {
            body += "{\"start\":\"" + std::to_string(at) + "\",\"open\":" + quoted + ",\"high\":" + quoted +
                ",\"low\":" + quoted + ",\"close\":" + quoted + ",\"volume\":\"1\"}";
        }
    }
    body += pearl ? "]" : "]}";
    return body;
}

std::string krakenHourBody(int64_t start, int64_t observed, std::string_view mode) {
    std::string body = R"({"error":[],"result":{"USDTZUSD":[)";
    const auto terminal = mode == "kraken-open-in-window" ? 59 : (observed / 60 * 60 - start) / 60;
    for (int i = 0; i <= terminal; ++i) {
        if (mode == "kraken-gap" && i == 12) continue;
        if (i) body += ',';
        auto minute = i;
        if (mode == "kraken-disordered" && (i == 13 || i == 15))
            minute = 28 - i;
        const auto time = start + minute * 60;
        const std::string price = i == terminal ? "\"999\"" : i < 30 ? "\"2\"" : "\"3\"";
        body += '[' + std::to_string(time) + ',' + price + ',' + price + ',' + price + ',' +
            price + ',' + price + ",\"1\",1]";
    }
    body += "],\"last\":" + std::to_string(start + (terminal - 1) * 60) + "}}";
    return body;
}

int sendReceipt(const om::PublicJsonResponse &response, bool requestClock = false) {
    std::string wire;
    if (!om::encodePublicJsonResponse(response, &wire, requestClock)) return 5;
#if defined(_WIN32)
    if (_setmode(_fileno(stdout), _O_BINARY) == -1) return 6;
#endif
    return std::fwrite(wire.data(), 1, wire.size(), stdout) == wire.size() && std::fflush(stdout) == 0 ? 0 : 7;
}

void recordMarketStart(const std::filesystem::path &dir, std::string_view feed) {
    const auto stamp = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    std::ofstream(dir / "market-attempts", std::ios::app) << feed << ' ' << stamp << '\n';
}

}  // namespace

int main(int argc, char **argv) {
    const bool requestClock = argc >= 9 && std::string_view(argv[1]) == "6" && argv[argc - 1] == om::publicObservationClockArg;
    if (requestClock) --argc;
    if (argc != 8 && argc != 9) return 2;
    if (argc == 9 && !om::validPublicDnsServer(argv[8])) return 2;
    const std::string_view feed(argv[1]);
    const bool gateIdentity = feed == "12";
    const bool mexcIdentity = feed == "13";
    const bool krakenHour = feed == "3";
    const bool candles = feed == "4" || feed == "5" || krakenHour;
    const bool indexedHash = feed == "9";
    const bool reward = feed == "6" || indexedHash;
    const bool trades = feed == "7" || feed == "8";
    if (!candles && !reward && !trades && !gateIdentity && !mexcIdentity && feed != "0" && feed != "2") return 3;
    int64_t from = 0, to = 0;
    if (!readTime(argv[2], from) || !readTime(argv[3], to) ||
        (candles ? from < 60 || from % 60 || to - from != 3600 || to > 253402300799LL :
            to || (indexedHash ? from > om::maxPearlRewardTipHeight : from != 0))) return 2;
    int64_t connect = 0, total = 0;
    if ((candles || trades || gateIdentity || mexcIdentity) &&
        (!readTime(argv[4], connect) || !readTime(argv[5], total) || total < 50 || total > 15000 ||
         connect != (std::min)(total, int64_t{5000}) ||
         std::string_view(argv[6]) != (gateIdentity || mexcIdentity ? "16384" : "65536"))) return 2;
    if (reward && (!readTime(argv[4], connect) || !readTime(argv[5], total) ||
                   total < 50 || total > 15000 || connect != (std::min)(total, int64_t{5000}) ||
                   std::string_view(argv[6]) != "16384")) return 2;
    const char *family = candles ? "candle" : reward ? "reward" : trades ? "trade" : "ticker";
    const auto dir = std::filesystem::u8path(om::selfExecutablePath()).parent_path();
    if (gateIdentity || mexcIdentity) {
        std::string mode;
        std::ifstream(dir / "identity-scenario") >> mode;
        if (mode == "pacing") recordMarketStart(dir, feed);
        std::ofstream log(dir / "identity-requests", std::ios::app);
        log << feed;
        if (argc == 9) log << ' ' << argv[8];
        log << '\n';
        log.flush();
        if (!log) return 4;
        if (mode == "old-helper") return 2;
        if (mode == "slow") std::this_thread::sleep_for(std::chrono::seconds(10));
        if (mode == "price-before-identity")
            std::this_thread::sleep_for(std::chrono::milliseconds(1600));
        if (mode == "budget") {
            std::ofstream(dir / "identity-budget") << total << '\n';
            std::this_thread::sleep_for(std::chrono::milliseconds(180));
        }
        om::PublicJsonResponse response;
        if (mode == "limited") {
            response.status = om::PublicHttpsStatus::HttpStatus;
            response.httpStatus = 429;
            response.retryAfterSeconds = 5;
        } else if (mode == "helper-clock") {
            response.status = om::PublicHttpsStatus::InvalidObservationTime;
            response.httpStatus = 200;
        } else {
            response.status = om::PublicHttpsStatus::Ok;
            response.httpStatus = 200;
            response.observedUtc = static_cast<uint64_t>(std::chrono::system_clock::to_time_t(std::chrono::system_clock::now()));
            if (mode == "stale-clock") response.observedUtc -= 60;
            if (mode == "future-clock") response.observedUtc += 60;
            if (mode == "price-before-identity")
                std::ofstream(dir / "identity-clock") << response.observedUtc << '\n';
            if (gateIdentity)
                response.body = mode == "perle" ? R"({"currency":"PRL","name":"Perle","chain":"SOL","delisted":false,"trade_disabled":false,"chains":[{"name":"SOL","addr":"synthetic"}]})" :
                    mode == "wrapped" ? R"({"currency":"PEARL","name":"Pearl","chain":"SOL","delisted":false,"trade_disabled":false,"chains":[{"name":"SOL","addr":"synthetic"}]})" :
                    R"({"currency":"PEARL","name":"Pearl","chain":"PEARL","delisted":false,"trade_disabled":false,"chains":[{"name":"PEARL","addr":""}]})";
            else
                response.body = mode == "wrong-pair" ?
                    R"({"symbols":[{"symbol":"PRLUSDT","baseAsset":"PRL","quoteAsset":"USDT","status":"1","isSpotTradingAllowed":true}]})" :
                    R"({"symbols":[{"symbol":"PEARLUSDT","baseAsset":"PEARL","quoteAsset":"USDT","status":"1","isSpotTradingAllowed":true,"filters":[],"baseAssetPrecision":2,"quotePrecision":3,"fullName":"PEARL"}]})";
        }
        return sendReceipt(response);
    }
    std::string mode;
    unsigned rewardStep = 0;
    {
        std::ifstream input(dir / (std::string(family) + "-scenario"));
        input >> mode;
        const auto requests = dir / (std::string(family) + "-requests");
        if (reward) {
            std::ifstream previous(requests);
            std::string line;
            while (std::getline(previous, line)) ++rewardStep;
            if (requestClock) std::ofstream(dir / "reward-observation-clock-requests", std::ios::app) << rewardStep << '\n';
        }
        std::ofstream output(requests, std::ios::app);
        output << feed;
        if (candles) output << ' ' << from << ' ' << to;
        if (indexedHash) output << ' ' << from;
        if (reward && mode == "budget") output << ' ' << total;
        output << '\n';
        if (!output) return 4;
    }
    if (argc == 9) {
        std::ofstream output(dir / "resolver-requests", std::ios::app);
        output << argv[8] << '\n';
        if (!output) return 4;
    }
    if (mode == "slow" || (mode == "slow-kraken" && krakenHour) ||
        (mode == "slow-closing" && rewardStep == 2))
        std::this_thread::sleep_for(std::chrono::seconds(10));
    if (reward && mode == "budget") std::this_thread::sleep_for(std::chrono::milliseconds(100));
    om::PublicJsonResponse response;
    response.status = om::PublicHttpsStatus::Ok;
    response.httpStatus = 200;
    // Match the real HTTPS worker's clock so coarse time() cannot lag the request's start second.
    if (requestClock) response.observedMonoMs = om::publicObservationMonoMs(std::chrono::steady_clock::now());
    const auto observed = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    response.observedUtc = static_cast<uint64_t>(observed);
    if (krakenHour) {
        if (mode == "kraken-limited-json") response.body = R"({"error":["EAPI:Rate limit exceeded"]})";
        else if (mode == "kraken-throttled" || mode == "prefix-gap-kraken-throttled")
            response.body = R"({"error":["EService: Throttled: )" + std::to_string(observed + 30) + R"("]})";
        else response.body = krakenHourBody(from, observed, mode);
        if (mode == "kraken-archive") {
            std::ofstream source(dir / "body-kraken", std::ios::binary);
            source << response.body;
            if (!source) return 4;
        }
    } else if (candles) {
        const bool pearl = feed == "4";
        // Index 60 adds an end-boundary row. The gap fixtures end at index 58.
        const bool gap = pearl ? mode == "gap-pearl" : mode == "gap-fx" || mode == "slow-kraken" ||
                                                       mode.rfind("kraken-", 0) == 0;
        response.body = candleBody(pearl, from, gap ? 58 : 60, !pearl && mode == "prefix-gap-kraken-throttled");
        if (mode == "archive" || mode == "kraken-archive") {
            response.body += std::string(33000, ' ') + "\r\n";
            std::ofstream source(dir / (pearl ? "body-pearl" : "body-fx"), std::ios::binary);
            source << response.body;
            if (!source) return 4;
        }
        if (!pearl && mode == "malformed") response.body = R"({"private-sentinel":"untrusted"})";
        if (!pearl && mode == "future") response.observedUtc += 3600;
        if (!pearl && mode == "stale") response.observedUtc -= 120;
        if (!pearl && mode == "blocked") {
            response = {};
            response.status = om::PublicHttpsStatus::DestinationBlocked;
        }
        if (!pearl && mode == "limited") {
            response = {};
            response.status = om::PublicHttpsStatus::HttpStatus;
            response.httpStatus = 429;
            response.retryAfterSeconds = 1;
        }
        if (!pearl && (mode == "forbidden" || mode == "restricted" || mode == "server-error")) {
            response = {};
            response.status = om::PublicHttpsStatus::HttpStatus;
            response.httpStatus = mode == "forbidden" ? 403 : mode == "restricted" ? 451 : 503;
        }
        if (!pearl && mode == "cancelled") {
            response = {};
            response.status = om::PublicHttpsStatus::Cancelled;
        }
    } else if (reward) {
        if (mode == "timeout" || (mode == "timeout-index" && indexedHash)) {
            response = {};
            response.status = om::PublicHttpsStatus::Timeout;
        } else if (mode == "limited-index" && indexedHash) {
            response = {};
            response.status = om::PublicHttpsStatus::HttpStatus;
            response.httpStatus = 429;
            response.retryAfterSeconds = 30;
        } else {
            const auto closing = dir / "reward-closing.json";
            const auto path = indexedHash ? dir / "reward-indexed.json" :
                rewardStep == 2 && std::filesystem::exists(closing) ? closing : dir / "reward-response.json";
            std::ifstream source(path, std::ios::binary);
            if (!source) return 4;
            response.body.assign(std::istreambuf_iterator<char>(source), std::istreambuf_iterator<char>());
            if (mode == "future" || (mode == "future-closing" && rewardStep == 2)) response.observedUtc += 3600;
        }
    } else if (trades) {
        if (mode == "limited" && feed == "8") {
            response = {};
            response.status = om::PublicHttpsStatus::HttpStatus;
            response.httpStatus = 429;
            response.retryAfterSeconds = 1;
        } else {
            std::ifstream source(dir / ("trade-response-" + std::string(feed) + ".json"), std::ios::binary);
            if (!source) return 4;
            response.body.assign(std::istreambuf_iterator<char>(source), std::istreambuf_iterator<char>());
            if (mode == "future") response.observedUtc += 60;
        }
    } else if (feed == "0") {
        std::string identityMode;
        std::ifstream(dir / "identity-scenario") >> identityMode;
        if (identityMode == "pacing") recordMarketStart(dir, feed);
        if (identityMode == "budget") std::ofstream(dir / "ticker-budget") << argv[5] << '\n';
        if (identityMode == "price-before-identity") {
            uint64_t identityUtc = 0;
            if (!(std::ifstream(dir / "identity-clock") >> identityUtc) || identityUtc < 2) return 4;
            response.observedUtc = identityUtc - 1;
        }
        response.body = R"([{"currency_pair":"PEARL_USDT","last":"2.50"}])";
        if (mode == "future") response.observedUtc += 3600;
        if (mode == "limited") {
            response = {};
            response.status = om::PublicHttpsStatus::HttpStatus;
            response.httpStatus = 429;
            response.retryAfterSeconds = 1;
        }
    } else {
        response.body = R"({"error":[],"result":{"USDTZUSD":{"c":["0.98","1"]}}})";
        if (mode == "foreign")
            response.body = R"({"error":[],"result":{"private-sentinel":{"c":["87213","1"]}}})";
    }
    if (!candles && !reward && !trades && mode == "successful-retry-header")
        response.retryAfterSeconds = 2;
    if (!candles && !reward && !trades && mode == "archive") {
        response.body = "\t" + response.body + "\r\n  ";
        std::ofstream original(dir / ("ticker-body-" + std::string(feed)), std::ios::binary);
        original << response.body;
        if (!original) return 4;
    }
    if (!candles && !reward && !trades && mode == "clock-rollback")
        response.observedUtc = feed == "0" ? 1760000061 : 1760000062;
    if (const int status = sendReceipt(response, requestClock)) return status;
    if (mode == "lagged" && feed == "0") std::this_thread::sleep_for(std::chrono::seconds(2));
    return 0;
}
