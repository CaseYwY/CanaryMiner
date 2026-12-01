#include "market_reward.h"
#include "market_reward_sample.h"

#include "civil_time.h"
#include "exact_decimal.h"
#include "hash.h"
#include "json_dom.h"
#include "local_review_archive.h"
#include "market_public_sample.h"
#include "native_process_admission.h"
#include "public_json_process.h"

#include <chrono>
#include <cstdio>
#if defined(_WIN32)
#include <shellapi.h>
#endif

namespace om {
namespace {

constexpr uint64_t grainsPerPrl = 100'000'000;
constexpr uint64_t emissionBlocks = (4 * 365 * 24 * 60 * 60) / 194;
constexpr std::string_view legacyRewardArchiveHeader = "CMR1 PearlMainnetTip\n";
constexpr std::string_view rewardArchiveHeader = "CMR2 PearlMainnetTip\n";
constexpr std::string_view rewardSampleHeader = "CMR3 PearlMainnetTip\n";
constexpr size_t rewardReportBytes = 1024;
constexpr size_t rewardWireBytes = marketRewardBodyBytes + 128;
constexpr size_t maxRewardArchiveBytes = 3 * rewardWireBytes + rewardReportBytes + 512;
constexpr uint64_t maxRewardSampleElapsedMs = marketRewardSampleMs + 1000;
// The live sample checks elapsed monotonic time, and permits up to five seconds of UTC drift.
constexpr uint64_t maxRewardCaptureUtcSeconds = marketRewardSampleMs / 1000 + 5;

bool stringIs(const JsonValue *field, const char *expected) {
    return field && field->isString() && field->text == expected;
}

bool validBlockHash(const JsonValue *field) {
    return field && field->isString() && field->text.size() == 64 &&
        field->text.find_first_not_of("0123456789abcdef") == std::string::npos &&
        field->text.find_first_not_of('0') != std::string::npos;
}

struct IndexTimestamp {
    uint64_t second;
    bool hasSubsecond;
};

std::optional<IndexTimestamp> utcTimestamp(std::string_view text) {
    if (text.size() < 20 || text.size() > 30 || text.back() != 'Z' || text[4] != '-' ||
        text[7] != '-' || text[10] != 'T' || text[13] != ':' || text[16] != ':') return {};
    if (text.size() != 20 &&
        (text.size() < 22 || text[19] != '.' ||
         text.substr(20, text.size() - 21).find_first_not_of("0123456789") != std::string_view::npos)) return {};
    const auto digits = [&](size_t pos, size_t width) {
        unsigned value = 0;
        for (const char digit : text.substr(pos, width)) {
            if (digit < '0' || digit > '9') return 10000u;
            value = value * 10 + static_cast<unsigned>(digit - '0');
        }
        return value;
    };
    const auto hour = digits(11, 2), minute = digits(14, 2), second = digits(17, 2);
    if (hour > 23 || minute > 59 || second > 59) return {};
    const auto serial = civilSerialDay({static_cast<int>(digits(0, 4)), digits(5, 2), digits(8, 2)});
    if (!serial || *serial < 0) return {};
    const auto unixSecond = static_cast<uint64_t>(*serial) * 86400 + hour * 3600 + minute * 60 + second;
    const auto hasSubsecond = text.size() != 20 &&
        text.substr(20, text.size() - 21).find_first_not_of('0') != std::string_view::npos;
    return IndexTimestamp{unixSecond, hasSubsecond};
}

std::optional<std::filesystem::path> nativeReviewFile(int argc, const char *const *argv,
                                                       const MarketRewardOptions &options) {
    const bool opening = options.action == MarketRewardAction::OpenReview;
    if (argc != (opening ? 4 : 6)) return {};
#if defined(_WIN32)
    (void)argv;
    int count = 0;
    struct Arguments {
        LPWSTR *values;
        ~Arguments() { if (values) LocalFree(values); }
    } args{CommandLineToArgvW(GetCommandLineW(), &count)};
    if (!args.values || count != argc) return {};
    const auto *a = args.values;
    if (std::wstring_view(a[1]) != L"market-reward" ||
        std::wstring_view(a[2]) != (opening ? L"--open-review" : L"--file") ||
        !a[3][0] || a[3][0] == L'-' || (!opening &&
        (std::wstring_view(a[4]) != L"--as-of" || std::wstring_view(a[5]) != std::to_wstring(options.cutoffUtc))))
        return {};
#else
    const auto *a = argv;
    if (std::string_view(a[1]) != "market-reward" ||
        std::string_view(a[2]) != (opening ? "--open-review" : "--file") ||
        !a[3][0] || a[3][0] == '-' || (!opening &&
        (std::string_view(a[4]) != "--as-of" || std::string_view(a[5]) != std::to_string(options.cutoffUtc))))
        return {};
#endif
    return std::filesystem::path(a[3]);
}

int reviewError(const char *message, int code = 3) {
    std::fprintf(stderr, "market-reward: %s\n", message);
    return code;
}

std::string renderSubsidy(const PearlSubsidyObservation &sample, uint64_t cutoffUtc,
                          const char *title, const char *cutoffLabel) {
    return std::string(title) + "\nIndexed height: " + std::to_string(sample.tipHeight) +
        "\nBackend tip hash: " + sample.backendTipHash +
        "\nIndexer update UTC: " + std::to_string(sample.indexUpdateUtc) +
        "\n" + cutoffLabel + std::to_string(cutoffUtc) +
        "\nNext block height: " + std::to_string(sample.tipHeight + 1) +
        "\nNext block subsidy: " + formatPearlSubsidy(sample.nextBlockGrains) +
        " PRL (scheduled consensus subsidy, excluding fees)\n";
}

std::string renderCapturedSubsidy(const PearlSubsidyObservation &sample, uint64_t sentUtc,
                                  uint64_t observedUtc, uint64_t receivedUtc) {
    return renderSubsidy(sample, observedUtc,
                         "Pearl mainnet subsidy [historical Blockbook capture]", "Observation UTC: ") +
        "Request start UTC: " + std::to_string(sentUtc) + "\nCapture completed UTC: " +
        std::to_string(receivedUtc) + "\n";
}

const char *rewardStatusProblem(PearlRewardStatus status) {
    if (status == PearlRewardStatus::Unsynced) return "Pearl indexer and backend are not synchronized";
    if (status == PearlRewardStatus::Stale) return "Pearl index time is invalid, future or over 1800 seconds old";
    return "invalid Pearl mainnet indexer response";
}

struct MarketRewardReply {
    uint64_t sentUtc = 0, observedUtc = 0, receivedUtc = 0;
    std::string body;
};
using MarketRewardReplies = std::array<MarketRewardReply, 3>;

const char *reconcileRewardReplies(const MarketRewardReplies &replies, uint64_t now, PearlSubsidyObservation &sample) {
    const auto &[opening, indexed, closing] = replies;
    auto previous = opening.sentUtc;
    for (const auto &reply : replies) {
        if (!reply.sentUtc || reply.sentUtc < previous || reply.sentUtc > reply.observedUtc ||
            reply.observedUtc > reply.receivedUtc)
            return "reward review observation times are invalid";
        previous = reply.receivedUtc;
    }
    if (closing.receivedUtc > now || closing.receivedUtc - opening.sentUtc > maxRewardCaptureUtcSeconds)
        return "reward review observation times are invalid or in the future";

    const auto first = parsePearlBlockbookTip(opening.body, opening.observedUtc, PearlRewardCutoff::WholeObservationSecond);
    if (!first.value) return rewardStatusProblem(first.status);
    const auto last = parsePearlBlockbookTip(closing.body, closing.observedUtc, PearlRewardCutoff::WholeObservationSecond);
    if (!last.value) return rewardStatusProblem(last.status);
    if (first.value->tipHeight != last.value->tipHeight || first.value->backendTipHash != last.value->backendTipHash)
        return "Pearl tip changed during the sample";

    JsonValue index;
    if (indexed.body.size() > marketRewardBodyBytes || !boundedPublicJson(indexed.body) ||
        !parseJsonStrict(indexed.body, &index, nullptr, {marketRewardBodyBytes, 256}) || !index.isObject())
        return "invalid Pearl indexed block hash response";
    const auto *hash = index.find("blockHash");
    if (!validBlockHash(hash)) return "invalid Pearl indexed block hash response";
    if (hash->text != last.value->backendTipHash) return "Pearl indexed block hash differs from the backend tip";
    sample = *last.value;
    return nullptr;
}

std::string renderReconciledSubsidy(const PearlSubsidyObservation &sample, const MarketRewardReplies &replies, bool saved) {
    const auto &[opening, indexed, closing] = replies;
    return renderSubsidy(sample, closing.observedUtc,
        saved ? "Pearl mainnet subsidy [historical Blockbook capture, tip verified across three requests]" :
                "Pearl mainnet subsidy [live Blockbook tip verified across three requests]",
        "Closing status observation UTC: ") +
        "Indexed block hash: " + sample.backendTipHash + "\nRequest start UTC: " + std::to_string(opening.sentUtc) +
        "\nOpening status observation UTC: " + std::to_string(opening.observedUtc) +
        "\nIndexed hash observation UTC: " + std::to_string(indexed.observedUtc) +
        "\nCapture completed UTC: " + std::to_string(closing.receivedUtc) + "\n";
}

// Replay follows the actual request sequence: only an admitted opening tip can
// select an indexed-height request, and only a successful index reply permits closing.
bool validateRewardSample(const MarketRewardCapture &capture, uint64_t now, MarketRewardReplies &replies,
                          PearlSubsidyObservation &sample, const char *&problem) {
    using namespace market_detail;
    if (!capture.count || capture.count > capture.receipts.size() || !capture.startedUtc ||
        capture.dnsSelection == MarketDnsSelection::Unrecorded) return false;
    const MarketSampleClock initial{0, capture.startedUtc};
    auto previous = initial;
    for (size_t i = 0; i < capture.count; ++i) {
        const auto &receipt = capture.receipts[i];
        const auto &response = receipt.response;
        const MarketSampleClock current{receipt.elapsedMs, receipt.receivedUtc};
        const bool expired = response.status == PublicHttpsStatus::Timeout && !response.httpStatus &&
            !response.retryAfterSeconds;
        if (receipt.sentUtc < previous.second || receipt.sentUtc > receipt.receivedUtc ||
            receipt.receivedUtc > now || receipt.elapsedMs > maxRewardSampleElapsedMs ||
            !marketSampleClockContinuous(initial, previous, current) ||
            (receipt.elapsedMs >= marketRewardSampleMs && !expired) ||
            (response.status == PublicHttpsStatus::HttpStatus && response.httpStatus == 200) ||
            response.status == PublicHttpsStatus::Cancelled || response.status > PublicHttpsStatus::InvalidJson)
            return false;
        previous = current;
        if (response.status != PublicHttpsStatus::Ok) {
            problem = publicHttpsStatusName(response.status);
        } else {
            if (response.httpStatus != 200 || response.observedUtc < receipt.sentUtc ||
                response.observedUtc > receipt.receivedUtc)
                return false;
            replies[i] = {receipt.sentUtc, response.observedUtc, receipt.receivedUtc, response.body};
            if (i == 0) {
                const auto tip = parsePearlBlockbookTip(response.body, response.observedUtc, PearlRewardCutoff::WholeObservationSecond);
                if (!tip.value) problem = rewardStatusProblem(tip.status);
            }
        }
        if (problem && i + 1 != capture.count) return false;
    }
    if (!problem) {
        if (capture.count != capture.receipts.size()) return false;
        problem = reconcileRewardReplies(replies, now, sample);
    }
    return true;
}

bool renderRewardSample(const MarketRewardCapture &capture, uint64_t now, bool saved,
                        std::string &report, const char *&problem) {
    MarketRewardReplies replies;
    PearlSubsidyObservation sample;
    if (!validateRewardSample(capture, now, replies, sample, problem)) return false;
    if (!problem) {
        report = renderReconciledSubsidy(sample, replies, saved);
    } else {
        constexpr const char *labels[] = {"Opening status", "Indexed hash", "Closing status"};
        report = std::string("Historical Pearl mainnet sample [subsidy unavailable]\nReason: ") + problem + '\n';
        for (size_t i = 0; i < capture.count; ++i) {
            const auto &receipt = capture.receipts[i];
            const auto &response = receipt.response;
            report += std::string(labels[i]) + " request UTC " + std::to_string(receipt.sentUtc) +
                " | receipt UTC " + std::to_string(receipt.receivedUtc);
            if (response.observedUtc) report += " | observation UTC " + std::to_string(response.observedUtc);
            if (response.httpStatus) report += " | HTTP " + std::to_string(response.httpStatus);
            if (response.retryAfterSeconds) report += " | Retry-After " + std::to_string(response.retryAfterSeconds) + " s";
            report += '\n';
        }
    }
    if (saved) market_detail::appendMarketDnsEvidence(report, capture.dnsSelection);
    return true;
}

int writeRewardReport(const std::string &text) {
    return std::fwrite(text.data(), 1, text.size(), stdout) == text.size() && std::fflush(stdout) == 0 ? 0 : 1;
}

bool rewardArchiveChecksum(const std::string &bytes, size_t offset) {
    return bytes.size() - offset == 65 && bytes.back() == '\n' &&
        bytes.compare(offset, 64, sha256Hex(bytes.substr(0, offset))) == 0;
}

const char *replayRewardSample(const std::string &bytes, uint64_t now, std::string &report) {
    using local_review_archive::readArchiveNumber;
    using local_review_archive::readArchivePart;
    size_t offset = rewardSampleHeader.size();
    constexpr auto invalid = "reward sample archive unavailable or invalid";
    MarketRewardCapture capture;
    int64_t started = 0, count = 0;
    if (!market_detail::readMarketDnsEvidence(bytes, offset, capture.dnsSelection) ||
        !readArchiveNumber(bytes, offset, rewardUtcLimit, started) ||
        !readArchiveNumber(bytes, offset, capture.receipts.size(), count)) return invalid;
    capture.startedUtc = static_cast<uint64_t>(started);
    capture.count = static_cast<size_t>(count);
    for (size_t i = 0; i < capture.count; ++i) {
        int64_t sent = 0, received = 0, elapsed = 0;
        std::string wire, canonical;
        auto &receipt = capture.receipts[i];
        if (!readArchiveNumber(bytes, offset, rewardUtcLimit, sent) ||
            !readArchiveNumber(bytes, offset, rewardUtcLimit, received) ||
            !readArchiveNumber(bytes, offset, maxRewardSampleElapsedMs + 1, elapsed) ||
            !readArchivePart(bytes, offset, rewardWireBytes, wire) ||
            !decodePublicJsonResponse(wire, marketRewardBodyBytes, &receipt.response) ||
            !encodePublicJsonResponse(receipt.response, &canonical) || canonical != wire) return invalid;
        receipt.sentUtc = static_cast<uint64_t>(sent);
        receipt.receivedUtc = static_cast<uint64_t>(received);
        receipt.elapsedMs = static_cast<uint64_t>(elapsed - 1);
    }
    std::string savedReport;
    const char *problem = nullptr;
    if (!readArchivePart(bytes, offset, rewardReportBytes, savedReport) || !rewardArchiveChecksum(bytes, offset) ||
        !renderRewardSample(capture, now, true, report, problem)) return invalid;
    return report == savedReport ? nullptr : "saved reward report differs from the recalculated report";
}

const char *replayLegacySubsidy(const std::string &bytes, uint64_t now, std::string &report) {
    using local_review_archive::readArchiveNumber;
    using local_review_archive::readArchivePart;
    size_t offset = legacyRewardArchiveHeader.size();
    int64_t sent = 0, observed = 0, received = 0;
    std::string body, savedReport;
    if (!readArchiveNumber(bytes, offset, rewardUtcLimit, sent) ||
        !readArchiveNumber(bytes, offset, rewardUtcLimit, observed) ||
        !readArchiveNumber(bytes, offset, rewardUtcLimit, received) ||
        !readArchivePart(bytes, offset, marketRewardBodyBytes, body) ||
        !readArchivePart(bytes, offset, rewardReportBytes, savedReport) ||
        !rewardArchiveChecksum(bytes, offset))
        return "reward review archive unavailable or invalid";
    if (sent > observed || observed > received || static_cast<uint64_t>(received) > now)
        return "reward review observation times are invalid or in the future";
    const auto result = parsePearlBlockbookTip(body, static_cast<uint64_t>(observed),
                                              PearlRewardCutoff::WholeObservationSecond);
    if (!result.value) return "saved Pearl mainnet indexer response is invalid or stale at capture";
    report = renderCapturedSubsidy(*result.value, sent, observed, received);
    return report == savedReport ? nullptr : "saved reward report differs from the recalculated report";
}

const char *replayCapturedSubsidy(const std::string &bytes, uint64_t now, std::string &report) {
    using local_review_archive::readArchiveNumber;
    using local_review_archive::readArchivePart;
    if (std::string_view(bytes).substr(0, rewardSampleHeader.size()) == rewardSampleHeader)
        return replayRewardSample(bytes, now, report);
    if (std::string_view(bytes).substr(0, legacyRewardArchiveHeader.size()) == legacyRewardArchiveHeader)
        return replayLegacySubsidy(bytes, now, report);

    size_t offset = rewardArchiveHeader.size();
    const auto *invalid = "reward review archive unavailable or invalid";
    if (std::string_view(bytes).substr(0, offset) != rewardArchiveHeader) return invalid;
    MarketRewardReplies replies;
    for (auto &reply : replies) {
        int64_t sent = 0, observed = 0, received = 0;
        if (!readArchiveNumber(bytes, offset, rewardUtcLimit, sent) ||
            !readArchiveNumber(bytes, offset, rewardUtcLimit, observed) ||
            !readArchiveNumber(bytes, offset, rewardUtcLimit, received) ||
            !readArchivePart(bytes, offset, marketRewardBodyBytes, reply.body)) return invalid;
        reply.sentUtc = static_cast<uint64_t>(sent);
        reply.observedUtc = static_cast<uint64_t>(observed);
        reply.receivedUtc = static_cast<uint64_t>(received);
    }
    std::string savedReport;
    if (!readArchivePart(bytes, offset, rewardReportBytes, savedReport) || !rewardArchiveChecksum(bytes, offset))
        return invalid;
    PearlSubsidyObservation sample;
    if (const auto *problem = reconcileRewardReplies(replies, now, sample)) return problem;
    report = renderReconciledSubsidy(sample, replies, true);
    return report == savedReport ? nullptr : "saved reward report differs from the recalculated report";
}

}  // namespace

const char *assessMarketReward(const MarketRewardCapture &capture, uint64_t now, PearlSubsidyObservation &sample) {
    MarketRewardReplies replies;
    const char *problem = nullptr;
    return validateRewardSample(capture, now, replies, sample, problem) ? problem :
        "reward sample clocks or request sequence are invalid";
}

std::string formatPearlSubsidy(uint64_t grains) {
    auto fraction = std::to_string(grains % grainsPerPrl);
    fraction.insert(0, 8 - fraction.size(), '0');
    return std::to_string(grains / grainsPerPrl) + "." + fraction;
}

bool nativeMarketRewardInvocation(const MarketRewardOptions &options, int argc, const char *const *argv) {
    using market_detail::nativeMarketArgumentPair;
    if (options.action == MarketRewardAction::Help)
        return argc == 3 && (nativeMarketArgumentPair(argc, argv, 1, "market-reward", 2, "--help") ||
                             nativeMarketArgumentPair(argc, argv, 1, "market-reward", 2, "-h"));
    return argc == 3 + (options.dnsFlag ? 2 : 0) + (options.saveFlag ? 2 : 0) &&
        nativeMarketArgumentPair(argc, argv, 1, "market-reward", 2, "--allow-public-reward") &&
        (!options.dnsFlag || nativeMarketArgumentPair(argc, argv, options.dnsFlag, "--dns-server",
                                                      options.dnsFlag + 1, options.dnsServer)) &&
        (!options.saveFlag || nativeMarketArgumentPair(argc, argv, options.saveFlag,
                                                       options.saveIncomplete ? "--save-sample" : "--save-review",
                                                       options.saveFlag + 1, options.archiveName));
}

std::optional<uint64_t> pearlMainnetSubsidyGrains(uint32_t height) {
    if (height > INT32_MAX) return {};
    if (!height) return 0;
    const uint64_t first = height + emissionBlocks;
    ExactDecimal supply, emission, numerator, denominator, nearest, accounted;
    std::string rounded;
    // The v1.5.8 mainnet consensus uses floor(S * H / ((h + H) * (h + H - 1))).
    if (!ExactDecimal::parse("210000000000000000", &supply) ||
        !ExactDecimal::parse(std::to_string(emissionBlocks), &emission) ||
        !supply.multiply(emission, &numerator) ||
        !ExactDecimal::parse(std::to_string(first * (first - 1)), &denominator) ||
        !numerator.formatRatio(denominator, 0, &rounded) || !ExactDecimal::parse(rounded, &nearest) ||
        !nearest.multiply(denominator, &accounted)) return {};
    uint64_t grains = 0;
    const auto end = rounded.data() + rounded.size();
    const auto parsed = std::from_chars(rounded.data(), end, grains);
    if (parsed.ec != std::errc() || parsed.ptr != end) return {};
    // Nearest differs from floor by at most one. Compare the product in exact base 10.
    return grains - static_cast<uint64_t>(accounted.compare(numerator) > 0);
}

PearlRewardResult parsePearlBlockbookTip(const std::string &body, uint64_t cutoffUtc, PearlRewardCutoff precision) {
    JsonValue root;
    if (!cutoffUtc || cutoffUtc > rewardUtcLimit || body.size() > marketRewardBodyBytes ||
        !boundedPublicJson(body) || !parseJsonStrict(body, &root, nullptr, {marketRewardBodyBytes, 256}) || !root.isObject()) return {};
    const auto *index = root.find("blockbook"), *node = root.find("backend");
    if (!index || !index->isObject() || !node || !node->isObject() ||
        !stringIs(index->find("coin"), "Pearl") || !stringIs(index->find("network"), "PRL") ||
        !stringIs(node->find("chain"), "mainnet")) return {};
    const auto *scale = index->find("decimals"), *height = index->find("bestHeight");
    const auto *blocks = node->find("blocks"), *headers = node->find("headers");
    const auto *hash = node->find("bestBlockHash"), *timestamp = index->find("lastBlockTime");
    const auto *inSync = index->find("inSync"), *initialSync = index->find("initialSync");
    uint64_t decimals = 0, bestHeight = 0, nodeBlocks = 0, nodeHeaders = 0;
    if (!scale || !scale->asUint64(&decimals) || decimals != 8 || !height || !height->asUint64(&bestHeight) ||
        bestHeight > maxPearlRewardTipHeight || !blocks || !blocks->asUint64(&nodeBlocks) || !headers ||
        !headers->asUint64(&nodeHeaders) || !validBlockHash(hash) || !timestamp || !timestamp->isString() ||
        !inSync || !inSync->isBool() || !initialSync || !initialSync->isBool()) return {};
    if (!inSync->boolean || initialSync->boolean || bestHeight != nodeBlocks || nodeBlocks != nodeHeaders)
        return {PearlRewardStatus::Unsynced, {}};
    const auto indexUpdateUtc = utcTimestamp(timestamp->text);
    if (!indexUpdateUtc || indexUpdateUtc->second > cutoffUtc ||
        (precision == PearlRewardCutoff::ExactSecond && indexUpdateUtc->second == cutoffUtc && indexUpdateUtc->hasSubsecond) ||
        cutoffUtc - indexUpdateUtc->second > maxRewardIndexAgeSeconds)
        return {PearlRewardStatus::Stale, {}};
    const auto subsidy = pearlMainnetSubsidyGrains(static_cast<uint32_t>(bestHeight + 1));
    if (!subsidy) return {};
    return {PearlRewardStatus::Ok, PearlSubsidyObservation{static_cast<uint32_t>(bestHeight), hash->text,
                                                         indexUpdateUtc->second, *subsidy}};
}

int reportPearlRewardFailure(const PearlRewardResult &result) {
    return reviewError(rewardStatusProblem(result.status));
}

int reportPublicMarketReward(const MarketRewardOptions &options, const MarketRewardCapture &capture,
                             const NativeProcessLifetime &lifetime, const volatile sig_atomic_t *stop) {
    using local_review_archive::ReviewSave;
    const auto &archiveName = options.archiveName;
    const char *problem = nullptr;
    std::string report;
    const bool valid = renderRewardSample(capture, rewardUtcLimit, !archiveName.empty(), report, problem);
    if (!lifetime.permitted()) return reviewError("helper ownership uncertain");
    if (market_detail::marketSampleStopped(stop)) return reviewError("sample cancelled", 130);
    if (!valid) return reviewError("reward sample clocks or request sequence are invalid");
    if (problem && !options.saveIncomplete) return reviewError(problem);
    if (archiveName.empty()) return writeRewardReport(report);
    if (report.size() > rewardReportBytes) return reviewError("reward review report exceeds the archive bound");
    std::string bytes(rewardSampleHeader);
    bytes += std::to_string(static_cast<unsigned>(capture.dnsSelection)) + '\n' + std::to_string(capture.startedUtc) + '\n' +
        std::to_string(capture.count) + '\n';
    for (size_t i = 0; i < capture.count; ++i) {
        const auto &receipt = capture.receipts[i];
        std::string wire;
        if (receipt.response.body.size() > marketRewardBodyBytes ||
            !encodePublicJsonResponse(receipt.response, &wire) || wire.size() > rewardWireBytes)
            return reviewError("could not save reward sample: invalid response receipt");
        bytes += std::to_string(receipt.sentUtc) + '\n' + std::to_string(receipt.receivedUtc) + '\n' +
            std::to_string(receipt.elapsedMs + 1) + '\n' + std::to_string(wire.size()) + '\n' + wire;
    }
    bytes += std::to_string(report.size()) + '\n' + report;
    const auto state = local_review_archive::saveWhileActive(archiveName, rewardReviewExtension,
        bytes + sha256Hex(bytes) + '\n', maxRewardArchiveBytes, [&] { return (stop && *stop) || !lifetime.permitted(); });
    if (state == ReviewSave::Stopped)
        return lifetime.permitted() ? reviewError("sample cancelled", 130) : reviewError("helper ownership uncertain");
    if (state == ReviewSave::Uncertain)
        return reviewError("archive publication or cleanup is uncertain; inspect the review and its temporary file");
    if (state != ReviewSave::Written)
        return reviewError("could not create the new reward review archive; any existing archive was preserved");
    if (const int error = writeRewardReport(report)) return error;
    return problem ? 3 : 0;
}

int commandMarketRewardFile(const MarketRewardOptions &options, int argc, const char *const *argv,
                            const volatile sig_atomic_t *stop) {
    const auto stopped = [&] { return stop && *stop; };
    if (stopped()) return reviewError("review cancelled", 130);
    try {
        const auto path = nativeReviewFile(argc, argv, options);
        if (!path) return reviewError("invalid arguments. See market-reward --help", 2);
        std::string body;
        const bool opening = options.action == MarketRewardAction::OpenReview;
        const bool read = readLocalReviewInput(*path, opening ? maxRewardArchiveBytes : marketRewardBodyBytes, body);
        if (stopped()) return reviewError("review cancelled", 130);
        if (!read || body.empty()) return reviewError("input file unavailable, empty, oversized or unsuitable");
        const auto now = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        if (now < 1 || static_cast<uint64_t>(now) > rewardUtcLimit)
            return reviewError("local UTC is unavailable");
        if (opening) {
            std::string report;
            const auto *problem = replayCapturedSubsidy(body, static_cast<uint64_t>(now), report);
            if (stopped()) return reviewError("review cancelled", 130);
            return problem ? reviewError(problem) : writeRewardReport(report);
        }
        if (options.cutoffUtc > static_cast<uint64_t>(now)) return reviewError("declared cutoff is in the future");
        const auto result = parsePearlBlockbookTip(body, options.cutoffUtc, PearlRewardCutoff::ExactSecond);
        if (stopped()) return reviewError("review cancelled", 130);
        if (!result.value) return reportPearlRewardFailure(result);
        return writeRewardReport(renderSubsidy(*result.value, options.cutoffUtc,
            "Pearl mainnet subsidy [saved Blockbook status, user-declared cutoff]", "Declared cutoff UTC: "));
    } catch (...) {
        if (stopped()) return reviewError("review cancelled", 130);
        return reviewError("could not review the saved indexer response");
    }
}

}  // namespace om
