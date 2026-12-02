#include "energy_authorization_settings.h"
#include "native_settings_text.h"
#include "terminal_settings_message.h"

#include <algorithm>

namespace om {
namespace {

using Action = EnergyAuthorizationAction;
using FieldKey = i18n::EnergyAuthorizationFieldMessageKey;
using NoticeKey = i18n::EnergyAuthorizationNoticeMessageKey;
using PanelKey = i18n::EnergyAuthorizationPanelMessageKey;
using ValueKey = i18n::EnergyAuthorizationValueMessageKey;
using PrivateKey = i18n::EnergyAuthorizationPrivateMessageKey;
using Lines = std::vector<std::string>;
using Arguments = std::vector<TerminalMessageArgument>;
constexpr char kLanguage[] = "zh-Hans";
constexpr char kReviewEnd[] = "[授权审阅结束]";

template<class Request, class Wrap>
bool appendMessage(const NativeSettingsText &text, Lines &rows, const Request &request, Wrap wrap,
                   std::string_view marker = {}) {
    TerminalMessageRows prepared;
    if (!wrap(request, text.policy(), 128, &prepared)) return false;
    text.appendMessage(rows, prepared, marker, request.literalTone);
    return true;
}

bool appendPanel(const NativeSettingsText &text, Lines &rows, PanelKey key, Tone tone = Tone::Plain) {
    return appendMessage(text, rows, TerminalEnergyAuthorizationPanelMessageRequest{kLanguage, key, tone},
                         wrapTerminalEnergyAuthorizationPanelMessage);
}

bool appendNotice(const NativeSettingsText &text, Lines &rows, NoticeKey key, Tone tone = Tone::Plain) {
    return appendMessage(text, rows, TerminalEnergyAuthorizationNoticeMessageRequest{kLanguage, key, tone},
                         wrapTerminalEnergyAuthorizationNoticeMessage);
}

bool appendValue(const NativeSettingsText &text, Lines &rows, ValueKey key, Arguments arguments = {},
                 Tone tone = Tone::Plain, std::string_view marker = {}) {
    return appendMessage(text, rows, TerminalEnergyAuthorizationValueMessageRequest{kLanguage, key, tone, std::move(arguments)},
                         wrapTerminalEnergyAuthorizationValueMessage, marker);
}

TerminalMessageArgument exact(const char *name, std::string bytes, Tone tone = Tone::Plain) {
    return {name, {{std::move(bytes), {}, true}, tone}};
}

TerminalMessageArgument human(const char *name, std::string localized, std::string english, Tone tone = Tone::Plain,
                              TerminalTextAtom atom = TerminalTextAtom::None) {
    return {name, {{std::move(localized), std::move(english), false, atom}, tone}};
}

TerminalMessageArgument valueArgument(const char *name, ValueKey key, Tone tone = Tone::Plain) {
    return human(name, std::string(i18n::energyAuthorizationValueMessage(kLanguage, key).text),
                 i18n::energyAuthorizationValueEnglish(key), tone);
}

TerminalMessageArgument fieldArgument(FieldKey key, Tone tone) {
    return human("field", std::string(i18n::energyAuthorizationFieldMessage(kLanguage, key).text),
                 i18n::energyAuthorizationFieldEnglish(key), tone);
}

bool appendPrivate(const NativeSettingsText &text, Lines &rows, PrivateKey key, Arguments arguments) {
    TerminalEnergyAuthorizationPrivateMessageRequest request{kLanguage, key, Tone::Plain, std::move(arguments)};
    if (appendMessage(text, rows, request, wrapTerminalEnergyAuthorizationPrivateMessage)) return true;

    // Opaque originals are indivisible in the typed wrapper. At narrower widths,
    // validate in the same wrapper first, then delimit exact pieces for review.
    const auto identity = std::find_if(request.arguments.begin(), request.arguments.end(),
        [](const auto &argument) { return argument.name == "identity"; });
    if (identity == request.arguments.end() || text.policy().columns <= 2) return false;
    auto wide = text.policy();
    wide.columns = 512;
    TerminalMessageLine prepared;
    if (!layoutTerminalEnergyAuthorizationPrivateMessage(request, wide, &prepared) || prepared.line.line.clipped)
        return false;
    std::string label;
    std::string original;
    for (const auto &run : prepared.line.runs) {
        if (run.content.control) continue;
        if (run.content.sourceSpan < prepared.metadata.sources.size() &&
            prepared.metadata.sources[run.content.sourceSpan] == "identity")
            original += run.content.text;
        else
            label += run.content.text;
    }
    if (original != identity->value.content.text || !text.append(rows, std::move(label))) return false;
    const auto width = text.policy().columns - 2;
    for (std::size_t at = 0; at < original.size(); at += width) {
        const auto part = '|' + original.substr(at, width) + '|';
        if (!text.append(rows, {{{part, {}, true}, Tone::Plain}})) return false;
    }
    return true;
}

const EnergyAuthorizationDocument *document(const EnergyAuthorizationSnapshot *snapshot) {
    return snapshot && snapshot->reply && snapshot->reply->document ? &*snapshot->reply->document : nullptr;
}

ValueKey enrollment(const EnergyAuthorizationDocument *saved) {
    if (!saved) return ValueKey::Unavailable;
    if (saved->enrollment == EnergyEnrollment::Pending) return ValueKey::EnrollmentPending;
    if (saved->enrollment == EnergyEnrollment::Ready) return ValueKey::EnrollmentReady;
    return ValueKey::EnrollmentNone;
}

ValueKey captureStatus(const EnergyAuthorizationAccess &access) {
    const auto snapshot = access.captureSnapshot ? access.captureSnapshot() : nullptr;
    if (!snapshot) return access.captureActive ? ValueKey::CaptureFrozen : ValueKey::CaptureInactive;
    switch (snapshot->state) {
        case EnergyCaptureState::Starting: return ValueKey::CaptureStarting;
        case EnergyCaptureState::Collecting: return ValueKey::CaptureFrozen;
        case EnergyCaptureState::NeedsReview: return ValueKey::CaptureReview;
        case EnergyCaptureState::Faulted:
        case EnergyCaptureState::ClockFault: return ValueKey::CaptureUnavailable;
        case EnergyCaptureState::Stopped: return ValueKey::CaptureInactive;
    }
    return ValueKey::CaptureUnavailable;
}

const char *compactNotice(NoticeKey key) {
    switch (key) {
        case NoticeKey::ConfirmedSaved: return "已 CONFIRMED 保存。";
        case NoticeKey::UnknownOutcome: return "结果 UNKNOWN。";
        case NoticeKey::NeedRevealAck: return "先显示并审阅私密内容。";
        case NoticeKey::InvalidInteger: return "输入有界整数。";
        case NoticeKey::InspectionAck: return "已确认检查。";
        case NoticeKey::Queued: return "已 QUEUED。";
        default: return nullptr;
    }
}

std::string frame(const Lines &header, const Lines &body, const Lines &note, const Lines &footer,
                  std::size_t first, std::size_t available) {
    std::string out;
    for (const auto &line : header) out += line + '\n';
    for (std::size_t index = first; index < body.size() && index - first < available; ++index)
        out += body[index] + '\n';
    for (const auto &line : note) out += line + '\n';
    for (const auto &line : footer) out += line + '\n';
    return out;
}

} // namespace

std::optional<std::string> EnergyAuthorizationPanel::renderNative(int columns, int rows, ColorLevel color,
    const EnergyAuthorizationAccess &access, const LanguagePreferences &preferences) const {
    using Page = EnergyAuthorizationPage;
    setNativeReviewGeometry(columns, rows);
    const auto previous = nativeReviewDelivery_.beginFrame();
    const auto publishNonReview = [&] {
        return nativeReviewDelivery_.publish(previous, columns, rows, 0, 0, false);
    };
    if (field >= i18n::energyAuthorizationFieldKeys().size() || rows == 1) return std::nullopt;

    const NativeSettingsText text(preferences, columns, color);
    const auto limit = rows > 0 ? static_cast<std::size_t>(rows - 1) : std::size_t(256);
    Lines header, body, note, footer;
    if (columns < 20 || (rows > 0 && rows < 12)) {
        if (columns < 20) {
            if (!text.append(header, "请增宽终端。", Tone::Canary)) return std::nullopt;
        } else if (!appendPanel(text, header, PanelKey::ShortTitle, Tone::Canary) ||
                   !appendPanel(text, header, PanelKey::ShortResize)) return std::nullopt;
        if (page == Page::Review) {
            if (!appendPanel(text, footer, PanelKey::ShortKeys)) return std::nullopt;
        } else if (!text.appendControls(footer, {{"[Esc]", "返回"}, {"[Q]", "停止"}})) return std::nullopt;
        if (footer.size() > limit) footer.erase(footer.begin(), footer.end() - limit);
        if (header.size() + footer.size() > limit) header.resize(limit - footer.size());
        if (page != Page::Review && !publishNonReview()) return std::nullopt;
        return frame(header, {}, {}, footer, 0, 0);
    }

    const bool reviewing = page == Page::Review;
    const bool editing = page == Page::Edit;
    const bool browsing = page == Page::Browse;
    const bool compact = columns < 32 || (rows > 0 && rows < 17);
    const bool privateReview = reviewing && (ackReview || reviewedCommand.action != Action::Save);
    const auto *snapshot = reviewing ? reviewed.get() : current.get();
    const auto *saved = document(snapshot);
    const auto *original = reviewing && ackReview && snapshot ? snapshot->uncertain.get() : nullptr;
    if (!appendPanel(text, header, PanelKey::Title, Tone::Canary)) return std::nullopt;
    if (snapshot && snapshot->cliNoEnergy &&
        !text.append(header, {{{"--no-energy", {}, true}, Tone::Amber},
                              {{" 覆盖采集", {}, false, TerminalTextAtom::None, TerminalTextRecovery::UnicodeOnly}, Tone::Amber}}))
        return std::nullopt;

    if (!snapshot) {
        if (!appendPanel(text, body, reviewing ? PanelKey::HelperFailed : PanelKey::Unavailable, Tone::Amber) ||
            !appendPanel(text, body, PanelKey::NoRetention) ||
            !text.appendControls(footer, {{"[Esc]", "返回"}, {"[Q]", "停止"}}) ||
            (!reviewing && !publishNonReview()))
            return std::nullopt;
        const auto available = limit > header.size() + footer.size() ? limit - header.size() - footer.size() : 0;
        return frame(header, body, {}, footer, 0, available);
    }

    const auto appendFields = [&](const EnergyCapturePolicy &policy, const EnergyHistoryLimits &limits,
                                  bool focus, std::size_t &focused) {
        const NativeSettingsText inset(preferences, columns - (focus ? 2 : 0), color);
        const auto requests = values(policy, limits);
        const auto &keys = i18n::energyAuthorizationFieldKeys();
        for (std::size_t i = 0; i < keys.size(); ++i) {
            const bool selected = focus && i == field;
            if (selected) focused = body.size();
            const Tone tone = selected ? Tone::Canary : Tone::Plain;
            Arguments args{fieldArgument(keys[i], tone)};
            const bool humanValue = i == 0 || i == 11 || (i >= 12 && !limits.compaction);
            if (humanValue) {
                const auto key = i == 0 ? (policy.persistenceAuthorized ? ValueKey::On : ValueKey::Off) :
                    i == 11 ? (limits.compaction ? ValueKey::On : ValueKey::Off) : ValueKey::Unavailable;
                args.push_back(valueArgument("value", key, tone));
            } else {
                args.push_back(exact("value", requests[i], tone));
            }
            if (!appendValue(inset, body, humanValue ? ValueKey::FieldHuman : ValueKey::FieldRequest, std::move(args),
                             tone, !focus ? "" : selected ? "> " : "  ")) return false;
        }
        return true;
    };

    const auto appendIdentity = [&](PrivateKey key, PrivateKey empty, const std::string &value, Arguments args = {}) {
        const auto identity = safe(value);
        if (!identity.empty()) args.push_back(exact("identity", identity));
        return appendPrivate(text, body, identity.empty() ? empty : key, std::move(args));
    };
    const auto appendRevealed = [&] {
        if (!reveal) return text.append(body, "私密原始内容已隐藏。") && appendPanel(text, body, PanelKey::PrivateHidden);
        const std::vector<std::string> *selected = nullptr;
        if (original) selected = &original->devices;
        else if (reviewing && reviewedCommand.action == Action::Enroll) selected = &reviewedCommand.devices;
        else if (!reviewing) selected = &access.selectedDevices;
        if (selected && !selected->empty()) {
            if (!text.append(body, original || reviewing ? "本次审阅的设备" : "当前显式选择的设备", Tone::Canary))
                return false;
            for (std::size_t i = 0; i < selected->size() && i < 64; ++i) {
                const auto position = std::to_string(i + 1);
                if (!appendIdentity(PrivateKey::SelectedUuid, PrivateKey::SelectedUuidEmpty, (*selected)[i],
                                    {human("position", position, position, Tone::Plain, TerminalTextAtom::LeftToRight)}))
                    return false;
            }
        }
        if (saved && saved->enrollment != EnergyEnrollment::None) {
            if (!text.append(body, "当前已保存的私密标识", Tone::Canary) ||
                !appendIdentity(PrivateKey::Namespace, PrivateKey::NamespaceEmpty, saved->privateNamespace) ||
                !appendIdentity(PrivateKey::Scope, PrivateKey::ScopeEmpty, saved->binding.evidence.scope) ||
                !appendPrivate(text, body, PrivateKey::HistoryBegin,
                               {exact("instant", std::to_string(saved->binding.historyBeginUtcMs))}) ||
                !appendIdentity(PrivateKey::LastSession, PrivateKey::LastSessionEmpty, saved->lastSessionId))
                return false;
            for (std::size_t i = 0; i < saved->binding.channels.size() && i < 64; ++i)
                if (!appendIdentity(PrivateKey::Channel, PrivateKey::ChannelEmpty, saved->binding.channels[i]))
                    return false;
        }
        return !original ||
               (appendPrivate(text, body, PrivateKey::OriginalAction,
                              {exact("action", std::to_string(static_cast<unsigned>(original->action))),
                               exact("instant", std::to_string(original->nowUtcMs))}) &&
                appendIdentity(PrivateKey::OriginalCas, PrivateKey::OriginalCasEmpty, original->expected));
    };

    std::size_t focused = 0;
    if (editing) {
        if (!appendValue(text, body, ValueKey::EditInput,
                         {fieldArgument(i18n::energyAuthorizationFieldKeys()[field], Tone::Canary), exact("input", input)},
                         Tone::Canary) ||
            !appendPanel(text, body, PanelKey::EditGuide) ||
            !text.appendControls(footer, {{"[Enter]", "暂存"}, {"[Esc]", "取消"}, {"[Q]", "停止"}}))
            return std::nullopt;
    } else if (page == Page::Leave) {
        if (!appendPanel(text, body, PanelKey::Leave, Tone::Amber) ||
            !text.appendControls(footer, {{"[D]", "丢弃"}, {"[Esc]", "继续"}, {"[Q]", "停止"}}))
            return std::nullopt;
    } else if (reviewing) {
        const auto action = reviewedCommand.action;
        const auto heading = ackReview ? PanelKey::ReviewInspection : action == Action::Enroll ? PanelKey::ReviewEnroll :
            action == Action::Confirm ? PanelKey::ReviewConfirm : PanelKey::ReviewSave;
        if (!appendPanel(text, body, heading, Tone::Canary) ||
            (ackReview && !text.append(body, "确认仅解除当前审阅阻塞。原请求不会重试。")) ||
            ((action == Action::Enroll || action == Action::Confirm) && !ackReview &&
             !text.append(body, "登记后仍为关闭。启用持久化需要单独保存。")) ||
            !appendValue(text, body, ValueKey::Enrollment, {valueArgument("state", enrollment(saved))}))
            return std::nullopt;
        if (original && (original->action == Action::Save || original->action == Action::Enroll)) {
            if (!text.append(body, "原始请求值", Tone::Canary) ||
                !appendFields(original->policy, original->limits, false, focused)) return std::nullopt;
        } else if (!ackReview && (action == Action::Save || action == Action::Enroll)) {
            if (!text.append(body, "本次提交值", Tone::Canary) ||
                !appendFields(reviewedCommand.policy, reviewedCommand.limits, false, focused)) return std::nullopt;
        }
        if (saved && (ackReview || action == Action::Confirm)) {
            if (!text.append(body, "当前已保存值", Tone::Canary) ||
                !appendFields(saved->policy, saved->limits, false, focused)) return std::nullopt;
        }
        if (!appendRevealed() || !appendPanel(text, body, PanelKey::SampleHold) ||
            !appendPanel(text, body, PanelKey::CompactionExpires) ||
            !appendPanel(text, body, PanelKey::NextParent) ||
            !text.append(body, kReviewEnd) ||
            !text.appendControls(footer, {{"[↑/↓]", "滚动"}, {"[Esc]", "返回"}, {"[Q]", "停止"}}) ||
            !text.append(footer, "滚至末尾。")) return std::nullopt;
    } else if (browsing) {
        if (!appendValue(text, body, ValueKey::CurrentCapture, {valueArgument("state", captureStatus(access))}) ||
            !appendPanel(text, body, snapshot->pending ? PanelKey::Busy : PanelKey::Idle) ||
            (snapshot->startupPending && !appendPanel(text, body, PanelKey::StartupPending, Tone::Amber)) ||
            (snapshot->uncertain && !appendPanel(text, body, PanelKey::UnknownRetained, Tone::Amber)) ||
            ((!snapshot->reply && snapshot->state == EnergyAuthorizationOwnerState::Faulted) &&
             !appendPanel(text, body, PanelKey::HelperFailed, Tone::Amber)) ||
            (snapshot->reply && !appendValue(text, body, ValueKey::LastResult,
                                              {valueArgument("state", statusKey(snapshot->reply->status))})) ||
            !appendValue(text, body, ValueKey::Enrollment, {valueArgument("state", enrollment(saved))}))
            return std::nullopt;
        if (editable() || dirty()) {
            if (!text.append(body, "草稿。仅供下次明确启动。") ||
                !appendFields(draftPolicy, draftLimits, true, focused)) return std::nullopt;
        }
        if (!appendRevealed() ||
            (access.selectedDevices.empty() && !appendPanel(text, body, PanelKey::NeedSelection)) ||
            !appendPanel(text, body, PanelKey::NextParent) ||
            !text.appendControls(footer, {{"[V]", "审阅"}, {"[E]", "登记"}, {"[F]", "检查"}, {"[C]", "确认"},
                                          {"[A]", "原请求"}, {"[I]", "私密"}, {"[Esc]", "返回"}, {"[Q]", "停止"}}))
            return std::nullopt;
    }

    if (header.size() + footer.size() >= limit) return std::nullopt;
    auto available = limit - header.size() - footer.size();
    if (!reviewing) {
        switch (nativeSpecialNotice_) {
            case NativeEnergyAuthorizationNotice::InputRejected:
                if (!text.append(note, "输入有界整数。请清除无效输入。", Tone::Amber)) return std::nullopt;
                break;
            case NativeEnergyAuthorizationNotice::OwnerUnavailable:
                if (!appendPanel(text, note, PanelKey::HelperFailed, Tone::Amber)) return std::nullopt;
                break;
            case NativeEnergyAuthorizationNotice::ActionUnavailable:
                if (!text.append(note, "操作不可用。草稿保留。", Tone::Amber)) return std::nullopt;
                break;
            default:
                if (nativeResult_) {
                    if (!text.append(note, "请求未确认。请保留本地存储。", Tone::Amber) ||
                        !appendValue(text, note, ValueKey::LastResult, {valueArgument("state", statusKey(*nativeResult_))}))
                        return std::nullopt;
                } else if (nativeNotice_) {
                    const auto *shortText = compact ? compactNotice(*nativeNotice_) : nullptr;
                    if (shortText ? !text.append(note, shortText, Tone::Amber) : !appendNotice(text, note, *nativeNotice_))
                        return std::nullopt;
                }
                break;
        }
        if (note.size() >= available) note.resize(available - 1);
        available -= note.size();
    }
    const auto maximum = body.size() > available ? body.size() - available : 0;
    std::size_t first = 0;
    if (reviewing) {
        reviewMaximum_ = static_cast<unsigned>(maximum);
        offset = (std::min)(offset, maximum);
        first = offset;
        const auto through = (std::min)(body.size(), first + available);
        const bool atEnd = offset == maximum;
        if (privateReview && !reveal) {
            footer.pop_back();
            if (!text.appendControls(footer, {{"[I]", "显示私密"}})) return std::nullopt;
        } else if (atEnd) {
            footer.pop_back();
            if (privateReview && !nativePrivateAcknowledged()) {
                if (!text.appendControls(footer, {{"[Space]", "确认"}})) return std::nullopt;
            } else if (!text.appendControls(footer, {{"[Enter]", "提交"}})) return std::nullopt;
        } else if (privateReview && nativePrivateAcknowledged()) {
            footer.pop_back();
            if (!text.append(footer, "已确认。滚至末尾。")) return std::nullopt;
        }
        if (!nativeReviewDelivery_.publish(previous, columns, rows, static_cast<unsigned>(first),
                                           static_cast<unsigned>(through), atEnd && (!privateReview || reveal)))
            return std::nullopt;
    } else if (browsing) {
        first = (std::min)(manualScroll ? offset : focused >= available ? focused - available + 1 : 0, maximum);
    }
    if (!reviewing && !publishNonReview())
        return std::nullopt;
    return frame(header, body, note, footer, first, available);
}

} // namespace om
