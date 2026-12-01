#include "market_hour.h"
#include "hash.h"
#include "json_dom.h"
#include "local_review_archive.h"
#include "market_asset_evidence.h"
#include "market_hour_capture.h"
#include "market_hour_payload.h"
#include "market_native_arguments.h"
#include "public_json_process.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <set>
#include <string_view>
#if defined(_WIN32)
#include <shellapi.h>
#endif

namespace om {
namespace {

using market_detail::HourFeed;
using market_detail::ReviewMinute;
using market_detail::marketHourMinutes;
using market_detail::marketHourSeconds;
using market_detail::marketUtcLimit;
constexpr size_t maxInputBytes = 64 * 1024;
constexpr size_t maxReportBytes = 4 * 1024;
constexpr size_t maxArchiveBytes = maxInputBytes + maxReportBytes + 256;
constexpr size_t maxSampleResponseBytes = market_detail::marketHourBodyBytes + 128;
constexpr size_t maxPublicArchiveBytes = 3 * maxSampleResponseBytes + maxMarketAssetBodyBytes + maxReportBytes + 512;
constexpr size_t maxCombinedArchiveBytes = maxCombinedPublicHours * (maxPublicArchiveBytes + 16) + maxReportBytes + 512;
constexpr size_t maxCombinedInputBytes = maxCombinedArchiveBytes - maxReportBytes - 512;
static_assert(maxCombinedArchiveBytes <= maxBoundedLocalFileBytes);
constexpr std::string_view archiveHeader = "CANARY-MARKET-HOUR-REVIEW-1\n";
constexpr std::string_view publicArchiveHeader = "CANARY-MARKET-HOUR-REVIEW-2\n";
constexpr std::string_view fallbackArchiveHeader = "CANARY-MARKET-HOUR-REVIEW-3\n";
constexpr std::string_view sampleArchiveHeader = "CANARY-MARKET-HOUR-REVIEW-4\n";
constexpr std::string_view evidenceArchiveHeader = "CANARY-MARKET-HOUR-REVIEW-5\n";
constexpr std::string_view combinedArchiveHeader = "CANARY-MARKET-HOUR-REVIEW-6\n";
constexpr std::string_view requestedArchiveHeader = "CANARY-MARKET-HOUR-REVIEW-7\n";
constexpr std::string_view combinedRequestedArchiveHeader = "CANARY-MARKET-HOUR-REVIEW-8\n";
constexpr std::string_view batchSampleArchiveHeader = "CANARY-MARKET-HOUR-REVIEW-9\n";
constexpr std::string_view minuteSampleArchiveHeader = "CANARY-MARKET-HOUR-REVIEW-10\n";
constexpr std::string_view dnsEvidenceArchiveHeader = "CANARY-MARKET-HOUR-REVIEW-11\n";
constexpr std::string_view requestedDnsEvidenceArchiveHeader = "CANARY-MARKET-HOUR-REVIEW-12\n";
constexpr std::string_view completeBatchArchiveHeader = "CANARY-MARKET-HOUR-REVIEW-13\n";
constexpr std::string_view combinedSampleArchiveHeader = "CANARY-MARKET-HOUR-REVIEW-14\n";
constexpr std::string_view combinedBatchInputsArchiveHeader = "CANARY-MARKET-HOUR-REVIEW-15\n";

std::string_view publicHourReviewHeader(std::string_view bytes) {
    const auto extended = bytes.substr(0, dnsEvidenceArchiveHeader.size());
    if (extended == dnsEvidenceArchiveHeader || extended == requestedDnsEvidenceArchiveHeader)
        return extended;
    return bytes.substr(0, publicArchiveHeader.size());
}

bool requestedHourHeader(std::string_view header) {
    return header == requestedArchiveHeader || header == requestedDnsEvidenceArchiveHeader;
}

std::string_view combinedReviewHeader(std::string_view bytes) {
    const auto extended = bytes.substr(0, minuteSampleArchiveHeader.size());
    if (extended == minuteSampleArchiveHeader || extended == completeBatchArchiveHeader ||
        extended == combinedSampleArchiveHeader || extended == combinedBatchInputsArchiveHeader) return extended;
    return bytes.substr(0, combinedArchiveHeader.size());
}

bool historicalBatchHeader(std::string_view header) {
    return header == batchSampleArchiveHeader || header == minuteSampleArchiveHeader ||
        header == completeBatchArchiveHeader;
}
constexpr char pearlSeriesId[] = "gate-pearl-mainnet-usdt-v1";
constexpr char fxSeriesId[] = "kraken-usdt-usd-v1";
constexpr char mexcSeriesId[] = "mexc-pearl-mainnet-usdt-v1";
constexpr char coinbaseSeriesId[] = "coinbase-usdt-usd-v1";

struct LocalSeries {
    uint64_t observedUtc = 0;
    std::vector<ReviewMinute> minutes;
};

bool integer(const JsonValue &object, const char *key, uint64_t &value) {
    const auto *member = object.find(key);
    return member && member->asUint64(&value);
}

bool declaredSeries(const JsonValue &object, const char *identity, uint64_t end, uint64_t now, LocalSeries &series) {
    const auto *id = object.find("series");
    return object.isObject() && object.members.size() == 3 && id && id->isString() &&
        id->text == identity && integer(object, "observed_utc", series.observedUtc) &&
        series.observedUtc >= end && series.observedUtc <= now;
}

bool decimal(const JsonValue *value, ExactDecimal &result, bool positive) {
    return value && value->isString() && ExactDecimal::parse(value->text, &result) &&
        !result.negative() && (!positive || !result.zero()) && result.digits() <= 38 && result.scale() <= 18;
}

bool readSeries(const JsonValue &object, const char *expectedSeries, uint64_t start, uint64_t end,
                uint64_t now, LocalSeries &series) {
    const auto *rows = object.find("minutes");
    if (!declaredSeries(object, expectedSeries, end, now, series) || !rows || !rows->isArray() ||
        rows->items.empty() || rows->items.size() > marketHourMinutes)
        return false;

    series.minutes.reserve(rows->items.size());
    uint64_t previous = 0;
    for (const auto &row : rows->items) {
        ReviewMinute minute;
        const auto *closed = row.find("closed");
        const auto *close = row.find("close");
        if (!row.isObject() || row.members.size() != 3 || !integer(row, "start_utc", minute.startUtc) ||
            minute.startUtc < start || minute.startUtc >= end || minute.startUtc % 60 ||
            minute.startUtc <= previous || !closed || !closed->isBool() || !closed->boolean ||
            !decimal(close, minute.close, true) || minute.close.text() != close->text)
            return false;
        previous = minute.startUtc;
        series.minutes.push_back(std::move(minute));
    }
    return true;
}

bool readPrices(const JsonValue *open, const JsonValue *high, const JsonValue *low,
                const JsonValue *close, const JsonValue *volume, ReviewMinute &minute) {
    ExactDecimal o, h, l, v;
    return decimal(open, o, true) && decimal(high, h, true) && decimal(low, l, true) &&
        decimal(close, minute.close, true) && decimal(volume, v, false) &&
        l.compare(o) <= 0 && o.compare(h) <= 0 && l.compare(minute.close) <= 0 && minute.close.compare(h) <= 0;
}

bool readMexcMinute(const JsonValue &row, ReviewMinute &minute) {
    if (!row.isArray() || row.items.size() != 8) return false;
    const auto &v = row.items;
    uint64_t openMs = 0, closeMs = 0;
    ExactDecimal quoteVolume;
    // Match the published millisecond example's exact 60,000-ms interval.
    if (!v[0].asUint64(&openMs) || !openMs || openMs % 60000 || openMs / 1000 > marketUtcLimit ||
        !v[6].asUint64(&closeMs) || closeMs != openMs + 60000 || !decimal(&v[7], quoteVolume, false))
        return false;
    minute.startUtc = openMs / 1000;
    return readPrices(&v[1], &v[2], &v[3], &v[4], &v[5], minute);
}

bool readCoinbaseMinute(const JsonValue &row, ReviewMinute &minute) {
    const auto *start = row.find("start");
    if (!row.isObject() || row.members.size() != 6 || !start || !start->isString()) return false;
    JsonValue seconds;
    seconds.type = JsonValue::Type::Number;
    seconds.text = start->text;
    return seconds.asUint64(&minute.startUtc) && minute.startUtc && minute.startUtc % 60 == 0 &&
        readPrices(row.find("open"), row.find("high"), row.find("low"), row.find("close"), row.find("volume"), minute);
}

const JsonValue *krakenHourRows(const JsonValue &payload) {
    const auto *error = payload.find("error"), *result = payload.find("result");
    uint64_t cursor = 0;
    if (!payload.isObject() || payload.members.size() != 2 || !error || !error->isArray() ||
        !error->items.empty() || !result || !result->isObject() || result->members.size() != 2 ||
        !integer(*result, "last", cursor))
        return nullptr;
    return result->find("USDTZUSD");
}

bool readKrakenMinute(const JsonValue &row, ReviewMinute &minute) {
    if (!row.isArray() || row.items.size() != 8) return false;
    const auto &v = row.items;
    ExactDecimal vwap;
    uint64_t count = 0;
    return v[0].asUint64(&minute.startUtc) && minute.startUtc && minute.startUtc % 60 == 0 &&
        readPrices(&v[1], &v[2], &v[3], &v[4], &v[6], minute) && decimal(&v[5], vwap, false) &&
        v[7].asUint64(&count);
}

}  // namespace

bool market_detail::readMarketHourPayload(const JsonValue &payload, HourFeed feed, uint64_t start, uint64_t end,
                                          uint64_t observedUtc, std::vector<ReviewMinute> &minutes) {
    if (minuteWindowBounds(start, end).expected != marketHourMinutes || observedUtc < end ||
        observedUtc > marketUtcLimit) return false;
    const bool kraken = feed == HourFeed::KrakenFx;
    unsigned maxRows = 500;
    auto readMinute = readMexcMinute;
    const auto *rows = &payload;
    if (feed == HourFeed::CoinbaseFx) {
        // Coinbase's payload is an object containing exactly one candles array.
        if (!rows->isObject() || rows->members.size() != 1) return false;
        rows = rows->find("candles");
        maxRows = 350;
        readMinute = readCoinbaseMinute;
    } else if (kraken) {
        rows = krakenHourRows(payload);
        maxRows = 720;
        readMinute = readKrakenMinute;
    }
    if (!rows || !rows->isArray() || rows->items.size() > maxRows || (kraken && rows->items.empty()))
        return false;
    std::vector<ReviewMinute> parsed;
    parsed.reserve(rows->items.size());
    for (const auto &row : rows->items) {
        ReviewMinute minute;
        if (!readMinute(row, minute) || minute.startUtc > observedUtc ||
            (kraken && !parsed.empty() && parsed.back().startUtc >= minute.startUtc))
            return false;
        parsed.push_back(std::move(minute));
    }
    if (kraken) {
        // Kraken defines its terminal row as current. Require its timestamp to match
        // the current UTC minute start at receipt before interpreting any row that way.
        if (parsed.back().startUtc != observedUtc - observedUtc % 60) return false;
        parsed.pop_back();
    } else {
        std::sort(parsed.begin(), parsed.end(), [](const auto &a, const auto &b) { return a.startUtc < b.startUtc; });
        if (std::adjacent_find(parsed.begin(), parsed.end(), [](const auto &a, const auto &b) {
                return a.startUtc == b.startUtc;
            }) != parsed.end()) return false;
    }
    parsed.erase(std::remove_if(parsed.begin(), parsed.end(), [&](const auto &minute) {
        return minute.startUtc < start || minute.startUtc >= end;
    }), parsed.end());
    minutes = std::move(parsed);
    return true;
}

namespace {

bool readCandleSeries(const JsonValue &object, const char *identity, HourFeed feed,
                      uint64_t start, uint64_t end, uint64_t now, LocalSeries &series) {
    const auto *payload = object.find("candles");
    return declaredSeries(object, identity, end, now, series) && payload &&
        market_detail::readMarketHourPayload(*payload, feed, start, end, series.observedUtc, series.minutes);
}

const char *checkDeclaredMexcPair(const JsonValue &record, uint64_t candleUtc, uint64_t &pairUtc) {
    constexpr uint64_t maxPairAgeSeconds = 120;
    const auto *body = record.find("response_json");
    if (!record.isObject() || record.members.size() != 2 || !integer(record, "observed_utc", pairUtc) ||
        !pairUtc || !body || !body->isString() || !boundedPublicJson(body->text, maxMarketAssetBodyBytes))
        return "invalid declared MEXC spot pair metadata";
    if (pairUtc > candleUtc) return "MEXC pair metadata observed after candles";
    if (candleUtc - pairUtc > maxPairAgeSeconds) return "MEXC pair metadata too old at candle observation";
    if (!marketIdentityMatches(PublicFeed::MexcPearlPair, body->text))
        return "MEXC metadata does not match the active Pearl spot pair";
    return nullptr;
}

int refuse(const char *message, int code = 3) {
    std::fprintf(stderr, "market-hour: %s\n", message);
    return code;
}

void appendCoverage(std::string &report, const char *series, const LocalSeries &input,
                    unsigned covered, unsigned expected, uint64_t now, bool vendor) {
    report += std::string(series) + ": " + std::to_string(covered) + "/" + std::to_string(expected) +
              (vendor ? " elapsed minute buckets" : " closed minutes") +
              "; declared observation UTC " + std::to_string(input.observedUtc) +
              " (age " + std::to_string(now - input.observedUtc) + " s)\n";
}

void appendMean(std::string &report, const char *units, const MarketExactMean &mean) {
    report += std::string("Mean ") + units + " (exact sum / minutes): " +
              market_detail::exactHourMean(mean) + "\n";
}

void appendPublicCoverage(std::string &report, const char *label, const market_detail::HourSample &sample,
                          uint64_t cutoff) {
    report += label;
    report += ": ";
    if (sample.problem) {
        report += sample.problem;
    } else {
        report += std::to_string(sample.minutes.size()) + "/60 elapsed minute buckets; observed UTC " +
            std::to_string(sample.observedUtc) + " (receipt age " +
            std::to_string(cutoff - sample.observedUtc) + " s)";
    }
    report += '\n';
}

const char *makeHourReport(const std::string &text, uint64_t now, std::string &report) {
    JsonValue root;
    uint64_t version = 0, end = 0;
    if (!parseJsonStrict(text, &root, nullptr) || !root.isObject())
        return "invalid hour document";
    const auto *pearlJson = root.find("pearl");
    const auto *fxJson = root.find("fx");
    const auto *krakenJson = root.find("kraken_fallback");
    const auto *pairJson = root.find("mexc_pair");
    if (!integer(root, "schema_version", version) || version < 1 || version > 4 ||
        !integer(root, "end_utc", end) || !pearlJson)
        return "invalid hour document";
    const size_t fieldCount = 3u + (fxJson != nullptr) + (krakenJson != nullptr) + (pairJson != nullptr);
    if (root.members.size() != fieldCount || (version == 4) != (pairJson != nullptr) ||
        (version == 3 && !krakenJson) || (krakenJson && (version < 3 || !fxJson)))
        return "invalid hour document";
    if (end <= marketHourSeconds || end % 60 || end > now)
        return "end_utc must be a completed UTC minute boundary";

    const uint64_t start = end - marketHourSeconds;
    LocalSeries pearl, fx, kraken;
    const bool vendor = version >= 2;
    const auto read = [&](const JsonValue &json, bool token, LocalSeries &series) {
        return vendor ? readCandleSeries(json, token ? mexcSeriesId : coinbaseSeriesId,
                                         token ? HourFeed::MexcPearl : HourFeed::CoinbaseFx, start, end, now, series)
                      : readSeries(json, token ? pearlSeriesId : fxSeriesId, start, end, now, series);
    };
    if (!read(*pearlJson, true, pearl)) return "invalid Pearl mainnet minute series";
    uint64_t pairUtc = 0;
    if (pairJson) {
        if (const char *problem = checkDeclaredMexcPair(*pairJson, pearl.observedUtc, pairUtc)) return problem;
    }
    if (fxJson && !read(*fxJson, false, fx)) return "invalid USDT/USD minute series";
    if (krakenJson) {
        if (fx.minutes.size() == marketHourMinutes) return "Kraken fallback requires incomplete Coinbase coverage";
        if (!readCandleSeries(*krakenJson, fxSeriesId, HourFeed::KrakenFx, start, end, now, kraken))
            return "invalid Kraken fallback minute series";
    }

    const auto &fxForMean = krakenJson ? kraken : fx;
    const auto window = market_detail::calculateMarketHour(start, end, pearl.minutes, fxForMean.minutes);
    if (window.status == MarketDataStatus::Arithmetic) return "exact PRL arithmetic limit exceeded";
    if (!window.tokenUsdt)
        return vendor ? "Pearl mainnet requires all 60 elapsed minute buckets" :
                        "Pearl mainnet requires all 60 closed minutes";

    report = "Historical market review from user-declared data (offline; freshness unverified)\n";
    if (vendor) report += "Candle finality is unverified; coverage is based on elapsed minute buckets.\n";
    if (pairJson) {
        report += "Declared MEXC spot pair metadata: identity checked | observed UTC " + std::to_string(pairUtc) + '\n';
        report += "Candle origin and asset network are unverified.\n";
    }
    report += "UTC seconds [" + std::to_string(start) + ", " + std::to_string(end) +
              "); window ended " + std::to_string(now - end) + " s ago\n";
    appendCoverage(report, vendor ? "Declared MEXC Pearl mainnet PRL/USDT" : "Declared Gate Pearl mainnet PRL/USDT",
                   pearl, window.pearlCovered, window.expected, now, vendor);
    appendMean(report, "USDT per PRL", *window.tokenUsdt);

    if (!fxJson) {
        report += "Mean USD per PRL unavailable (no FX series)\n";
    } else {
        appendCoverage(report, vendor ? "Declared Coinbase USDT/USD" : "Declared Kraken USDT/USD",
                       fx, static_cast<unsigned>(fx.minutes.size()), window.expected, now, vendor);
        if (krakenJson) {
            appendCoverage(report, "Declared Kraken USDT/USD fallback", kraken,
                           static_cast<unsigned>(kraken.minutes.size()), window.expected, now, true);
            report += "Kraken minute starts inferred from declared observation.\n";
            if (window.tokenUsd) report += "The USD mean uses the declared Kraken series.\n";
        }
        if (window.tokenUsd)
            appendMean(report, "USD per PRL", *window.tokenUsd);
        else if (fxForMean.minutes.size() != marketHourMinutes)
            report += "Mean USD per PRL unavailable (incomplete aligned FX coverage)\n";
        else
            report += "Mean USD per PRL unavailable (exact arithmetic limit exceeded)\n";
    }

    return nullptr;
}

struct HourReviewOriginal {
    int64_t cutoff = 0;
    std::string input, report;
};

std::string encodeHourReview(const HourReviewOriginal &original) {
    std::string body(archiveHeader);
    body += std::to_string(original.cutoff) + '\n';
    for (const auto *part : {&original.input, &original.report}) {
        body += std::to_string(part->size()) + '\n';
        body += *part;
    }
    return body + sha256Hex(body) + '\n';
}

bool decodeHourReview(const std::string &bytes, HourReviewOriginal &original) {
    using local_review_archive::readArchiveNumber;
    using local_review_archive::readArchivePart;
    if (std::string_view(bytes).substr(0, archiveHeader.size()) != archiveHeader) return false;
    size_t offset = archiveHeader.size();
    return readArchiveNumber(bytes, offset, marketUtcLimit, original.cutoff) &&
           readArchivePart(bytes, offset, maxInputBytes, original.input) &&
           readArchivePart(bytes, offset, maxReportBytes, original.report) &&
           bytes.size() - offset == 65 && bytes.back() == '\n' &&
           bytes.compare(offset, 64, sha256Hex(bytes.substr(0, offset))) == 0;
}

bool readPublicHourReceipt(const std::string &bytes, size_t &offset, market_detail::PublicHourReceipt &receipt) {
    using local_review_archive::readArchiveNumber;
    int64_t sent = 0, observed = 0, received = 0;
    if (!readArchiveNumber(bytes, offset, marketUtcLimit, sent) ||
        !readArchiveNumber(bytes, offset, marketUtcLimit, observed) ||
        !readArchiveNumber(bytes, offset, marketUtcLimit, received) ||
        !local_review_archive::readArchivePart(bytes, offset, market_detail::marketHourBodyBytes, receipt.response.body))
        return false;
    receipt.sentUtc = static_cast<uint64_t>(sent);
    receipt.receivedUtc = static_cast<uint64_t>(received);
    receipt.response.status = PublicHttpsStatus::Ok;
    receipt.response.httpStatus = 200;
    receipt.response.observedUtc = static_cast<uint64_t>(observed);
    return true;
}

bool readSampleReceipt(const std::string &bytes, size_t &offset, market_detail::PublicHourReceipt &receipt) {
    using local_review_archive::readArchiveNumber;
    int64_t sent = 0, received = 0;
    std::string wire, canonical;
    if (!readArchiveNumber(bytes, offset, marketUtcLimit, sent) ||
        !readArchiveNumber(bytes, offset, marketUtcLimit, received) || received < sent ||
        !local_review_archive::readArchivePart(bytes, offset, maxSampleResponseBytes, wire) ||
        !decodePublicJsonResponse(wire, market_detail::marketHourBodyBytes, &receipt.response) ||
        receipt.response.status == PublicHttpsStatus::Cancelled ||
        !encodePublicJsonResponse(receipt.response, &canonical) || canonical != wire)
        return false;
    receipt.sentUtc = static_cast<uint64_t>(sent);
    receipt.receivedUtc = static_cast<uint64_t>(received);
    return true;
}

bool decodePublicHourReview(const std::string &bytes, market_detail::PublicHourOriginal &original,
                            std::string &savedReport) {
    const auto header = publicHourReviewHeader(bytes);
    size_t offset = header.size();
    int64_t initial = 0, end = 0;
    if (!local_review_archive::readArchiveNumber(bytes, offset, marketUtcLimit, initial) ||
        !local_review_archive::readArchiveNumber(bytes, offset, marketUtcLimit, end))
        return false;
    const bool dnsRecorded = header == dnsEvidenceArchiveHeader || header == requestedDnsEvidenceArchiveHeader;
    if (dnsRecorded && !market_detail::readMarketDnsEvidence(bytes, offset, original.dnsSelection))
        return false;
    original.requestedWindow = requestedHourHeader(header);
    original.withIdentityEvidence = header == evidenceArchiveHeader || original.requestedWindow || dnsRecorded;
    bool sample = header == sampleArchiveHeader;
    bool fallback = header == fallbackArchiveHeader;
    if (original.withIdentityEvidence) {
        int64_t mode = 0, receipts = 0;
        if (!local_review_archive::readArchiveNumber(bytes, offset, 2, mode) ||
            !local_review_archive::readArchiveNumber(bytes, offset, 3, receipts) || receipts < 2) return false;
        sample = mode == 2;
        fallback = receipts == 3;
    }
    if (sample) {
        int64_t permission = 0;
        if (!local_review_archive::readArchiveNumber(bytes, offset, 2, permission)) return false;
        original.captureFallbackAllowed = permission == 2;
        if (!original.withIdentityEvidence) {
            int64_t receipts = 0;
            if (!local_review_archive::readArchiveNumber(bytes, offset, 3, receipts) || receipts < 2) return false;
            fallback = receipts == 3;
        }
    }
    const auto readReceipt = sample ? readSampleReceipt : readPublicHourReceipt;
    if (!readReceipt(bytes, offset, original.pearl) || !readReceipt(bytes, offset, original.coinbase) ||
        (fallback && !readReceipt(bytes, offset, original.kraken.emplace())) ||
        (!original.withIdentityEvidence && original.pearl.response.status == PublicHttpsStatus::AssetObservation) ||
        original.coinbase.response.status == PublicHttpsStatus::AssetObservation ||
        (original.kraken && original.kraken->response.status == PublicHttpsStatus::AssetObservation) ||
        (original.withIdentityEvidence && !market_detail::readMarketAssetEvidence(bytes, offset, marketUtcLimit,
                                                                                  original.pearl.response)) ||
        !local_review_archive::readArchivePart(bytes, offset, maxReportBytes, savedReport) ||
        bytes.size() - offset != 65 || bytes.back() != '\n' ||
        bytes.compare(offset, 64, sha256Hex(bytes.substr(0, offset))) != 0)
        return false;
    original.initialUtc = static_cast<uint64_t>(initial);
    original.endUtc = static_cast<uint64_t>(end);
    const bool validEnd = original.requestedWindow ?
        market_detail::publicHourEndSelectable(original.initialUtc, original.endUtc) :
        original.endUtc && original.endUtc == market_detail::publicHourEnd(original.initialUtc);
    return validEnd &&
           original.initialUtc <= original.pearl.sentUtc && original.pearl.receivedUtc <= original.coinbase.sentUtc &&
           (!original.kraken || original.coinbase.receivedUtc <= original.kraken->sentUtc);
}

struct VerifiedPublicHour {
    uint64_t endUtc = 0, capturedUtc = 0;
    uint64_t commandUtc = 0, firstSentUtc = 0;
    std::optional<bool> captureFallbackAllowed;
    market_detail::MarketDnsSelection dnsSelection = market_detail::MarketDnsSelection::Unrecorded;
    std::string batchStopDetails;
    std::vector<ReviewMinute> pearl, coinbase, kraken;
};

void appendBatchStop(std::string &report, const char *source, const market_detail::HourSample &sample) {
    using market_detail::BatchProviderStop;
    if (sample.batchStop == BatchProviderStop::None) return;
    report += std::string(source) + (sample.batchStop == BatchProviderStop::AccessRefused ?
        ": provider refused access" : ": provider requested backoff");
    if (sample.httpStatus && sample.httpStatus != 200)
        report += ". HTTP " + std::to_string(sample.httpStatus);
    if (sample.retryAfterSeconds)
        report += ". Retry-After " + std::to_string(sample.retryAfterSeconds) + " s";
    report += '\n';
}

const char *replayPublicHour(const std::string &bytes, uint64_t clock, std::string &report,
                             VerifiedPublicHour *verified = nullptr) {
    using namespace market_detail;
    PublicHourOriginal original;
    std::string savedReport;
    if (!decodePublicHourReview(bytes, original, savedReport))
        return "review archive unavailable or invalid";
    const auto cutoff = original.kraken ? original.kraken->receivedUtc : original.coinbase.receivedUtc;
    if (cutoff > clock) return "saved review cutoff is in the future";
    const auto start = original.endUtc - marketHourSeconds;
    const bool captured = original.captureFallbackAllowed.has_value();
    auto pearl = decodePublicHourReply(original.pearl, HourFeed::MexcPearl, start, original.endUtc);
    auto coinbase = decodePublicHourReply(original.coinbase, HourFeed::CoinbaseFx, start, original.endUtc);
    if (!captured && (pearl.problem || coinbase.problem))
        return "saved public hour response unavailable or invalid";
    const bool eligibleFallback = canFallbackHourFx(pearl, coinbase);
    if (captured && original.kraken.has_value() != (*original.captureFallbackAllowed && eligibleFallback))
        return "saved Kraken fallback does not match the captured request permission and coverage";
    HourSample kraken;
    if (original.kraken) {
        kraken = decodePublicHourReply(*original.kraken, HourFeed::KrakenFx, start, original.endUtc);
        if (!captured && (!eligibleFallback || kraken.problem))
            return "saved Kraken fallback unavailable or invalid";
    }
    const bool complete = renderPublicHour(original.endUtc, cutoff, pearl, coinbase,
                                           original.kraken ? &kraken : nullptr, report, captured, original.requestedWindow);
    if (!complete && !captured)
        return "saved public hour requires complete aligned minute coverage and exact means";
    report += publicHourCaptureTime(cutoff);
    if (original.withIdentityEvidence && !appendMarketAssetEvidence(report, "MEXC Pearl spot pair", PublicFeed::MexcPearlPair,
            original.pearl.response, original.pearl.sentUtc, original.pearl.receivedUtc))
        return "saved MEXC pair metadata evidence is invalid";
    appendMarketDnsEvidence(report, original.dnsSelection);
    if (savedReport != report) return "saved review report differs from the recalculated report";
    if (verified) {
        verified->endUtc = original.endUtc;
        verified->capturedUtc = cutoff;
        verified->commandUtc = original.initialUtc;
        verified->firstSentUtc = original.pearl.sentUtc;
        verified->captureFallbackAllowed = original.captureFallbackAllowed;
        verified->dnsSelection = original.dnsSelection;
        appendBatchStop(verified->batchStopDetails, "MEXC Pearl mainnet PRL/USDT", pearl);
        appendBatchStop(verified->batchStopDetails, "Coinbase USDT/USD", coinbase);
        appendBatchStop(verified->batchStopDetails, "Kraken USDT/USD fallback", kraken);
        if (!pearl.problem) verified->pearl = std::move(pearl.minutes);
        if (!coinbase.problem) verified->coinbase = std::move(coinbase.minutes);
        if (!kraken.problem && kraken.minutes.size() == marketHourMinutes)
            verified->kraken = std::move(kraken.minutes);
    }
    return nullptr;
}

struct CombinedPublicReview {
    uint64_t endUtc = 0, cutoffUtc = 0;
    unsigned minutes = 0;
    bool sample = false;
    bool minuteSample = false;
    bool completeBatch = false;
    bool offlineSample = false;
    bool includesBatches = false;
    std::vector<std::string> originals;
    std::string report;
};

bool decodeCombinedReview(const std::string &bytes, CombinedPublicReview &review);

struct CombinedMinutes {
    struct Slot {
        std::optional<ExactDecimal> close;
        bool disputed = false;
    };
    explicit CombinedMinutes(unsigned count) : slots(count) {}
    std::vector<Slot> slots;
    unsigned disputes = 0;

