#include "tariff_settings.h"

#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
#include "native_settings_text.h"
#include "terminal_settings_message.h"

#include <algorithm>
#include <iterator>
#include <utility>

namespace om { namespace {

using Rows = std::vector<std::string>;

// Original tariff text is private. Append it only to a Settings viewport and
// keep its exact bytes, including when it is too wide for the typed atomic span.
bool appendOriginal(TerminalTextPolicy policy, Rows &rows, std::string_view original, bool delimit) {
    if (original.size() > tariffDeclarationMaxBytes) return false;
    if (delimit) {
        if (policy.columns < 4) return false;
        policy.columns -= 2;
    }

    Rows complete;
    const auto printableAscii = [](unsigned char ch) { return ch >= 32 && ch <= 126; };
    do {
        auto size = std::min(original.size(), terminalRecordByteLimit);
        if (size < original.size()) {
            // Between two printable ASCII scalars is a grapheme boundary. The
            // tariff schema limits labels to short ASCII, so a sizable JSON
            // record always has a usable boundary within this bound.
            while (size && !(printableAscii(original[size - 1]) && printableAscii(original[size]))) --size;
            if (!size) return false;
        }
        const auto chunk = original.substr(0, size);
        Rows wrapped;
        if (!wrapLogicalTerminalRecord(chunk, policy, &wrapped)) return false;

        std::size_t consumed = 0;
        for (auto &row : wrapped) {
            // The generic wrapper can replace an orphan grapheme. Never show a
            // modified version of a financial value as if it were the original.
            if (chunk.substr(consumed, row.size()) != row) return false;
            consumed += row.size();
            if (delimit) {
                // Keep an original trailing space visible next to a delimiter
                // instead of letting the terminal pad the row indistinguishably.
                row.insert(row.begin(), '|');
                row += '|';
            }
        }
        if (consumed != chunk.size()) return false;
        complete.insert(complete.end(), std::make_move_iterator(wrapped.begin()),
                        std::make_move_iterator(wrapped.end()));
        original.remove_prefix(size);
    } while (!original.empty());

    rows.insert(rows.end(), std::make_move_iterator(complete.begin()), std::make_move_iterator(complete.end()));
    return true;
}

using PanelKey = i18n::TariffPanelMessageKey;
using MonthlyKey = i18n::TariffMonthlyMessageKey;

TerminalMessageArgument exact(std::string name, std::string value) {
    return {std::move(name), TerminalSegment(TerminalTextSpan(std::move(value), {}, true))};
}

TerminalMessageArgument count(std::string name, std::size_t value) {
    return {std::move(name), TerminalSegment(TerminalTextSpan(std::to_string(value), {}, false,
                                                            TerminalTextAtom::LeftToRight))};
}

bool appendPanel(const NativeSettingsText &text, Rows &rows, PanelKey key, Tone tone = Tone::Plain) {
    TerminalMessageRows wrapped;
    if (!wrapTerminalTariffPanelMessage({"zh-Hans", key, tone}, text.policy(), 128, &wrapped)) return false;
    text.appendMessage(rows, wrapped);
    return true;
}

bool appendMonthly(const NativeSettingsText &text, Rows &rows, MonthlyKey key) {
    const auto value = i18n::tariffMonthlyChinese(key);
    return !value.empty() && text.append(rows, std::string(value));
}

bool appendChange(const NativeSettingsText &text, Rows &rows, const TariffDeclarationChange &record) {
    using Key = i18n::TariffReviewMessageKey;
    const bool rowCount = record.kind == TariffDeclarationChange::Kind::RowCount;
    const bool nested = !record.path.empty();
    const auto key = rowCount ? (nested ? Key::Rows : Key::RowsRoot) : (nested ? Key::Value : Key::ValueRoot);
    TerminalTariffReviewMessageRequest request{"zh-Hans", key, Tone::Plain, {}};
    if (nested) request.arguments.push_back(exact("path", record.path));
    if (rowCount) {
        request.arguments.push_back(count("before", record.beforeRows));
        request.arguments.push_back(count("after", record.afterRows));
    } else {
        request.arguments.push_back(exact("before", record.beforeJson));
        request.arguments.push_back(exact("after", record.afterJson));
    }

    TerminalMessageRows wrapped;
    if (wrapTerminalTariffReviewMessage(request, text.policy(), 128, &wrapped)) {
        text.appendMessage(rows, wrapped);
        return true;
    }

    // A referenced path or exact JSON token can exceed the display-column
    // budget of an invariant span. Give each original its own physical rows.
    const auto before = rowCount ? std::to_string(record.beforeRows) : record.beforeJson;
    const auto after = rowCount ? std::to_string(record.afterRows) : record.afterJson;
    return (nested ? text.append(rows, u8"字段路径") && appendOriginal(text.policy(), rows, record.path, true)
                   : text.append(rows, u8"根节点")) &&
           text.append(rows, rowCount ? u8"原行数" : u8"原值") && appendOriginal(text.policy(), rows, before, true) &&
           text.append(rows, rowCount ? u8"草稿行数" : u8"草稿值") && appendOriginal(text.policy(), rows, after, true);
}

std::optional<std::string> localizedReason(const TariffProblem &problem, TerminalTextPolicy policy) {
    policy.columns = 4096;
    TerminalMessageLine localized;
    if (problem.kind == TariffProblemKind::ModelStatus && problem.modelStatus) {
        const auto key = electricityStatusSourceKey(*problem.modelStatus);
        if (!key || i18n::electricityStatusEnglish(*key) != problem.message ||
            !layoutTerminalElectricityStatusMessage({"zh-Hans", *key, Tone::Amber}, policy, &localized))
            return std::nullopt;
    } else {
        const auto key = tariffDiagnosticKey(problem.kind);
        if (!key) return std::nullopt;

        TerminalTariffDiagnosticMessageRequest request{"zh-Hans", *key, Tone::Amber, {}};
        i18n::MessageArguments source;
        if (*key == i18n::TariffDiagnosticMessageKey::Choice) {
            std::string choices;
            for (const auto &choice : problem.choices) {
                if (choice.empty()) return std::nullopt;
                if (!choices.empty()) choices += " / ";
                choices += choice;
            }
            if (choices.empty()) return std::nullopt;
            source.emplace_back("choices", choices);
            request.arguments.push_back(exact("choices", std::move(choices)));
        }
        if (i18n::tariffDiagnosticEnglish(*key, source) != problem.message ||
            !layoutTerminalTariffDiagnosticMessage(request, policy, &localized)) return std::nullopt;
    }

    if (localized.metadata.renderedLanguage != "zh-Hans" || localized.line.line.clipped ||
        localized.line.line.replacedOrphan) return std::nullopt;
    std::string complete;
    for (const auto &run : localized.line.runs)
        if (!run.content.control) complete += run.content.text;
    return complete;
}

} // namespace

bool appendNativeTariffOriginal(const NativeSettingsText &text, Rows &rows, std::string_view original) {
    return appendOriginal(text.policy(), rows, original, false);
}

bool TariffSettingsPanel::appendNativeProblem(const NativeSettingsText &text, Rows &rows) const {
    if (!nativeProblem_) return true;
    const auto &problem = *nativeProblem_;
    using Key = i18n::TariffErrorMessageKey;
    const auto reason = localizedReason(problem, text.policy());
    const bool nested = !problem.path.empty();
    const auto key = reason ? (nested ? Key::HumanPath : Key::HumanRoot) :
                             (nested ? Key::OriginalPath : Key::OriginalRoot);
    TerminalTariffErrorMessageRequest request{"zh-Hans", key, Tone::Amber, {}};
    if (nested) request.arguments.push_back(exact("path", problem.path));
    if (reason) request.arguments.push_back({"reason", TerminalSegment(TerminalTextSpan(*reason, problem.message), Tone::Amber)});
    else request.arguments.push_back(exact("reason", problem.message));

    TerminalMessageRows wrapped;
    if (wrapTerminalTariffErrorMessage(request, text.policy(), 128, &wrapped)) {
        text.appendMessage(rows, wrapped);
        return true;
    }

    Rows complete;
    if (!text.append(complete, u8"请检查电价申报。", Tone::Amber)) return false;
    if (nested && !appendNativeTariffOriginal(text, complete, problem.path))
        return text.append(rows, u8"电价申报错误。无法显示原始错误。", Tone::Amber);
    if (reason ? !text.append(complete, *reason, Tone::Amber) :
                 (problem.message.empty() || !appendNativeTariffOriginal(text, complete, problem.message)))
        return text.append(rows, u8"电价申报错误。无法显示原始错误。", Tone::Amber);
    rows.insert(rows.end(), std::make_move_iterator(complete.begin()), std::make_move_iterator(complete.end()));
    return true;
}

bool TariffSettingsPanel::appendNativeReview(const NativeSettingsText &text, Rows &rows) const {
    Rows complete;
    const auto panel = [&](PanelKey key, Tone tone = Tone::Plain) { return appendPanel(text, complete, key, tone); };
    const auto monthly = [&](MonthlyKey key) { return appendMonthly(text, complete, key); };

    const auto *reset = draft.find("reset_policy");
    const bool prorated = recurring() && reset && reset->find("daily_fee_allocation");
    const bool contracted = anyDemandRule("contracted_capacity");
    const bool separateDemand = independentDemand();
    const bool demandRule = demand();
    const bool concurrent = concurrentDemand();
    const bool taxes = hasTaxes(draft);
    const bool taxPeriods = hasSegmentedTaxes(draft);
    const auto *payment = exportRule(draft);
    const auto *plan = draft.find("plan");
    const auto *rounding = plan ? plan->find("rounding") : nullptr;
    const auto cycle = bimonthly() ? MonthlyKey::BimonthlyReview : annual() ? MonthlyKey::AnnualReview : MonthlyKey::Review;
    if (!panel(PanelKey::ReviewHeading, Tone::Canary) || !panel(PanelKey::NoActivation) ||
        !panel(PanelKey::DeclaredForecast) || !(recurring() ? monthly(cycle) : panel(PanelKey::ResetLimit))) return false;

    // Match the legacy review's conditional rules in their display order.
    if (rounding && rounding->text == meterHalfHourRounding &&
        !text.append(complete, u8"仅适用于电表累计读数。每个完整的 UTC 半小时用电量先按四舍六入五成双舍入到 0.01 kWh，再计费。"))
        return false;
    if (prorated && !monthly(MonthlyKey::FeeReview)) return false;
    const std::pair<bool, const char *> advisories[] = {
        {taxPeriods, u8"电量和固定费用按各自的服务期间计税。需量和最低费用调整使用结算时的税期。"},
        {taxes, u8"按申报的收费基数和已计入的前序税项依次计税。已含税的费用仍保留输入金额。"},
        {hasComponents(draft), u8"单位费率 = 未乘部分 + 参与计算的部分 × 系数。费率变化时须使用新方案键和期初键。"},
        {scheduledDemand(), u8"需量只计算方案时钟中的合格时段，并按 UTC 需量窗口对齐。"},
        {separateDemand && contracted, u8"每个需量月单独计收约定容量费和超出约定容量的费用。"},
        {separateDemand, u8"需量费在每个需量月结算时入账。期初小计排除需量费。未结算峰值跨供电重置延续。"},
        {separateTiers(), u8"各登记表独立累计递进阶梯。各登记表的期初 kWh 合计须等于电表购入电量。"},
        {contracted && !separateDemand, u8"约定容量按整个周期收费。超出合同容量的计费需量按需量费率计价。期初小计排除这些费用。"},
        {concurrent, u8"每项需量费都有单独的峰值和期初键。期初小计排除全部需量费。"},
        {!concurrent && demandRule && !contracted && !separateDemand,
         u8"每个周期仅对峰值需量收费一次。期初小计排除此费用。请核对方案键和期初键。"},
        {apparentDemand(), u8"需量以 kVA 计，须提供整表视在功率依据。电量使用购入有功电量 kWh。"},
        {payment != nullptr, payment && payment->find("dynamic") ?
            u8"上网电量按申报的 UTC 费率结算。负费率表示上网须付费。供电费使用购入电量。" :
            u8"上网电量单独结算。申报费率从期初时点起适用。供电费使用购入电量。"},
        {restrictedCredit(draft), u8"受限抵扣在结算时冲抵购入电量费用。余额在指定的绝对 UTC 时间失效。"},
        {ratchet(), u8"计费需量取本月实际峰值与历史最高峰值按比例折算后的较大值。"},
    };
    for (const auto &[applies, message] : advisories)
        if (applies && !text.append(complete, message)) return false;
    if (seasonal() && !monthly(MonthlyKey::SeasonalReview)) return false;

    const bool limits = exports(draft) ? text.append(complete, u8"本独立上网结算规则不处理受限上网抵扣、资格或余额结转。") :
                        demandRule ? text.append(complete, separateDemand ? u8"需量使用完整的 UTC 固定窗口，并按独立的需量月重置。" :
                                                                          u8"需量使用完整的 UTC 固定窗口，并随供电周期重置。") :
                        taxPeriods ? text.append(complete, u8"各税期须连续覆盖整个供电周期。") :
                        taxes ? text.append(complete, u8"每个供电周期需要一个已发布税期。受限结算抵扣须另行申报。") :
                        prorated ? monthly(MonthlyKey::ProratedExclusions) : panel(PanelKey::Excludes);
    if (!limits || !panel(PanelKey::NoZeroFill) || !panel(PanelKey::FullCycle) ||
        !panel(PanelKey::ChangesHeading, Tone::Canary)) return false;

    const auto changes = tariffDeclarationChangeRecords(active, draft);
    if (changes.empty() && !panel(PanelKey::NoChanges)) return false;
    for (const auto &change : changes)
        if (!appendChange(text, complete, change)) return false;

    if (!text.append(complete, u8"读取 JSON 时，按行连接两侧竖线之间的内容。") ||
        !text.append(complete, u8"当前编辑基线 JSON（原始值）", Tone::Canary) ||
        !appendOriginal(text.policy(), complete, tariffJson(active), true) ||
        !text.append(complete, u8"本次申报 JSON（草稿）", Tone::Canary) ||
        !appendOriginal(text.policy(), complete, tariffJson(draft), true) ||
        !panel(PanelKey::ConfirmationOnly) || !text.append(complete, u8"[电价申报审阅结束]")) return false;

    rows.insert(rows.end(), std::make_move_iterator(complete.begin()), std::make_move_iterator(complete.end()));
    return true;
}

} // namespace om
#endif
