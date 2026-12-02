#include "pool_security_settings.h"
#include "donation_tls_route.h"
#include "native_settings_text.h"
#include "terminal_settings_message.h"

namespace om {
namespace {

using FieldKey = i18n::PoolFieldMessageKey;
using MigrationKey = i18n::PoolMigrationMessageKey;
using NoticeKey = i18n::PoolNoticeMessageKey;
using PanelKey = i18n::PoolPanelMessageKey;
using RuleKey = i18n::PoolRuleMessageKey;
using TransportKey = i18n::PoolTransportMessageKey;
using ValueKey = i18n::PoolValueMessageKey;
using ScreenRows = std::vector<std::string>;
using Controls = std::initializer_list<std::pair<std::string_view, std::string_view>>;

constexpr auto chinese = "zh-Hans";

TerminalMessageArgument invariant(const char *name, std::string value, Tone tone = Tone::Plain) {
    return {name, {{std::move(value), {}, true}, tone}};
}

TerminalMessageArgument human(const char *name, std::string text, std::string ascii, Tone tone) {
    return {name, {{std::move(text), std::move(ascii)}, tone}};
}

template <typename Request>
bool appendMessage(const NativeSettingsText &layout, ScreenRows &rows, const Request &request,
                   bool (*wrap)(const Request &, const TerminalTextPolicy &, std::size_t, TerminalMessageRows *),
                   bool (*expand)(const Request &, const TerminalTextPolicy &, TerminalMessageLine *),
                   std::string_view marker = {}) {
    TerminalMessageRows wrapped;
    if (wrap(request, layout.policy(), 128, &wrapped)) {
        layout.appendMessage(rows, wrapped, marker, request.literalTone);
        return true;
    }

    // Render validated overlong display values in full at a wide width before relaxing only their
    // atomic wrapping. Fields such as ports, modes and ordinary URLs retain their original boundaries.
    const auto overlong = [&](const TerminalMessageArgument &argument) {
        return argument.value.content.invariant && argument.value.content.text.size() > layout.policy().columns;
    };
    if (std::none_of(request.arguments.begin(), request.arguments.end(), overlong)) return false;
    auto wide = layout.policy();
    wide.columns = 4096;
    TerminalMessageLine whole;
    if (!expand(request, wide, &whole) || whole.line.line.clipped) return false;
    std::vector<TerminalSegment> parts;
    for (const auto &run : whole.line.runs) {
        if (run.content.control) continue;
        if (run.content.sourceSpan >= whole.metadata.sources.size()) return false;
        const auto &name = whole.metadata.sources[run.content.sourceSpan];
        const auto argument = std::find_if(request.arguments.begin(), request.arguments.end(),
            [&](const TerminalMessageArgument &candidate) { return candidate.name == name; });
        const bool atomic = argument != request.arguments.end() && argument->value.content.invariant && !overlong(*argument);
        parts.emplace_back(TerminalTextSpan(run.content.text, {}, false,
            atomic ? TerminalTextAtom::LeftToRight : TerminalTextAtom::None,
            TerminalTextRecovery::UnicodeOnly), run.tone);
    }
    const auto first = rows.size();
    if (!layout.append(rows, std::move(parts))) return false;
    if (!marker.empty()) {
        for (auto i = first; i < rows.size(); ++i)
            rows[i].insert(0, i == first ? marker : std::string_view("  "));
    }
    return true;
}

bool appendPanel(const NativeSettingsText &layout, ScreenRows &rows, PanelKey key, Tone tone = Tone::Plain) {
    TerminalMessageRows wrapped;
    if (!wrapTerminalPoolPanelMessage({chinese, key, tone}, layout.policy(), 128, &wrapped)) return false;
    layout.appendMessage(rows, wrapped);
    return true;
}

bool appendControls(const NativeSettingsText &layout, ScreenRows &rows, Controls controls) {
    std::vector<TerminalSegment> parts;
    for (const auto &[key, action] : controls) {
        if (!parts.empty()) parts.emplace_back(TerminalTextSpan(" "));
        parts.emplace_back(TerminalTextSpan(std::string(key) + ' ' + std::string(action), {}, false,
            TerminalTextAtom::LeftToRight, TerminalTextRecovery::UnicodeOnly));
    }
    return layout.append(rows, std::move(parts));
}

bool appendValue(const NativeSettingsText &layout, ScreenRows &rows, ValueKey key,
                 std::vector<TerminalMessageArgument> arguments = {}, Tone tone = Tone::Plain,
                 std::string_view marker = {}) {
    return appendMessage(layout, rows, TerminalPoolValueMessageRequest{chinese, key, tone, std::move(arguments)},
                         wrapTerminalPoolValueMessage, layoutTerminalPoolValueMessage, marker);
}

bool appendRule(const NativeSettingsText &layout, ScreenRows &rows, const PoolSecurityRule &rule, bool before) {
    const bool tls = !rule.tlsUrl.empty(), tcp = !rule.plaintextUrl.empty();
    const auto key = before ? (tls ? (tcp ? RuleKey::BeforeBoth : RuleKey::BeforeTls) :
        (tcp ? RuleKey::BeforeTcp : RuleKey::BeforeUnset)) : (tls ? (tcp ? RuleKey::AfterBoth : RuleKey::AfterTls) :
        (tcp ? RuleKey::AfterTcp : RuleKey::AfterUnset));
    std::vector<TerminalMessageArgument> arguments{invariant("mode", poolSecurityModeName(rule.mode)),
                                                  invariant("consent", rule.plaintextConsent ? "YES" : "off")};
    if (tls) arguments.push_back(invariant("tls", rule.tlsUrl));
    if (tcp) arguments.push_back(invariant("tcp", rule.plaintextUrl));
    return appendMessage(layout, rows, TerminalPoolRuleMessageRequest{chinese, key, Tone::Plain, std::move(arguments)},
                         wrapTerminalPoolRuleMessage, layoutTerminalPoolRuleMessage);
}

bool appendMigration(const NativeSettingsText &layout, ScreenRows &rows, MigrationKey key,
                     std::vector<TerminalMessageArgument> arguments = {}, Tone tone = Tone::Plain) {
    return appendMessage(layout, rows, TerminalPoolMigrationMessageRequest{chinese, key, tone, std::move(arguments)},
                         wrapTerminalPoolMigrationMessage, layoutTerminalPoolMigrationMessage);
}

bool appendTransport(const NativeSettingsText &layout, ScreenRows &rows, TransportKey key,
                     std::vector<TerminalMessageArgument> arguments = {}, Tone tone = Tone::Plain) {
    return appendMessage(layout, rows, TerminalPoolTransportMessageRequest{chinese, key, tone, std::move(arguments)},
                         wrapTerminalPoolTransportMessage, layoutTerminalPoolTransportMessage);
}

bool appendSession(const NativeSettingsText &layout, ScreenRows &rows, const PoolSecuritySettingsContext &context) {
    const auto now = poolTransportNowMs();
    const auto current = context.running ? currentPoolTransport(context.current, now) : StatsPoolTransport{};
    const auto &observation = current.observation;
    const auto tone = poolTransportTone(current, now);
    auto key = TransportKey::Unknown;
    std::vector<TerminalMessageArgument> arguments;
    if (current.mixed) {
        key = TransportKey::Mixed;
    } else {
        switch (observation.security) {
            case PoolTransportSecurity::Disconnected: key = TransportKey::Disconnected; break;
            case PoolTransportSecurity::Connecting: key = TransportKey::Connecting; break;
            case PoolTransportSecurity::VerifiedTls:
            case PoolTransportSecurity::Plaintext:
                key = observation.security == PoolTransportSecurity::VerifiedTls ?
                    TransportKey::VerifiedTls : TransportKey::Plaintext;
                arguments.push_back(invariant("port", std::to_string(observation.effectivePort), tone));
                break;
            default: break;
        }
    }
    if (!appendTransport(layout, rows, key, std::move(arguments), tone)) return false;
    if (observation.error != PoolTransportError::None &&
        !appendTransport(layout, rows, TransportKey::Error,
                         {invariant("code", poolTransportErrorName(observation.error), Tone::Amber)}, Tone::Amber))
        return false;

    auto policy = TransportKey::PolicyUnknown;
    switch (context.effective) {
        case PoolTransportPolicy::Plaintext: policy = TransportKey::PolicyPlaintext; break;
        case PoolTransportPolicy::StrictTls: policy = TransportKey::PolicyStrict; break;
        case PoolTransportPolicy::PreferTls: policy = TransportKey::PolicyPrefer; break;
        default: break;
    }
    if (!appendTransport(layout, rows, policy)) return false;
    if (context.frozenHost.empty()) return true;
    if (!i18n::validPoolTransportMessageArgument("host", context.frozenHost))
        return layout.append(rows, "首个用户矿池主机无法显示。");
    return appendTransport(layout, rows, TransportKey::Host, {invariant("host", context.frozenHost)});
}

bool appendLaunchConditions(const NativeSettingsText &layout, ScreenRows &rows,
                            const PoolSecurityPreferences &draft, const PoolSecuritySettingsContext &context) {
    const bool firstUserTls = !draft.users.empty() && draft.users.front().mode != PoolSecurityMode::Unchanged;
    const bool donationTls = draft.donation.mode != PoolSecurityMode::Unchanged;
    if (!layout.append(rows, "下次明确启动时会检查这些声明。仅首个用户矿池支持 TLS。")) return false;
    if (firstUserTls &&
        !layout.append(rows, "TLS 端点须匹配主配置中首个用户矿池的 DNS 主机。")) return false;
    if (draft.users.size() > 1 && std::any_of(draft.users.begin() + 1, draft.users.end(), [](const PoolSecurityRule &rule) {
            return rule.mode != PoolSecurityMode::Unchanged;
        }) && !layout.append(rows, "其余用户矿池的 TLS 声明会导致启动被拒绝。", Tone::Amber)) return false;
    if ((firstUserTls || donationTls) && !context.migrationRuntimeAvailable &&
        !layout.append(rows, "当前构建不支持矿池 TLS。按这些声明启动会被拒绝。", Tone::Amber)) return false;
    const auto approved = DonationTlsRoute::forQualifiedPeer(qualifiedDonationTlsPeer);
    if (context.migrationDonationEnabled && firstUserTls) {
        if (approved)
            return layout.append(rows, "捐赠已启用。须另有匹配合格固定端点的严格 TLS 声明，或关闭捐赠并清除捐赠 TLS 声明。",
                                 Tone::Amber);
        auto warning = std::string("捐赠已启用。当前构建没有合格的捐赠 TLS 端点。用户矿池 TLS 要求关闭捐赠");
        if (donationTls) warning += "并清除捐赠 TLS 声明";
        return layout.append(rows, std::move(warning) + "。", Tone::Amber);
    }
    if (donationTls && !approved)
        return layout.append(rows, "当前构建没有合格的捐赠 TLS 端点。捐赠 TLS 声明会导致启动被拒绝。", Tone::Amber);
    if (donationTls && !context.migrationDonationEnabled)
        return layout.append(rows, "主配置已关闭捐赠。按捐赠 TLS 声明启动会被拒绝。", Tone::Amber);
    return true;
}

std::string valueText(ValueKey key) {
    return std::string(i18n::poolValueMessage(chinese, key).text);
}

std::string saveStatus(PreferenceSaveNotice status, bool compact) {
    switch (status) {
        case PreferenceSaveNotice::NotAdmitted:
            return compact ? "保存未受理。" : "矿池设置保存未受理。草稿保留。";
        case PreferenceSaveNotice::Rejected:
            return compact ? "保存被拒绝。" : "矿池设置保存被拒绝。草稿保留，请重新打开后再保存。";
        case PreferenceSaveNotice::Unconfirmed:
            return compact ? "保存未确认。" : "矿池设置的保存结果未确认。请检查后再操作。";
        default:
            return {};
    }
}

std::string validationStatus(PoolSecurityRuleError error, bool compact) {
    switch (error) {
        case PoolSecurityRuleError::InvalidMode:
            return compact ? "模式无效。" : "请选择 unchanged、strict_tls 或 prefer_tls。";
        case PoolSecurityRuleError::InvalidTls:
            return compact ? "TLS URL 无效。" :
                "TLS URL 须使用规范格式 stratum+ssl://DNS:PORT。请填写明确的 DNS 主机名和端口。";
        case PoolSecurityRuleError::TlsRequired:
            return compact ? "请填写 TLS URL。" : "该模式需要明确的 TLS URL。请填写主机名和端口。";
        case PoolSecurityRuleError::InvalidPlaintext:
            return compact ? "TCP URL 无效。" :
                "TCP URL 须使用规范格式 stratum+tcp://DNS:PORT。请填写明确的 DNS 主机名和端口。";
        case PoolSecurityRuleError::InvalidConsent:
            return compact ? "明文许可无效。" : "明文许可需要 prefer_tls 模式及单独配置的 TCP URL。";
        case PoolSecurityRuleError::None:
            return {};
    }
    return {};
}

std::string frame(const ScreenRows &header, const ScreenRows &body, const ScreenRows &status,
                  const ScreenRows &footer, std::size_t first, std::size_t budget) {
    std::string result;
    for (const auto &line : header) result += line + '\n';
    for (auto i = first; i < body.size() && i - first < budget; ++i) result += body[i] + '\n';
    for (const auto &line : status) result += line + '\n';
    for (const auto &line : footer) result += line + '\n';
    return result;
}

} // namespace

std::optional<std::string> PoolSecuritySettingsPanel::renderNative(int columns, int rows, ColorLevel color,
                                                                   const LanguagePreferences &preferences) const {
    const auto previousMigration = nativeMigrationViewport_;
    clearNativeViewport();
    if (rows == 1) return std::nullopt;
    const NativeSettingsText layout(preferences, columns, color);
    const auto limit = rows > 0 ? static_cast<std::size_t>(rows - 1) : std::size_t(1024);
    ScreenRows header, body, footer, status;
    if (columns < 20) {
        if (!layout.append(header, "终端宽度不足。", Tone::Canary) ||
            !layout.append(header, "请增宽终端。")) return std::nullopt;
        if (header.size() > limit) header.resize(limit);
        return frame(header, {}, {}, {}, 0, 0);
    }
    const bool editing = page == PoolSecuritySettingsPage::Edit;
    const bool reviewing = page == PoolSecuritySettingsPage::Review;
    const bool reviewingMigration = reviewing && migrationDraft();
    const bool browsing = page == PoolSecuritySettingsPage::Browse;
    if (rows > 0 && rows < 12) {
        if (!appendPanel(layout, header, PanelKey::ShortTitle, Tone::Canary) ||
            !appendPanel(layout, header, PanelKey::ShortResize) ||
            !appendControls(layout, footer, editing ? Controls{{"[Esc]", "取消"}, {"[Ctrl+C]", "停止"}} :
                                                     Controls{{"[Esc]", "返回"}, {"[Q]", "停止"}}))
            return std::nullopt;
        if (footer.size() > limit) footer.erase(footer.begin(), footer.end() - limit);
        if (header.size() + footer.size() > limit) header.resize(limit - footer.size());
        return frame(header, {}, {}, footer, 0, 0);
    }

    const auto &fields = i18n::poolFieldKeys();
    if (field >= fields.size() || (browsing && !donation && slot >= draft.users.size())) return std::nullopt;
    auto title = std::string(i18n::poolPanelMessage(chinese, PanelKey::Title).text);
    if (dirty()) title += i18n::poolPanelMessage(chinese, PanelKey::UnsavedSuffix).text;
    if (!layout.append(header, std::move(title), Tone::Canary)) return std::nullopt;

    std::size_t focus = 0, focusEnd = 0;
    if (editing) {
        if (field == 4) {
            if (!appendPanel(layout, header, PanelKey::PlaintextRisk, Tone::Amber) ||
                !appendPanel(layout, header, PanelKey::LoginExposed, Tone::Amber) ||
                !layout.appendControls(header, {{"ALLOW PLAINTEXT", "须照录"}})) return std::nullopt;
        } else if (field == 6) {
            if (!appendPanel(layout, header, PanelKey::RemoveOnly) ||
                !layout.appendControls(header, {{"REMOVE POOL", "须照录"}})) return std::nullopt;
        } else {
            const auto *scheme = field == 2 ? "stratum+ssl://" : "stratum+tcp://";
            TerminalMessageRows label;
            if (!wrapTerminalPoolFieldMessage({chinese, fields[field], Tone::Canary}, layout.policy(), 128, &label))
                return std::nullopt;
            layout.appendMessage(header, label);
            if (!appendPanel(layout, header, PanelKey::ExplicitDns) ||
                !layout.appendControls(header, {{scheme, "DNS 和端口"}})) return std::nullopt;
        }
        if (!appendPanel(layout, header, PanelKey::EditorKeys) ||
            !appendValue(layout, body, ValueKey::EditInput, {invariant("input", input)}) ||
            !appendControls(layout, footer, {{"[Enter]", "暂存"}, {"[Esc]", "取消"}, {"[Ctrl+C]", "停止"}}))
            return std::nullopt;
        // The help text can grow to several physical rows. Keep the confirmation token and editor
        // reachable on a 12-row terminal even when the full description requires more space.
        if (header.size() + footer.size() + 3 > limit) {
            header.clear();
            if (field == 4) {
                if (!layout.append(header, "明文会暴露登录信息和证明。", Tone::Amber) ||
                    !layout.appendControls(header, {{"ALLOW PLAINTEXT", ""}})) return std::nullopt;
            } else if (field == 6) {
                if (!layout.append(header, "移除所选用户矿池。") ||
                    !layout.appendControls(header, {{"REMOVE POOL", ""}})) return std::nullopt;
            } else if (!layout.appendControls(header, {{field == 2 ? "stratum+ssl://" : "stratum+tcp://", "DNS 及端口"}})) {
                return std::nullopt;
            }
        }
    } else if (page == PoolSecuritySettingsPage::Leave) {
        if (!appendPanel(layout, body, PanelKey::LeaveTitle, Tone::Canary) ||
            !appendControls(layout, footer, {{"[Enter]", "审阅"}, {"[D]", "丢弃"}, {"[Esc]", "继续"}, {"[Q]", "停止"}}))
            return std::nullopt;
    } else if (reviewing) {
        const bool narrowReview = columns < 38;
        if (!(narrowReview ? layout.append(header, "审阅矿池 TLS 声明", Tone::Canary) :
            appendPanel(layout, header, PanelKey::ReviewHeading, Tone::Canary))) return std::nullopt;
        if (reviewingMigration) {
            if (!appendMigration(layout, body, MigrationKey::Heading, {}, Tone::Canary) ||
                !appendMigration(layout, body, MigrationKey::Source,
                                 {invariant("endpoint", poolTlsMigrationSource(context.migrationCandidate))}) ||
                !appendMigration(layout, body, MigrationKey::Target,
                                 {invariant("endpoint", poolTlsMigrationTarget(context.migrationCandidate))}) ||
                !appendMigration(layout, body, MigrationKey::Fallback) ||
                !appendMigration(layout, body, MigrationKey::Preserved) ||
                !appendLaunchConditions(layout, body, draft, context)) return std::nullopt;
        }
        if (!appendSession(layout, body, context) ||
            (!reviewingMigration && !appendLaunchConditions(layout, body, draft, context)) ||
            !appendPanel(layout, body, PanelKey::NoDowngrade) ||
            !appendPanel(layout, body, PanelKey::PlaintextExposure, Tone::Amber)) return std::nullopt;
        if (active.users.size() > draft.users.size() &&
            !layout.append(body, "移除槽位后，其后的用户矿池按顺序前移。")) return std::nullopt;
        for (std::size_t i = 0; i < std::max(active.users.size(), draft.users.size()); ++i) {
            if (!appendValue(layout, body, ValueKey::UserPool,
                             {invariant("slot", std::to_string(i + 1), Tone::Canary)}, Tone::Canary) ||
                !(i < active.users.size() ? appendRule(layout, body, active.users[i], true) :
                    appendPanel(layout, body, PanelKey::BeforeAbsent)) ||
                !(i < draft.users.size() ? appendRule(layout, body, draft.users[i], false) :
                    appendPanel(layout, body, PanelKey::AfterRemoved))) return std::nullopt;
        }
        if (!appendPanel(layout, body, PanelKey::DonationIndependent, Tone::Canary) ||
            !appendRule(layout, body, active.donation, true) || !appendRule(layout, body, draft.donation, false) ||
            (narrowReview && !appendPanel(layout, body, PanelKey::ReviewHeading)) ||
            !appendPanel(layout, body, context.running ? PanelKey::CurrentUnchanged : PanelKey::NoSessionNetwork) ||
            !layout.append(body, "保存声明不代表端点已经验证。捐赠 TLS 需要独立的固定端点和严格 TLS 声明。") ||
            !appendPanel(layout, body, PanelKey::EndMarker)) return std::nullopt;
        if (reviewingMigration) {
            if (!appendControls(layout, footer, {{"[Up/Down]", "滚动"}, {"[PgUp/PgDn]", "翻页"},
                                                 {"[Esc]", "编辑"}, {"[Q]", "停止"}}) ||
                !layout.append(footer, "滚至末尾后保存。")) return std::nullopt;
        } else if (!appendControls(layout, footer, {{"[Up/Down]", "滚动"}, {"[PgUp/PgDn]", "翻页"}, {"[Enter]", "保存"},
                                                    {"[Esc]", "编辑"}, {"[Q]", "停止"}})) return std::nullopt;
    } else {
        if (!appendSession(layout, body, context)) return std::nullopt;
        const NativeSettingsText indented(preferences, columns - 2, color);
        const auto &rule = selected();
        for (unsigned i = 0; i < fields.size(); ++i) {
            const auto tone = i == field ? Tone::Canary : Tone::Plain;
            const bool literal = i == 1 || (i == 2 && !rule.tlsUrl.empty()) || (i == 3 && !rule.plaintextUrl.empty());
            auto label = human("field", std::string(i18n::poolFieldMessage(chinese, fields[i]).text),
                               i18n::poolFieldEnglish(fields[i]), tone);
            auto localized = valueText(ValueKey::Unset);
            if (i == 0) localized = donation ? valueText(ValueKey::Donation) : "用户矿池 " + std::to_string(slot + 1);
            if (i == 4) localized = valueText(rule.plaintextConsent ? ValueKey::ConsentEnabled : ValueKey::ConsentDisabled);
            if (i == 5) localized = valueText(ValueKey::AddAction);
            if (i == 6) localized = valueText(ValueKey::RemoveAction);
            auto entry = literal ? invariant("value", value(rule, i), tone) :
                human("value", std::move(localized), value(rule, i), tone);
            if (i == field) focus = body.size();
            if (!appendValue(indented, body, literal ? ValueKey::FieldValue : ValueKey::HumanFieldValue,
                             {std::move(label), std::move(entry)}, tone, i == field ? "> " : "  ")) return std::nullopt;
            if (i == field) focusEnd = body.size();
        }
        if (!layout.append(body, "启动时只允许回退到单独授权的同主机明文端点。捐赠设置单独审阅。") ||
            !appendControls(layout, footer, {{"[Tab]", "字段"}, {"[Enter]", "更改"}, {"[V]", "审阅"},
                                             {"[Esc]", "返回"}, {"[Q]", "停止"}, {"[PgUp/PgDn]", "查看"}}))
            return std::nullopt;
        if (canMigrateDeclaration() &&
            !appendControls(layout, footer, {{"[M]", "TLS 迁移审阅"}})) return std::nullopt;
    }

    const auto noticeText = [&](bool compact) {
        if (editing && unsupportedInput_)
            return std::string(compact ? "仅限可打印 ASCII。" : "输入仅支持可打印的 ASCII 字符。按 Esc 后重新输入。");
        auto text = saveStatus(saveNotice, compact);
        if (!text.empty()) return text;
        if (saveConfirmed)
            return std::string(compact ? "已保存矿池默认值。" : "已保存矿池默认值。启动时会检查声明。");
        if (conflictBaselineAccepted)
            return std::string(compact ? "已采用当前文件。" : "已采用当前文件继续编辑。此前的保存结果仍未确认。");
        return validationStatus(validationError, compact);
    };
    auto notice = noticeText(columns < 28);
    if (notice.empty() && !message.empty()) {
        for (std::size_t i = 0; i < i18n::poolNoticeMessageKeyCount && notice.empty(); ++i) {
            const auto key = static_cast<NoticeKey>(i);
            if (message == i18n::poolNoticeEnglish(key)) notice = i18n::poolNoticeMessage(chinese, key).text;
        }
        for (const auto key : {MigrationKey::NoCandidate, MigrationKey::DraftBlocked, MigrationKey::DeclarationBlocked})
            if (message == i18n::poolMigrationEnglish(key)) notice = i18n::poolMigrationMessage(chinese, key).text;
        if (notice.empty()) notice = "矿池设置状态待确认。请检查当前文件。";
    }
    if (!notice.empty() && !layout.append(status, std::move(notice))) return std::nullopt;
    if (header.size() + footer.size() >= limit) return std::nullopt;
    auto budget = limit - header.size() - footer.size();
    const auto wanted = browsing && !browseScroll ? std::min(focusEnd - focus, budget) : std::size_t(1);
    if (wanted + status.size() > budget) {
        status.clear();
        auto compact = noticeText(true);
        if (compact.empty()) compact = editing ? "输入无效。" : "请放大查看状态。";
        if (!layout.append(status, std::move(compact))) return std::nullopt;
    }
    if (status.size() >= budget) status.resize(budget - 1);
    budget -= status.size();

    std::size_t first = 0;
    if (reviewing) {
        if (reviewingMigration && nativeMigrationWidth_ != columns) {
            nativeMigrationWidth_ = columns;
            reviewOffset = 0;
        }
        const auto maximum = static_cast<unsigned>(body.size() > budget ? body.size() - budget : 0);
        reviewOffset = std::min(reviewOffset, maximum);
        first = reviewOffset;
        // The key handler uses this limit only after the terminal owner confirms the matching frame.
        reviewMaximum_ = reviewingMigration ? (std::min)(maximum, reviewOffset + static_cast<unsigned>(budget)) : maximum;
        if (reviewingMigration) {
            const bool atEnd = reviewOffset == maximum;
            if (atEnd) {
                footer.pop_back();
                if (!appendControls(layout, footer, {{"[Enter]", "保存"}})) return std::nullopt;
            }
            const bool same = previousMigration.marker && previousMigration.columns == columns && previousMigration.rows == rows &&
                previousMigration.first == reviewOffset && previousMigration.through == reviewMaximum_ &&
                previousMigration.atEnd == atEnd;
            // Coalescing repeated copies of the same viewport must not invalidate their receipt.
            if (!same && nextMigrationMarker_ == UINT64_MAX) return std::nullopt;
            const auto marker = same ? previousMigration.marker : ++nextMigrationMarker_;
            nativeMigrationViewport_ = {marker, columns, rows, reviewOffset, reviewMaximum_, atEnd};
        }
    } else if (browsing) {
        browseMaximum_ = static_cast<unsigned>(body.size() > budget ? body.size() - budget : 0);
        browseOffset = std::min(browseOffset, browseMaximum_);
        if (browseScroll) first = browseOffset;
        else if (focusEnd > budget) {
            first = std::min(focus, static_cast<std::size_t>(browseMaximum_));
            if (focusEnd - focus > budget && budget > 1) {
                if (!layout.append(status, "完整网址见审阅。")) return std::nullopt;
                --budget;
            }
        }
    } else if (editing && body.size() > budget) {
        if (budget > 1) {
            if (!layout.append(status, "仅显示输入末尾。")) return std::nullopt;
            --budget;
        }
        first = body.size() - budget;
    }
    if (reviewing || browsing) nativeViewportPage_ = page;
    return frame(header, body, status, footer, first, budget);
}

} // namespace om
