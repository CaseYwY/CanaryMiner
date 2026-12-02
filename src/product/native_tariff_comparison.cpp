#include "tariff_comparison_settings.h"

#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
#include "electricity_status_source.h"
#include "native_settings_text.h"
#include "terminal_message_internal.h"

#include <algorithm>

namespace om {
namespace {

using Key = i18n::TariffComparisonMessageKey;
using Lines = std::vector<std::string>;
constexpr char kLanguage[] = "zh-Hans";

std::string_view statusText(ElectricityStatus status) {
    if (const auto key = electricityStatusSourceKey(status))
        return i18n::electricityStatusMessage(kLanguage, *key).text;

    using Status = ElectricityStatus;
    switch (status) {
        case Status::MeterBoundary: return u8"表计在电量费率切换时缺少读数";
        case Status::TierRegisterBoundary: return u8"表计在分档累计量的边界处缺少读数";
        case Status::MeterRoundingBoundary: return u8"表计舍入要求读数与周期边界均对齐 UTC 半小时";
        case Status::SeasonalDayBoundary: return u8"季节额度要求完整、连续的费率日";
        case Status::DemandWindowBoundary: return u8"需量费要求完整且对齐的计量窗口，窗口内表计增量须非零";
        case Status::DemandHistoryNotYetKnown: return u8"需量历史超出决策时点";
        case Status::DemandApparentEvidence: return u8"视在需量需要整表 VA、允许的功率因数或配对的 kWh/kVAh 读数";
        case Status::ExportEvidenceMissing: return u8"外送结算需要带符号的整表功率或进出口累计电量的两套读数";
        case Status::ExportRateBoundary: return u8"外送表计在外送费率切换时缺少读数";
        case Status::TaxPeriodBoundary: return u8"一个已申报的税期须覆盖整个供电周期";
        case Status::TaxScheduleBoundary: return u8"已申报的税期须无间断地覆盖整个供电周期";
        case Status::TaxMeterBoundary: return u8"有非零表计增量的计量区间跨过税期边界";
        default: return i18n::electricityStatusMessage(kLanguage, i18n::ElectricityStatusMessageKey::Unknown).text;
    }
}

bool appendComparison(const NativeSettingsText &text, Lines &lines, Key key, TerminalMessageRequest request = {},
                      std::optional<bool> focus = {}) {
    request.language = kLanguage;
    const auto message = i18n::tariffComparisonMessage(kLanguage, key);
    auto english = i18n::tariffComparisonMessage("en", key);
    std::string nativeSource;
    constexpr std::string_view legacyMoney = "{amount} {currency}";
    // The native template validator needs the same atomic money argument as the translated row.
    if (const auto at = english.text.find(legacyMoney); at != std::string_view::npos) {
        nativeSource.assign(english.text);
        nativeSource.replace(at, legacyMoney.size(), "{money}");
        english.text = nativeSource;
    }
    const terminal_message_detail::Templates templates{message, english, message.review};
    auto policy = text.policy();
    if (focus) policy.columns -= 2;
    TerminalMessageRows wrapped;
    if (!terminal_message_detail::wrapTemplate(request, templates, policy, 128, &wrapped) ||
        wrapped.metadata.renderedLanguage != kLanguage) return false;
    const std::string_view marker = focus ? (*focus ? "> " : "  ") : "";
    text.appendMessage(lines, wrapped, marker, request.literalTone);
    return true;
}

bool appendLiteral(const NativeSettingsText &text, Lines &lines, Key key, Tone tone = Tone::Plain) {
    TerminalMessageRequest request;
    request.literalTone = tone;
    return appendComparison(text, lines, key, std::move(request));
}

std::string frame(const Lines &header, const Lines &body, const Lines &footer,
                  std::size_t first, std::size_t count) {
    std::string out;
    for (const auto &line : header) out += line + '\n';
    for (std::size_t i = first; i < body.size() && i - first < count; ++i) out += body[i] + '\n';
    for (const auto &line : footer) out += line + '\n';
    return out;
}

std::optional<std::string> renderShort(const NativeSettingsText &text, std::size_t limit) {
    Lines header, resize, footer;
    if (!appendLiteral(text, header, Key::ShortTitle, Tone::Canary) ||
        !appendLiteral(text, resize, Key::Resize, Tone::Amber) ||
        !appendLiteral(text, footer, Key::Back)) return std::nullopt;
    if (footer.size() > 1) {
        footer.clear();
        if (!text.append(footer, text.policy().columns >= 9 ? "[Esc] [Q]" : "[Q]")) return std::nullopt;
    }
    if (footer.size() + resize.size() > limit) resize.clear();
    if (footer.size() + resize.size() + header.size() > limit) header.clear();
    return frame(header, resize, footer, 0, resize.size());
}

} // namespace

std::optional<std::string> TariffComparisonSettings::renderNative(int columns, int terminalRows, ColorLevel color,
                                                                  const LanguagePreferences &preferences) const {
    nativeGeometryUsable_ = false;
    nativeMaximum_ = 0;
    nativePageStep_ = 1;
    if (columns < 4 || terminalRows == 1 || !canRenderChineseSettings(preferences)) return std::nullopt;

    const std::size_t limit = terminalRows > 0 ? (std::min)(128, terminalRows - 1) : 128;
    const NativeSettingsText text(preferences, (std::min)(columns, 320), color);
    if (columns < 60 || (terminalRows > 0 && terminalRows < 12)) return renderShort(text, limit);

    Lines header, body, footer;
    if (!appendLiteral(text, header, Key::Title, Tone::Canary) ||
        !appendLiteral(text, footer, declaration_ ? Key::Footer : Key::Back)) return std::nullopt;
    for (const auto &row : rows()) {
        TerminalMessageRequest request;
        if (row.focus && *row.focus) request.literalTone = Tone::Canary;
        std::string_view amount, currency;
        for (const auto &[name, value] : row.arguments) {
            if (name == "amount") amount = value;
            else if (name == "currency") currency = value;
            else request.arguments.push_back({name, {{value, {}, true}, request.literalTone}});
        }
        if (!amount.empty() && !currency.empty()) {
            std::string money(amount);
            money += ' ';
            money += currency;
            request.arguments.push_back({"money", {{std::move(money), {}, true}, request.literalTone}});
        }
        if (row.status) {
            request.literalTone = Tone::Amber;
            const auto label = std::string(statusText(*row.status));
            request.arguments.push_back({"status", {{label, {}, false, TerminalTextAtom::None,
                                                     TerminalTextRecovery::UnicodeOnly}, Tone::Amber}});
        }
        if (!appendComparison(text, body, row.key, std::move(request), row.focus)) return std::nullopt;
        if (row.dailyFee && !text.append(body, std::string(i18n::tariffMonthlyChinese(i18n::TariffMonthlyMessageKey::FeeLabel))))
            return std::nullopt;
    }

    if (header.size() + body.size() + footer.size() > limit &&
        !text.appendControls(footer, {{"[PgUp/PgDn]", u8"翻页"}})) return std::nullopt;
    if (header.size() + footer.size() >= limit) return std::nullopt;
    const auto available = limit - header.size() - footer.size();
    nativeMaximum_ = body.size() > available ? body.size() - available : 0;
    nativeOffset_ = (std::min)(nativeOffset_, nativeMaximum_);
    nativePageStep_ = available;
    nativeGeometryUsable_ = declaration_.has_value();
    return frame(header, body, footer, nativeOffset_, available);
}

} // namespace om
#endif
