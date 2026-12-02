// Messages for the whole-meter comparison.
#pragma once
#include "localization.h"

namespace om { namespace i18n {
enum class TariffComparisonMessageKey {
    Hint, ShortTitle, Resize, Back, Title, NeedDeclaration, Span, Instruction, WithoutWatts, WithWatts,
    Footer, NeedWatts, Clock, Pending, Failed, ModelStatus, DisplayRange, WithoutCharge, WithCharge, Difference,
    RetryAfterCancel, Cycles, EndUnavailable, CycleStatus, ChargedDay,
    WithoutApparent, WithApparent, ApparentInput, ApparentFactorInput, NeedApparent, NeedApparentFactor,
    WithoutNetWatts, WithNetWatts, NetInstruction, NetCycles, NeedNetWatts, WithoutNetCharge, WithNetCharge,
    WithoutCreditCharge, WithCreditCharge, IndependentDemand, IndependentDemandCycles,
    WithoutSignedWatts, WithSignedWatts
};

inline LocalizedMessage tariffComparisonMessage(std::string_view locale, TariffComparisonMessageKey key) {
    static constexpr std::string_view messages[] = {
        "[P] Compare whole-meter", "Whole-meter comparison", "Resize to 60 x 12", "[Esc] Back [Q] Stop",
        "Whole-meter comparison | HYPOTHETICAL", "Save a valid combined tariff and opening first.",
        "Saved opening | UTC ms {begin} to {end}", "Enter constant whole-meter import for that entire span.",
        "Without mining (W): {watts}", "With mining (W):    {watts}", "[Tab] Field [Enter] Compare [Esc] Back [Q] Stop",
        "Enter both watt values as nonnegative decimals.", "Comparison unavailable at the current local time.",
        "Calculating the saved scenario...", "Comparison unavailable.", "Comparison unavailable: {status}",
        "Comparison unavailable: display range exceeded.",
        "Remaining without mining: {amount} {currency}", "Remaining with mining:    {amount} {currency}",
        "Difference (with - without): {amount} {currency}",
        "Previous comparison cancelled. Press Enter again to retry.",
        "[Left/Right] Cycles {count}/{max} | Constant watts",
        "UTC end unavailable for this span.",
        "Comparison unavailable in cycle {cycle}: {status}",
        "Cycle {cycle} starts within a charged tariff day.",
        "Without mining: {power}", "With mining:    {power}",
        "Enter whole-meter watts/VA for each scenario.",
        "Enter whole-meter watts/VA or watts@power_factor.",
        "Enter watts/VA for both scenarios. VA must be at least the watts.",
        "Enter watts/VA or watts@power_factor for both scenarios. The factor must be greater than 0 and up to 1.",
        "Without mining (net W): {watts}", "With mining (net W):    {watts}",
        "Net watts per scenario (+import, -export).",
        "[Left/Right] {count}/{max} | +import -export",
        "Enter signed net watts for each scenario (+import, -export).",
        "Net without mining: {amount} {currency}", "Net with mining:    {amount} {currency}",
        "Cash due without mining: {amount} {currency}", "Cash due with mining:    {amount} {currency}",
        "One supply period | Demand fees at month close",
        "[Left/Right] {count}/{max} | Demand fees at month close",
        "Without (+import/-export W): {watts}", "With (+import/-export W):    {watts}"
    };
    const auto index = static_cast<size_t>(key);
    if (index >= sizeof(messages) / sizeof(*messages)) return {};
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
    static constexpr std::string_view chinese[] = {
        u8"[P] \u6bd4\u8f83\u6574\u8868\u7535\u4ef7",
        u8"\u6574\u8868\u7535\u4ef7\u6bd4\u8f83",
        u8"\u8bf7\u8c03\u6574\u81f3\u81f3\u5c11 60 \u5217\u548c 12 \u884c\u3002",
        u8"[Esc] \u8fd4\u56de [Q] \u505c\u6b62",
        u8"\u6574\u8868\u7535\u4ef7\u6bd4\u8f83\uff5c\u5047\u8bbe\u60c5\u666f",
        u8"\u8bf7\u5148\u4fdd\u5b58\u6709\u6548\u7684\u7ec4\u5408\u7535\u4ef7\u53ca\u671f\u521d\u72b6\u6001\u3002",
        u8"\u5df2\u4fdd\u5b58\u671f\u521d\uff5cUTC \u6beb\u79d2 {begin} \u81f3 {end}",
        u8"\u8bf7\u8f93\u5165\u6b64\u65f6\u6bb5\u6052\u5b9a\u7684\u6574\u8868\u8fdb\u53e3\u529f\u7387\u3002",
        u8"\u4e0d\u6316\u77ff\uff08W\uff09\uff1a{watts}",
        u8"\u6316\u77ff\uff08W\uff09\uff1a{watts}",
        u8"[Tab] \u5207\u6362\u8f93\u5165 [Enter] \u6bd4\u8f83 [Esc] \u8fd4\u56de [Q] \u505c\u6b62",
        u8"\u8bf7\u8f93\u5165\u4e24\u4e2a\u975e\u8d1f\u74e6\u6570\u3002",
        u8"\u5f53\u524d\u672c\u5730\u65f6\u95f4\u65e0\u6cd5\u7528\u4e8e\u6bd4\u8f83\u3002",
        u8"\u6b63\u5728\u8ba1\u7b97\u5df2\u4fdd\u5b58\u7684\u60c5\u666f\u2026",
        u8"\u65e0\u6cd5\u6bd4\u8f83\u3002",
        u8"\u65e0\u6cd5\u6bd4\u8f83\uff1a{status}",
        u8"\u7ed3\u679c\u8d85\u51fa\u4e86\u53ef\u663e\u793a\u8303\u56f4\u3002",
        u8"\u4e0d\u6316\u77ff\u5269\u4f59\u7535\u8d39\uff1a{money}",
        u8"\u6316\u77ff\u5269\u4f59\u7535\u8d39\uff1a{money}",
        u8"\u5dee\u989d\uff08\u6316\u77ff \u2212 \u4e0d\u6316\u77ff\uff09\uff1a{money}",
        u8"\u4e0a\u6b21\u6bd4\u8f83\u5df2\u53d6\u6d88\u3002\u518d\u6309 Enter \u91cd\u8bd5\u3002",
        u8"[\u2190/\u2192] \u5468\u671f {count}/{max}\uff5c\u6052\u5b9a\u529f\u7387",
        u8"\u65e0\u6cd5\u786e\u5b9a\u6b64\u65f6\u6bb5\u7684 UTC \u7ed3\u675f\u65f6\u95f4\u3002",
        u8"\u7b2c {cycle} \u4e2a\u5468\u671f\u65e0\u6cd5\u6bd4\u8f83\uff1a{status}",
        u8"\u7b2c {cycle} \u4e2a\u5468\u671f\u4ece\u5df2\u6536\u53d6\u65e5\u8d39\u7684\u8d39\u7387\u65e5\u5185\u5f00\u59cb\u3002",
        u8"\u4e0d\u6316\u77ff\uff1a{power}",
        u8"\u6316\u77ff\uff1a{power}",
        u8"\u5206\u522b\u8f93\u5165\u4e24\u79cd\u60c5\u666f\u7684\u6574\u8868 W/VA\u3002",
        u8"\u8f93\u5165\u6574\u8868 W/VA \u6216 W@\u529f\u7387\u56e0\u6570\u3002",
        u8"\u8bf7\u8f93\u5165\u4e24\u4e2a\u60c5\u666f\u7684 W/VA\uff0c\u4e14 VA \u4e0d\u5f97\u5c0f\u4e8e W\u3002",
        u8"\u8bf7\u8f93\u5165\u4e24\u4e2a\u60c5\u666f\u7684 W/VA \u6216 W@\u529f\u7387\u56e0\u6570\u3002VA \u4e0d\u5f97\u5c0f\u4e8e W\uff0c\u529f\u7387\u56e0\u6570\u987b\u5927\u4e8e 0 \u4e14\u4e0d\u8d85\u8fc7 1\u3002",
        u8"\u4e0d\u6316\u77ff\uff08\u51c0 W\uff09\uff1a{watts}",
        u8"\u6316\u77ff\uff08\u51c0 W\uff09\uff1a{watts}",
        u8"\u5206\u522b\u8f93\u5165\u51c0\u529f\u7387\uff08\u6b63\u503c\u8fdb\u53e3\uff0c\u8d1f\u503c\u51fa\u53e3\uff09\u3002",
        u8"[\u2190/\u2192] \u5468\u671f {count}/{max}\uff5c\u6b63\u503c\u8fdb\u53e3\u3001\u8d1f\u503c\u51fa\u53e3",
        u8"\u8bf7\u8f93\u5165\u4e24\u4e2a\u5e26\u7b26\u53f7\u7684\u51c0\u529f\u7387\uff08\u6b63\u503c\u8fdb\u53e3\uff0c\u8d1f\u503c\u51fa\u53e3\uff09\u3002",
        u8"\u4e0d\u6316\u77ff\u51c0\u989d\uff1a{money}",
        u8"\u6316\u77ff\u51c0\u989d\uff1a{money}",
        u8"\u4e0d\u6316\u77ff\u5e94\u4ed8\u91d1\u989d\uff1a{money}",
        u8"\u6316\u77ff\u5e94\u4ed8\u91d1\u989d\uff1a{money}",
        u8"\u4e00\u4e2a\u4f9b\u7535\u5468\u671f\uff5c\u6708\u7ed3\u65f6\u8ba1\u6536\u9700\u91cf\u8d39",
        u8"[\u2190/\u2192] \u5468\u671f {count}/{max}\uff5c\u6708\u7ed3\u65f6\u8ba1\u6536\u9700\u91cf\u8d39",
        u8"\u4e0d\u6316\u77ff\uff08\u6b63\u8fdb\u53e3\uff0f\u8d1f\u51fa\u53e3 W\uff09\uff1a{watts}",
        u8"\u6316\u77ff\uff08\u6b63\u8fdb\u53e3\uff0f\u8d1f\u51fa\u53e3 W\uff09\uff1a{watts}",
    };
    static_assert(sizeof(chinese) == sizeof(messages));
    if (locale == "zh-Hans") return {chinese[index], "zh-Hans", ReviewStatus::MachineAssisted, false, false};
#endif
    return {messages[index], "en", ReviewStatus::Source, locale != "en", false};
}

inline std::string tariffComparisonEnglish(TariffComparisonMessageKey key, const MessageArguments &args = {}) {
    std::string result;
    formatMessageTemplate(tariffComparisonMessage("en", key).text, args, &result);
    return result;
}
} }  // namespace om::i18n
