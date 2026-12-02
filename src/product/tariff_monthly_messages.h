// Source messages for the monthly billing-cycle editor.
#pragma once
#include "localization.h"

namespace om { namespace i18n {
enum class TariffMonthlyMessageKey { Toggle, Derive, Enabled, Day, RetainAmounts, Derived, Review,
    FeeToggle, FeeReview, FeeLabel, FeeOpeningRequired, ProratedExclusions,
    AnnualToggle, AnnualEnabled, AnnualChanged, AnnualMonth, AnnualReview,
    BimonthlyToggle, BimonthlyEnabled, BimonthlyChanged, BimonthlyMonth, BimonthlyReview, MonthlyAmount,
    SeasonalToggle, SeasonalEnabled, SeasonalReview, SeasonalConflict, SeasonalOpening, SeasonalBand,
    SeasonalOpeningPoint, Count };

inline LocalizedMessage tariffMonthlyMessage(std::string_view locale,TariffMonthlyMessageKey key) {
    static constexpr std::array<std::string_view,static_cast<size_t>(TariffMonthlyMessageKey::Count)> messages = {{
        "[M] Cycle policy", "[G] Derive cycle",
        "Enter the reset day and check the reset clock. Use G to derive dates.",
        "Day 1-31 at 00:00. Short months use their last day.",
        "Clear both opening amounts before changing the cycle start.",
        "Draft cycle dates derived. Review before saving.",
        "Monthly reset at 00:00 in the declared reset clock. Draft dates only.",
        "[F] Daily fee rule",
        "Daily fees use the civil-midnight rate, split by minutes in each billing cycle.",
        "fees prorated",
        "Re-enter the accrued subtotal using the selected daily fee rule.",
        "EXCLUDES demand/export/prepaid/independent resets/other proration/ordered taxes/unsupported rounding.",
        "[Y] Annual reset",
        "Enter the annual month and day. Derive dates with G and re-enter both opening amounts.",
        "Annual policy removed. Review the cycle dates and re-enter both opening amounts.",
        "Month 1-12 in the declared reset clock.",
        "Annual reset at the selected date in the declared reset clock. Usage carries across months.",
        "[B] Two-month reset",
        "Enter the start month and reset day. Use G to derive dates and re-enter both opening amounts.",
        "Two-month policy removed. Review the dates, tariff amounts and opening.",
        "Enter 1 for odd start months or 2 for even start months.",
        "Two-month bill uses twice the monthly charge at the cycle's monthly-average usage.",
        "Enter the monthly value for this two-month rule.",
        "[A] Seasonal allowance",
        "Enter the publication time and add seasonal start dates in calendar order.",
        "The allowance sums each tariff day's quota for the full cycle. Clear both band bounds. Use new plan and opening keys when changing a saved rule.",
        "Choose either the two-month rule or seasonal allowance.",
        "The allowance changed. Re-enter the accrued subtotal.",
        "Clear both bounds. The first band's limit comes from the seasonal allowance.",
        "The opening changed. Re-enter the import and accrued subtotal."
    }};
    const auto index=static_cast<size_t>(key);
    if(index>=messages.size())return {};
    return {messages[index],"en",ReviewStatus::Source,locale!="en",false};
}

#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
inline std::string_view tariffMonthlyChinese(TariffMonthlyMessageKey key) {
    static constexpr std::array<std::string_view,static_cast<size_t>(TariffMonthlyMessageKey::Count)> chinese = {{
        u8"[M] \u6708\u5ea6\u91cd\u7f6e", u8"[G] \u63a8\u7b97\u5468\u671f",
        u8"\u586b\u5199\u91cd\u7f6e\u65e5\u5e76\u68c0\u67e5\u91cd\u7f6e\u65f6\u949f\u3002\u6309 G \u63a8\u7b97\u65e5\u671f\u3002",
        u8"\u91cd\u7f6e\u65e5\u4e3a 1 \u5230 31 \u65e5\u7684 00:00\u3002\u8f83\u77ed\u6708\u4efd\u4f7f\u7528\u5f53\u6708\u6700\u540e\u4e00\u5929\u3002",
        u8"\u66f4\u6539\u5468\u671f\u8d77\u70b9\u524d\uff0c\u8bf7\u6e05\u7a7a\u4e24\u9879\u671f\u521d\u91d1\u989d\u3002",
        u8"\u5df2\u63a8\u7b97\u8349\u7a3f\u5468\u671f\u65e5\u671f\u3002\u8bf7\u5728\u4fdd\u5b58\u524d\u5ba1\u9605\u3002",
        u8"\u6309\u58f0\u660e\u7684\u91cd\u7f6e\u65f6\u949f\u5728 00:00 \u8fdb\u884c\u6708\u5ea6\u91cd\u7f6e\u3002\u65e5\u671f\u4ec5\u4f9b\u8349\u7a3f\u4f7f\u7528\u3002",
        u8"[F] \u65e5\u8d39\u5206\u644a",
        u8"\u6309\u5f53\u5730\u5348\u591c\u8d39\u7387\u8ba1\u7b97\u65e5\u8d39\uff0c\u5e76\u6309\u5404\u8d26\u5355\u5468\u671f\u6240\u5360\u7684\u5206\u949f\u6570\u5206\u644a\u3002",
        u8"\u65e5\u8d39\u5df2\u5206\u644a",
        u8"\u8bf7\u6309\u9009\u5b9a\u7684\u65e5\u8d39\u89c4\u5219\u91cd\u65b0\u586b\u5199\u7d2f\u8ba1\u5c0f\u8ba1\u3002",
        u8"\u6392\u9664\u9700\u91cf\u3001\u5916\u9001\u3001\u9884\u4ed8\u3001\u72ec\u7acb\u91cd\u7f6e\u3001\u5176\u4ed6\u6309\u6bd4\u4f8b\u89c4\u5219\u3001\u987a\u5e8f\u7a0e\u9879\u53ca\u4e0d\u652f\u6301\u7684\u820d\u5165\u89c4\u5219\u3002",
        u8"[Y] \u5e74\u5ea6\u91cd\u7f6e",
        u8"\u586b\u5199\u5e74\u5ea6\u91cd\u7f6e\u7684\u6708\u4efd\u548c\u65e5\u671f\u3002\u6309 G \u63a8\u7b97\u65e5\u671f\uff0c\u518d\u586b\u5199\u4e24\u9879\u671f\u521d\u91d1\u989d\u3002",
        u8"\u5df2\u79fb\u9664\u5e74\u5ea6\u89c4\u5219\u3002\u8bf7\u6838\u5bf9\u5468\u671f\u65e5\u671f\u5e76\u91cd\u65b0\u586b\u5199\u4e24\u9879\u671f\u521d\u91d1\u989d\u3002",
        u8"\u6309\u58f0\u660e\u7684\u91cd\u7f6e\u65f6\u949f\u586b\u5199 1 \u5230 12 \u6708\u3002",
        u8"\u6309\u58f0\u660e\u7684\u91cd\u7f6e\u65f6\u949f\u5728\u9009\u5b9a\u65e5\u671f\u8fdb\u884c\u5e74\u5ea6\u91cd\u7f6e\u3002\u7528\u91cf\u8de8\u6708\u7d2f\u8ba1\u3002",
        u8"[B] \u53cc\u6708\u91cd\u7f6e",
        u8"\u586b\u5199\u8d77\u59cb\u6708\u4efd\u548c\u91cd\u7f6e\u65e5\u3002\u6309 G \u63a8\u7b97\u65e5\u671f\uff0c\u518d\u586b\u5199\u4e24\u9879\u671f\u521d\u91d1\u989d\u3002",
        u8"\u5df2\u79fb\u9664\u53cc\u6708\u89c4\u5219\u3002\u8bf7\u6838\u5bf9\u65e5\u671f\u3001\u8d39\u7387\u91d1\u989d\u548c\u671f\u521d\u72b6\u6001\u3002",
        u8"\u5947\u6570\u6708\u5f00\u59cb\u586b 1\uff0c\u5076\u6570\u6708\u5f00\u59cb\u586b 2\u3002",
        u8"\u53cc\u6708\u8d26\u5355\u4ee5\u8be5\u5468\u671f\u7684\u6708\u5747\u7528\u91cf\u8ba1\u7b97\u6708\u8d39\uff0c\u518d\u4e58\u4ee5\u4e8c\u3002",
        u8"\u8bf7\u586b\u5199\u53cc\u6708\u89c4\u5219\u6240\u7528\u7684\u6708\u5ea6\u503c\u3002",
        u8"[A] \u5b63\u8282\u7528\u91cf\u989d\u5ea6",
        u8"\u586b\u5199\u53d1\u5e03\u65f6\u95f4\uff0c\u5e76\u6309\u65e5\u5386\u987a\u5e8f\u6dfb\u52a0\u5404\u5b63\u8282\u7684\u8d77\u59cb\u65e5\u671f\u3002",
        u8"\u6574\u4e2a\u5468\u671f\u7684\u989d\u5ea6\u4e3a\u5404\u8d39\u7387\u65e5\u989d\u5ea6\u4e4b\u548c\u3002\u6e05\u7a7a\u4e24\u4e2a\u5206\u6863\u754c\u9650\u3002\u66f4\u6539\u5df2\u4fdd\u5b58\u89c4\u5219\u65f6\u4f7f\u7528\u65b0\u7684\u8ba1\u5212\u548c\u671f\u521d\u6807\u8bc6\u3002",
        u8"\u8bf7\u9009\u62e9\u53cc\u6708\u89c4\u5219\u6216\u5b63\u8282\u7528\u91cf\u989d\u5ea6\u3002",
        u8"\u7528\u91cf\u989d\u5ea6\u5df2\u66f4\u6539\u3002\u8bf7\u91cd\u65b0\u586b\u5199\u7d2f\u8ba1\u5c0f\u8ba1\u3002",
        u8"\u6e05\u7a7a\u4e24\u4e2a\u754c\u9650\u3002\u7b2c\u4e00\u6863\u7684\u4e0a\u9650\u53d6\u81ea\u5b63\u8282\u7528\u91cf\u989d\u5ea6\u3002",
        u8"\u671f\u521d\u72b6\u6001\u5df2\u66f4\u6539\u3002\u8bf7\u91cd\u65b0\u586b\u5199\u8fdb\u53e3\u7535\u91cf\u548c\u7d2f\u8ba1\u5c0f\u8ba1\u3002"
    }};
    const auto index=static_cast<size_t>(key);
    return index<chinese.size()?chinese[index]:std::string_view{};
}
#endif

inline std::string tariffMonthlyEnglish(TariffMonthlyMessageKey key) {
    return std::string(tariffMonthlyMessage("en",key).text);
}
} } // namespace om::i18n
