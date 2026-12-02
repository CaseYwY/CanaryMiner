#include "manual_market_settings.h"
#include "native_settings_text.h"
#include "terminal_settings_message.h"

#include <algorithm>
#include <limits>
#include <type_traits>

namespace om {
namespace {

using NoticeKey = i18n::ManualMarketNoticeMessageKey;
using PanelKey = i18n::ManualMarketPanelMessageKey;
using ValueKey = i18n::ManualMarketValueMessageKey;
using ContextKey = i18n::ManualMarketContextMessageKey;
using Lines = std::vector<std::string>;
using Arguments = std::vector<TerminalMessageArgument>;
constexpr char kPublicReferenceSaveRestriction[] = "当前会话已请求公开参考。保存时须关闭手工参考开关。";

template <class Request, class Wrap, class Layout>
bool appendMessage(const NativeSettingsText &layout, Lines &rows, const Request &request, Wrap wrap, Layout whole,
                   std::string_view marker = {}, std::string_view protectedToken = {}) {
    TerminalMessageRows wrapped;
    if (protectedToken.empty() && wrap(request, layout.policy(), 128, &wrapped)) {
        layout.appendMessage(rows, wrapped, marker, request.literalTone);
        return true;
    }

    // Apply the typed validation to the whole message before allowing a wide value
    // to continue onto the next physical row. Only the display spans are reflowed.
    auto policy = layout.policy();
    policy.columns = 512;
    TerminalMessageLine complete;
    if (!whole(request, policy, &complete) || complete.line.line.clipped) return false;
    std::vector<TerminalSegment> spans;
    for (const auto &run : complete.line.runs) {
        if (run.content.control) continue;
        const std::string_view value = run.content.text;
        const auto emit = [&](std::string_view part, bool invariant) {
            if (!part.empty()) spans.emplace_back(TerminalTextSpan(std::string(part), {}, invariant,
                TerminalTextAtom::None, invariant ? TerminalTextRecovery::RequireAscii : TerminalTextRecovery::UnicodeOnly),
                run.tone);
        };
        const auto token = protectedToken.empty() ? value.npos : value.find(protectedToken);
        if (token != value.npos) {
            emit(value.substr(0, token), false);
            emit(protectedToken, true);
            emit(value.substr(token + protectedToken.size()), false);
        } else {
            // Named human arguments may also contain ASCII. Their provenance is not a machine identity.
            bool invariant = false;
            if (run.content.sourceSpan < complete.metadata.sources.size() && run.content.cells <= layout.policy().columns) {
                const auto &source = complete.metadata.sources[run.content.sourceSpan];
                if constexpr (std::is_same_v<Request, TerminalManualMarketValueMessageRequest> ||
                              std::is_same_v<Request, TerminalManualMarketContextMessageRequest>) {
                    const auto it = std::find_if(request.arguments.begin(), request.arguments.end(),
                        [&](const auto &argument) { return argument.name == source; });
                    invariant = it != request.arguments.end() && it->value.content.invariant;
                }
            }
            emit(value, invariant);
        }
    }
    if (!wrapTerminalSegments(spans, layout.policy(), 128, &wrapped.rows)) return false;
    layout.appendMessage(rows, wrapped, marker, request.literalTone);
    return true;
}

bool appendPanel(const NativeSettingsText &layout, Lines &rows, PanelKey key, Tone tone = Tone::Plain,
                 std::string_view protectedToken = {}) {
    return appendMessage(layout, rows, TerminalManualMarketPanelMessageRequest{"zh-Hans", key, tone},
        wrapTerminalManualMarketPanelMessage, layoutTerminalManualMarketPanelMessage, {}, protectedToken);
}

bool appendValue(const NativeSettingsText &layout, Lines &rows, ValueKey key, Arguments arguments,
                 Tone tone = Tone::Plain, std::string_view marker = {}) {
    return appendMessage(layout, rows, TerminalManualMarketValueMessageRequest{"zh-Hans", key, tone, std::move(arguments)},
        wrapTerminalManualMarketValueMessage, layoutTerminalManualMarketValueMessage, marker);
}

bool appendContext(const NativeSettingsText &layout, Lines &rows, ContextKey key, Arguments arguments = {}) {
    return appendMessage(layout, rows, TerminalManualMarketContextMessageRequest{"zh-Hans", key, Tone::Plain, std::move(arguments)},
        wrapTerminalManualMarketContextMessage, layoutTerminalManualMarketContextMessage);
}

bool appendNotice(const NativeSettingsText &layout, Lines &rows, NoticeKey key, Tone tone = Tone::Plain) {
    return appendMessage(layout, rows, TerminalManualMarketNoticeMessageRequest{"zh-Hans", key, tone},
        wrapTerminalManualMarketNoticeMessage, layoutTerminalManualMarketNoticeMessage, {},
        key == NoticeKey::SavedCliDisabled ? "--no-market" : "");
}

TerminalMessageArgument stable(const char *name, std::string text, Tone tone = Tone::Plain) {
    return {name, {{std::move(text), {}, true}, tone}};
}

TerminalMessageArgument labelArgument(unsigned index, Tone tone = Tone::Plain) {
    const auto key = i18n::manualMarketFieldKeys()[index];
    return {"field", {{std::string(i18n::manualMarketFieldMessage("zh-Hans", key).text),
                      i18n::manualMarketFieldEnglish(key)}, tone}};
}

TerminalMessageArgument stateArgument(const char *name, bool enabled, Tone tone = Tone::Plain) {
    const auto key = enabled ? ValueKey::On : ValueKey::Off;
    return {name, {{std::string(i18n::manualMarketValueMessage("zh-Hans", key).text),
                    i18n::manualMarketValueEnglish(key)}, tone}};
}

bool appendSessionToggle(const NativeSettingsText &layout, Lines &rows, const char *label, const char *english,
                         bool enabled) {
    return appendValue(layout, rows, ValueKey::HumanFieldValue,
                       {{"field", {{label, english}, Tone::Plain}}, stateArgument("value", enabled)});
}

std::string referenceTime(uint64_t utc) {
    if (utc <= static_cast<uint64_t>((std::numeric_limits<time_t>::max)())) {
        auto iso = utcIsoClock(static_cast<time_t>(utc));
        if (!iso.empty() && iso != "[invalid UTC]") return iso;
    }
    // The validated Unix seconds remain available even outside the platform calendar range.
    return std::to_string(utc) + " s";
}

bool appendTime(const NativeSettingsText &layout, Lines &rows, std::string label, uint64_t value) {
    if (!value) return layout.append(rows, std::move(label) + "未提供");
    const auto text = referenceTime(value);
    return layout.append(rows, {
        {{std::move(label), {}, false, TerminalTextAtom::None, TerminalTextRecovery::UnicodeOnly}, Tone::Plain},
        {{text, {}, text.size() <= layout.policy().columns}, Tone::Plain},
    });
}

bool appendCurrent(const NativeSettingsText &layout, Lines &rows, const ManualMarketContext &context) {
    if (context.cliDisabled) return appendPanel(layout, rows, PanelKey::CurrentOff, Tone::Amber, "--no-market");
    if (!context.running) return appendPanel(layout, rows, PanelKey::NoSession);
    if (!context.projectionAvailable) return layout.append(rows, "当前构建无法显示手工参考。", Tone::Amber);

    const auto &p = context.effective;
    if (!layout.append(rows, "当前会话的手工参考设置", Tone::Canary) ||
        !layout.append(rows, "能否显示取决于参考 UTC 和有效期等条件。") ||
        !appendSessionToggle(layout, rows, "会话参考开关", "Session manual reference switch", p.enabled))
        return false;
    Arguments values;
    if (!p.prlUsdt.empty()) values.push_back(stable("price", p.prlUsdt));
    if (p.prlAsOfUtc) values.push_back(stable("stamp", referenceTime(p.prlAsOfUtc)));
    const auto key = p.prlUsdt.empty() ? (p.prlAsOfUtc ? ContextKey::CurrentPrlStamp : ContextKey::CurrentPrlUnset) :
        (p.prlAsOfUtc ? ContextKey::CurrentPrlBoth : ContextKey::CurrentPrlPrice);
    if (!appendContext(layout, rows, key, std::move(values)) ||
        !appendSessionToggle(layout, rows, "会话 FX 开关", "Session FX switch", p.fxEnabled)) return false;

    if (!p.fxEnabled && p.usdtUsd.empty() && !p.fxAsOfUtc) return true;
    Arguments fx = {{"field", {{"当前 FX 价格（USD/USDT）", "Current FX price (USD/USDT)"}, Tone::Plain}}};
    if (!p.usdtUsd.empty()) fx.push_back(stable("value", p.usdtUsd));
    return appendValue(layout, rows, p.usdtUsd.empty() ? ValueKey::MissingFieldValue : ValueKey::FieldValue,
                       std::move(fx)) &&
           appendTime(layout, rows, "当前 FX UTC：", p.fxAsOfUtc);
}

bool appendPermission(const NativeSettingsText &layout, Lines &rows, const ManualMarketContext &context,
                      bool enabled) {
    if (context.publicReferencesRequested)
        return layout.append(rows, kPublicReferenceSaveRestriction, enabled ? Tone::Amber : Tone::Plain);
    if (enabled && !context.projectionAvailable)
        return layout.append(rows, "当前构建无法启用手工参考。", Tone::Amber);
    return true;
}

std::string rejection(PreferenceSaveNotice status, bool compact) {
    switch (status) {
        case PreferenceSaveNotice::NotAdmitted: return compact ? "保存未受理。" : "保存未受理。草稿保留。";
        case PreferenceSaveNotice::Rejected: return "保存被拒绝。草稿保留，请重新打开后再保存。";
        case PreferenceSaveNotice::Unconfirmed: return compact ? "保存未确认。" : "保存未确认。请检查文件。";
        default: return {};
    }
}

std::string specialNotice(NativeManualNotice status) {
    switch (status) {
        case NativeManualNotice::ConflictBaselineAccepted: return "已采用当前文件。之前的保存结果仍未确认。";
        case NativeManualNotice::PublicReferencesRequested: return std::string("保存未提交。") + kPublicReferenceSaveRestriction;
        case NativeManualNotice::ProjectionUnavailable: return "保存未提交。当前构建无法启用手工参考。草稿保留。";
        case NativeManualNotice::ActionUnavailable: return "无法完成操作。请检查保存状态。";
        default: return {};
    }
}

std::string validationNotice(ManualMarketValidationError status) {
    switch (status) {
        case ManualMarketValidationError::InvalidUtc: return "参考 UTC 超出支持范围。";
        case ManualMarketValidationError::PrlPair: return "请同时填写 PRL 价格及其参考 UTC。";
        case ManualMarketValidationError::FxPair: return "请同时填写 FX 价格及其参考 UTC。";
        case ManualMarketValidationError::PrlMissing: return "启用显示前，请填写 PRL 价格及其参考 UTC。";
        case ManualMarketValidationError::FxMissing: return "启用 FX 前，请填写 FX 价格及其参考 UTC。";
        case ManualMarketValidationError::FutureReference: return "启用的参考时间必须在当前 UTC 或之前。";
        default: return {};
    }
}

std::optional<NoticeKey> validationCatalog(ManualMarketValidationError status) {
    switch (status) {
        case ManualMarketValidationError::InvalidValidity: return NoticeKey::InvalidValidity;
        case ManualMarketValidationError::InvalidSkew: return NoticeKey::InvalidSkew;
        case ManualMarketValidationError::InvalidPrice: return NoticeKey::InvalidDecimal;
        case ManualMarketValidationError::ClockUnavailable: return NoticeKey::ClockUnavailable;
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

std::optional<std::string> ManualMarketSettingsPanel::renderNative(int columns, int rows, ColorLevel color,
                                                                  const LanguagePreferences &preferences) const {
    const auto previous = nativeReviewDelivery_.beginFrame();
    if (field >= i18n::manualMarketFieldKeys().size() || rows == 1) return std::nullopt;
    const NativeSettingsText layout(preferences, columns, color);
    const auto limit = rows > 0 ? static_cast<std::size_t>(rows - 1) : std::size_t(256);
    Lines header, body, footer, status;
    const bool editing = page == ManualMarketSettingsPage::Edit;
    const bool reviewing = page == ManualMarketSettingsPage::Review;
    const bool browsing = page == ManualMarketSettingsPage::Browse;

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

    auto title = std::string(i18n::manualMarketPanelMessage("zh-Hans", PanelKey::Title).text);
    if (dirty()) title += i18n::manualMarketPanelMessage("zh-Hans", PanelKey::UnsavedSuffix).text;
    if (!layout.append(header, std::move(title), Tone::Canary)) return std::nullopt;

    const auto appendConfigured = [&](const NativeSettingsText &text, unsigned index, Tone tone,
                                      std::string_view marker = {}) {
        Arguments args{labelArgument(index, tone)};
        const bool toggle = index == 0 || index == 3;
        const auto key = missingPrice(draft, index) ? ValueKey::MissingFieldValue :
            (toggle ? ValueKey::HumanFieldValue : ValueKey::FieldValue);
        if (key != ValueKey::MissingFieldValue)
            args.push_back(toggle ? stateArgument("value", index == 0 ? draft.enabled : draft.fxEnabled, tone) :
                                    stable("value", value(draft, index), tone));
        return appendValue(text, body, key, std::move(args), tone, marker);
    };

    std::size_t focus = 0, focusEnd = 0;
    if (editing) {
        const auto guide = field == 1 || field == 4 ? PanelKey::DecimalGuide :
            field == 6 ? PanelKey::ValidityGuide : field == 7 ? PanelKey::SkewGuide : PanelKey::ReferenceGuide;
        if (!appendValue(layout, body, ValueKey::EditHeading, {labelArgument(field, Tone::Canary)}, Tone::Canary))
            return std::nullopt;
        focus = body.size();
        if (!appendValue(layout, body, ValueKey::EditInput, {stable("input", input)})) return std::nullopt;
        focusEnd = body.size();
        if (!appendPanel(layout, body, guide) || !appendPanel(layout, body, PanelKey::EditorKeys) ||
            !layout.appendControls(footer, {{"[Enter]", "暂存"}, {"[Esc]", "取消"}, {"[Ctrl+C]", "停止"}}))
            return std::nullopt;
    } else if (page == ManualMarketSettingsPage::Leave) {
        if (!appendPanel(layout, body, PanelKey::LeaveTitle, Tone::Canary) ||
            !layout.appendControls(footer, {{"[Enter]", "审阅"}, {"[D]", "丢弃"}, {"[Esc]", "继续"}, {"[Q]", "停止"}}))
            return std::nullopt;
    } else if (reviewing) {
        if (!appendPanel(layout, body, PanelKey::ReviewHeading, Tone::Canary) ||
            (!dirty() && !appendPanel(layout, body, PanelKey::NoChanges))) return std::nullopt;
        for (unsigned i = 0; i < i18n::manualMarketFieldKeys().size(); ++i) {
            const bool changed = value(active, i) != value(draft, i);
            if (changed) {
                const bool toggle = i == 0 || i == 3;
                const bool beforeMissing = missingPrice(active, i), afterMissing = missingPrice(draft, i);
                const auto key = toggle ? ValueKey::HumanFieldChange : beforeMissing ? ValueKey::FieldAfterOnly :
                    afterMissing ? ValueKey::FieldBeforeOnly : ValueKey::FieldChange;
                Arguments args{labelArgument(i)};
                if (!beforeMissing) args.push_back(toggle ? stateArgument("before", i == 0 ? active.enabled : active.fxEnabled) :
                    stable("before", value(active, i)));
                if (!afterMissing) args.push_back(toggle ? stateArgument("after", i == 0 ? draft.enabled : draft.fxEnabled) :
                    stable("after", value(draft, i)));
                if (!appendValue(layout, body, key, std::move(args))) return std::nullopt;
            } else if (!appendConfigured(layout, i, Tone::Plain)) return std::nullopt;
            if (i == 2 || i == 5) {
                const auto before = i == 2 ? active.prlAsOfUtc : active.fxAsOfUtc;
                const auto after = i == 2 ? draft.prlAsOfUtc : draft.fxAsOfUtc;
                if ((changed && !appendTime(layout, body, "之前 UTC：", before)) ||
                    !appendTime(layout, body, "草稿 UTC：", after)) return std::nullopt;
            }
        }
        if (!appendCurrent(layout, body, context) ||
            !appendPermission(layout, body, context, draft.enabled)) return std::nullopt;
        if (context.cliDisabled && !appendPanel(layout, body, PanelKey::CliWins, Tone::Amber, "--no-market"))
            return std::nullopt;
        const bool enableAllowed = context.projectionAvailable && !context.publicReferencesRequested;
        if (!draft.enabled || enableAllowed) {
            if (!context.running) {
                if (!appendPanel(layout, body, PanelKey::ActivationNext)) return std::nullopt;
            } else if (context.cliDisabled) {
                if (!layout.append(body, "此次保存更新本地设置。")) return std::nullopt;
            } else if (draft.enabled) {
                if (!appendPanel(layout, body, PanelKey::ActivationLive)) return std::nullopt;
            } else if (!layout.append(body, "此次保存将关闭当前会话的手工参考设置。")) {
                return std::nullopt;
            }
        }
        if (!appendPanel(layout, body, PanelKey::Identity) ||
            !appendPanel(layout, body, PanelKey::NoFinance) || !appendPanel(layout, body, PanelKey::LocalOnly) ||
            !layout.append(body, "保存记录确认 UTC。PRL／FX 参考时间采用草稿中的值。") ||
            !layout.append(body, "[手工参考审阅结束]") ||
            !layout.appendControls(footer, {{"[Up/Down]", "滚动"}, {"[Esc]", "编辑"}, {"[Q]", "停止"}}) ||
            !layout.append(footer, "滚至末尾后保存。")) return std::nullopt;
    } else if (browsing) {
        const NativeSettingsText inset(preferences, columns - 2, color);
        for (unsigned i = 0; i < i18n::manualMarketFieldKeys().size(); ++i) {
            const bool selected = i == field;
            if (selected) focus = body.size();
            if (!appendConfigured(inset, i, selected ? Tone::Canary : Tone::Plain, selected ? "> " : "  "))
                return std::nullopt;
            if (selected && (field == 2 || field == 5)) {
                const auto utc = field == 2 ? draft.prlAsOfUtc : draft.fxAsOfUtc;
                if (!appendContext(layout, body, utc ? ContextKey::UtcStamp : ContextKey::UtcUnset,
                                   utc ? Arguments{stable("stamp", referenceTime(utc))} : Arguments{}))
                    return std::nullopt;
            }
            if (selected) focusEnd = body.size();
        }
        if (!appendCurrent(layout, body, context) || !appendPermission(layout, body, context, draft.enabled) ||
            !appendPanel(layout, body, PanelKey::ConfiguredBoundary) ||
            !appendPanel(layout, body, PanelKey::NoProvider) ||
            !layout.appendControls(footer, {{"[Tab]", "字段"}, {"[Enter]", "更改"}, {"[V]", "审阅"},
                                            {"[Esc]", "返回"}, {"[Q]", "停止"}}))
            return std::nullopt;
    }

    if (header.size() + footer.size() >= limit) return std::nullopt;
    auto budget = limit - header.size() - footer.size();
    const auto appendStatus = [&](bool compact) {
        auto text = rejection(saveNotice, compact);
        if (text.empty()) text = specialNotice(nativeSpecialNotice_);
        if (text.empty() && editing && invalidNativeInput_)
            text = compact ? "按 Esc 重新编辑。" : "输入仅支持 ASCII 字符。请按 Esc 重新编辑。";
        if (text.empty()) text = validationNotice(nativeValidationError_);
        if (!text.empty()) return layout.append(status, std::move(text), Tone::Amber);
        const auto catalog = nativeNotice_ ? nativeNotice_ : validationCatalog(nativeValidationError_);
        if (catalog == NoticeKey::Saved) {
            if (!context.running) return layout.append(status, "已保存。下次明确启动仪表盘时使用。");
            if (!draft.enabled) return layout.append(status, "已保存。手工参考设置已关闭。");
            return layout.append(status, "已保存。会话设置已更新。");
        }
        if (catalog == NoticeKey::SavedCliDisabled && compact)
            return layout.append(status, "已保存。") && layout.append(status, "--no-market 生效");
        if (catalog == NoticeKey::StampedNow && compact)
            return layout.append(status, "已标记为 NOW。");
        if (catalog == NoticeKey::ClockUnavailable && compact)
            return layout.append(status, "UTC 时钟不可用。", Tone::Amber);
        if (catalog) return appendNotice(layout, status, *catalog);
        return message.empty() || layout.append(status, "手工参考状态待确认。", Tone::Amber);
    };
    if (!appendStatus(columns < 28)) return std::nullopt;
    const auto wanted = editing || browsing ? focusEnd - focus : std::size_t(1);
    if (wanted + status.size() > budget) {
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
        const bool atEnd = reviewOffset == maximum;
        if (atEnd) {
            footer.pop_back();
            if (!layout.appendControls(footer, {{"[Enter]", "保存"}})) return std::nullopt;
        }
        if (!nativeReviewDelivery_.publish(previous, columns, rows, reviewOffset, reviewMaximum_, atEnd))
            return std::nullopt;
    } else if (browsing && focusEnd > budget) {
        first = focus;
    } else if (editing && focusEnd > budget) {
        first = focusEnd - budget;
        if (first > focus && budget > 1) {
            // Keep the tail and cursor visible even for an overlong invalid paste.
            if (!layout.append(status, "仅显示输入末尾。")) return std::nullopt;
            --budget;
            ++first;
        }
    }
    return frame(header, body, status, footer, first, budget);
}

} // namespace om
