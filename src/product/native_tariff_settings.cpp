#include "tariff_settings.h"
#include "native_settings_text.h"
#include "terminal_settings_message.h"

#include <algorithm>

namespace om {

bool appendNativeTariffOriginal(const NativeSettingsText &, std::vector<std::string> &, std::string_view);

namespace {

using Lines = std::vector<std::string>;
using Arguments = std::vector<TerminalMessageArgument>;
using ContextKey = i18n::TariffContextMessageKey;
using MonthlyKey = i18n::TariffMonthlyMessageKey;
using PanelKey = i18n::TariffPanelMessageKey;
using ValueKey = i18n::TariffValueMessageKey;
using Page = TariffSettingsPage;
constexpr char kLanguage[] = "zh-Hans";

template<class Request, class Wrap>
bool appendTyped(const NativeSettingsText &text, Lines &lines, const Request &request, Wrap wrap,
                 std::string_view marker = {}) {
    TerminalMessageRows rendered;
    if (!wrap(request, text.policy(), 128, &rendered)) return false;
    text.appendMessage(lines, rendered, marker, request.literalTone);
    return true;
}

TerminalMessageArgument exact(const char *name, std::string bytes, Tone tone = Tone::Plain) {
    return {name, {{std::move(bytes), {}, true}, tone}};
}

TerminalMessageArgument number(const char *name, std::size_t value, Tone tone = Tone::Plain) {
    return {name, {{std::to_string(value), {}, false, TerminalTextAtom::LeftToRight}, tone}};
}

bool appendPanel(const NativeSettingsText &text, Lines &lines, PanelKey key, Tone tone = Tone::Plain) {
    return appendTyped(text, lines, TerminalTariffPanelMessageRequest{kLanguage, key, tone},
                       wrapTerminalTariffPanelMessage);
}

bool appendContext(const NativeSettingsText &text, Lines &lines, ContextKey key, Arguments arguments = {},
                   Tone tone = Tone::Plain) {
    return appendTyped(text, lines, TerminalTariffContextMessageRequest{kLanguage, key, tone, std::move(arguments)},
                       wrapTerminalTariffContextMessage);
}

std::string frame(const Lines &header, const Lines &body, const Lines &note, const Lines &footer,
                  std::size_t first, std::size_t available) {
    std::string out;
    for (const auto &line : header) out += line + '\n';
    for (std::size_t i = first; i < body.size() && i - first < available; ++i) out += body[i] + '\n';
    for (const auto &line : note) out += line + '\n';
    for (const auto &line : footer) out += line + '\n';
    return out;
}

} // namespace

bool TariffSettingsPanel::appendNativeNotice(const NativeSettingsText &text, Lines &note) const {
    switch (nativeSaveNotice) {
        case PreferenceSaveNotice::NotAdmitted:
            return text.append(note, "保存未受理。草稿保留。", Tone::Amber);
        case PreferenceSaveNotice::Rejected:
            return text.append(note, "保存被拒绝。草稿保留，请重新打开以检查当前声明。", Tone::Amber);
        case PreferenceSaveNotice::Unconfirmed:
            return text.append(note, "保存未确认。请检查当前文件。", Tone::Amber);
        case PreferenceSaveNotice::None:
            break;
    }
    if (nativeProblem_) return appendNativeProblem(text, note);
    if (nativeNotice_ && !appendTyped(text, note, TerminalTariffNoticeMessageRequest{kLanguage, *nativeNotice_, Tone::Amber},
                                      wrapTerminalTariffNoticeMessage)) return false;
    if (nativeMonthlyNotice_ && !text.append(note, std::string(i18n::tariffMonthlyChinese(*nativeMonthlyNotice_)), Tone::Amber))
        return false;
    if (nativeAdvisory_ && !text.append(note, nativeAdvisory_, Tone::Amber)) return false;
    if (!nativeAdvisorySuffix_.empty() && !text.append(note, nativeAdvisorySuffix_, Tone::Amber)) return false;
    return !note.empty() || page == Page::Review || appendPanel(text, note, PanelKey::OfflineDefault);
}

std::optional<std::string> TariffSettingsPanel::renderNative(int columns, int rows, ColorLevel color,
                                                            const LanguagePreferences &preferences) const {
    if (comparisonVisible()) {
        clearNativeReviewFrame();
        return comparison_.renderNative(columns, rows, color, preferences);
    }
    prepareNativeReviewFrame(columns, rows);
    auto previous = nativeReviewDelivery_.beginFrame();
    if (columns < 4 || rows == 1) return std::nullopt;

    // Keep even a very large terminal viewport within the bounded console-output message.
    const int layoutColumns = (std::min)(columns, 320);
    const std::size_t limit = rows > 0 ? (std::min)(128, rows - 1) : 128;
    const NativeSettingsText text(preferences, layoutColumns, color);
    Lines header, body, note, footer;
    if (columns < 60 || (rows > 0 && rows < 12)) {
        if (columns < 60 && !text.append(header, "请将终端宽度调整至至少 60 列。", Tone::Canary)) return std::nullopt;
        if (rows > 0 && rows < 12 && !appendPanel(text, header, PanelKey::ShortResize)) return std::nullopt;
        if (columns >= 20 && limit >= 2) {
            if (!text.appendControls(footer, {{"[Esc]", "返回"}, {"[Q]", "停止"}})) return std::nullopt;
        } else if (!text.append(footer, text.policy().columns >= 9 ? "[Esc] [Q]" : "[Q]")) return std::nullopt;
        if (footer.size() > limit) footer.resize(limit);
        if (header.size() + footer.size() > limit) header.resize(limit - footer.size());
        if (nativeReplacementPending_ && page != Page::Review && !footer.empty() &&
            !nativeReviewDelivery_.publish(previous, columns, rows, 0, 0, false)) return std::nullopt;
        return frame(header, {}, {}, footer, 0, 0);
    }

    const bool reviewing = page == Page::Review;
    if (reviewing) {
        const auto &policy = text.policy();
        if (!nativeReviewBody_ || nativeReviewBody_->columns != policy.columns ||
            nativeReviewBody_->ambiguousCells != policy.ambiguousCells || nativeReviewBody_->emojiCells != policy.emojiCells ||
            nativeReviewBody_->color != color) {
            // A different layout can change a row without changing its position. Require a new viewport receipt.
            reviewOffset = 0;
            previous = nativeReviewDelivery_.beginFrame();
            auto rendered = std::make_shared<NativeReviewBody>(NativeReviewBody{
                policy.columns, policy.ambiguousCells, policy.emojiCells, color, dirty(), {}});
            if (!appendNativeReview(text, rendered->rows) || rendered->rows.empty()) return std::nullopt;
            nativeReviewBody_ = std::move(rendered);
        }
    }

    auto title = std::string(i18n::tariffPanelMessage(kLanguage, PanelKey::Title).text);
    if (reviewing ? nativeReviewBody_->dirty : dirty()) title += i18n::tariffPanelMessage(kLanguage, PanelKey::UnsavedSuffix).text;
    if (!text.append(header, std::move(title), Tone::Canary) || !appendNativeNotice(text, note)) return std::nullopt;

    if (reviewing) {
        const auto &reviewBody = nativeReviewBody_->rows;
        if (!text.appendControls(footer, {{"[↑/↓/PgUp/PgDn]", "滚动"}, {"[Esc]", "编辑"}, {"[Q]", "停止"}}))
            return std::nullopt;
        if (header.size() + footer.size() + 1 >= limit) return std::nullopt;
        auto budget = limit - header.size() - footer.size() - 1;
        if (note.size() >= budget) note.resize(budget - 1);
        budget -= note.size();
        nativeReviewMaximum_ = reviewBody.size() > budget ? reviewBody.size() - budget : 0;
        nativeReviewPageStep_ = (std::max)(std::size_t{1}, budget - 1);
        reviewOffset = (std::min)(reviewOffset, nativeReviewMaximum_);
        const auto through = (std::min)(reviewOffset + budget, reviewBody.size());
        const bool prompt = nativeReviewCanPrompt();
        if (!text.append(footer, prompt ? "[Enter/F2] 保存声明" :
            reviewOffset == nativeReviewMaximum_ ? "请按 Esc 返回编辑。" : "滚至末尾后保存。")) return std::nullopt;
        if (!nativeReviewDelivery_.publish(previous, columns, rows, static_cast<unsigned>(reviewOffset),
                                           static_cast<unsigned>(through), prompt)) return std::nullopt;
        return frame(header, reviewBody, note, footer, reviewOffset, budget);
    }

    std::size_t focusRows = 0;
    if (page == Page::Edit) {
        const auto fieldName = selectedName();
        if (field >= count()) {
            if (!appendContext(text, body, ContextKey::EditBlank, {}, Tone::Canary)) return std::nullopt;
        } else if (node()->isObject()) {
            if (!appendContext(text, body, ContextKey::EditField, {exact("field", fieldName)}, Tone::Canary) &&
                !appendNativeTariffOriginal(text, body, "编辑 " + fieldName)) return std::nullopt;
        } else if (!appendContext(text, body, ContextKey::EditRow, {number("position", field)}, Tone::Canary)) {
            return std::nullopt;
        }
        if (!appendContext(text, body, ContextKey::EditInput, {exact("input", input)}) &&
            !appendNativeTariffOriginal(text, body, "> " + input + "_")) return std::nullopt;
        focusRows = body.size();
        if (!text.append(body, hint(fieldName, true)) || !appendPanel(text, body, PanelKey::EditorKeys) ||
            !appendPanel(text, footer, PanelKey::FooterEdit)) return std::nullopt;
    } else if (page == Page::Leave) {
        if (!appendPanel(text, body, PanelKey::LeaveTitle, Tone::Amber) ||
            !appendPanel(text, footer, PanelKey::LeaveKeys) || !text.append(footer, "[Q] 停止")) return std::nullopt;
    } else if (page == Page::Remove) {
        if (!appendContext(text, body, ContextKey::RemoveRow, {number("position", field)}, Tone::Amber) ||
            !appendPanel(text, body, PanelKey::RemovePreserve) ||
            !appendPanel(text, footer, PanelKey::RemoveKeys) || !text.append(footer, "[Q] 停止")) return std::nullopt;
    } else {
        const auto *container = node();
        const auto pathText = path();
        const bool object = container->isObject();
        const auto fields = count();
        const NativeSettingsText inset(preferences, layoutColumns - 2, color);
        const auto appendValue = [&](std::size_t index) {
            const auto &value = object ? container->members[index].second : container->items[index];
            const auto fieldName = object ? container->members[index].first : std::string{};
            const Tone tone = index == field ? Tone::Canary : Tone::Plain;
            Arguments arguments{object ? exact("field", fieldName, tone) : number("position", index, tone)};
            ValueKey key;
            std::string json;
            if (value.isObject()) key = object ? ValueKey::FieldFields : ValueKey::RowFields;
            else if (value.isArray()) {
                key = object ? ValueKey::FieldRows : ValueKey::RowRows;
                arguments.push_back(number("count", value.items.size(), tone));
            } else {
                key = object ? (readOnly(fieldName) ? ValueKey::FieldJsonFixed : ValueKey::FieldJson) : ValueKey::RowJson;
                json = tariffJson(value);
                arguments.push_back(exact("value", json, tone));
            }
            const std::string marker = index == field ? "> " : "  ";
            if (appendTyped(inset, body, TerminalTariffValueMessageRequest{kLanguage, key, tone, std::move(arguments)},
                            wrapTerminalTariffValueMessage, marker)) return true;

            const std::string name = object ? fieldName : "行 " + std::to_string(index);
            const std::string data = value.isObject() ? "[Enter] 字段" :
                value.isArray() ? "[Enter] " + std::to_string(value.items.size()) + " 行" : std::move(json);
            Lines exactRows;
            if (!appendNativeTariffOriginal(inset, exactRows, name + "：" + data +
                 (key == ValueKey::FieldJsonFixed ? " [固定]" : ""))) return false;
            for (std::size_t i = 0; i < exactRows.size(); ++i) body.push_back((i == 0 ? marker : "  ") + exactRows[i]);
            return true;
        };
        if (field < fields) {
            if (!appendValue(field)) return std::nullopt;
        } else if (!fields && !appendPanel(text, body, PanelKey::EmptyTable)) {
            return std::nullopt;
        }
        focusRows = body.size();
        if (pathText.empty()) {
            if (!appendContext(text, body, ContextKey::RootPath)) return std::nullopt;
        } else if (!appendContext(text, body, ContextKey::Path, {exact("path", pathText)}) &&
                   !appendNativeTariffOriginal(text, body, "路径：" + pathText)) {
            return std::nullopt;
        }
        if (!appendContext(text, body, ContextKey::FieldPosition,
                           {number("position", fields ? field + 1 : 0), number("count", fields)})) return std::nullopt;
        for (std::size_t i = field + 1; i < fields && i < field + 6; ++i)
            if (!appendValue(i)) return std::nullopt;

        std::string shortcuts;
        const auto add = [&](std::string_view shortcut) {
            if (!shortcuts.empty()) shortcuts += ' ';
            shortcuts += shortcut;
        };
        if (onTierToggle()) add("[I] 共享／独立分档");
        if (onCyclePolicy()) {
            add(i18n::tariffMonthlyChinese(MonthlyKey::Toggle));
            add(i18n::tariffMonthlyChinese(MonthlyKey::AnnualToggle));
            add(i18n::tariffMonthlyChinese(MonthlyKey::BimonthlyToggle));
            if (recurring() && !bimonthly()) add(i18n::tariffMonthlyChinese(MonthlyKey::FeeToggle));
        }
        if (onSeasonalToggle()) add(i18n::tariffMonthlyChinese(MonthlyKey::SeasonalToggle));
        if (onComponentToggle()) add("[C] 分项乘数");
        if (onDemandToggle()) add("[D] 需量费用");
        if (onConcurrentDemandToggle()) add("[N] 多项需量费用");
        if (onExportToggle()) add("[E] 外送款项");
        if (pathText == "plan.export_payment") add("[E] 固定／分时外送费率");
        if (onRestrictedCreditToggle()) add("[U] 受限抵扣额");
        if (onTaxToggle()) add("[T] 顺序税项");
        if (onTaxAllocation()) add("[J] 税期分摊");
        if (onRatchetToggle()) add("[R] 历史需量下限 [K] kW/kVA [H] 适用时段");
        if (onContractedDemandToggle()) add("[C] 合同容量");
        if (onDemandResetToggle()) add("[W] 需量月");
        if (recurring()) add(i18n::tariffMonthlyChinese(MonthlyKey::Derive));
        if (onTariffClock() && civilNamedTimeAvailable()) add("[Z] 命名时区／UTC");
        add("[P] 整表场景");
        if (!text.append(footer, std::move(shortcuts)) || !appendPanel(text, footer, PanelKey::FooterBrowse))
            return std::nullopt;
    }

    if (header.size() + footer.size() >= limit) return std::nullopt;
    auto budget = limit - header.size() - footer.size();
    const auto reservedNotice = !note.empty() && budget > 1 ? std::size_t{1} : std::size_t{0};
    const auto minimumBody = (std::min)((std::max)(std::size_t{4}, focusRows),
                                        (std::min)(budget - reservedNotice, body.size()));
    if (note.size() > budget - minimumBody) {
        note.resize(budget - minimumBody);
        if (note.size() > 1) note.back() = "请放大窗口以查看完整提示。";
    }
    budget -= note.size();
    if (nativeReplacementPending_ && !nativeReviewDelivery_.publish(previous, columns, rows, 0, 0, false))
        return std::nullopt;
    return frame(header, body, note, footer, 0, budget);
}

} // namespace om
