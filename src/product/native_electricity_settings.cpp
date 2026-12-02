#include "electricity_settings.h"
#include "native_settings_text.h"
#include "terminal_settings_message.h"

#include <algorithm>
#include <limits>
#include <type_traits>

namespace om {
namespace {

using NoticeKey = i18n::ElectricityNoticeMessageKey;
using PanelKey = i18n::ElectricityPanelMessageKey;
using ValueKey = i18n::ElectricityValueMessageKey;
using ContextKey = i18n::ElectricityContextMessageKey;
using TariffKey = i18n::ElectricityTariffMessageKey;
using Lines = std::vector<std::string>;
using Arguments = std::vector<TerminalMessageArgument>;
constexpr char kLanguage[] = "zh-Hans";
constexpr char kReviewEnd[] = "[电费审阅结束]";

template <class Request, class Wrap, class Layout>
bool appendTyped(const NativeSettingsText &text, Lines &rows, const Request &request, Wrap wrap, Layout layout,
                 std::string_view marker = {}, std::string_view protectedToken = {}) {
    TerminalMessageRows wrapped;
    if (protectedToken.empty() && wrap(request, text.policy(), 128, &wrapped)) {
        text.appendMessage(rows, wrapped, marker, request.literalTone);
        return true;
    }

    // Validate typed identities and literal controls first. A long identity can
    // then continue on physical rows without changing its source bytes.
    auto policy = text.policy();
    policy.columns = 512;
    TerminalMessageLine complete;
    if (!layout(request, policy, &complete) || complete.line.line.clipped) return false;
    std::vector<TerminalSegment> spans;
    for (const auto &run : complete.line.runs) {
        if (run.content.control) continue;
        const std::string_view value = run.content.text;
        const auto emit = [&](std::string_view part, bool atomic = false) {
            if (!part.empty()) spans.emplace_back(TerminalTextSpan(std::string(part), {}, atomic,
                TerminalTextAtom::None, atomic ? TerminalTextRecovery::RequireAscii : TerminalTextRecovery::UnicodeOnly),
                run.tone);
        };
        const auto token = protectedToken.empty() ? value.npos : value.find(protectedToken);
        if (token != value.npos) {
            emit(value.substr(0, token));
            emit(protectedToken, protectedToken.size() <= text.policy().columns);
            emit(value.substr(token + protectedToken.size()));
        } else {
            bool atomic = false;
            if constexpr (std::is_same_v<Request, TerminalElectricityValueMessageRequest> ||
                          std::is_same_v<Request, TerminalElectricityContextMessageRequest> ||
                          std::is_same_v<Request, TerminalElectricityTariffMessageRequest>) {
                if (run.content.sourceSpan < complete.metadata.sources.size() &&
                    run.content.cells <= text.policy().columns) {
                    const auto &source = complete.metadata.sources[run.content.sourceSpan];
                    const auto argument = std::find_if(request.arguments.begin(), request.arguments.end(),
                        [&](const auto &candidate) { return candidate.name == source; });
                    atomic = argument != request.arguments.end() && argument->value.content.invariant;
                }
            }
            emit(value, atomic);
        }
    }
    if (!wrapTerminalSegments(spans, text.policy(), 128, &wrapped.rows)) return false;
    text.appendMessage(rows, wrapped, marker, request.literalTone);
    return true;
}

bool appendPanel(const NativeSettingsText &text, Lines &rows, PanelKey key, Tone tone = Tone::Plain,
                 std::string_view protectedToken = {}) {
    return appendTyped(text, rows, TerminalElectricityPanelMessageRequest{kLanguage, key, tone},
        wrapTerminalElectricityPanelMessage, layoutTerminalElectricityPanelMessage, {}, protectedToken);
}

bool appendValue(const NativeSettingsText &text, Lines &rows, ValueKey key, Arguments args, Tone tone = Tone::Plain,
                 std::string_view marker = {}) {
    return appendTyped(text, rows, TerminalElectricityValueMessageRequest{kLanguage, key, tone, std::move(args)},
        wrapTerminalElectricityValueMessage, layoutTerminalElectricityValueMessage, marker);
}

bool appendContext(const NativeSettingsText &text, Lines &rows, ContextKey key, Arguments args = {},
                   std::string_view protectedToken = {}) {
    return appendTyped(text, rows, TerminalElectricityContextMessageRequest{kLanguage, key, Tone::Plain, std::move(args)},
        wrapTerminalElectricityContextMessage, layoutTerminalElectricityContextMessage, {}, protectedToken);
}

bool appendTariff(const NativeSettingsText &text, Lines &rows, TariffKey key, Arguments args = {}) {
    return appendTyped(text, rows, TerminalElectricityTariffMessageRequest{kLanguage, key, Tone::Plain, std::move(args)},
        wrapTerminalElectricityTariffMessage, layoutTerminalElectricityTariffMessage);
}

bool appendNotice(const NativeSettingsText &text, Lines &rows, NoticeKey key, Tone tone) {
    return appendTyped(text, rows, TerminalElectricityNoticeMessageRequest{kLanguage, key, tone},
        wrapTerminalElectricityNoticeMessage, layoutTerminalElectricityNoticeMessage);
}

TerminalMessageArgument exact(const char *name, std::string bytes, Tone tone = Tone::Plain) {
    return {name, {{std::move(bytes), {}, true}, tone}};
}

TerminalMessageArgument human(const char *name, std::string display, std::string ascii,
                              Tone tone = Tone::Plain, TerminalTextAtom atom = TerminalTextAtom::None) {
    return {name, {{std::move(display), std::move(ascii), false, atom}, tone}};
}

TerminalMessageArgument fieldLabel(unsigned index, Tone tone = Tone::Plain) {
    const auto key = i18n::electricityFieldKeys()[index];
    return human("field", std::string(i18n::electricityFieldMessage(kLanguage, key).text),
                 i18n::electricityFieldEnglish(key), tone);
}

TerminalMessageArgument humanValue(const char *name, ValueKey key, Tone tone = Tone::Plain) {
    return human(name, std::string(i18n::electricityValueMessage(kLanguage, key).text),
                 i18n::electricityValueEnglish(key), tone);
}

ValueKey clockValue(const ElectricityPreferences &settings) {
    return settings.fixedStandardTime ? ValueKey::FixedClock : ValueKey::ExplicitUtc;
}

bool appendPlanFragments(const NativeSettingsText &text, Lines &rows, std::string_view key) {
    if (key.empty()) return text.append(rows, "未选择方案");
    const auto perRow = text.policy().columns - 2;
    for (std::size_t at = 0; at < key.size(); at += perRow) {
        // Keep the delimiters in the same atomic span as its contents. The
        // visible right delimiter distinguishes key spaces from screen padding.
        auto fragment = std::string("|") + std::string(key.substr(at, perRow)) + '|';
        if (!text.append(rows, {{{std::move(fragment), {}, true}, Tone::Plain}})) return false;
    }
    return true;
}

bool appendPlan(const NativeSettingsText &text, Lines &rows, const char *label, std::string_view key) {
    return text.append(rows, label) && appendPlanFragments(text, rows, key);
}

bool appendPlanScope(const NativeSettingsText &text, Lines &rows, bool compact) {
    const auto source = compact ? "从综合费率复制 " : "从电费的综合费率页复制 ";
    if (!text.append(rows, {
            {{source, {}, false, TerminalTextAtom::None, TerminalTextRecovery::UnicodeOnly}, Tone::Plain},
            {{"plan.key", {}, true}, Tone::Plain},
            {{"。", {}, false, TerminalTextAtom::None, TerminalTextRecovery::UnicodeOnly}, Tone::Plain},
        })) return false;
    if (compact)
        return text.append(rows, "使用方案的币种和时钟。") && text.append(rows, "缺失或不支持则无法计价。");
    return text.append(rows, "该页为 Combined tariff / declared whole-meter opening。") &&
           text.append(rows, "下次会话使用所选方案的能量单价、币种和时钟。") &&
           text.append(rows, "包含其他账单项目的方案不受支持。") &&
           text.append(rows, "方案缺失或不受支持时，显卡能耗无法计价。");
}

std::string utcText(uint64_t seconds) {
    if (seconds <= static_cast<uint64_t>((std::numeric_limits<time_t>::max)())) {
        const auto iso = utcIsoClock(static_cast<time_t>(seconds));
        if (!iso.empty() && iso != "[invalid UTC]") return iso;
    }
    return std::to_string(seconds) + " s";
}

bool appendTime(const NativeSettingsText &text, Lines &rows, const char *label, uint64_t seconds) {
    if (!seconds) return text.append(rows, std::string(label) + " 未提供");
    const auto value = utcText(seconds);
    return text.append(rows, label) && text.append(rows, {{{value, {}, value.size() <= text.policy().columns}, Tone::Plain}});
}

bool appendCurrent(const NativeSettingsText &text, Lines &rows, const ElectricitySettingsContext &context) {
    if (context.cliNoEnergy)
        return appendContext(text, rows, ContextKey::CollectionCli, {}, "--no-energy") &&
               appendTariff(text, rows, TariffKey::Off);
    if (!context.running) return text.append(rows, "无运行中的会话。");
    const auto &p = context.effective;
    if (!text.append(rows, "当前会话设置", Tone::Canary) || !text.append(rows, "采集状态以打开设置时为准。"))
        return false;
    if (!appendContext(text, rows, p.collectEnergy ? ContextKey::CollectionOn : ContextKey::CollectionOff)) return false;
    if (!p.collectEnergy) return appendTariff(text, rows, TariffKey::Off);
    if (!p.sessionTariffKey.empty()) return appendPlan(text, rows, "当前会话方案键", p.sessionTariffKey);
    if (!p.tariffEnabled) return appendTariff(text, rows, TariffKey::Off);

    Arguments args;
    if (!p.ratePerKwh.empty()) args.push_back(exact("rate", p.ratePerKwh));
    if (!p.currency.empty()) args.push_back(exact("currency", p.currency));
    if (!p.version.empty()) args.push_back(exact("version", p.version));
    const auto tariff = i18n::electricityTariffPresenceKey(!p.ratePerKwh.empty(), !p.currency.empty(), !p.version.empty());
    return appendTariff(text, rows, tariff, std::move(args)) && text.append(rows, "费率为启动时的声明值。");
}

const char *panelNotice(PanelKey key) {
    switch (key) {
        case PanelKey::PlanKeyInvalid: return "方案键无效。请用可打印 ASCII，首尾不留空格。";
        case PanelKey::PlanKeyTooLong: return "方案键最多 128 个字符。";
        case PanelKey::PlanConflict: return "请选择已保存方案或固定费率。";
        case PanelKey::PlanConfirmation: return "请确认仅计能耗的排除项，再保存方案键。";
        default: return nullptr;
    }
}

const char *validationNotice(ElectricityValidationError error) {
    switch (error) {
        case ElectricityValidationError::InvalidUtc: return "UTC 秒数超出支持范围。";
        case ElectricityValidationError::MissingDeclaration: return "启用固定费率前，请填全费率声明。零费率有效。";
        case ElectricityValidationError::MissingExclusions: return "请确认仅计能耗的排除项。";
        case ElectricityValidationError::InvalidEffectiveRange: return "请填写生效起止 UTC。结束须晚于开始。";
        case ElectricityValidationError::MissingConfirmation: return "固定费率需要确认保存。";
        case ElectricityValidationError::ClockUnavailable: return "UTC 时钟不可用。";
        default: return nullptr;
    }
}

std::optional<NoticeKey> validationCatalog(ElectricityValidationError error) {
    switch (error) {
        case ElectricityValidationError::InvalidInterval: return NoticeKey::InvalidInterval;
        case ElectricityValidationError::InvalidLabel: return NoticeKey::InvalidLabel;
        case ElectricityValidationError::InvalidCurrency: return NoticeKey::InvalidCurrency;
        case ElectricityValidationError::InvalidOffset: return NoticeKey::InvalidOffset;
        case ElectricityValidationError::InvalidRate: return NoticeKey::InvalidRate;
        default: return std::nullopt;
    }
}

std::string frame(const Lines &header, const Lines &body, const Lines &status, const Lines &footer,
                  std::size_t first, std::size_t budget) {
    std::string result;
    for (const auto &line : header) result += line + '\n';
    for (auto i = first; i < body.size() && i - first < budget; ++i) result += body[i] + '\n';
    for (const auto &line : status) result += line + '\n';
    for (const auto &line : footer) result += line + '\n';
    return result;
}

} // namespace

std::optional<std::string> ElectricitySettingsPanel::renderNative(int columns, int rows, ColorLevel color,
                                                                 const LanguagePreferences &preferences) const {
    const auto previous = nativeReviewDelivery_.beginFrame();
    if (field >= i18n::electricityFieldKeys().size() || rows == 1) return std::nullopt;
    const NativeSettingsText text(preferences, columns, color);
    const auto limit = rows > 0 ? static_cast<std::size_t>(rows - 1) : std::size_t(256);
    Lines header, body, status, footer;

    if (columns < 20 || (rows > 0 && rows < 12)) {
        if (columns < 20) {
            if (!text.append(header, "终端宽度不足。", Tone::Canary) ||
                !text.append(header, "请增宽终端。")) return std::nullopt;
        } else if (!appendPanel(text, header, PanelKey::ShortTitle, Tone::Canary) ||
                   !appendPanel(text, header, PanelKey::ShortResize) ||
                   !text.appendControls(footer, {{"[Esc]", "返回"}, {"[Ctrl+C]", "停止"}})) {
            return std::nullopt;
        }
        if (footer.size() > limit) footer.erase(footer.begin(), footer.end() - limit);
        if (header.size() + footer.size() > limit) header.resize(limit - footer.size());
        return frame(header, {}, {}, footer, 0, 0);
    }

    const bool planEditing = page == ElectricitySettingsPage::TariffKey;
    const bool editing = planEditing || page == ElectricitySettingsPage::Edit;
    const bool browsing = page == ElectricitySettingsPage::Browse;
    const bool reviewing = page == ElectricitySettingsPage::Review;
    const bool compact = columns < 28 || (rows > 0 && rows < 16);
    const bool saveBlocked = nativeReopenRequired_ || saveNotice == PreferenceSaveNotice::Rejected ||
        saveNotice == PreferenceSaveNotice::Unconfirmed;
    auto title = std::string(i18n::electricityPanelMessage(kLanguage, PanelKey::Title).text);
    if (planEditing) title += " 方案键";
    if (dirty()) title += i18n::electricityPanelMessage(kLanguage, PanelKey::UnsavedSuffix).text;
    if (!text.append(header, std::move(title), Tone::Canary)) return std::nullopt;

    const auto fieldArgument = [&](const char *name, const ElectricityPreferences &p, unsigned index, Tone tone) {
        auto bytes = value(p, index, false);
        if (!humanField(index)) return exact(name, std::move(bytes), tone);
        const auto key = index == 13 ? clockValue(p) :
            bytes == i18n::electricityValueEnglish(ValueKey::On) ? ValueKey::On : ValueKey::Off;
        return humanValue(name, key, tone);
    };
    const auto appendConfigured = [&](const NativeSettingsText &layout, unsigned index, Tone tone,
                                      std::string_view marker = {}) {
        Arguments args{fieldLabel(index, tone)};
        const bool absent = missingDeclaration(draft, index);
        if (!absent) args.push_back(fieldArgument("value", draft, index, tone));
        const auto key = absent ? ValueKey::MissingFieldValue :
            humanField(index) ? ValueKey::HumanFieldValue : ValueKey::FieldValue;
        return appendValue(layout, body, key, std::move(args), tone, marker);
    };

    std::size_t focus = 0, focusEnd = 0;
    if (planEditing) {
        if (!appendPlanFragments(text, body, input)) return std::nullopt;
        focusEnd = body.size();
        if (!appendPlanScope(text, body, compact) ||
            !text.append(body, "留空取消选用。") ||
            !text.append(body, "选用方案会关闭固定费率开关。") ||
            !text.appendControls(footer, {{"[Enter]", "暂存"}, {"[Esc]", "取消"}})) return std::nullopt;
    } else if (editing) {
        const auto guide = field == 12 ? PanelKey::RateGuide : field >= 6 && field <= 11 ? PanelKey::IdentityGuide :
            field == 14 ? PanelKey::OffsetGuide : field >= 15 ? PanelKey::UtcGuide : PanelKey::IntervalGuide;
        if (!appendValue(text, body, ValueKey::EditHeading, {fieldLabel(field, Tone::Canary)}, Tone::Canary))
            return std::nullopt;
        focus = body.size();
        if (!appendValue(text, body, ValueKey::EditInput, {exact("input", input)})) return std::nullopt;
        focusEnd = body.size();
        if (!appendPanel(text, body, guide) || !appendPanel(text, body, PanelKey::EditorKeys) ||
            !text.appendControls(footer, {{"[Enter]", "暂存"}, {"[Esc]", "取消"}, {"[Ctrl+C]", "停止"}}))
            return std::nullopt;
    } else if (page == ElectricitySettingsPage::Leave) {
        if (!appendPanel(text, body, PanelKey::LeaveTitle, Tone::Canary) ||
            !text.appendControls(footer, {{"[Enter]", "审阅"}, {"[D]", "丢弃"}, {"[Esc]", "继续"}, {"[Q]", "停止"}}))
            return std::nullopt;
    } else if (reviewing) {
        if (!appendPanel(text, body, PanelKey::ReviewHeading, Tone::Canary, "electricity-preferences.json") ||
            (!dirty() && !appendPanel(text, body, PanelKey::NoChanges)) ||
            (active.sessionTariffKey != draft.sessionTariffKey &&
             !appendPlan(text, body, "之前方案键", active.sessionTariffKey)) ||
            !appendPlan(text, body, "草稿方案键", draft.sessionTariffKey)) return std::nullopt;

        for (unsigned i = 0; i < i18n::electricityFieldKeys().size(); ++i) {
            const bool changed = value(active, i, false) != value(draft, i, false);
            if (changed) {
                const auto beforeMissing = missingDeclaration(active, i), afterMissing = missingDeclaration(draft, i);
                const auto key = humanField(i) ? ValueKey::HumanFieldChange : beforeMissing ? ValueKey::FieldAfterOnly :
                    afterMissing ? ValueKey::FieldBeforeOnly : ValueKey::FieldChange;
                Arguments args{fieldLabel(i)};
                if (!beforeMissing) args.push_back(fieldArgument("before", active, i, Tone::Plain));
                if (!afterMissing) args.push_back(fieldArgument("after", draft, i, Tone::Plain));
                if (!appendValue(text, body, key, std::move(args))) return std::nullopt;
            } else if (!appendConfigured(text, i, Tone::Plain)) {
                return std::nullopt;
            }
            if (i == 15 || i == 16) {
                const auto before = i == 15 ? active.effectiveFromUtc : active.effectiveThroughUtc;
                const auto after = i == 15 ? draft.effectiveFromUtc : draft.effectiveThroughUtc;
                if ((changed && !appendTime(text, body, i == 15 ? "之前开始 UTC" : "之前结束 UTC", before)) ||
                    !appendTime(text, body, i == 15 ? "草稿开始 UTC" : "草稿结束 UTC", after)) return std::nullopt;
            }
        }

        if (draft.sessionTariffKey.empty()) {
            if (!appendContext(text, body, ContextKey::ModelBasis,
                               {humanValue("clock", clockValue(draft)), exact("offset", std::to_string(draft.fixedOffsetSeconds))}) ||
                !appendPanel(text, body, PanelKey::Exclusions)) return std::nullopt;
        } else if (!appendPlanScope(text, body, false)) {
            return std::nullopt;
        }
        if (!appendCurrent(text, body, context) ||
            (context.cliNoEnergy && !appendPanel(text, body, PanelKey::CliWins, Tone::Amber, "--no-energy")) ||
            !text.append(body, "保存只用于下次明确启动的会话。子进程重试沿用当前设置。") ||
            !text.append(body, "保存记录确认 UTC。生效起止时间采用草稿中的值。") ||
            !appendTime(text, body, "上次确认 UTC", active.confirmedUtc) ||
            (electricityDeclarationNeedsNewVersion(active, draft) &&
             !text.append(body, "费率声明有变更。请先填写新的生效版本键。", Tone::Amber)) ||
            !appendPanel(text, body, PanelKey::SeparateDrafts) ||
            !appendPanel(text, body, PanelKey::NoPermission) ||
            !text.append(body, kReviewEnd) ||
            !text.appendControls(footer, {{"[Up/Down]", "滚动"}, {"[Esc]", "编辑"}, {"[Q]", "停止"}}) ||
            !text.append(footer, saveBlocked ? "请重新打开设置。" : "滚至末尾后保存。")) return std::nullopt;
    } else if (browsing) {
        if (!compact) {
            const auto position = std::to_string(field + 1);
            if (!appendContext(text, body, ContextKey::FieldPosition,
                               {human("position", position, position, Tone::Plain, TerminalTextAtom::LeftToRight)}) ||
                (!draft.sessionTariffKey.empty() && !appendPlan(text, body, "草稿方案键", draft.sessionTariffKey)) ||
                !appendCurrent(text, body, context)) return std::nullopt;
        }
        const NativeSettingsText inset(preferences, columns - 2, color);
        for (unsigned i = 0; i < i18n::electricityFieldKeys().size(); ++i) {
            const bool selected = i == field;
            if (selected) focus = body.size();
            if (!appendConfigured(inset, i, selected ? Tone::Canary : Tone::Plain, selected ? "> " : "  "))
                return std::nullopt;
            if (selected && (i == 15 || i == 16)) {
                const auto utc = i == 15 ? draft.effectiveFromUtc : draft.effectiveThroughUtc;
                if (!appendTime(text, body, i == 15 ? "开始 UTC" : "结束 UTC", utc)) return std::nullopt;
            }
            if (selected) focusEnd = body.size();
        }
        if (!appendPanel(text, body, PanelKey::NoInference)) return std::nullopt;
        if (compact) {
            if (!text.appendControls(footer, {{"[Tab]", "字段"}, {"[T]", "方案"}}) ||
                !text.appendControls(footer, {{"[Enter]", "改"}, {"[V]", "审阅"}})) return std::nullopt;
        } else if (!text.appendControls(footer, {{"[Tab]", "字段"}, {"[Enter]", "更改"},
                                                {"[T]", "方案"}, {"[V]", "审阅"}})) {
            return std::nullopt;
        }
        if ((field == 15 && !text.appendControls(footer, {{"[N]", compact ? "当前 UTC" : "开始设为当前 UTC"}})) ||
            !text.appendControls(footer, {{"[Esc]", "返回"}, {"[Q]", "停止"}})) return std::nullopt;
    }

    if (header.size() + footer.size() >= limit) return std::nullopt;
    auto budget = limit - header.size() - footer.size();
    const auto wanted = editing || browsing ? focusEnd - focus : std::size_t(1);
    const auto appendDetail = [&](bool shortStatus) {
        switch (nativeSpecialNotice_) {
            case NativeElectricityNotice::ConflictBaselineAccepted:
                return text.append(status, "已采用当前文件。之前的保存结果仍未确认。", Tone::Amber);
            case NativeElectricityNotice::ClockUnavailable: return text.append(status, "UTC 时钟不可用。", Tone::Amber);
            case NativeElectricityNotice::ActionUnavailable:
                return text.append(status, "无法完成操作。草稿保留。", Tone::Amber);
            case NativeElectricityNotice::NewVersionRequired:
                return text.append(status, shortStatus ? "请填写新版本键。" : "请填写新的生效版本键。", Tone::Amber);
            default: break;
        }
        if (nativePanelNotice_) {
            if (const auto literal = panelNotice(*nativePanelNotice_)) return text.append(status, literal, Tone::Amber);
            return appendPanel(text, status, *nativePanelNotice_, Tone::Amber);
        }
        if (const auto literal = validationNotice(nativeValidationError_)) return text.append(status, literal, Tone::Amber);
        const auto catalog = nativeNotice_ ? nativeNotice_ : validationCatalog(nativeValidationError_);
        if (catalog == NoticeKey::Saved)
            return text.append(status, "已保存。供下次明确启动时使用。") &&
                   (!compact || !context.cliNoEnergy || text.append(status, "--no-energy 生效"));
        if (catalog == NoticeKey::StampedNow)
            return text.append(status, shortStatus ? "已设为当前 UTC。" : "已把生效开始标记为当前 UTC。");
        if (shortStatus && (catalog == NoticeKey::NonAscii || catalog == NoticeKey::RejectedInput))
            return text.append(status, "输入无效。请用 ASCII。", Tone::Amber);
        if (catalog) return appendNotice(text, status, *catalog, Tone::Amber);
        if (!message.empty()) return text.append(status, "电费设置状态待确认。", Tone::Amber);
        return !browsing || !compact || !context.cliNoEnergy || text.append(status, "--no-energy 生效");
    };
    const auto appendStatus = [&](bool shortStatus) {
        if (editing && nativeReopenRequired_ && (nativePanelNotice_ || nativeNotice_ ||
                                               nativeValidationError_ != ElectricityValidationError::None)) {
            if (!appendDetail(shortStatus)) return false;
            const auto detailRows = status.size();
            if (!text.append(status, "请重新打开设置后再保存。", Tone::Amber)) return false;
            if (wanted + status.size() > budget) status.resize(detailRows);
            return true;
        }
        switch (saveNotice) {
            case PreferenceSaveNotice::NotAdmitted: return text.append(status, "保存未受理。草稿保留。", Tone::Amber);
            case PreferenceSaveNotice::Rejected:
                return text.append(status, "保存被拒绝。请重新打开设置后再保存。", Tone::Amber) &&
                    (!electricityDeclarationNeedsNewVersion(active, draft) ||
                     text.append(status, "费率声明有变更。请填写新版本键。", Tone::Amber));
            case PreferenceSaveNotice::Unconfirmed: return text.append(status, "保存未确认。请检查文件。", Tone::Amber);
            default: return appendDetail(shortStatus);
        }
    };
    if (!appendStatus(compact)) return std::nullopt;
    if (!compact && wanted + status.size() > budget) {
        status.clear();
        if (!appendStatus(true)) return std::nullopt;
    }
    if (status.size() >= budget) status.resize(budget - 1);
    budget -= status.size();

    std::size_t first = 0;
    if (reviewing) {
        if (nativeReviewWidth_ != columns) {
            nativeReviewWidth_ = columns;
            reviewOffset = 0;
        }
        const auto maximum = static_cast<unsigned>(body.size() > budget ? body.size() - budget : 0);
        reviewOffset = std::min(reviewOffset, maximum);
        first = reviewOffset;
        reviewMaximum_ = std::min(maximum, reviewOffset + static_cast<unsigned>(budget));
        const bool atEnd = reviewOffset == maximum && !saveBlocked;
        if (atEnd) {
            footer.pop_back();
            if (!text.appendControls(footer, {{"[Enter]", "保存"}})) return std::nullopt;
        }
        if (!nativeReviewDelivery_.publish(previous, columns, rows, reviewOffset, reviewMaximum_, atEnd))
            return std::nullopt;
    } else if (browsing && focusEnd > budget) {
        first = focus;
    } else if (editing && focusEnd > budget) {
        first = focusEnd - budget;
        if (first > focus && budget > 1) {
            if (!text.append(status, "仅显示输入末尾。")) return std::nullopt;
            --budget;
            ++first;
        }
    }
    return frame(header, body, status, footer, first, budget);
}

} // namespace om
