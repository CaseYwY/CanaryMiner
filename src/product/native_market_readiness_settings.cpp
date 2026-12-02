#include "market_readiness_settings.h"

#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
#include "native_settings_text.h"
#include "terminal_message_internal.h"

#include <algorithm>

namespace om {
namespace {

using Key = i18n::MarketReadinessMessageKey;
using Lines = std::vector<std::string>;
using Tokens = std::initializer_list<std::pair<std::string_view, std::string_view>>;
constexpr char language[] = "zh-Hans";

TerminalMessageArgument exact(std::string_view name, std::string_view value) {
    return {std::string(name), {{std::string(value), {}, true}, Tone::Plain}};
}

bool appendMessage(const NativeSettingsText &text, Lines &lines, Key key, TerminalMessageRequest request,
                   i18n::LocalizedMessage source) {
    request.language = language;
    const auto translated = i18n::marketReadinessMessage(language, key);
    const terminal_message_detail::Templates templates{translated, source, translated.review};
    TerminalMessageRows wrapped;
    if (!terminal_message_detail::wrapTemplate(request, templates, text.policy(), 128, &wrapped) ||
        wrapped.metadata.renderedLanguage != language) return false;
    text.appendMessage(lines, wrapped);
    return true;
}

bool appendLiteral(const NativeSettingsText &text, Lines &lines, Key key, Tone tone = Tone::Plain) {
    TerminalMessageRequest request;
    request.literalTone = tone;
    return appendMessage(text, lines, key, std::move(request), i18n::marketReadinessMessage("en", key));
}

bool appendFlags(const NativeSettingsText &text, Lines &lines, Key key, Tokens tokens) {
    TerminalMessageRequest request;
    auto source = i18n::marketReadinessMessage("en", key);
    std::string sourceTemplate(source.text);
    for (const auto &[name, token] : tokens) {
        const auto at = sourceTemplate.find(token);
        if (at == std::string::npos) return false;
        sourceTemplate.replace(at, token.size(), "{" + std::string(name) + "}");
        request.arguments.push_back(exact(name, token));
    }
    // Check the translation against the existing launch contract and wrap each flag as an atomic value.
    source.text = sourceTemplate;
    return appendMessage(text, lines, key, std::move(request), source);
}

bool appendLaunch(const NativeSettingsText &text, Lines &lines, Key key) {
    switch (key) {
        case Key::LatestFlags:
            return appendFlags(text, lines, key, {{"tickers", "--allow-public-tickers"},
                                                 {"trades", "--allow-public-trades"}});
        case Key::HourFlags:
            return appendFlags(text, lines, key, {{"hour_only", "--allow-public-hour-only"},
                                                 {"candles", "--allow-public-candles"}});
        case Key::FallbackFlags:
            return appendFlags(text, lines, key, {{"fallback", "--kraken-fallback"}});
        case Key::SubsidyFlags:
            return appendFlags(text, lines, key, {{"reward", "--allow-public-reward"}});
        default:
            return false;
    }
}

std::string frame(const Lines &header, const Lines &body, const Lines &footer,
                  std::size_t first, std::size_t count) {
    std::string result;
    for (const auto &line : header) result += line + '\n';
    for (std::size_t i = first; i < body.size() && i - first < count; ++i) result += body[i] + '\n';
    for (const auto &line : footer) result += line + '\n';
    return result;
}

} // namespace

std::optional<std::string> MarketReadinessSettings::renderNative(int columns, int rows, ColorLevel color,
                                                                 const LanguagePreferences &preferences) const {
    nativeMaximum_ = 0;
    nativePageStep_ = 1;
    if (columns < 4 || rows == 1 || !canRenderChineseSettings(preferences)) return std::nullopt;

    const auto limit = rows > 0 ? static_cast<std::size_t>((std::min)(rows - 1, 128)) : std::size_t{128};
    const NativeSettingsText text(preferences, (std::min)(columns, 320), color);
    Lines header, body, footer;
    TerminalMessageRequest title;
    title.literalTone = Tone::Canary;
    title.arguments = {exact("page", std::to_string(selected_ + 1)), exact("total", std::to_string(feeds_.size()))};
    if (!appendMessage(text, header, Key::Title, std::move(title), i18n::marketReadinessMessage("en", Key::Title)))
        return std::nullopt;

    if (columns < 30 || (rows > 0 && rows < 12)) {
        nativeOffset_ = 0;
        if (!appendLiteral(text, body, Key::Resize, Tone::Amber) || !appendLiteral(text, footer, Key::Back))
            return std::nullopt;
        if (footer.size() > 1) {
            footer.clear();
            if (!text.append(footer, text.policy().columns >= 9 ? "[Esc] [Q]" : "[Q]")) return std::nullopt;
        }
        if (footer.size() + body.size() > limit) body.clear();
        if (footer.size() + body.size() + header.size() > limit) header.clear();
        return frame(header, body, footer, 0, body.size());
    }

    const auto &feed = feeds_[selected_];
    const auto role = i18n::marketReadinessMessage(language, feed.role);
    if (role.locale != language || !text.append(header, {
        TerminalSegment({i18n::marketReadinessEnglish(feed.pair), {}, true}),
        TerminalSegment({" | " + std::string(role.text), {}, false, TerminalTextAtom::None,
                         TerminalTextRecovery::UnicodeOnly})
    }) || !appendLiteral(text, body, feed.timing) || !appendLaunch(text, body, feed.flags) ||
        !appendLiteral(text, body, httpsAvailable_ ? Key::BuildOn : Key::BuildOff) ||
        (cliNoMarket_ && !appendFlags(text, body, Key::CliBlocked, {{"no_market", "--no-market"}})) ||
        !appendLiteral(text, body, Key::Approval, Tone::Amber) ||
        !appendLiteral(text, body, Key::Credit, Tone::Amber) ||
        !text.appendControls(footer, {{u8"[Tab/\u2190/\u2192]", u8"\u5207\u6362"},
                                      {"[Esc]", u8"\u8fd4\u56de"}, {"[Q]", u8"\u505c\u6b62"}}))
        return std::nullopt;

    if (header.size() + footer.size() >= limit) return std::nullopt;
    if (body.size() > limit - header.size() - footer.size() &&
        !text.appendControls(footer, {{"[PgUp/PgDn]", u8"\u6eda\u52a8"}})) return std::nullopt;
    if (header.size() + footer.size() >= limit) return std::nullopt;
    const auto budget = limit - header.size() - footer.size();
    nativeMaximum_ = body.size() > budget ? body.size() - budget : 0;
    nativePageStep_ = (std::max)(std::size_t{1}, budget - 1);
    nativeOffset_ = (std::min)(nativeOffset_, nativeMaximum_);
    return frame(header, body, footer, nativeOffset_, budget);
}

} // namespace om
#endif
