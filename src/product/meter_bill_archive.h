#pragma once
#include "hash.h"
#include "local_review_archive.h"
#include "meter_bill.h"
#include "meter_prepaid.h"
#include "octopus_meter_rates.h"
#include "tariff_declaration.h"

#include <algorithm>

namespace om::meter_bill_detail {

constexpr size_t maxOrdinaryMeterFileBytes = 1024 * 1024;
constexpr size_t maxMeterFileBytes = 1792 * 1024;  // Room for a leap year of half-hour readings.
constexpr size_t maxExactResultsBytes = 108 * 1024;  // Room for full statement coverage within the total archive limit.
constexpr size_t maxOriginalArchiveBytes = tariffDeclarationMaxBytes + maxMeterFileBytes + maxExactResultsBytes + 256;
constexpr size_t maxRatesArchiveBytes = maxOriginalArchiveBytes + maxOctopusRateFileBytes + 16;
constexpr size_t maxInvoiceArchiveBytes = maxRatesArchiveBytes + maxInvoiceBytes + 16;
constexpr size_t maxExtendedArchiveBytes = maxInvoiceArchiveBytes + 192;
constexpr size_t maxCycleArchiveBytes = maxInvoiceArchiveBytes + 480;
constexpr size_t maxDeclaredCycleArchiveBytes = maxOriginalArchiveBytes + maxInvoiceBytes + 208;
constexpr size_t maxUpdatedDeclaredCycleArchiveBytes = maxDeclaredCycleArchiveBytes + tariffDeclarationMaxBytes + 16;
constexpr size_t maxRollingDeclaredCycleArchiveBytes = maxUpdatedDeclaredCycleArchiveBytes + 16;
constexpr size_t maxPrepaidArchiveBytes = maxExtendedArchiveBytes + maxPrepaidFileBytes + 16;
constexpr size_t maxArchiveBytes = (std::max)(maxCycleArchiveBytes, maxPrepaidArchiveBytes);
static_assert(maxArchiveBytes <= maxBoundedLocalFileBytes);
constexpr std::string_view archiveHeader = "CANARY-METER-REVIEW-1\n";

constexpr std::string_view archiveRatesHeader = "CANARY-METER-REVIEW-2\n";
constexpr std::string_view archiveInvoiceHeader = "CANARY-METER-REVIEW-3\n";

constexpr std::string_view archiveExtendedHeader = "CANARY-METER-REVIEW-4\n";
constexpr std::string_view archivePrepaidHeader = "CANARY-METER-REVIEW-5\n";
constexpr std::string_view archiveCycleHeader = "CANARY-METER-REVIEW-6\n";
constexpr std::string_view archiveDeclaredCycleHeader = "CANARY-METER-REVIEW-7\n";
constexpr std::string_view archiveUpdatedDeclaredCycleHeader = "CANARY-METER-REVIEW-8\n";
constexpr std::string_view archiveRollingDeclaredCycleHeader = "CANARY-METER-REVIEW-9\n";
static_assert(maxRollingDeclaredCycleArchiveBytes <= maxArchiveBytes);

struct PreviousMeterReview {
    int64_t cutoff = 0, through = 0;
    std::string archiveSha256, prefixSha256;
};

struct PreviousMeterCycle {
    int64_t cutoff = 0, closedAt = 0;
    std::string archiveSha256, bindingSha256, registerEnd;
};
constexpr size_t maxCycleRegisterBytes = 150;

struct PreviousDeclaredCycle {
    int64_t cutoff = 0, closedAt = 0;
    std::string archiveSha256, meterBoundarySha256;
};

struct ReviewOriginal {
    std::string tariff, intervals, results, supplierRates, invoice;
    int64_t cutoff = 0;
    std::optional<PreviousMeterReview> previous;
    std::string prepaid;
    std::optional<PreviousMeterCycle> previousCycle;
    std::optional<PreviousDeclaredCycle> previousDeclaredCycle;
    std::string declaredRates;
    std::size_t retiredDeclaredRates = 0;
};

inline bool validReviewDigest(std::string_view text) {
    return text.size() == 64 && std::all_of(text.begin(), text.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    });
}