    void add(std::vector<ReviewMinute> &minutes, const MarketWindow &window, const MarketWindow &selection) {
        for (auto &minute : minutes) {
            if (minute.startUtc < selection.startUtc || minute.startUtc >= selection.endUtc) continue;
            auto &slot = slots[(minute.startUtc - window.startUtc) / 60];
            if (slot.disputed) continue;
            if (!slot.close) slot.close = std::move(minute.close);
            else if (slot.close->compare(minute.close) != 0) {
                slot.close.reset();
                slot.disputed = true;
                ++disputes;
            }
        }
    }
    std::vector<ReviewMinute> take(uint64_t start) {
        std::vector<ReviewMinute> minutes;
        for (auto &slot : slots) {
            if (slot.close) minutes.push_back({start, std::move(*slot.close)});
            start += 60;
        }
        return minutes;
    }
};

const char *combinePublicReviews(const CombinedPublicReview &input, uint64_t clock, std::string &report,
                                 bool &complete, const volatile sig_atomic_t *stop, std::string *liveStop = nullptr,
                                 CapturedMarketReference *reference = nullptr) {
    using namespace market_detail;
    const uint64_t duration = static_cast<uint64_t>(input.minutes) * 60;
    if (!duration || input.endUtc <= duration || input.cutoffUtc < input.endUtc || input.cutoffUtc > clock)
        return "invalid completed UTC window or review cutoff";
    const auto spec = minuteWindowBounds(input.endUtc - duration, input.endUtc);
    if (!spec.expected) return "invalid completed UTC window or review cutoff";
    CombinedMinutes pearl(spec.expected), coinbase(spec.expected), kraken(spec.expected);
    std::set<std::string> originals;
    uint64_t lastCapture = 0;
    const auto hours = publicHourChunks(spec.expected);
    const bool oneInvocation = input.sample || input.completeBatch;
    if (oneInvocation) {
        const bool legacyHours = hours >= 2 && hours <= maxPublicBatchHours && spec.expected % marketHourMinutes == 0;
        if ((!input.completeBatch && !input.minuteSample && !legacyHours) || input.endUtc <= hours * marketHourSeconds ||
            input.originals.empty() || input.originals.size() > hours)
            return "invalid historical batch sample bounds";
    }
    std::string lastStopDetails;
    uint64_t batchCommandUtc = 0;
    std::optional<bool> batchFallbackAllowed;
    MarketDnsSelection batchDns = MarketDnsSelection::Unrecorded;
    std::array<size_t, marketDnsSelectionCount> dnsCounts{};
    size_t checkedHours = 0;
    bool seenBatch = false;
    const auto addHour = [&](const std::string &bytes, const MarketWindow &selection, bool fromBatch) -> const char * {
        if (stop && *stop) return "local market review stopped";
        if (++checkedHours > maxCombinedPublicHours) return "combined review exceeds the original public hour limit";
        if (bytes.size() > maxPublicArchiveBytes) return "original public hour archive unavailable or invalid";
        const auto header = publicHourReviewHeader(bytes);
        if (header != evidenceArchiveHeader && header != dnsEvidenceArchiveHeader && !requestedHourHeader(header))
            return "combined review requires original public hour archives with pair metadata records";
        VerifiedPublicHour hour;
        std::string originalReport;
        if (const auto *problem = replayPublicHour(bytes, input.cutoffUtc, originalReport, &hour)) return problem;
        if (hour.endUtc <= selection.startUtc || hour.endUtc - marketHourSeconds >= selection.endUtc)
            return fromBatch ? nullptr : "an original public hour does not overlap the requested window";
        // The original replay checked the checksum and its canonical position.
        if (!originals.insert(bytes.substr(bytes.size() - 65, 64)).second)
            return "duplicate original public hour archive";
        if (oneInvocation) {
            if (input.completeBatch && hour.dnsSelection == MarketDnsSelection::Unrecorded)
                return "historical batch review lacks a recorded DNS selection";
            if (originals.size() == 1) {
                batchCommandUtc = hour.commandUtc;
                batchFallbackAllowed = hour.captureFallbackAllowed;
                batchDns = hour.dnsSelection;
            }
            if (!requestedHourHeader(header) || !batchFallbackAllowed.has_value() ||
                hour.captureFallbackAllowed != batchFallbackAllowed || hour.commandUtc != batchCommandUtc ||
                hour.dnsSelection != batchDns ||
                hour.firstSentUtc < lastCapture || !lastStopDetails.empty() ||
                hour.endUtc != spec.endUtc - (hours - originals.size()) * marketHourSeconds)
                return "historical batch sample does not match the requested sequence";
        }
        ++dnsCounts[static_cast<size_t>(hour.dnsSelection)];
        lastStopDetails = std::move(hour.batchStopDetails);
        lastCapture = (std::max)(lastCapture, hour.capturedUtc);
        pearl.add(hour.pearl, spec, selection);
        coinbase.add(hour.coinbase, spec, selection);
        kraken.add(hour.kraken, spec, selection);
        return nullptr;
    };
    for (const auto &bytes : input.originals) {
        if (stop && *stop) return "local market review stopped";
        if (!input.includesBatches || !historicalBatchHeader(combinedReviewHeader(bytes))) {
            if (const auto *problem = addHour(bytes, spec, false)) return problem;
            continue;
        }
        seenBatch = true;
        CombinedPublicReview batch;
        if (!decodeCombinedReview(bytes, batch)) return "historical batch archive unavailable or invalid";
        if (batch.originals.size() > maxCombinedPublicHours - checkedHours)
            return "combined review exceeds the original public hour limit";
        std::string batchReport;
        bool batchComplete = false;
        if (const auto *problem = combinePublicReviews(batch, input.cutoffUtc, batchReport, batchComplete, stop))
            return problem;
        if ((!batchComplete && !batch.sample) || batch.report != batchReport)
            return "saved historical batch report differs from the recalculated report";
        const auto selection = minuteWindowBounds((std::max)(spec.startUtc, batch.endUtc - uint64_t{60} * batch.minutes),
                                                   (std::min)(spec.endUtc, batch.endUtc));
        if (!selection.expected) return "a historical batch does not overlap the requested window";
        const auto before = originals.size();
        for (const auto &original : batch.originals)
            if (const auto *problem = addHour(original, selection, true)) return problem;
        if (originals.size() == before) return "a historical batch has no recorded hours overlapping the requested window";
    }
    if (input.includesBatches && !seenBatch) return "combined batch review requires a historical batch archive";
    if (oneInvocation && !publicHourEndSelectable(batchCommandUtc, input.endUtc))
        return "historical batch sample end was unavailable at command startup";
    if (oneInvocation && input.cutoffUtc != lastCapture) return "invalid historical batch sample cutoff";
    if (oneInvocation && originals.size() < hours && lastStopDetails.empty())
        return "historical batch sample ended without a provider stop";
    const auto prl = pearl.take(spec.startUtc), primary = coinbase.take(spec.startUtc), fallback = kraken.take(spec.startUtc);
    const std::vector<ReviewMinute> *fx = nullptr;
    if (primary.size() == spec.expected) fx = &primary;
    else if (!coinbase.disputes && fallback.size() == spec.expected) fx = &fallback;
    auto result = accumulateMinuteWindow(spec, prl, fx);
    if (fx && result.status == MarketDataStatus::Arithmetic)
        result = accumulateMinuteWindow<ReviewMinute>(spec, prl, nullptr);
    complete = result.tokenUsd.has_value();
    if (reference && complete)
        *reference = {result, fx == &fallback ? PublicFeed::KrakenUsdtCandles : PublicFeed::CoinbaseUsdtHour, lastCapture};
    report = "Historical candidate from replayed public hour archives. Candle finality is unverified.\n";
    report += "UTC seconds [" + std::to_string(spec.startUtc) + ", " + std::to_string(spec.endUtc) +
        "). Historical review cutoff UTC " + std::to_string(input.cutoffUtc) + "\n";
    report += "Original public hours " + std::to_string(originals.size()) +
        ". Latest capture UTC " + std::to_string(lastCapture) + "\n";
    if (dnsCounts[0] != originals.size()) {
        report += "DNS selections in original hours";
        for (size_t index = 0; index < dnsCounts.size(); ++index) {
            if (!dnsCounts[index]) continue;
            report += " | " + std::string(marketDnsSelectionLabel(static_cast<MarketDnsSelection>(index))) +
                "=" + std::to_string(dnsCounts[index]);
        }
        report += '\n';
    }
    const auto coverage = [&](const char *label, size_t count, unsigned disputed) {
        report += std::string(label) + ": " + std::to_string(count) + "/" + std::to_string(spec.expected) +
            " usable minutes";
        if (disputed) report += ". Conflicting closes in " + std::to_string(disputed) +
            (disputed == 1 ? " minute" : " minutes");
        report += '\n';
    };
    coverage("MEXC Pearl mainnet PRL/USDT", prl.size(), pearl.disputes);
    coverage("Coinbase USDT/USD", primary.size(), coinbase.disputes);
    coverage("Kraken USDT/USD fallback", fallback.size(), kraken.disputes);
    if (result.tokenUsdt) appendMean(report, "USDT per PRL", *result.tokenUsdt);
    else report += "Mean USDT per PRL unavailable (complete nonconflicting coverage and exact arithmetic required)\n";
    if (result.tokenUsd) {
        report += fx == &fallback
            ? "FX source for USD mean: Kraken USDT/USD (candidate, minute starts inferred at receipt)\n"
            : "FX source for USD mean: Coinbase USDT/USD\n";
        appendMean(report, "USD per PRL", *result.tokenUsd);
    } else {
        report += "Mean USD per PRL unavailable (complete aligned coverage from one FX source and exact arithmetic required)\n";
    }
    if (input.sample || input.offlineSample)
        report += complete ? "Sample result: complete\n" : "Sample result: incomplete\n";
    if ((input.sample || liveStop) && !lastStopDetails.empty()) {
        // Keep version 8 replay's canonical report separate from a live warning.
        auto &details = !input.sample && complete ? *liveStop : report;
        if (originals.size() < hours) details += "Remaining hours withheld after a provider response.\n";
        details += lastStopDetails;
    }
    return nullptr;
}

bool hasRequestedHour(const CombinedPublicReview &review) {
    return std::any_of(review.originals.begin(), review.originals.end(), [](const auto &bytes) {
        return requestedHourHeader(publicHourReviewHeader(bytes));
    });
}

std::string encodeCombinedReview(const CombinedPublicReview &review) {
    auto header = hasRequestedHour(review) ? combinedRequestedArchiveHeader : combinedArchiveHeader;
    if (review.sample) header = review.minuteSample ? minuteSampleArchiveHeader : batchSampleArchiveHeader;
    else if (review.completeBatch) header = completeBatchArchiveHeader;
    else if (review.includesBatches) header = combinedBatchInputsArchiveHeader;
    else if (review.offlineSample) header = combinedSampleArchiveHeader;
    std::string body(header);
    body += std::to_string(review.endUtc) + '\n' + std::to_string(review.minutes) + '\n' +
        std::to_string(review.cutoffUtc) + '\n' + std::to_string(review.originals.size()) + '\n';
    if (review.includesBatches) body += review.offlineSample ? "2\n" : "1\n";
    for (const auto &bytes : review.originals) body += std::to_string(bytes.size()) + '\n' + bytes;
    body += std::to_string(review.report.size()) + '\n' + review.report;
    return body + sha256Hex(body) + '\n';
}

bool decodeCombinedReview(const std::string &bytes, CombinedPublicReview &review) {
    using local_review_archive::readArchiveNumber;
    using local_review_archive::readArchivePart;
    const auto header = combinedReviewHeader(bytes);
    review.minuteSample = header == minuteSampleArchiveHeader;
    review.sample = review.minuteSample || header == batchSampleArchiveHeader;
    review.completeBatch = header == completeBatchArchiveHeader;
    review.offlineSample = header == combinedSampleArchiveHeader;
    review.includesBatches = header == combinedBatchInputsArchiveHeader;
    if (header != combinedArchiveHeader && header != combinedRequestedArchiveHeader &&
        !review.sample && !review.completeBatch && !review.offlineSample && !review.includesBatches) return false;
    size_t offset = header.size();
    int64_t end = 0, minutes = 0, cutoff = 0, count = 0;
    if (!readArchiveNumber(bytes, offset, marketUtcLimit, end) ||
        !readArchiveNumber(bytes, offset, maxPublicWindowMinutes, minutes) ||
        !readArchiveNumber(bytes, offset, marketUtcLimit, cutoff) ||
        !readArchiveNumber(bytes, offset, maxCombinedPublicHours, count))
        return false;
    review.endUtc = static_cast<uint64_t>(end);
    review.minutes = static_cast<unsigned>(minutes);
    review.cutoffUtc = static_cast<uint64_t>(cutoff);
    if (review.includesBatches) {
        int64_t mode = 0;
        if (!readArchiveNumber(bytes, offset, 2, mode)) return false;
        review.offlineSample = mode == 2;
    }
    size_t remaining = maxCombinedInputBytes;
    for (int64_t i = 0; i < count; ++i) {
        auto &original = review.originals.emplace_back();
        if (!readArchivePart(bytes, offset, review.includesBatches ? remaining : maxPublicArchiveBytes, original))
            return false;
        remaining -= original.size();
    }
    const bool expectedHours = header == combinedRequestedArchiveHeader || review.sample || review.completeBatch;
    return (review.offlineSample || review.includesBatches || hasRequestedHour(review) == expectedHours) &&
        readArchivePart(bytes, offset, maxReportBytes, review.report) &&
        bytes.size() - offset == 65 && bytes.back() == '\n' &&
        bytes.compare(offset, 64, sha256Hex(bytes.substr(0, offset))) == 0;
}

uint64_t localHourClock() {
    const auto clock = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    return clock > 0 && static_cast<uint64_t>(clock) <= marketUtcLimit ? static_cast<uint64_t>(clock) : 0;
}

int writeHourReport(const std::string &report, int code = 0) {
    if (std::fwrite(report.data(), 1, report.size(), stdout) != report.size() || std::fflush(stdout) != 0)
        return refuse("could not write report", 1);
    return code;
}

int reviewCombinedHours(const MarketHourOptions &options, const std::vector<std::filesystem::path> &paths,
                        const volatile sig_atomic_t *stop) {
    using local_review_archive::ReviewSave;
    const auto stopped = [stop] { return stop && *stop; };
    const auto cancelled = [] { return refuse("local market review stopped", 130); };
    if (stopped()) return cancelled();
    const auto clock = localHourClock();
    if (!clock) return refuse("local UTC clock unavailable");
    CombinedPublicReview review;
    review.endUtc = options.windowEndUtc;
    review.minutes = options.windowMinutes;
    review.cutoffUtc = options.reviewCutoffUtc;
    review.offlineSample = options.saveCombinedSample;
    size_t remaining = maxCombinedInputBytes;
    for (const auto &path : paths) {
        if (stopped()) return cancelled();
        std::string original;
        if (!readLocalReviewInput(path, remaining, original))
            return refuse("original public hour archive unavailable or invalid");
        const bool batch = historicalBatchHeader(combinedReviewHeader(original));
        if (!batch && original.size() > maxPublicArchiveBytes)
            return refuse("original public hour archive unavailable or invalid");
        review.includesBatches |= batch;
        remaining -= original.size();
        // Keep only the bytes read. The temporary buffer reserves the remaining input budget.
        review.originals.emplace_back(original.data(), original.size());
    }
    bool complete = false;
    if (const auto *problem = combinePublicReviews(review, clock, review.report, complete, stop))
        return stopped() ? cancelled() : refuse(problem);
    if (stopped()) return cancelled();
    if (options.saveFlag) {
        if (!complete && !review.offlineSample)
            return refuse("could not save combined review: complete aligned coverage and exact means required");
        if (review.report.size() > maxReportBytes) return refuse("review report exceeds archive bound");
        const auto saved = local_review_archive::save(options.archiveName, marketReviewExtension,
            encodeCombinedReview(review), maxCombinedArchiveBytes, stop);
        if (saved == ReviewSave::Stopped) return cancelled();
        if (saved == ReviewSave::Uncertain)
            return refuse("archive publication or cleanup is uncertain; inspect the review and its temporary file");
        if (saved != ReviewSave::Written)
            return refuse("could not create the new review archive; any existing archive was preserved");
    }
    return writeHourReport(review.report, complete ? 0 : 3);
}

int reviewHour(const MarketHourOptions &options, const std::filesystem::path &path,
               const volatile sig_atomic_t *stop) {
    using local_review_archive::ReviewSave;
    const bool saving = options.action == MarketHourAction::Save;
    const bool reopening = options.action == MarketHourAction::Open;
    const auto stopped = [stop] { return stop && *stop; };
    const auto cancelled = [] { return refuse("local market review stopped", 130); };

    if (stopped()) return cancelled();
    HourReviewOriginal original;
    std::string bytes;
    bool publicArchive = false, combinedArchive = false;
    if (reopening) {
        if (!readLocalReviewInput(path, maxCombinedArchiveBytes, bytes))
            return refuse("review archive unavailable or invalid");
        const auto header = combinedReviewHeader(bytes);
        combinedArchive = header == combinedArchiveHeader || header == combinedRequestedArchiveHeader ||
            historicalBatchHeader(header) || header == combinedSampleArchiveHeader ||
            header == combinedBatchInputsArchiveHeader;
        const auto publicHeader = publicHourReviewHeader(bytes);
        publicArchive = publicHeader == publicArchiveHeader || publicHeader == fallbackArchiveHeader ||
                        publicHeader == sampleArchiveHeader || publicHeader == evidenceArchiveHeader ||
                        publicHeader == dnsEvidenceArchiveHeader || requestedHourHeader(publicHeader);
        if ((publicArchive && bytes.size() > maxPublicArchiveBytes) ||
            (!publicArchive && !combinedArchive && (bytes.size() > maxArchiveBytes || !decodeHourReview(bytes, original))))
            return refuse("review archive unavailable or invalid");
    } else if (!readLocalReviewInput(path, maxInputBytes, original.input)) {
        return refuse("input file unavailable, oversized or unsuitable");
    }

    if (stopped()) return cancelled();
    const auto clock = localHourClock();
    if (!clock) return refuse("local UTC clock unavailable");
    if (original.cutoff > static_cast<int64_t>(clock)) return refuse("saved review cutoff is in the future");
    if (!reopening) original.cutoff = clock;

    std::string report;
    if (combinedArchive) {
        CombinedPublicReview combined;
        if (!decodeCombinedReview(bytes, combined)) return refuse("combined review archive unavailable or invalid");
        bool complete = false;
        if (const auto *problem = combinePublicReviews(combined, clock, report, complete, stop))
            return stopped() ? cancelled() : refuse(problem);
        if ((!complete && !combined.sample && !combined.offlineSample) || combined.report != report)
            return refuse("saved combined report differs from the recalculated report");
    } else if (publicArchive) {
        if (const auto *problem = replayPublicHour(bytes, clock, report))
            return stopped() ? cancelled() : refuse(problem);
    } else {
        if (const char *problem = makeHourReport(original.input, static_cast<uint64_t>(original.cutoff), report))
            return refuse(problem);
        if (saving || reopening)
            report += "Review UTC " + std::to_string(original.cutoff) + " (ages as of this review)\n";
        if (reopening && original.report != report)
            return refuse("saved review report differs from the recalculated report");
    }
    if (stopped()) return cancelled();
    if (saving) {
        if (report.size() > maxReportBytes) return refuse("review report exceeds archive bound");
        original.report = report;
        const auto result = local_review_archive::save(options.archiveName, marketReviewExtension,
                                                       encodeHourReview(original), maxArchiveBytes, stop);
        if (result == ReviewSave::Stopped) return cancelled();
        if (result == ReviewSave::Uncertain)
            return refuse("archive publication or cleanup is uncertain; inspect the review and its temporary file");
        if (result != ReviewSave::Written)
            return refuse("could not create the new review archive; any existing archive was preserved");
    }
    return writeHourReport(report);
}

}  // namespace

market_detail::BatchProviderStop market_detail::publicHourTransportStop(const PublicJsonResponse &reply) {
    if (reply.httpStatus == 401 || reply.httpStatus == 403 || reply.httpStatus == 451)
        return BatchProviderStop::AccessRefused;
    if (reply.httpStatus == 429 || (reply.status != PublicHttpsStatus::Ok && reply.retryAfterSeconds))
        return BatchProviderStop::Backoff;
    return BatchProviderStop::None;
}

bool market_detail::isPublicHourProviderStop(PublicFeed feed,const PublicJsonResponse &reply) noexcept {
    if (publicHourTransportStop(reply) != BatchProviderStop::None) return true;
    if (feed != PublicFeed::KrakenUsdtCandles || reply.status != PublicHttpsStatus::Ok || reply.httpStatus != 200)
        return false;
    try {
        JsonValue payload;
        if (reply.body.size() > marketHourBodyBytes || !parseJsonStrict(reply.body, &payload, nullptr)) return false;
        const auto status = krakenEnvelopeStatus(payload);
        return status == MarketDataStatus::RateLimited || status == MarketDataStatus::ProviderThrottled;
    } catch (...) {
        return false;
    }
}

market_detail::HourSample market_detail::decodePublicHourReply(const PublicHourReceipt &receipt, HourFeed feed,
                                                               uint64_t start, uint64_t end) {
    HourSample sample;
    const auto &reply = receipt.response;
    sample.httpStatus = reply.httpStatus;
    sample.retryAfterSeconds = reply.retryAfterSeconds;
    using BatchStop = market_detail::BatchProviderStop;
    sample.batchStop = publicHourTransportStop(reply);
    if (reply.status != PublicHttpsStatus::Ok) {
        sample.problem = reply.httpStatus == 429 ? "provider rate limited the request" : publicHttpsStatusName(reply.status);
    } else if (reply.httpStatus != 200) {
        sample.problem = "unexpected HTTP status";
    } else {
        const auto status = decodePublicHourPayload(reply, feed, start, end, receipt.sentUtc, receipt.receivedUtc,
                                                   sample.minutes);
        if (status == MarketDataStatus::RateLimited || status == MarketDataStatus::ProviderThrottled)
            sample.batchStop = BatchStop::Backoff;
        if (status == MarketDataStatus::Timestamp)
            sample.problem = "invalid response observation time";
        else if (status == MarketDataStatus::RateLimited)
            sample.problem = "provider rate limited the request";
        else if (status == MarketDataStatus::ProviderThrottled)
            sample.problem = "provider throttled the request";
        else if (status == MarketDataStatus::ProviderError)
            sample.problem = "provider error envelope";
        else if (status != MarketDataStatus::Ok)
            sample.problem = "invalid minute response schema or timestamp";
        else
            sample.observedUtc = reply.observedUtc;
    }
    return sample;
}

std::string market_detail::publicHourCoverage(uint64_t end, uint64_t cutoff, const HourSample &pearl,
                                              const HourSample &coinbase, const HourSample *kraken) {
    std::string details="UTC seconds ["+std::to_string(end-marketHourSeconds)+", "+std::to_string(end)+
        "); window ended "+std::to_string(cutoff-end)+" s ago\n";
    appendPublicCoverage(details,"MEXC Pearl mainnet PRL/USDT",pearl,cutoff);
    appendPublicCoverage(details, "Coinbase USDT/USD", coinbase, cutoff);
    if (kraken)
        appendPublicCoverage(details, "Kraken USDT/USD fallback", *kraken, cutoff);
    return details;
}

bool market_detail::renderPublicHour(uint64_t end, uint64_t cutoff, const HourSample &pearl,
                                    const HourSample &coinbase, const HourSample *kraken, std::string &report,
                                    bool capture, bool requestedWindow) {
    const auto &fx = kraken ? *kraken : coinbase;
    const auto window = calculateMarketHour(end-marketHourSeconds,end,pearl.minutes,fx.minutes);
    report = requestedWindow ? "Historical public candle sample; candle finality is unverified.\n" :
        "One public candle sample; candle finality is unverified.\n";
    report += publicHourCoverage(end, cutoff, pearl, coinbase, kraken);
    if (kraken && window.tokenUsd)
        report += "FX source for USD mean: Kraken USDT/USD (candidate, minute starts inferred at receipt)\n";
    report += "Mean USDT per PRL (exact sum / minutes): ";
    report += window.tokenUsdt ? exactHourMean(*window.tokenUsdt) :
        window.status == MarketDataStatus::Arithmetic ? "N/A (exact arithmetic limit exceeded)" :
        "N/A (requires all 60 PRL minutes)";
    report += "\nMean USD per PRL (exact sum / minutes): ";
    report += window.tokenUsd ? exactHourMean(*window.tokenUsd) :
        window.tokenUsdt && fx.minutes.size() == marketHourMinutes ? "N/A (exact arithmetic limit exceeded)" :
        "N/A (requires complete aligned PRL and FX coverage)";
    report += '\n';
    if (capture) {
        report += window.tokenUsd ? "Sample result: complete\n" : "Sample result: incomplete\n";
        const auto detail = [&](const char *name, const HourSample &sample) {
            if (sample.problem) {
                if (sample.httpStatus || sample.retryAfterSeconds) {
                    report += name;
                    if (sample.httpStatus) report += " HTTP status " + std::to_string(sample.httpStatus);
                    if (sample.retryAfterSeconds)
                        report += " (Retry-After " + std::to_string(sample.retryAfterSeconds) + " s)";
                    report += '\n';
                }
                return;
            }
            if (sample.minutes.size() == marketHourMinutes) return;
            report += std::string(name) + " missing elapsed-minute ranges (UTC seconds)";
            uint64_t expected = end - marketHourSeconds;
            const auto gapBefore = [&](uint64_t next) {
                if (expected < next)
                    report += " [" + std::to_string(expected) + ", " + std::to_string(next) + ")";
            };
            for (const auto &minute : sample.minutes) {
                gapBefore(minute.startUtc);
                expected = minute.startUtc + 60;
            }
            gapBefore(end);
            report += '\n';
        };
        detail("MEXC Pearl mainnet PRL/USDT", pearl);
        detail("Coinbase USDT/USD", coinbase);
        if (kraken) detail("Kraken USDT/USD fallback", *kraken);
    }
    return window.tokenUsd.has_value();
}

std::optional<std::string> market_detail::encodePublicHourReview(const PublicHourOriginal &original,
                                                               const std::string &report) {
    if (report.empty() || report.size() > maxReportBytes) return std::nullopt;
    const bool capture = original.captureFallbackAllowed.has_value();
    const bool dnsRecorded = original.dnsSelection != MarketDnsSelection::Unrecorded;
    const auto header = original.requestedWindow ?
        (dnsRecorded ? requestedDnsEvidenceArchiveHeader : requestedArchiveHeader) :
        (dnsRecorded ? dnsEvidenceArchiveHeader : evidenceArchiveHeader);
    std::string body(header);
    body += std::to_string(original.initialUtc) + '\n' + std::to_string(original.endUtc) + '\n';
    if (dnsRecorded) body += std::to_string(static_cast<unsigned>(original.dnsSelection)) + '\n';
    body += capture ? "2\n" : "1\n";
    body += original.kraken ? "3\n" : "2\n";
    if (capture) body += *original.captureFallbackAllowed ? "2\n" : "1\n";
    const auto appendReceipt = [&](const PublicHourReceipt &receipt) {
        if (receipt.response.body.size() > marketHourBodyBytes) return false;
        body += std::to_string(receipt.sentUtc) + '\n';
        if (capture) {
            std::string wire;
            if (receipt.response.status == PublicHttpsStatus::Cancelled ||
                !encodePublicJsonResponse(receipt.response, &wire) || wire.size() > maxSampleResponseBytes) return false;
            body += std::to_string(receipt.receivedUtc) + '\n' + std::to_string(wire.size()) + '\n' + wire;
        } else {
            if (receipt.response.body.empty()) return false;
            body += std::to_string(receipt.response.observedUtc) + '\n' + std::to_string(receipt.receivedUtc) + '\n' +
                std::to_string(receipt.response.body.size()) + '\n' + receipt.response.body;
        }
        return true;
    };
    if (!appendReceipt(original.pearl) || !appendReceipt(original.coinbase) ||
        (original.kraken && !appendReceipt(*original.kraken))) return std::nullopt;
    encodeMarketAssetEvidence(body, original.pearl.response);
    body += std::to_string(report.size()) + '\n' + report;
    body += sha256Hex(body) + '\n';
    if (body.size() > maxPublicArchiveBytes) return std::nullopt;
    return body;
}

MarketCaptureResult market_detail::replayCapturedMarketReference(unsigned minutes, uint64_t end, uint64_t cutoff,
                                                                 std::vector<std::string> originals) {
    CombinedPublicReview review;
    review.endUtc = end;
    review.cutoffUtc = cutoff;
    review.minutes = minutes;
    review.sample = review.minuteSample = true;
    review.originals = std::move(originals);
    std::string report;
    bool complete = false;
    CapturedMarketReference reference;
    if (combinePublicReviews(review, cutoff, report, complete, nullptr, nullptr, &reference))
        return {MarketCaptureStatus::Invalid, {}};
    if (!complete) return {MarketCaptureStatus::Incomplete, {}};
    return {MarketCaptureStatus::Complete, std::move(reference)};
}

local_review_archive::ReviewSave market_detail::savePublicHourReview(const std::string &name,
                                                                    const PublicHourOriginal &original,
                                                                    const std::string &report,
                                                                    const std::function<bool()> &stopped) {
    const auto archive = encodePublicHourReview(original, report);
    return archive ? local_review_archive::saveWhileActive(name, marketReviewExtension, *archive, maxPublicArchiveBytes, stopped)
                   : local_review_archive::ReviewSave::Unavailable;
}

int market_detail::finishPublicHourBatch(const MarketHourOptions &options, unsigned minutes, uint64_t end,
                                        uint64_t cutoff, std::vector<std::string> originals,
                                        const volatile sig_atomic_t *stop, const std::function<bool()> &permitted) {
    using local_review_archive::ReviewSave;
    const auto stopped = [&] { return (stop && *stop) || !permitted(); };
    const auto cancelled = [&] {
        return permitted() ? refuse("sample cancelled", 130) : refuse("helper ownership uncertain");
    };
    if (stopped()) return cancelled();
    CombinedPublicReview review;
    review.endUtc = end;
    review.cutoffUtc = cutoff;
    review.minutes = minutes;
    review.sample = options.action == MarketHourAction::PublicCapture;
    review.minuteSample = review.sample && options.publicMinutesFlag;
    review.completeBatch = !review.sample;
    review.originals = std::move(originals);
    bool complete = false;
    std::string liveStop;
    const auto *problem = combinePublicReviews(review, cutoff, review.report, complete, stop, &liveStop);
    if (stopped()) return cancelled();
    if (problem) return refuse(problem);
    if (options.action == MarketHourAction::PublicSave || review.sample) {
        if (!complete && !review.sample) {
            refuse("could not save public review: complete aligned minute coverage and exact means required");
            std::fputs(review.report.c_str(), stderr);
            return 3;
        }
        if (review.report.size() > maxReportBytes) return refuse("review report exceeds archive bound");
        const auto saved = local_review_archive::saveWhileActive(options.archiveName, marketReviewExtension,
            encodeCombinedReview(review), maxCombinedArchiveBytes, stopped);
        if (saved == ReviewSave::Stopped) return cancelled();
        if (saved == ReviewSave::Uncertain)
            return refuse("archive publication or cleanup is uncertain; inspect the review and its temporary file");
        if (saved != ReviewSave::Written)
            return refuse("could not create the new review archive; any existing archive was preserved");
    }
    if (!liveStop.empty()) {
        if (std::fwrite(liveStop.data(), 1, liveStop.size(), stderr) != liveStop.size() || std::fflush(stderr) != 0)
            return refuse("could not write provider stop warning", 1);
    }
    return writeHourReport(review.report, complete ? 0 : 3);
}

bool nativePublicMarketHourInvocation(const MarketHourOptions &options, int argc, const char *const *argv) {
    using market_detail::nativeMarketArgumentPair;
    if (!options.samplesPublic()) return false;
    const bool capture = options.action == MarketHourAction::PublicCapture;
    const bool saving = options.action == MarketHourAction::PublicSave || capture;
    const bool fallback = options.krakenFallbackFlag != 0;
    const int expected = 3 + (saving ? 2 : 0) + (options.dnsFlag ? 2 : 0) +
        (options.publicEndFlag ? 2 : 0) + (options.publicHoursFlag ? 2 : 0) +
        (options.publicMinutesFlag ? 2 : 0) + (fallback ? 1 : 0);
    return argc == expected &&
        nativeMarketArgumentPair(argc, argv, 1, "market-hour", 2, "--allow-public-candles") &&
        (!saving || nativeMarketArgumentPair(argc, argv, options.saveFlag, capture ? "--save-sample" : "--save-review",
                                              options.saveFlag + 1, options.archiveName)) &&
        (!options.dnsFlag || nativeMarketArgumentPair(argc, argv, options.dnsFlag, "--dns-server",
                                                        options.dnsFlag + 1, options.dnsServer)) &&
        (!options.publicEndFlag || nativeMarketArgumentPair(argc, argv, options.publicEndFlag, "--end-utc",
            options.publicEndFlag + 1, std::to_string(options.windowEndUtc))) &&
        (!options.publicHoursFlag || nativeMarketArgumentPair(argc, argv, options.publicHoursFlag, "--hours",
            options.publicHoursFlag + 1, std::to_string(options.publicHours))) &&
        (!options.publicMinutesFlag || nativeMarketArgumentPair(argc, argv, options.publicMinutesFlag, "--minutes",
            options.publicMinutesFlag + 1, std::to_string(options.windowMinutes))) &&
        (!fallback || nativeCliArguments(argc, argv, {{options.krakenFallbackFlag, "--kraken-fallback"}}));
}

int commandMarketHour(const MarketHourOptions &options, int argc, const char *const *argv,
                      const volatile sig_atomic_t *stop) {
    try {
        const bool help = options.action == MarketHourAction::Help;
        const bool saving = options.action == MarketHourAction::Save;
        const bool combining = options.action == MarketHourAction::Combine;
        constexpr int firstArchiveFlag = 9;
        if (combining && (options.archiveCount < 1 || options.archiveCount > maxCombinedPublicHours))
            return refuse("invalid arguments; use market-hour --help", 2);
        const int afterArchives = firstArchiveFlag + 2 * options.archiveCount;
        if (argc != (combining ? afterArchives + (options.saveFlag ? 2 : 0) : help ? 3 : saving ? 6 : 4))
            return refuse("invalid arguments; use market-hour --help", 2);
#if defined(_WIN32)
        (void)argv;
        // Use the native operands and require the command/options as spelled on the wide command line.
        struct WideArguments {
            LPWSTR *values;
            ~WideArguments() { if (values) LocalFree(values); }
        };
        int count = 0;
        const WideArguments args{CommandLineToArgvW(GetCommandLineW(), &count)};
        if (!args.values || count != argc || std::wstring_view(args.values[1]) != L"market-hour")
            return refuse("invalid arguments; use market-hour --help", 2);
        const auto option = std::wstring_view(args.values[2]);
        if (combining) {
            if (option != L"--combine-public-hours" || std::wstring_view(args.values[3]) != L"--end-utc" ||
                std::wstring_view(args.values[4]) != std::to_wstring(options.windowEndUtc) ||
                std::wstring_view(args.values[5]) != L"--minutes" ||
                std::wstring_view(args.values[6]) != std::to_wstring(options.windowMinutes) ||
                std::wstring_view(args.values[7]) != L"--as-of-utc" ||
                std::wstring_view(args.values[8]) != std::to_wstring(options.reviewCutoffUtc))
                return refuse("invalid arguments; use market-hour --help", 2);
            for (int i = firstArchiveFlag; i < afterArchives; i += 2)
                if (std::wstring_view(args.values[i]) != L"--archive" || !args.values[i+1][0])
                    return refuse("invalid arguments; use market-hour --help", 2);
        } else {
            const auto fileFlag = options.action == MarketHourAction::Open ? L"--open-review" : L"--file";
            if (help ? option != L"--help" && option != L"-h" : option != fileFlag)
                return refuse("invalid arguments; use market-hour --help", 2);
        }
        const int saveIndex = combining ? (options.saveFlag ? afterArchives : 0) : saving ? 4 : 0;
        const auto saveOption = options.saveCombinedSample ? L"--save-sample" : L"--save-review";
        if (saveIndex && (std::wstring_view(args.values[saveIndex]) != saveOption ||
                          std::wstring_view(args.values[saveIndex+1]) !=
                              std::wstring(options.archiveName.begin(), options.archiveName.end())))
            return refuse("invalid arguments; use market-hour --help", 2);
#endif
        if (combining) {
            std::vector<std::filesystem::path> paths;
            for (int i = firstArchiveFlag; i < afterArchives; i += 2) {
#if defined(_WIN32)
                paths.emplace_back(args.values[i+1]);
#else
                paths.emplace_back(argv[i+1]);
#endif
            }
            return reviewCombinedHours(options, paths, stop);
        }
        if (help) {
            std::printf("canary-miner market-hour --file FILE [--save-review NAME.cmh]\n"
                        "canary-miner market-hour --open-review FILE\n"
                        "canary-miner market-hour --combine-public-hours --end-utc END --minutes N --as-of-utc CUTOFF\n"
                        "    --archive FILE [--archive FILE ...] [--save-review NAME.cmh | --save-sample NAME.cmh]\n"
                        "canary-miner market-hour --allow-public-candles [--kraken-fallback] [--dns-server IP|cloudflare-doh]\n"
                        "    [--end-utc END] [--hours 2..8 | --minutes 1..719] [--save-review NAME.cmh | --save-sample NAME.cmh]\n"
                        "Use --end-utc to select a completed UTC minute. --minutes counts only the requested minutes.\n"
                        "Request consecutive hours from the installed HTTPS helper for MEXC Pearl/USDT and Coinbase USDT/USD.\n"
                        "With --kraken-fallback, request Kraken USDT/USD if the valid Coinbase hour has missing minutes and MEXC is complete.\n"
                        "Review an hour of user-declared UTC minute prices, offline.\n"
                        "Combine single hours and historical batch archives for 1 to 719 UTC minutes, offline.\n"
                        "The input archives together can contain up to 16 original public hours.\n"
                        "Use --save-sample to keep valid combined results with gaps or conflicting closes.\n"
                        "Save a new archive in your trusted local folder. Open recalculates the original review.\n"
                        "JSON (up to 64 KiB): schema_version, end_utc, pearl, optional fx.\n"
                        "Local schema 3 requires fx (incomplete Coinbase) and kraken_fallback.\n"
                        "Version 4 requires mexc_pair with observed_utc and response_json (original MEXC pair JSON, up to 16 KiB).\n"
                        "Supply active PEARLUSDT spot metadata observed 0 to 120 seconds before the MEXC candle observation.\n"
                        "Version 4 accepts optional Coinbase fx and optional Kraken fallback for incomplete Coinbase coverage.\n"
                        "Version 1 accepts normalized minutes. Version 2 accepts declared MEXC and Coinbase candle payloads.\n"
                        "Version 1 series have series, observed_utc and minutes. Use %s for pearl\n"
                        "and %s for fx. UTC times are Unix seconds.\n"
                        "Each minute has start_utc, closed (true), and close (a positive decimal string).\n"
                        "End is exclusive. In version 1, include 60 consecutive PRL minutes, oldest first.\n"
                        "Aligned USDT/USD minutes produce a second exact mean when coverage is complete.\n"
                        "Version 2 uses candles (raw JSON response) in place of minutes. Use %s for pearl\n"
                        "and %s for fx. Supply the actual observation UTC in seconds.\n"
                        "Version 2 reports elapsed minute buckets, with candle finality unverified.\n",
                        pearlSeriesId, fxSeriesId, mexcSeriesId, coinbaseSeriesId);
            return 0;
        }
#if defined(_WIN32)
        return reviewHour(options, args.values[3], stop);
#else
        return reviewHour(options, argv[3], stop);
#endif
    } catch (const std::exception &) {
        return refuse("could not review local input");
    }
}

}  // namespace om
