#include "runtime_settings.h"
#include "activation_messages.h"
#include "native_settings_text.h"
#include "terminal_settings_message.h"

namespace om {
namespace {

using FieldKey = i18n::RuntimeFieldMessageKey;
using PanelKey = i18n::RuntimePanelMessageKey;
using Lines = std::vector<std::string>;
using Arguments = std::vector<TerminalMessageArgument>;

std::string panelText(PanelKey key) {
    return std::string(i18n::runtimePanelMessage("zh-Hans", key).text);
}

std::string stateText(bool on) {
    const auto key = on ? i18n::UiFieldMessageKey::On : i18n::UiFieldMessageKey::Off;
    return std::string(i18n::uiFieldMessage("zh-Hans", key).text);
}

TerminalMessageArgument stateArgument(const char *name, bool on, Tone tone = Tone::Plain) {
    return {name, {{stateText(on), on ? "on" : "off", false, TerminalTextAtom::LeftToRight}, tone}};
}

TerminalMessageArgument waitArgument(const char *name, unsigned ms, Tone tone = Tone::Plain) {
    return {name, {{std::to_string(ms) + " ms", {}, true, TerminalTextAtom::LeftToRight}, tone}};
}

bool appendPanel(const NativeSettingsText &layout, Lines &rows, PanelKey key,
                 Tone tone = Tone::Plain, Arguments arguments = {}) {
    TerminalMessageRows wrapped;
    const TerminalRuntimePanelMessageRequest request{"zh-Hans", key, tone, std::move(arguments)};
    if (!wrapTerminalRuntimePanelMessage(request, layout.policy(), 128, &wrapped)) return false;
    layout.appendMessage(rows, wrapped);
    return true;
}

bool appendField(const NativeSettingsText &layout, Lines &rows, FieldKey key, Arguments arguments,
                 Tone tone = Tone::Plain, std::string_view marker = {}) {
    TerminalMessageRows wrapped;
    const TerminalRuntimeFieldMessageRequest request{"zh-Hans", key, tone, std::move(arguments)};
    if (!wrapTerminalRuntimeFieldMessage(request, layout.policy(), 128, &wrapped)) return false;
    layout.appendMessage(rows, wrapped, marker, tone);
    return true;
}

bool appendHistory(const NativeSettingsText &layout, Lines &rows, const RuntimeContext &context) {
    const auto state = stateArgument("history", context.effective.historyEnabled);
    if (!context.cliNoHistory) return appendField(layout, rows, FieldKey::CurrentHistoryDefaults, {state});

    // Resolve the catalog message first, then keep the CLI token whole when rewrapping it.
    const TerminalRuntimeFieldMessageRequest request{"zh-Hans", FieldKey::CurrentHistoryCli, Tone::Plain, {state}};
    auto policy = layout.policy();
    policy.columns = 256;
    TerminalMessageLine full;
    if (!layoutTerminalRuntimeFieldMessage(request, policy, &full)) return false;
    std::vector<TerminalSegment> segments;
    constexpr std::string_view flag = "--no-history";
    for (const auto &run : full.line.runs) {
        if (run.content.control) continue;
        const auto append = [&](std::string_view text, bool invariant = false) {
            if (!text.empty()) segments.emplace_back(TerminalTextSpan(std::string(text), {}, invariant,
                TerminalTextAtom::None, invariant ? TerminalTextRecovery::RequireAscii : TerminalTextRecovery::UnicodeOnly),
                run.tone);
        };
        const std::string_view text = run.content.text;
        const auto start = text.find(flag);
        if (start == text.npos) append(text);
        else {
            append(text.substr(0, start));
            append(flag, true);
            append(text.substr(start + flag.size()));
        }
    }
    return layout.append(rows, std::move(segments));
}

bool appendCurrent(const NativeSettingsText &layout, Lines &lines, const RuntimeContext &context,
                   const RuntimePreferences &draft) {
    if (!context.running) return appendPanel(layout, lines, PanelKey::NoSession);
    const auto source = context.cliWorkWait ? FieldKey::SourceCli : FieldKey::SourceDefaults;
    const auto next = effectiveRuntimePreferences(draft, context);
    return appendField(layout, lines, FieldKey::CurrentWait, {
               waitArgument("wait", context.effective.workWaitMs),
               {"source", {{std::string(i18n::runtimeFieldMessage("zh-Hans", source).text),
                            i18n::runtimeFieldEnglish(source)}, Tone::Plain}}
           }) &&
           appendHistory(layout, lines, context) &&
           layout.append(lines, "当前会话的经济模式请求 [" + stateText(context.effective.economicModeRequested) + "]") &&
           appendField(layout, lines, FieldKey::NextSameFlags,
                       {waitArgument("wait", next.workWaitMs), stateArgument("history", next.historyEnabled)});
}

bool appendEconomyRule(const NativeSettingsText &layout, Lines &lines, const RuntimeContext &context) {
    return layout.append(lines, "经济模式默认关闭。启用需要合格的币价和电费数据。") &&
           (!context.cliNoMarket || layout.append(lines, {
               {{"本次启动使用 ", {}, false, TerminalTextAtom::None, TerminalTextRecovery::UnicodeOnly}, Tone::Amber},
               {{"--no-market", {}, true}, Tone::Amber},
               {{"，市场数据源已禁用。", {}, false, TerminalTextAtom::None, TerminalTextRecovery::UnicodeOnly}, Tone::Amber}
           }));
}

bool appendActivation(const NativeSettingsText &layout, Lines &lines) {
    const auto key = i18n::ActivationMessageKey::NextStart;
    return appendField(layout, lines, FieldKey::Activation,
        {{"activation", {{std::string(i18n::activationMessage("zh-Hans", key).text),
                          std::string(i18n::activationMessage("en", key).text)}, Tone::Plain}}});
}

std::string noticeText(PreferenceSaveNotice save, NativeRuntimeNotice notice, bool compact) {
    switch (save) {
        case PreferenceSaveNotice::NotAdmitted:
            return compact ? "保存未受理。" : "运行设置保存未受理。草稿保留。";
        case PreferenceSaveNotice::Rejected:
            return compact ? "保存被拒绝。" : "运行设置保存被拒绝。草稿保留，请重新打开后再保存。";
        case PreferenceSaveNotice::Unconfirmed:
            return compact ? "保存未确认。" : "运行设置的保存结果未确认。请检查后再操作。";
        default: break;
    }
    switch (notice) {
        case NativeRuntimeNotice::InvalidWait:
            return compact ? "请输入 0..1000 ms。" : panelText(PanelKey::InvalidWait);
        case NativeRuntimeNotice::Saved:
            return compact ? "已保存运行默认值。" : "已保存运行默认值。下次明确启动时读取这些默认值。";
        case NativeRuntimeNotice::EconomySaved:
            return compact ? "已保存经济请求。" : "已保存经济模式请求。启用仍需合格的币价和电费数据。";
        case NativeRuntimeNotice::SaveFailed:
            return compact ? "保存失败。" : panelText(PanelKey::SaveFailed);
        case NativeRuntimeNotice::ConflictBaselineAccepted:
            return compact ? "已采用当前文件。" : "已采用当前文件。之前的保存结果仍未确认。请重新编辑和审阅。";
        default: return {};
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

std::optional<std::string> RuntimeSettingsPanel::renderNative(int columns, int rows, ColorLevel color,
                                                             const LanguagePreferences &preferences) const {
    const auto previous = nativeReviewDelivery_.beginFrame();
    if ((section_ != RuntimeSettingsSection::Controls && section_ != RuntimeSettingsSection::History) ||
        page == RuntimeSettingsPage::EditRefresh || rows == 1) return std::nullopt;
    const NativeSettingsText layout(preferences, columns, color);
    const auto limit = rows > 0 ? static_cast<std::size_t>(rows - 1) : std::size_t(256);
    Lines header, body, footer, status;
    const bool editing = page == RuntimeSettingsPage::EditWait;
    const bool reviewing = page == RuntimeSettingsPage::Review;
    const bool browsing = page == RuntimeSettingsPage::Browse;

    if (columns < 20 || (rows > 0 && rows < 12)) {
        if (columns < 20) {
            if (!layout.append(header, "终端宽度不足。", Tone::Canary) ||
                !layout.append(header, "请增宽终端。")) return std::nullopt;
        } else if (!appendPanel(layout, header, PanelKey::ShortTitle, Tone::Canary) ||
                   !appendPanel(layout, header, PanelKey::ShortResize) ||
                   !appendPanel(layout, footer, PanelKey::ShortKeys)) return std::nullopt;
        if (footer.size() > limit) footer.erase(footer.begin(), footer.end() - limit);
        if (header.size() + footer.size() > limit) header.resize(limit - footer.size());
        return frame(header, {}, {}, footer, 0, 0);
    }

    const bool compact = columns < 50 || (rows > 0 && rows < 20);
    const auto title = panelText(compact ? PanelKey::TitleCompact : PanelKey::TitleFull);
    if (!layout.append(header, title + (dirty() ? panelText(PanelKey::UnsavedSuffix) : ""), Tone::Canary))
        return std::nullopt;

    std::size_t focus = 0;
    std::size_t focusEnd = 0;
    if (editing) {
        if (!appendPanel(layout, body, PanelKey::EditPrompt, Tone::Canary) ||
            !appendPanel(layout, body, PanelKey::EditInput, Tone::Plain, {{"input", {{input, {}, true}, Tone::Plain}}}) ||
            !appendPanel(layout, body, PanelKey::EditExplanation) ||
            !appendPanel(layout, body, PanelKey::EditKeys) ||
            !layout.appendControls(footer, {{"[Enter]", "暂存"}, {"[Esc]", "取消"}, {"[Ctrl+C]", "停止"}}))
            return std::nullopt;
    } else if (page == RuntimeSettingsPage::Leave) {
        if (!appendPanel(layout, body, PanelKey::LeaveTitle, Tone::Canary) ||
            !layout.appendControls(footer, {{"[Enter]", "审阅"}, {"[D]", "丢弃"}, {"[Esc]", "继续"}, {"[Q]", "停止"}}))
            return std::nullopt;
    } else if (reviewing) {
        if (!appendPanel(layout, header, PanelKey::ReviewHeading, Tone::Canary) ||
            (!dirty() && !appendPanel(layout, body, PanelKey::NoChanges)) ||
            !appendField(layout, body, FieldKey::WaitChange,
                         {waitArgument("before", active.workWaitMs), waitArgument("after", draft.workWaitMs)}) ||
            !appendField(layout, body, FieldKey::HistoryChange,
                         {stateArgument("before", active.historyEnabled), stateArgument("after", draft.historyEnabled)}) ||
            !layout.append(body, "经济模式请求：" + stateText(active.economicModeRequested) + " -> " +
                                 stateText(draft.economicModeRequested)) ||
            !appendCurrent(layout, body, context, draft) || !appendActivation(layout, body) ||
            !appendPanel(layout, body, PanelKey::Scope) ||
            ((context.cliWorkWait || context.cliNoHistory) && !appendPanel(layout, body, PanelKey::FutureCli)) ||
            !appendPanel(layout, body, draft.historyEnabled ? PanelKey::CollectionOn : PanelKey::CollectionOff) ||
            !appendEconomyRule(layout, body, context) ||
            !layout.append(body, "[运行设置审阅结束]") ||
            !layout.appendControls(footer, {{"[Up/Down]", "滚动"}, {"[Esc]", "编辑"}, {"[Q]", "停止"}}) ||
            !layout.append(footer, "滚至末尾后保存。")) return std::nullopt;
    } else if (browsing) {
        if (field > 2) return std::nullopt;
        const NativeSettingsText inset(preferences, columns - 2, color);
        for (unsigned i = 0; i < 3; ++i) {
            const bool selected = i == field;
            const auto tone = selected ? Tone::Canary : Tone::Plain;
            const auto marker = selected ? "> " : "  ";
            if (selected) focus = body.size();
            if (i == 0 && !appendField(inset, body, compact ? FieldKey::WaitCompact : FieldKey::WaitConfigured,
                                       {waitArgument("wait", draft.workWaitMs, tone)}, tone, marker)) return std::nullopt;
            if (i == 1 && !appendField(inset, body, compact ? FieldKey::HistoryCompact : FieldKey::HistoryConfigured,
                                       {stateArgument("history", draft.historyEnabled, tone)}, tone, marker)) return std::nullopt;
            if (i == 2 && !layout.append(body, std::string(marker) + (compact ? "经济请求 [" : "经济模式请求 [") +
                                               stateText(draft.economicModeRequested) + "]", tone)) return std::nullopt;
            if (selected) focusEnd = body.size();
        }
        if (!appendCurrent(layout, body, context, draft) || !appendEconomyRule(layout, body, context) ||
            !appendPanel(layout, body, PanelKey::ActivationNotice) ||
            !appendPanel(layout, body, PanelKey::ZeroWait) ||
            !appendPanel(layout, body, draft.historyEnabled ? PanelKey::CollectionOn : PanelKey::CollectionOff) ||
            !layout.appendControls(footer, {{"[Tab]", "字段"}, {"[Enter]", "更改"}, {"[V]", "审阅"},
                                            {"[Esc]", "返回"}, {"[Q]", "停止"}})) return std::nullopt;
    }

    if (header.size() + footer.size() >= limit) return std::nullopt;
    auto budget = limit - header.size() - footer.size();
    const auto notice = [&](bool concise) {
        if (editing && invalidNativeWaitInput_) {
            return concise ? std::string("按 Esc 重新编辑。") : "输入仅支持 ASCII 数字。请按 Esc 重新编辑。";
        }
        auto text = noticeText(saveNotice, nativeNotice_, concise);
        if (text.empty() && !message.empty()) text = "运行设置状态待确认。";
        return text;
    };
    auto summary = notice(columns < 28);
    if (!summary.empty() && !layout.append(status, std::move(summary))) return std::nullopt;
    const auto wanted = browsing ? focusEnd - focus : editing ? std::size_t(3) : std::size_t(1);
    if (wanted + status.size() > budget) {
        status.clear();
        summary = notice(true);
        if (!summary.empty() && !layout.append(status, std::move(summary))) return std::nullopt;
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
        const bool atEnd = reviewOffset == maximum;
        if (atEnd) {
            footer.pop_back();
            if (!layout.appendControls(footer, {{"[Enter]", "保存"}})) return std::nullopt;
        }
        if (!nativeReviewDelivery_.publish(previous, columns, rows, reviewOffset, reviewMaximum_, atEnd))
            return std::nullopt;
    } else if (browsing && focusEnd > budget) {
        first = focus;
    }
    return frame(header, body, status, footer, first, budget);
}

} // namespace om