inline std::string encodeReviewOriginal(const ReviewOriginal &review) {
    const bool hasPrepaid=!review.prepaid.empty();
    const unsigned mask=(!review.invoice.empty() ? 1u : 0u) | (!review.supplierRates.empty() ? 2u : 0u);
    std::string body(review.previousDeclaredCycle ?
        (review.retiredDeclaredRates ? archiveRollingDeclaredCycleHeader :
         review.declaredRates.empty() ? archiveDeclaredCycleHeader : archiveUpdatedDeclaredCycleHeader) :
        review.previousCycle ? archiveCycleHeader : hasPrepaid ? archivePrepaidHeader : review.previous ? archiveExtendedHeader :
        !review.invoice.empty() ? archiveInvoiceHeader : review.supplierRates.empty() ? archiveHeader : archiveRatesHeader);
    body += std::to_string(review.cutoff) + '\n';
    for (const auto *part : {&review.tariff, &review.intervals, &review.results}) {
        body += std::to_string(part->size()) + '\n';
        body += *part;
    }
    if (hasPrepaid) body+=std::to_string(1u+mask+(review.previous ? 4u : 0u))+'\n';
    if (review.previous) {
        const auto &previous = *review.previous;
        body += std::to_string(previous.cutoff) + '\n' + std::to_string(previous.through) + '\n';
        body += previous.archiveSha256 + '\n' + previous.prefixSha256 + '\n';
        if (!hasPrepaid) body+=std::to_string(mask+1)+'\n';
    }
    if (review.previousCycle) {
        const auto &previous = *review.previousCycle;
        body += std::to_string(previous.cutoff) + '\n' + std::to_string(previous.closedAt) + '\n';
        body += previous.archiveSha256 + '\n' + previous.bindingSha256 + '\n';
        body += std::to_string(previous.registerEnd.size()) + '\n' + previous.registerEnd;
        body += review.invoice.empty() ? "1\n" : "2\n";
    }
    if (review.previousDeclaredCycle) {
        const auto &previous = *review.previousDeclaredCycle;
        body += std::to_string(previous.cutoff) + '\n' + std::to_string(previous.closedAt) + '\n';
        body += previous.archiveSha256 + '\n' + previous.meterBoundarySha256 + '\n';
        body += review.invoice.empty() ? "1\n" : "2\n";
        if (review.retiredDeclaredRates)
            body += std::to_string(review.retiredDeclaredRates) + '\n';
    }
    for (const auto *part : {&review.invoice, &review.supplierRates, &review.prepaid, &review.declaredRates}) {
        if (part->empty()) continue;
        body += std::to_string(part->size()) + '\n';
        body += *part;
    }
    return body + sha256Hex(body) + '\n';
}

inline bool readReviewDigest(const std::string &bytes, size_t &offset, std::string &out) {
    constexpr size_t width = 64;
    if (bytes.size() - offset < width + 1 || bytes[offset + width] != '\n' ||
        !validReviewDigest(std::string_view(bytes).substr(offset, width)))
        return false;
    out = bytes.substr(offset, width);
    offset += width + 1;
    return true;
}

