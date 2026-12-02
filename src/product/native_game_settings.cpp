#include "game_settings.h"
#include "native_settings_text.h"
#include "terminal_settings_message.h"

namespace om {
namespace {

using FieldKey = i18n::GameFieldMessageKey;
using PanelKey = i18n::GamePanelMessageKey;
using ValueKey = i18n::GameValueMessageKey;

std::string chinese(PanelKey key) {
    return std::string(i18n::gamePanelMessage("zh-Hans", key).text);
}

TerminalMessageArgument labelArgument(const char *name, FieldKey key, Tone tone) {
    return {name, {{std::string(i18n::gameFieldMessage("zh-Hans", key).text), i18n::gameFieldEnglish(key)}, tone}};
}

TerminalMessageArgument invariantArgument(const char *name, const std::string &text, Tone tone) {
    return {name, {{text, {}, true}, tone}};
}

bool appendValue(const NativeSettingsText &layout, std::vector<std::string> &rows, ValueKey key,
                 std::vector<TerminalMessageArgument> arguments, Tone tone = Tone::Plain,
                 std::string_view marker = {}) {
    const TerminalGameValueMessageRequest request{"zh-Hans", key, tone, std::move(arguments)};
    TerminalMessageRows wrapped;
    if (wrapTerminalGameValueMessage(request, layout.policy(), 128, &wrapped)) {
        layout.appendMessage(rows, wrapped, marker, tone);
        return true;
    }

    // Validate and expand the complete invariant input before allowing a long basename to fold
    // across multiple display rows. The same bytes are shown in order and never fed back to editing.
    const auto overlong = [&](const TerminalMessageArgument &arg) {
        return arg.value.content.invariant && arg.value.content.text.size() > layout.policy().columns;
    };
    if (std::none_of(request.arguments.begin(), request.arguments.end(), overlong)) return false;
    auto wide = layout.policy();
    wide.columns = 4096;
    TerminalMessageLine whole;
    if (!layoutTerminalGameValueMessage(request, wide, &whole)) return false;
    std::vector<TerminalSegment> parts;
    for (const auto &run : whole.line.runs) {
        if (run.content.control) continue;
        if (run.content.sourceSpan >= whole.metadata.sources.size()) return false;
        const auto &source = whole.metadata.sources[run.content.sourceSpan];
        const bool atomic = std::any_of(request.arguments.begin(), request.arguments.end(),
            [&](const TerminalMessageArgument &arg) {
                return arg.name == source && arg.value.content.invariant && !overlong(arg);
            });
        parts.emplace_back(TerminalTextSpan(run.content.text, {}, false,
            atomic ? TerminalTextAtom::LeftToRight : TerminalTextAtom::None, TerminalTextRecovery::UnicodeOnly), run.tone);
    }
    const auto first = rows.size();
    if (!layout.append(rows, std::move(parts))) return false;
    if (!marker.empty()) {
        for (auto i = first; i < rows.size(); ++i)
            rows[i].insert(0, i == first ? marker : std::string_view("  "));
    }
    return true;
}

std::string saveStatus(PreferenceSaveNotice status, bool compact = false) {
    switch (status) {
        case PreferenceSaveNotice::NotAdmitted:
            return compact ? "保存未受理。" : "游戏设置保存未受理。草稿保留。";
        case PreferenceSaveNotice::Rejected:
            return compact ? "保存被拒绝。" : "游戏设置保存被拒绝。草稿保留，请重新打开后再保存。";
        case PreferenceSaveNotice::Unconfirmed:
            return compact ? "保存未确认。" : "游戏设置的保存结果未确认。请检查后再操作。";
        default:
            return {};
    }
}

} // namespace

std::optional<std::string> GameSettingsPanel::renderNative(int columns, int rows, ColorLevel color,
                                                           const LanguagePreferences &preferences) const {
    if (columns < 20 || rows == 1) return std::nullopt;
    const NativeSettingsText layout(preferences, columns, color);
    const auto limit = rows > 0 ? static_cast<std::size_t>(rows - 1) : std::size_t(256);
    std::vector<std::string> header, body, footer, status;
    const auto literal = [&](std::vector<std::string> &out, PanelKey key, Tone tone = Tone::Plain) {
        return layout.append(out, chinese(key), tone);
    };
    const bool editing = page == GameSettingsPage::Edit;
    if (rows > 0 && rows < 12) {
        if (!literal(header, PanelKey::ShortTitle, Tone::Canary) || !literal(header, PanelKey::ShortResize) ||
            !layout.appendControls(footer, editing ?
                std::initializer_list<std::pair<std::string_view, std::string_view>>{{"[Esc]", "取消"}, {"[Ctrl+C]", "停止"}} :
                std::initializer_list<std::pair<std::string_view, std::string_view>>{{"[Esc]", "返回"}, {"[Q]", "停止"}}))
            return std::nullopt;
        const auto footerRows = std::min(limit, footer.size());
        std::string frame;
        for (std::size_t i = 0; i < header.size() && i < limit - footerRows; ++i) frame += header[i] + '\n';
        for (auto i = footer.size() - footerRows; i < footer.size(); ++i) frame += footer[i] + '\n';
        return frame;
    }
    if (!layout.append(header, chinese(PanelKey::Title) + (dirty() ? chinese(PanelKey::UnsavedSuffix) : ""),
                       Tone::Canary)) return std::nullopt;

    const auto &fields = i18n::gameFieldKeys();
    if (field >= fields.size()) return std::nullopt;
    const auto argument = [&](const char *name, const GamePreferences &valueSet, unsigned index, Tone tone) {
        if (index == 2) return labelArgument(name, valueSet.adapter == GameProcessAdapter::WindowsSessionImage
            ? FieldKey::WindowsSession : FieldKey::LinuxNativeUid, tone);
        return invariantArgument(name, value(valueSet, index), tone);
    };
    const auto present = [&](const NativeSettingsText &targetLayout, const GamePreferences &valueSet, unsigned index,
                             Tone tone, std::string_view marker = {}) {
        return appendValue(targetLayout, body, index == 2 ? ValueKey::ScopeValue : ValueKey::FieldValue,
            {labelArgument("field", fields[index], tone), argument("value", valueSet, index, tone)}, tone, marker);
    };

    std::size_t focus = 0, focusEnd = 0;
    if (editing) {
        if (!appendValue(layout, header, ValueKey::EditPrompt, {labelArgument("field", fields[field], Tone::Canary)},
                         Tone::Canary) ||
            !literal(header, PanelKey::EditKeys) ||
            !appendValue(layout, body, ValueKey::EditInput, {invariantArgument("input", input, Tone::Plain)}) ||
            !layout.appendControls(footer, {{"[Enter]", "暂存"}, {"[Esc]", "取消"}, {"[Ctrl+C]", "停止"}})) return std::nullopt;
    } else if (page == GameSettingsPage::Leave) {
        if (!literal(body, PanelKey::LeaveTitle, Tone::Canary) ||
            !layout.appendControls(body, {{"[Enter]", "审阅"}, {"[D]", "放弃"}, {"[Esc]", "继续"}}) ||
            !layout.appendControls(footer, {{"[Q]", "停止"}})) return std::nullopt;
    } else if (page == GameSettingsPage::Review) {
        if (!literal(header, PanelKey::ReviewHeading, Tone::Canary) ||
            !literal(body, PanelKey::NextParentStart) || !literal(body, PanelKey::NativeUnavailable) ||
            !literal(body, PanelKey::NonOffRefusal)) return std::nullopt;
        for (unsigned i = 0; i < fields.size(); ++i) {
            if (!appendValue(layout, body, i == 2 ? ValueKey::ScopeChange : ValueKey::FieldChange,
                {labelArgument("field", fields[i], Tone::Plain),
                 argument("before", active, i, Tone::Plain), argument("after", draft, i, Tone::Plain)})) return std::nullopt;
        }
        if (context.running) {
            if (!literal(body, context.effective ? PanelKey::FrozenHeading : PanelKey::EffectiveUnavailableHeading))
                return std::nullopt;
            if (context.effective) {
                for (unsigned i = 0; i < fields.size(); ++i)
                    if (!present(layout, *context.effective, i, Tone::Plain)) return std::nullopt;
            }
        } else if (!literal(body, PanelKey::NoSession)) return std::nullopt;
        if (!literal(body, PanelKey::ScopeUnknown) || !literal(body, PanelKey::CoexistQualification) ||
            !literal(body, PanelKey::CurrentFrozen) || !literal(body, PanelKey::EndMarker) ||
            !layout.appendControls(footer, {{"[Up/Down]", "滚动"}, {"[Enter]", "保存"},
                                            {"[Esc]", "编辑"}, {"[Q]", "停止"}})) return std::nullopt;
    } else {
        if (context.running && context.effective) {
            if (!appendValue(layout, header, ValueKey::EffectiveFrozen,
                {invariantArgument("mode", gameModeName(context.effective->mode), Tone::Plain)})) return std::nullopt;
        } else if (!literal(header, context.running ? PanelKey::EffectiveUnavailable : PanelKey::NoSessionCompact))
            return std::nullopt;
        const NativeSettingsText indented(preferences, columns - 2, color);
        for (unsigned i = 0; i < fields.size(); ++i) {
            const bool selected = i == field;
            if (selected) focus = body.size();
            if (!present(indented, draft, i, selected ? Tone::Canary : Tone::Plain, selected ? "> " : "  "))
                return std::nullopt;
            if (selected) focusEnd = body.size();
        }
        if (!literal(body, PanelKey::ConfiguredOnly) || !literal(body, PanelKey::ExactBasename) ||
            !layout.appendControls(footer, {{"[Tab]", "字段"}, {"[Enter]", "更改"}, {"[V]", "审阅"},
                                            {"[Esc]", "返回"}, {"[Q]", "停止"}})) return std::nullopt;
    }

    auto notice = saveStatus(saveNotice);
    if (notice.empty() && !message.empty()) {
        for (const auto key : {PanelKey::Saved, PanelKey::SaveFailed, PanelKey::InvalidTarget, PanelKey::InvalidPoll,
                               PanelKey::InvalidDebounce, PanelKey::InvalidAge})
            if (message == i18n::gamePanelEnglish(key)) notice = chinese(key);
        std::string validation;
        unsigned invalidField = 0;
        if (notice.empty() && !validGamePreferences(draft, &validation, &invalidField) && message == validation) {
            if (invalidField == 0) notice = "请选择 off、pause 或 coexist。";
            else if (invalidField == 2) notice = "请选择 Windows 会话或 Linux 原生 UID。";
            else notice = chinese(invalidField == 1 ? PanelKey::InvalidTarget : invalidField == 3 ? PanelKey::InvalidPoll :
                                  invalidField == 4 ? PanelKey::InvalidDebounce : PanelKey::InvalidAge);
        }
        if (notice.empty()) notice = message;
    }
    if (notice.empty()) notice = chinese(PanelKey::LocalDefaults);
    if (!layout.append(status, notice)) {
        if (!layout.append(status, "状态文本无法显示。")) return std::nullopt;
    }
    if (header.size() + footer.size() >= limit) return std::nullopt;
    auto budget = limit - header.size() - footer.size();
    // Keep output controls and an actionable status without displacing an entire selected field.
    const auto wanted = page == GameSettingsPage::Browse ? focusEnd - focus :
        page == GameSettingsPage::Leave ? body.size() : std::size_t(1);
    if (wanted + status.size() > budget) {
        status.clear();
        if (!message.empty()) {
            auto summary = saveStatus(saveNotice, true);
            if (summary.empty()) {
                summary = message == i18n::gamePanelEnglish(PanelKey::Saved) ? "已保存游戏默认值。" :
                    editing ? "输入无效。" : "请放大查看状态。";
            }
            if (!layout.append(status, summary)) return std::nullopt;
        }
    }
    if (status.size() >= budget) status.resize(budget - 1);
    budget -= status.size();

    const auto fitHint = [&](const char *text) {
        std::vector<std::string> hint;
        if (!layout.append(hint, text)) return false;
        if (hint.size() >= budget && header.size() > 1) {
            // Trade the leading title row for an explicit description of a clipped value.
            header.erase(header.begin());
            ++budget;
        }
        if (hint.size() >= budget) return false;
        budget -= hint.size();
        status.insert(status.end(), hint.begin(), hint.end());
        return true;
    };
    std::size_t first = 0;
    if (page == GameSettingsPage::Review) {
        reviewMaximum_ = static_cast<unsigned>(body.size() > budget ? body.size() - budget : 0);
        first = std::min(reviewOffset, reviewMaximum_);
        reviewOffset = static_cast<unsigned>(first);
    } else if (page == GameSettingsPage::Browse && focusEnd > budget) {
        first = focus;
        if (focusEnd - focus > budget && !fitHint("长名称见审阅。")) return std::nullopt;
    } else if (editing && body.size() > budget) {
        if (!fitHint("仅显示末尾。")) return std::nullopt;
        first = body.size() - budget;
    }
    std::string frame;
    for (const auto &line : header) frame += line + '\n';
    for (auto i = first; i < body.size() && i - first < budget; ++i) frame += body[i] + '\n';
    for (const auto &line : status) frame += line + '\n';
    for (const auto &line : footer) frame += line + '\n';
    return frame;
}

} // namespace om
