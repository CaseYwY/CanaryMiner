#include "octopus_meter_rates.h"

#include "market_native_arguments.h"
#include "octopus_json.h"
#include "octopus_rate_cli.h"
#include "public_https.h"

#include <algorithm>
#include <string_view>
#include <utility>

namespace om {
namespace {

using namespace octopus_detail;
constexpr std::size_t maxPages = 96; // Legacy file imports permit smaller pages.

struct Rate {
    int64_t begin = 0, end = 0;
    ExactDecimal pounds;
};

bool validLink(const JsonValue &value, bool present) {
    return present ? value.isString() && !value.text.empty() && value.text.size() <= 2048
                   : value.type == JsonValue::Type::Null;
}

bool paymentName(const JsonValue &method) {
    return method.isString() && (method.text == "DIRECT_DEBIT" || method.text == "NON_DIRECT_DEBIT");
}

bool rates(const JsonValue &pages, const std::string &payment, std::size_t maxRows, bool standing,
           OctopusRateProduct product, std::vector<Rate> &selected, const std::function<bool()> &stop) {
    const bool allowOpenEnd = standing || product == OctopusRateProduct::Flexible;
    if (!pages.isArray() || pages.items.empty() || pages.items.size() > maxPages) return false;
    uint64_t count = 0, read = 0;
    for (std::size_t index = 0; index < pages.items.size(); ++index) {
        const auto &page = pages.items[index];
        uint64_t pageCount = 0;
        if (!fields(page, {"count", "next", "previous", "results"}) ||
            !page.find("count")->asUint64(&pageCount) || !pageCount || pageCount > maxRows ||
            (index && pageCount != count) ||
            !validLink(*page.find("next"), index + 1 < pages.items.size()) ||
            !validLink(*page.find("previous"), index != 0))
            return false;
        count = pageCount;
        const auto &rows = *page.find("results");
        if (!rows.isArray() || rows.items.empty() || rows.items.size() > count - read) return false;
        read += rows.items.size();
        for (const auto &entry : rows.items) {
            if (stop && stop()) return false;
            if (!fields(entry, {"value_exc_vat", "value_inc_vat", "valid_from", "valid_to", "payment_method"}))
                return false;
            const auto &method = *entry.find("payment_method");
            const bool generic = method.type == JsonValue::Type::Null;
            if (!generic && !paymentName(method)) return false;
            Rate rate;
            // Open-ended rates are clipped to the declaration's completely observed window.
            rate.end = meterBillMaxUtcMs;
            const auto &end = *entry.find("valid_to");
            const auto &inclusive = *entry.find("value_inc_vat");
            const auto &exclusive = *entry.find("value_exc_vat");
            ExactDecimal pence, untaxed;
            if (!utcInstant(*entry.find("valid_from"), rate.begin) ||
                (!(allowOpenEnd && end.type == JsonValue::Type::Null) && !utcInstant(end, rate.end)) ||
                rate.end <= rate.begin || !exactNumber(inclusive, pence) || !exactNumber(exclusive, untaxed) ||
                (standing && (pence.negative() || untaxed.negative())) ||
                !pence.divideExact(100, &rate.pounds))
                return false;
            if (generic || method.text == payment) selected.push_back(std::move(rate));
        }
    }
    if (read != count || selected.empty()) return false;
    std::sort(selected.begin(), selected.end(), [](const Rate &a, const Rate &b) { return a.begin < b.begin; });
    return true;
}

bool compatiblePlan(const TariffPlan &plan) {
    if (plan.origin != TariffOrigin::UserDeclaredOffline || plan.supplier != "Octopus Energy" ||
        plan.territory.size() != 1 ||
        octopusRateRegions.find(plan.territory) == std::string_view::npos ||
        plan.currency != "GBP" || plan.tiers != TierMode::None ||
        plan.rounding != TariffRounding::MeterHalfHourKwhHalfEven2 ||
        plan.clock.kind != CivilClockKind::NamedIana || plan.clock.zone != "Europe/London" ||
        !plan.cycleCharge.zero() || plan.minimumCycleSubtotal ||
        !plan.subtotalMultiplier || plan.subtotalMultiplier->text() != "1" || plan.revisions.size() != 1)
        return false;
    const auto &revision = plan.revisions.front();
    return revision.timeMode == TimeRateMode::Dynamic && revision.dynamic.empty() && revision.chargePerCivilDay.zero();
}

bool localMidnight(const CivilClock &clock, int64_t instant) {
    const auto date = civilAt(clock, instant);
    return date.status == CivilStatus::Ok && date.millisecondOfDay == 0;
}

bool alignUnitRates(std::vector<Rate> &rates, bool agile, int64_t begin, int64_t end) {
    if (!agile) {
        // Published intervals can extend beyond either end of the review.
        rates.erase(std::remove_if(rates.begin(), rates.end(), [=](const Rate &rate) {
            return rate.end <= begin || rate.begin >= end;
        }), rates.end());
    }
    auto cursor = begin;
    for (auto &rate : rates) {
        if (!agile) {
            if (rate.begin % halfHourMs || (rate.end != meterBillMaxUtcMs && rate.end % halfHourMs)) return false;
            rate.begin = (std::max)(rate.begin, begin);
            rate.end = (std::min)(rate.end, end);
        } else if (rate.end - rate.begin != halfHourMs) {
            return false;
        }
        if (rate.begin != cursor || rate.end > end) return false;
        cursor = rate.end;
    }
    return cursor == end;
}

}  // namespace

bool nativeOctopusRateInvocation(const OctopusRateOptions &options, int argc, const char *const *argv) {
    using market_detail::nativeMarketArguments;
    if (options.help) return argc == 3 &&
        (nativeMarketArguments(argc, argv, {{1, "meter-rates"}, {2, "--help"}}) ||
         nativeMarketArguments(argc, argv, {{1, "meter-rates"}, {2, "-h"}}));
    return argc == (options.dns.empty() ? 9 : 11) &&
        nativeMarketArguments(argc, argv, {{1, "meter-rates"}, {2, "--allow-public-rates"}, {3, "--tariff"},
            {5, "--payment-method"}, {6, options.payment}, {7, "--save-rates"}, {8, options.output}}) &&
        (options.dns.empty() || nativeMarketArguments(argc, argv, {{9, "--dns-server"}, {10, options.dns}}));
}


const char *checkOctopusRateDeclaration(const TariffDeclaration &declaration) {
    const auto &plan = declaration.plan;
    const auto product = octopusRateProduct(plan.product);
    if (product == OctopusRateProduct::Unsupported)
        return "tariff declaration is unsuitable for an Octopus rate import";
    if (declaration.componentMultipliers || plan.hasDemand() || !compatiblePlan(plan)) {
        if (product == OctopusRateProduct::Go) return "tariff declaration is unsuitable for an Octopus Go rate import";
        if (product == OctopusRateProduct::Agile) return "tariff declaration is unsuitable for an Octopus Agile rate import";
        return "tariff declaration is unsuitable for an Octopus Flexible rate import";
    }
    for (const auto &period : plan.taxPeriods)
        if (std::any_of(period.rules.begin(), period.rules.end(), [](const auto &rule) { return rule.addsCharge(); }))
            return "Octopus rate imports already include VAT and cannot be used with added tax rules";
    return nullptr;
}

const char *importOctopusRates(const std::string &bytes, int64_t cutoff, TariffDeclaration &declaration,
                              OctopusRateImport &summary, const std::function<bool()> &stop) {
    if (const auto *problem = checkOctopusRateDeclaration(declaration)) return problem;
    auto &plan = declaration.plan;
    const auto kind = octopusRateProduct(plan.product);
    const bool agile = kind == OctopusRateProduct::Agile;
    const auto byProduct = [kind](const char *agileText, const char *goText, const char *flexibleText) {
        if (kind == OctopusRateProduct::Agile) return agileText;
        if (kind == OctopusRateProduct::Go) return goText;
        return flexibleText;
    };
    const auto *standingError = byProduct("Octopus Agile standing charges need complete, unambiguous London days",
                                         "Octopus Go standing charges need complete, unambiguous London days",
                                         "Octopus Flexible standing charges need complete, unambiguous London days");
    JsonValue root;
    if (!parseJsonStrict(bytes, &root, nullptr, {maxOctopusRateFileBytes, 7}) ||
        !fields(root, {"schema_version", "product_code", "tariff_code", "payment_method", "observed_utc_ms",
                       "unit_rate_pages", "standing_charge_pages"}))
        return byProduct("invalid Octopus Agile rate file", "invalid Octopus Go rate file", "invalid Octopus Flexible rate file");
    uint64_t version = 0, observed = 0;
    const auto &product = *root.find("product_code");
    const auto &tariff = *root.find("tariff_code");
    const auto &method = *root.find("payment_method");
    const auto &placeholder = plan.revisions.front();
    if (!root.find("schema_version")->asUint64(&version) || version != 1 ||
        !product.isString() || product.text != plan.product || !tariff.isString() ||
        tariff.text != "E-1R-" + plan.product + "-" + plan.territory || !paymentName(method) ||
        !root.find("observed_utc_ms")->asUint64(&observed) || !observed || observed > meterBillMaxUtcMs)
        return byProduct("invalid Octopus Agile rate identity or observation",
                         "invalid Octopus Go rate identity or observation",
                         "invalid Octopus Flexible rate identity or observation");
    if (cutoff <= 0 || observed > static_cast<uint64_t>(cutoff))
        return byProduct("Octopus Agile rates observed after the review cutoff",
                         "Octopus Go rates observed after the review cutoff",
                         "Octopus Flexible rates observed after the review cutoff");
    if (placeholder.endUtcMs > static_cast<int64_t>(observed))
        return byProduct("Octopus Agile review requires a wholly observed rate window",
                         "Octopus Go review requires a wholly observed rate window",
                         "Octopus Flexible review requires a wholly observed rate window");
    if (!localMidnight(plan.clock, placeholder.beginUtcMs) || !localMidnight(plan.clock, placeholder.endUtcMs))
        return byProduct("Octopus Agile rate window must start and end at London local midnight",
                         "Octopus Go rate window must start and end at London local midnight",
                         "Octopus Flexible rate window must start and end at London local midnight");

    std::vector<Rate> unit, fees;
    if (!rates(*root.find("unit_rate_pages"), method.text, octopusMaxUnitRows, false, kind, unit, stop) ||
        !rates(*root.find("standing_charge_pages"), method.text, octopusMaxStandingRows, true, kind, fees, stop))
        return byProduct("invalid or incomplete Octopus Agile rate pages", "invalid or incomplete Octopus Go rate pages",
                         "invalid or incomplete Octopus Flexible rate pages");
    if (!alignUnitRates(unit, agile, placeholder.beginUtcMs, placeholder.endUtcMs))
        return byProduct("Octopus Agile energy rates must cover every exact half hour once",
                         "Octopus Go energy rates must align to UTC half hours without gaps or overlaps",
                         "Octopus Flexible energy rates must align to UTC half hours without gaps or overlaps");

    int64_t cursor = placeholder.beginUtcMs;
    std::size_t slot = 0;
    std::vector<TariffRevision> revisions;
    const auto published = (std::max)(placeholder.publishedUtcMs, static_cast<int64_t>(observed));
    for (const auto &fee : fees) {
        if (stop && stop())
            return byProduct("Octopus Agile rate import cancelled", "Octopus Go rate import cancelled",
                             "Octopus Flexible rate import cancelled");
        const auto begin = (std::max)(placeholder.beginUtcMs, fee.begin);
        const auto end = (std::min)(placeholder.endUtcMs, fee.end);
        if (begin >= end) continue;
        if (cursor != begin || !localMidnight(plan.clock, begin) || !localMidnight(plan.clock, end) ||
            revisions.size() == 128)
            return standingError;
        TariffRevision revision;
        revision.key = byProduct("octopus-agile-", "octopus-go-", "octopus-flexible-") +
            std::to_string(revisions.size() + 1);
        revision.beginUtcMs = begin;
        revision.endUtcMs = end;
        revision.publishedUtcMs = published;
        revision.timeMode = TimeRateMode::Dynamic;
        revision.chargePerCivilDay = fee.pounds;
        while (slot < unit.size() && unit[slot].begin < end) {
            const auto &rate = unit[slot];
            const auto unitBegin = (std::max)(rate.begin, begin);
            const auto unitEnd = (std::min)(rate.end, end);
            if (agile && unitEnd != rate.end) return "Octopus Agile standing charge changes inside a half hour";
            revision.dynamic.push_back({unitBegin, unitEnd, published, rate.pounds});
            if (unitEnd != rate.end) break;
            ++slot;
        }
        revisions.push_back(std::move(revision));
        cursor = end;
    }
    if (cursor != placeholder.endUtcMs || slot != unit.size()) return standingError;
    summary = {static_cast<int64_t>(observed), unit.size(), method.text, kind};
    plan.revisions = std::move(revisions);
    return nullptr;
}

}  // namespace om