inline bool decodeReviewOriginal(const std::string &bytes, ReviewOriginal &out) {
    const auto header = std::string_view(bytes).substr(0, archiveHeader.size());
    const bool extended=header==archiveExtendedHeader;
    const bool prepaid=header==archivePrepaidHeader;
    const bool cycle=header==archiveCycleHeader;
    const bool rollingDeclaredCycle=header==archiveRollingDeclaredCycleHeader;
    const bool updatedDeclaredCycle=header==archiveUpdatedDeclaredCycleHeader || rollingDeclaredCycle;
    const bool declaredCycle=header==archiveDeclaredCycleHeader || updatedDeclaredCycle;
    bool hasRates = header == archiveRatesHeader;
    bool hasInvoice = header == archiveInvoiceHeader;
    if (bytes.size() > (rollingDeclaredCycle ? maxRollingDeclaredCycleArchiveBytes :
                       updatedDeclaredCycle ? maxUpdatedDeclaredCycleArchiveBytes :
                       declaredCycle ? maxDeclaredCycleArchiveBytes :
                       cycle ? maxCycleArchiveBytes : prepaid ? maxPrepaidArchiveBytes : extended ? maxExtendedArchiveBytes :
                       hasInvoice ? maxInvoiceArchiveBytes : hasRates ? maxRatesArchiveBytes : maxOriginalArchiveBytes) ||
        (!declaredCycle && !cycle && !prepaid && !extended && !hasRates && !hasInvoice && header!=archiveHeader))
        return false;

    using local_review_archive::readArchiveNumber;
    using local_review_archive::readArchivePart;
    ReviewOriginal candidate;
    size_t offset = archiveHeader.size();
    if (!readArchiveNumber(bytes, offset, meterBillMaxUtcMs, candidate.cutoff) ||
        !readArchivePart(bytes, offset, tariffDeclarationMaxBytes, candidate.tariff) ||
        !readArchivePart(bytes, offset, maxMeterFileBytes, candidate.intervals) ||
        !readArchivePart(bytes, offset, maxExactResultsBytes, candidate.results))
        return false;
    bool hasPrevious=extended;
    int64_t mask=0;
    if (prepaid) {
        if (!readArchiveNumber(bytes,offset,8,mask)) return false;
        --mask;
        hasPrevious=(mask&4)!=0;
    }
    if (hasPrevious) {
        auto &previous = candidate.previous.emplace();
        if (!readArchiveNumber(bytes, offset, candidate.cutoff, previous.cutoff) ||
            !readArchiveNumber(bytes, offset, previous.cutoff, previous.through) ||
            !readReviewDigest(bytes, offset, previous.archiveSha256) ||
            !readReviewDigest(bytes,offset,previous.prefixSha256)) return false;
    }
    if (extended) {
        if (!readArchiveNumber(bytes,offset,4,mask)) return false;
        --mask;
    }
    if (extended || prepaid) {
        hasInvoice = (mask & 1) != 0;
        hasRates = (mask & 2) != 0;
    }
    if (cycle) {
        auto &previous = candidate.previousCycle.emplace();
        if (!readArchiveNumber(bytes, offset, candidate.cutoff, previous.cutoff) ||
            !readArchiveNumber(bytes, offset, previous.cutoff, previous.closedAt) ||
            !readReviewDigest(bytes, offset, previous.archiveSha256) ||
            !readReviewDigest(bytes, offset, previous.bindingSha256) ||
            !readArchivePart(bytes, offset, maxCycleRegisterBytes, previous.registerEnd) ||
            !readArchiveNumber(bytes, offset, 2, mask)) return false;
        hasInvoice = mask == 2;
        hasRates = true;
    }
    if (declaredCycle) {
        auto &previous = candidate.previousDeclaredCycle.emplace();
        if (!readArchiveNumber(bytes, offset, candidate.cutoff, previous.cutoff) ||
            !readArchiveNumber(bytes, offset, previous.cutoff, previous.closedAt) ||
            !readReviewDigest(bytes, offset, previous.archiveSha256) ||
            !readReviewDigest(bytes, offset, previous.meterBoundarySha256) ||
            !readArchiveNumber(bytes, offset, 2, mask)) return false;
        hasInvoice = mask == 2;
        if (rollingDeclaredCycle) {
            int64_t retired = 0;
            if (!readArchiveNumber(bytes, offset, tariffDeclarationMaxRevisions, retired) || !retired)
                return false;
            candidate.retiredDeclaredRates = static_cast<std::size_t>(retired);
        }
    }
    if ((hasInvoice && !readArchivePart(bytes, offset, maxInvoiceBytes, candidate.invoice)) ||
        ((hasRates || (!declaredCycle && !prepaid && !extended && hasInvoice && bytes.size()-offset>65)) &&
            !readArchivePart(bytes, offset, maxOctopusRateFileBytes, candidate.supplierRates)) ||
        (prepaid && (!readArchivePart(bytes,offset,maxPrepaidFileBytes,candidate.prepaid) || candidate.prepaid.empty())) ||
        (updatedDeclaredCycle && (!readArchivePart(bytes, offset, tariffDeclarationMaxBytes, candidate.declaredRates) ||
                                  candidate.declaredRates.empty())) ||
        bytes.size() - offset != 65 || bytes.back() != '\n' ||
        bytes.compare(offset, 64, sha256Hex(bytes.substr(0, offset))) != 0)
        return false;
    out = std::move(candidate);
    return true;
}

}  // namespace om::meter_bill_detail
