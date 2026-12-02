// Native runtime-default editor. Pure state/rendering; persistence is an injected action.
#pragma once

#include <charconv>
#include <functional>
#include "dashboard.h"
#include "runtime_preferences.h"
#include "runtime_field_messages.h"
#include "runtime_panel_messages.h"
#include "ui_field_messages.h"
#include "market_readiness_messages.h"
#include "market_ticker_settings_messages.h"
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
#include "language_preferences.h"
#include "native_review_delivery.h"
#include "preference_save_notice.h"
#endif

namespace om {

enum class RuntimeSettingsResult { None, Close, Quit };
enum class RuntimeSettingsPage { Browse, EditWait, Review, Leave, EditRefresh };
enum class RuntimeSettingsSection { Controls, History, PublicTickers, MarketRefresh, EconomicMarketTiming, MarketDns, PublicReward };

#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
constexpr bool nativeRuntimeSettingsSection(RuntimeSettingsSection section) {
    return section == RuntimeSettingsSection::Controls || section == RuntimeSettingsSection::History;
}
enum class NativeRuntimeNotice { None, InvalidWait, Saved, EconomySaved, SaveFailed, ConflictBaselineAccepted };
#endif

class RuntimeSettingsPanel {
   public:
    using Save = std::function<bool(const RuntimePreferences &, std::string *)>;
    bool visible = false;
    unsigned field = 0;
    mutable unsigned reviewOffset = 0;
    RuntimeSettingsPage page = RuntimeSettingsPage::Browse;
    RuntimePreferences active, draft;
    RuntimeContext context;
    std::string input, message;
    bool replaceInput = true;
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
    PreferenceSaveNotice saveNotice = PreferenceSaveNotice::None;
    RuntimeSettingsSection section() const { return section_; }
    std::optional<std::string> renderNative(int columns, int rows, ColorLevel color, const LanguagePreferences &preferences) const;
    void clearNativeViewport() const { nativeReviewDelivery_.clear(); }
    uint64_t nativeReviewFrameMarker() const { return visible ? nativeReviewDelivery_.marker() : 0; }
    void observeNativeReviewFrame(uint64_t marker, int columns, int rows) { nativeReviewDelivery_.observe(marker, columns, rows); }
    void confirmConflictBaseline() { nativeNotice_ = NativeRuntimeNotice::ConflictBaselineAccepted; }
#endif
    void open(RuntimePreferences value, RuntimeContext current, RuntimeSettingsSection section=RuntimeSettingsSection::Controls) {
        active = draft = value; context = current; visible = true;
        section_ = section;
        page = RuntimeSettingsPage::Browse; field = section == RuntimeSettingsSection::History ? 1 : 0;
        reviewOffset = 0; clearMessage();
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        clearNativeViewport();
        nativeReviewWidth_ = 0;
        invalidNativeWaitInput_ = false;
#endif
    }
    bool dirty() const { return active != draft; }
    void confirmSaved(const RuntimePreferences &value) {
        const bool economyChanged = active.economicModeRequested != value.economicModeRequested;
        active = draft = value;
        page = RuntimeSettingsPage::Browse;
        using TickerKey=i18n::MarketTickerSettingsKey;
        message = isPublicReward() ? i18n::marketTickerSettingsEnglish(TickerKey::RewardSaved) :
            section_ == RuntimeSettingsSection::MarketDns ? i18n::marketTickerSettingsEnglish(TickerKey::DnsSaved) :
            isEconomicTiming() ? i18n::marketTickerSettingsEnglish(TickerKey::EconomicTimingSaved) :
            section_ == RuntimeSettingsSection::MarketRefresh ? i18n::marketTickerSettingsEnglish(TickerKey::RefreshSaved) :
            section_ == RuntimeSettingsSection::PublicTickers ? i18n::marketTickerSettingsEnglish(TickerKey::SaveNotice) :
            economyChanged ? i18n::marketReadinessEnglish(i18n::MarketReadinessMessageKey::EconomySaved) :
            i18n::runtimePanelEnglish(i18n::RuntimePanelMessageKey::Saved);
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        saveNotice = PreferenceSaveNotice::None;
        nativeNotice_ = economyChanged ? NativeRuntimeNotice::EconomySaved : NativeRuntimeNotice::Saved;
        clearNativeViewport();
#endif
    }
    RuntimeSettingsResult key(int key, const Save &save, [[maybe_unused]] bool nativeReview = false) {
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        const bool native = nativeReview && nativeRuntimeSettingsSection(section_);
#endif
        if (key == 3) return RuntimeSettingsResult::Quit;
        if (page == RuntimeSettingsPage::EditWait || page == RuntimeSettingsPage::EditRefresh) {
            const bool refresh = page == RuntimeSettingsPage::EditRefresh;
            if (key == 27) { page = RuntimeSettingsPage::Browse; clearMessage(); }
            else if (key == '\r' || key == '\n') {
                unsigned value = 0;
                bool valid = refresh ? parseTiming(input, value) : parseWorkWaitMs(input, &value);
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
                if (native && invalidNativeWaitInput_) valid = false;
#endif
                if (!valid) {
                    message = refresh ? i18n::marketTickerSettingsEnglish(timingRange()) :
                        i18n::runtimePanelEnglish(i18n::RuntimePanelMessageKey::InvalidWait);
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
                    if (!refresh) nativeNotice_ = NativeRuntimeNotice::InvalidWait;
#endif
                } else {
                    if (refresh) selectedTiming() = value;
                    else draft.workWaitMs = value;
                    page = RuntimeSettingsPage::Browse;
                    clearMessage();
                }
            } else if (key == 8 || key == 127) {
                if (replaceInput) input.clear(); else if (!input.empty()) input.pop_back();
                replaceInput = false;
            } else if (key >= 32 && key <= 126) {
                if (replaceInput) input.clear();
                replaceInput = false;
                if (input.size() < 16) input += static_cast<char>(key);
            } else if (refresh && key >= 128 && key <= 255) {
                if (replaceInput) input.clear();
                replaceInput = false;
                if (input.size() < 16) input += '?';
            }
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
            else if (native && key > 0 && key <= 255) invalidateNativeWait();
#endif
            return RuntimeSettingsResult::None;  // Q/D/L/S are text here, not global shortcuts
        }
        if (key == 'q' || key == 'Q') return RuntimeSettingsResult::Quit;
        if (page == RuntimeSettingsPage::Leave) {
            if (key == 'd' || key == 'D') { draft = active; visible = false; return RuntimeSettingsResult::Close; }
            if (key == 27) page = RuntimeSettingsPage::Browse;
            else if (key == '\r' || key == '\n' || key == kKeyF2) enterReview(nativeReview, false);
        } else if (page == RuntimeSettingsPage::Review) {
            if (key == 27) {
                page = RuntimeSettingsPage::Browse;
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
                if (native) { clearNativeViewport(); clearMessage(); }
#endif
            } else if (key == kKeyUp || key == kKeyPageUp) {
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
                if (native && !nativeReviewDelivery_.delivered()) return RuntimeSettingsResult::None;
#endif
                if (reviewOffset > 0) --reviewOffset;
            } else if (key == kKeyDown || key == kKeyPageDown) {
                unsigned maximum = 30;
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
                if (native) {
                    if (!nativeReviewDelivery_.delivered()) return RuntimeSettingsResult::None;
                    maximum = reviewMaximum_;
                }
#endif
                reviewOffset = (std::min)(maximum, reviewOffset + 1);
            }
            else if (key == '\r' || key == '\n' || key == kKeyF2) {
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
                if (native && !nativeReviewDelivery_.canSave(reviewOffset)) return RuntimeSettingsResult::None;
                if (native) clearMessage();
#endif
                std::string error;
                if (save && save(draft, &error)) confirmSaved(draft);
                else {
                    message = error.empty() ? i18n::runtimePanelEnglish(i18n::RuntimePanelMessageKey::SaveFailed) : error;
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
                    if (native) nativeNotice_ = NativeRuntimeNotice::SaveFailed;
#endif
                }
            }
        } else if (key == 27) {
            if (dirty()) page = RuntimeSettingsPage::Leave;
            else { visible = false; return RuntimeSettingsResult::Close; }
        } else if (key == 'v' || key == 'V' || key == kKeyF2) enterReview(nativeReview, true);
        else if (section_ == RuntimeSettingsSection::PublicTickers || section_ == RuntimeSettingsSection::MarketDns) {
            if (key == ' ' || key == '\r' || key == '\n') {
                auto &setting = section_ == RuntimeSettingsSection::MarketDns ?
                    draft.publicMarketCloudflareDoh : draft.publicTickersRequested;
                setting = !setting;
                message.clear();
            }
        } else if (section_ == RuntimeSettingsSection::MarketRefresh || isEconomicTiming() || isPublicReward()) {
            const unsigned fieldCount = isEconomicTiming() ? 2 : isPublicReward() ? 3 : 4;
            if (key == kKeyUp || key == kKeyBackTab) field = (field + fieldCount - 1) % fieldCount;
            else if (key == kKeyDown || key == '\t') field = (field + 1) % fieldCount;
            else if (key == ' ' || key == '\r' || key == '\n') {
                if (isPublicReward() && field == 0) draft.publicRewardRequested = !draft.publicRewardRequested;
                else {
                    input = std::to_string(selectedTiming());
                    replaceInput = true;
                    page = RuntimeSettingsPage::EditRefresh;
                }
                message.clear();
            }
        }
        else if (key == kKeyUp || key == kKeyBackTab) field = (field + 2) % 3;
        else if (key == kKeyDown || key == '\t') field = (field + 1) % 3;
        else if (key == ' ' || key == '\r' || key == '\n') {
            clearMessage();
            if (field == 1) draft.historyEnabled = !draft.historyEnabled;
            else if (field == 2) draft.economicModeRequested = !draft.economicModeRequested;
            else {
                input = std::to_string(draft.workWaitMs); replaceInput = true; page = RuntimeSettingsPage::EditWait;
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
                invalidNativeWaitInput_ = false;
#endif
            }
        }
        return RuntimeSettingsResult::None;
    }
    std::string render(int columns, int rows, ColorLevel color) const {
        using namespace dash_detail;
        using FieldKey=i18n::RuntimeFieldMessageKey;
        using PanelKey=i18n::RuntimePanelMessageKey;
        using MarketKey=i18n::MarketReadinessMessageKey;
        using TickerKey=i18n::MarketTickerSettingsKey;
        using i18n::marketReadinessEnglish;
        using i18n::marketTickerSettingsEnglish;
        const size_t width = static_cast<size_t>(std::max(20, columns) - 1);
        if (rows > 0 && rows < 12) return i18n::runtimePanelEnglish(PanelKey::ShortTitle)+"\n"+i18n::runtimePanelEnglish(PanelKey::ShortResize)+"\n"+i18n::runtimePanelEnglish(PanelKey::ShortKeys)+"\n";
        const bool compact = width < 50 || (rows > 0 && rows < 20);
        const bool publicTickers=section_==RuntimeSettingsSection::PublicTickers;
        const bool refresh=section_==RuntimeSettingsSection::MarketRefresh;
        const bool economicTiming=isEconomicTiming();
        const bool marketDns=section_==RuntimeSettingsSection::MarketDns;
        const bool reward=isPublicReward();
        const bool narrowTickers=publicTickers&&width<50;
        const bool compactReward=reward && (width<50 || (rows>0 && rows<16));
        const bool narrowRefresh=((refresh||economicTiming)&&width<50) || compactReward;
        const auto tickerTitle=narrowTickers?(page==RuntimeSettingsPage::Review?TickerKey::CompactReview:TickerKey::CompactTitle):TickerKey::Title;
        const auto refreshTitle=narrowRefresh?(page==RuntimeSettingsPage::Review?TickerKey::RefreshCompactReview:TickerKey::RefreshCompactTitle):TickerKey::RefreshTitle;
        const auto economicTitle=narrowRefresh?(page==RuntimeSettingsPage::Review?TickerKey::EconomicTimingReview:TickerKey::EconomicTimingCompact):TickerKey::EconomicTimingTitle;
        const auto title=reward?marketTickerSettingsEnglish(narrowRefresh?TickerKey::RewardCompactTitle:TickerKey::RewardTitle):
            marketDns?marketTickerSettingsEnglish(width<50?TickerKey::DnsTitleCompact:TickerKey::DnsTitle):
            economicTiming?marketTickerSettingsEnglish(economicTitle):refresh?marketTickerSettingsEnglish(refreshTitle):publicTickers?marketTickerSettingsEnglish(tickerTitle):
            i18n::runtimePanelEnglish(compact?PanelKey::TitleCompact:PanelKey::TitleFull);
        std::vector<std::string> body = {title + (dirty()?i18n::runtimePanelEnglish(PanelKey::UnsavedSuffix):std::string{})};
        auto line = [&](const std::string &text) { body.push_back(text); };
        if (page == RuntimeSettingsPage::EditWait) {
            line(i18n::runtimePanelEnglish(PanelKey::EditPrompt)); line(i18n::runtimePanelEnglishInput(input));
            line(i18n::runtimePanelEnglish(PanelKey::EditExplanation));
            line(i18n::runtimePanelEnglish(PanelKey::EditKeys));
        } else if (page == RuntimeSettingsPage::EditRefresh) {
            line(reward ? rewardTimingField(field, narrowRefresh) : economicTiming ? economicTimingField(field) : marketRefreshField(field, narrowRefresh));
            line(i18n::runtimePanelEnglishInput(input));
            auto prompt = timingRange();
            if (refresh)
                prompt = field == 2 ? TickerKey::RefreshAttemptsPrompt : field == 3 ? TickerKey::ObservationAgePrompt : TickerKey::RefreshPrompt;
            else if (reward && field == 2)
                prompt = TickerKey::RewardObservationAgePrompt;
            line(marketTickerSettingsEnglish(prompt));
            line(i18n::runtimePanelEnglish(PanelKey::EditKeys));
        } else if (page == RuntimeSettingsPage::Leave) {
            line(i18n::runtimePanelEnglish(PanelKey::LeaveTitle)); line(i18n::runtimePanelEnglish(PanelKey::LeaveKeys));
        } else if (reward) {
            if (page == RuntimeSettingsPage::Review) {
                if (!dirty()) line(i18n::runtimePanelEnglish(PanelKey::NoChanges));
                if (draft.publicRewardRequested != active.publicRewardRequested)
                    line(marketTickerSettingsEnglish(TickerKey::RewardChange,
                        {{"before", on(active.publicRewardRequested)}, {"after", on(draft.publicRewardRequested)}}));
                if (draft.rewardRefreshSeconds != active.rewardRefreshSeconds)
                    line(marketTickerSettingsEnglish(narrowRefresh ? TickerKey::EconomicRefreshShortChange : TickerKey::RewardRefreshChange,
                        {{"before", std::to_string(active.rewardRefreshSeconds)}, {"after", std::to_string(draft.rewardRefreshSeconds)}}));
                if (draft.rewardMaxObservationAgeSeconds != active.rewardMaxObservationAgeSeconds)
                    line(marketTickerSettingsEnglish(narrowRefresh ? TickerKey::CompactObservationAgeChange : TickerKey::ObservationAgeChange,
                        {{"before", std::to_string(active.rewardMaxObservationAgeSeconds)}, {"after", std::to_string(draft.rewardMaxObservationAgeSeconds)}}));
            } else {
                if (!compactReward) line(marketReadinessEnglish(MarketKey::Blockbook));
                line(std::string(field == 0 ? "> " : "  ") + marketTickerSettingsEnglish(TickerKey::RewardRequest,
                    {{"request", on(draft.publicRewardRequested)}}));
                line(std::string(field == 1 ? "> " : "  ") + rewardTimingField(1, narrowRefresh));
                line(std::string(field == 2 ? "> " : "  ") + rewardTimingField(2, narrowRefresh));
                if (context.running)
                    line(marketTickerSettingsEnglish(narrowRefresh ? TickerKey::CompactRunObservationAge : TickerKey::RunObservationAge,
                        {{"seconds", std::to_string(context.effective.rewardMaxObservationAgeSeconds)}}));
            }
            if (context.cliNoMarket) line(marketTickerSettingsEnglish(TickerKey::CompactCliBlocked));
            line(marketTickerSettingsEnglish(compactReward ? TickerKey::RewardCompactPermission : TickerKey::RewardPermission));
            if (!context.cliNoMarket) line(marketTickerSettingsEnglish(compactReward ? TickerKey::RewardCompactBlocked : TickerKey::RewardBlocked));
            if (!context.publicTickerRuntimeAvailable) line(marketTickerSettingsEnglish(TickerKey::CompactUnavailable));
        } else if (marketDns) {
            const auto resolver = [](bool cloudflare) {
                return marketTickerSettingsEnglish(cloudflare ? TickerKey::DnsCloudflare : TickerKey::DnsSystem);
            };
            if (page == RuntimeSettingsPage::Review) {
                if (dirty()) line(marketTickerSettingsEnglish(TickerKey::DnsChange,
                    {{"before", resolver(active.publicMarketCloudflareDoh)}, {"after", resolver(draft.publicMarketCloudflareDoh)}}));
                else line(i18n::runtimePanelEnglish(PanelKey::NoChanges));
            } else {
                line("> " + resolver(draft.publicMarketCloudflareDoh));
            }
            if (context.cliNoMarket) line(marketTickerSettingsEnglish(width<50?TickerKey::CompactCliBlocked:TickerKey::CliBlocked));
            if (context.publicTickerRuntimeAvailable)
                line(marketTickerSettingsEnglish(width<50?TickerKey::CompactNextStart:TickerKey::DnsNext));
            else line(marketTickerSettingsEnglish(width<50?TickerKey::CompactUnavailable:TickerKey::Unavailable));
        } else if (economicTiming) {
            const auto &configured=draft.economicMarketTiming;
            const auto &saved=active.economicMarketTiming;
            if(page==RuntimeSettingsPage::Review){
                if(!narrowRefresh)line(i18n::runtimePanelEnglish(PanelKey::ReviewHeading));
                if(configured==saved)line(i18n::runtimePanelEnglish(PanelKey::NoChanges));
                if(configured.refreshSeconds!=saved.refreshSeconds)
                    line(marketTickerSettingsEnglish(narrowRefresh?TickerKey::EconomicRefreshShortChange:TickerKey::EconomicRefreshChange,
                        {{"before",std::to_string(saved.refreshSeconds)},{"after",std::to_string(configured.refreshSeconds)}}));
                if(configured.lookbackMinutes!=saved.lookbackMinutes)
                    line(marketTickerSettingsEnglish(narrowRefresh?TickerKey::EconomicLookbackShortChange:TickerKey::EconomicLookbackChange,
                        {{"before",std::to_string(saved.lookbackMinutes)},{"after",std::to_string(configured.lookbackMinutes)}}));
            }else{
                line(std::string(field==0?"> ":"  ")+economicTimingField(0));
                line(std::string(field==1?"> ":"  ")+economicTimingField(1));
            }
            line(marketTickerSettingsEnglish(narrowRefresh?TickerKey::EconomicTimingNextCompact:TickerKey::EconomicTimingNext));
            if(context.cliNoMarket)line(marketTickerSettingsEnglish(narrowRefresh?TickerKey::CompactCliBlocked:TickerKey::CliBlocked));
        } else if (refresh) {
            const auto &configured=draft.marketRefresh;
            if(page==RuntimeSettingsPage::Review){
                if(!narrowRefresh)line(i18n::runtimePanelEnglish(PanelKey::ReviewHeading));
                if(configured==active.marketRefresh) line(i18n::runtimePanelEnglish(PanelKey::NoChanges));
                if(configured.latestSeconds!=active.marketRefresh.latestSeconds)
                    line(marketTickerSettingsEnglish(narrowRefresh?TickerKey::RefreshCompactLatestChange:TickerKey::RefreshLatestChange,
                        {{"before",std::to_string(active.marketRefresh.latestSeconds)},{"after",std::to_string(configured.latestSeconds)}}));
                if(configured.hourSeconds!=active.marketRefresh.hourSeconds)
                    line(marketTickerSettingsEnglish(narrowRefresh?TickerKey::RefreshCompactHourChange:TickerKey::RefreshHourChange,
                        {{"before",std::to_string(active.marketRefresh.hourSeconds)},{"after",std::to_string(configured.hourSeconds)}}));
                if (configured.maxAttempts != active.marketRefresh.maxAttempts)
                    line(marketTickerSettingsEnglish(narrowRefresh ? TickerKey::RefreshCompactAttemptsChange : TickerKey::RefreshAttemptsChange,
                        {{"before",std::to_string(active.marketRefresh.maxAttempts)},{"after",std::to_string(configured.maxAttempts)}}));
                if (configured.maxObservationAgeSeconds != active.marketRefresh.maxObservationAgeSeconds)
                    line(marketTickerSettingsEnglish(narrowRefresh ? TickerKey::CompactObservationAgeChange : TickerKey::ObservationAgeChange,
                        {{"before",std::to_string(active.marketRefresh.maxObservationAgeSeconds)},{"after",std::to_string(configured.maxObservationAgeSeconds)}}));
            }else{
                for (unsigned index = 0; index < 4; ++index)
                    line(std::string(field == index ? "> " : "  ") + marketRefreshField(index, narrowRefresh));
            }
            if(context.cliNoMarket)line(marketTickerSettingsEnglish(narrowRefresh?TickerKey::CompactCliBlocked:TickerKey::CliBlocked));
            line(marketTickerSettingsEnglish(narrowRefresh?TickerKey::CompactNextStart:TickerKey::NextStart));
            if(page==RuntimeSettingsPage::Browse && context.running){
                const auto &current=context.effective.marketRefresh;
                const auto intervals=marketTickerSettingsEnglish(narrowRefresh?TickerKey::RefreshCompactSession:TickerKey::RefreshSession,
                    {{"latest",std::to_string(current.latestSeconds)},{"hour",std::to_string(current.hourSeconds)}});
                const auto attempts=marketTickerSettingsEnglish(narrowRefresh?TickerKey::RefreshCompactSessionAttempts:TickerKey::RefreshSessionAttempts,
                    {{"attempts",std::to_string(current.maxAttempts)}});
                const auto age=marketTickerSettingsEnglish(narrowRefresh?TickerKey::CompactRunObservationAge:TickerKey::RunObservationAge,
                    {{"seconds",std::to_string(current.maxObservationAgeSeconds)}});
                // Short terminals clip the last rows. Show the focused field's session value first.
                if(field==2) line(attempts);
                if(field==3) line(age);
                line(intervals);
                if(field!=2) line(attempts);
                if(field!=3) line(age);
            }
        } else if (publicTickers) {
            if (page == RuntimeSettingsPage::Review) {
                if(!narrowTickers)line(i18n::runtimePanelEnglish(PanelKey::ReviewHeading));
                if (dirty()) line(marketTickerSettingsEnglish(narrowTickers?TickerKey::CompactChange:TickerKey::Change,
                    {{"before",on(active.publicTickersRequested)},{"after",on(draft.publicTickersRequested)}}));
                else line(i18n::runtimePanelEnglish(PanelKey::NoChanges));
            } else {
                line("> "+marketTickerSettingsEnglish(narrowTickers?TickerKey::CompactRequest:TickerKey::Request,{{"request",on(draft.publicTickersRequested)}}));
                if (context.running) line(marketTickerSettingsEnglish(narrowTickers?TickerKey::CompactCurrent:TickerKey::Current,
                    {{"request",on(context.effective.publicTickersRequested)}}));
            }
            if (context.cliNoMarket) line(marketTickerSettingsEnglish(narrowTickers?TickerKey::CompactCliBlocked:TickerKey::CliBlocked));
            if(context.publicTickerRuntimeAvailable)
                line(marketTickerSettingsEnglish(narrowTickers?TickerKey::CompactLaunchPermission:TickerKey::LaunchPermission));
            else line(marketTickerSettingsEnglish(narrowTickers?TickerKey::CompactUnavailable:TickerKey::Unavailable));
            line(marketTickerSettingsEnglish(narrowTickers?TickerKey::CompactNextStart:TickerKey::NextStart));
            line(marketTickerSettingsEnglish(narrowTickers?TickerKey::CompactScope:TickerKey::Scope));
            if(narrowTickers&&page==RuntimeSettingsPage::Review){
                line(marketTickerSettingsEnglish(TickerKey::CompactGate));
                line(marketTickerSettingsEnglish(TickerKey::CompactKraken));
            }
            line(marketTickerSettingsEnglish(narrowTickers?TickerKey::CompactConflict:TickerKey::Conflict));
        } else if (page == RuntimeSettingsPage::Review) {
            const bool economyChanged = active.economicModeRequested != draft.economicModeRequested;
            const bool nextStartChanged = active.workWaitMs != draft.workWaitMs || active.historyEnabled != draft.historyEnabled;
            const bool showNextStart = !economyChanged || nextStartChanged;
            if (economyChanged) {
                line(marketReadinessEnglish(compact ? MarketKey::EconomyChangeCompact : MarketKey::EconomyChange,
                    {{"before",on(active.economicModeRequested)},{"after",on(draft.economicModeRequested)}}));
                line(marketReadinessEnglish(compact ? MarketKey::EconomyOffCompact : MarketKey::EconomyOff));
            }
            line(i18n::runtimePanelEnglish(PanelKey::ReviewHeading));
            if (showNextStart) line(i18n::runtimePanelEnglish(PanelKey::NextStartReview));
            if (!dirty()) line(i18n::runtimePanelEnglish(PanelKey::NoChanges));
            if (active.workWaitMs != draft.workWaitMs) line(i18n::runtimeFieldEnglish(FieldKey::WaitChange,{{"before",std::to_string(active.workWaitMs)},{"after",std::to_string(draft.workWaitMs)+" ms"}}));
            if (active.historyEnabled != draft.historyEnabled) line(i18n::runtimeFieldEnglish(FieldKey::HistoryChange,{{"before",on(active.historyEnabled)},{"after",on(draft.historyEnabled)}}));
            if (showNextStart) {
                line(i18n::runtimeFieldEnglish(FieldKey::Activation,{{"activation",activationName(ChangeActivation::NextStart)}}));
                line(i18n::runtimePanelEnglish(PanelKey::Scope));
                if (context.cliWorkWait || context.cliNoHistory) line(i18n::runtimePanelEnglish(PanelKey::FutureCli));
            }
            line(i18n::runtimePanelEnglish(PanelKey::Untouched));
        } else {
            const auto economy = std::string(field == 2 ? "> " : "  ") +
                marketReadinessEnglish(MarketKey::Economy, {{"request",on(draft.economicModeRequested)}});
            if (compact && field == 2) {
                line(economy);
                line(marketReadinessEnglish(MarketKey::EconomyOffCompact));
            }
            line(std::string(field == 0 ? "> " : "  ") + i18n::runtimeFieldEnglish(compact?FieldKey::WaitCompact:FieldKey::WaitConfigured,{{"wait",std::to_string(draft.workWaitMs)+" ms"}}));
            line(std::string(field == 1 ? "> " : "  ") + i18n::runtimeFieldEnglish(compact?FieldKey::HistoryCompact:FieldKey::HistoryConfigured,{{"history",on(draft.historyEnabled)}}));
            if (!compact || field != 2) line(economy);
            if (context.running) {
                line(i18n::runtimeFieldEnglish(FieldKey::CurrentWait,{{"wait",std::to_string(context.effective.workWaitMs)+" ms"},{"source",i18n::runtimeFieldEnglish(context.cliWorkWait?FieldKey::SourceCli:FieldKey::SourceDefaults)}}));
                line(i18n::runtimeFieldEnglish(context.cliNoHistory?FieldKey::CurrentHistoryCli:FieldKey::CurrentHistoryDefaults,{{"history",on(context.effective.historyEnabled)}}));
                const auto next = effectiveRuntimePreferences(draft, context);
                line(i18n::runtimeFieldEnglish(FieldKey::NextSameFlags,{{"wait",std::to_string(next.workWaitMs)+" ms"},{"history",on(next.historyEnabled)}}));
            } else line(i18n::runtimePanelEnglish(PanelKey::NoSession));
            line(marketReadinessEnglish(MarketKey::EconomyOff));
            line(i18n::runtimePanelEnglish(PanelKey::ActivationNotice));
            line(i18n::runtimePanelEnglish(PanelKey::ZeroWait));
            line(i18n::runtimePanelEnglish(PanelKey::CollectionOff));
            line(i18n::runtimePanelEnglish(PanelKey::CollectionOn));
        }
        const bool editing=page==RuntimeSettingsPage::EditWait||page==RuntimeSettingsPage::EditRefresh;
        std::string footer=i18n::runtimePanelEnglish(editing?PanelKey::FooterEdit:page==RuntimeSettingsPage::Review?PanelKey::FooterReview:PanelKey::FooterBrowse);
        if((refresh||economicTiming||reward)&&page==RuntimeSettingsPage::Browse)
            footer=marketTickerSettingsEnglish(narrowRefresh?TickerKey::RefreshCompactFooter:TickerKey::RefreshFooter);
        if((publicTickers||marketDns)&&page==RuntimeSettingsPage::Browse)
            footer=marketTickerSettingsEnglish(width<50?TickerKey::CompactFooter:TickerKey::Footer);
        if((publicTickers||refresh||economicTiming||marketDns||reward)&&page==RuntimeSettingsPage::Review)
            footer=marketTickerSettingsEnglish(width<50?TickerKey::CompactReviewFooter:TickerKey::ReviewFooter);
        const auto footerRows = wrapText(footer, width);
        const size_t budget = rows > 0 ? static_cast<size_t>(std::max(1, rows - static_cast<int>(footerRows.size()) - 2)) : 1000;
        std::vector<std::string> wrapped;
        for (const auto &text : body) for (const auto &part : wrapText(text, width)) wrapped.push_back(part);
        if (page == RuntimeSettingsPage::Review && wrapped.size() > budget) {
            const size_t start = std::min(static_cast<size_t>(reviewOffset), wrapped.size() - std::min(wrapped.size(), budget));
            wrapped.erase(wrapped.begin(), wrapped.begin() + start);
        }
        if (wrapped.size() > budget) wrapped.resize(budget);  // focused fields/editor always precede explanatory rows
        std::string text;
        for (size_t i = 0; i < wrapped.size(); ++i) text += paint(wrapped[i], i == 0 ? Tone::Canary : Tone::Plain, color) + "\n";
        text += paint(clip(message.empty() ? i18n::runtimePanelEnglish(PanelKey::LocalDefaults) : message, width), Tone::Plain, color) + "\n";
        for (const auto &part : footerRows) text += paint(part, Tone::Plain, color) + "\n";
        return text;
    }
   private:
    RuntimeSettingsSection section_=RuntimeSettingsSection::Controls;
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
    NativeReviewDelivery nativeReviewDelivery_{NativeReviewDomain::Runtime};
    mutable unsigned reviewMaximum_ = 0;
    mutable int nativeReviewWidth_ = 0;
    NativeRuntimeNotice nativeNotice_ = NativeRuntimeNotice::None;
    bool invalidNativeWaitInput_ = false;

    void invalidateNativeWait() {
        invalidNativeWaitInput_ = true;
        nativeNotice_ = NativeRuntimeNotice::InvalidWait;
        message = i18n::runtimePanelEnglish(i18n::RuntimePanelMessageKey::InvalidWait);
    }
#endif
    void clearMessage() {
        message.clear();
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        nativeNotice_ = NativeRuntimeNotice::None;
        saveNotice = PreferenceSaveNotice::None;
#endif
    }
    void enterReview([[maybe_unused]] bool nativeReview, bool resetLegacyOffset) {
        page = RuntimeSettingsPage::Review;
        if (resetLegacyOffset) reviewOffset = 0;
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        if (nativeReview && nativeRuntimeSettingsSection(section_)) {
            reviewOffset = 0;
            nativeReviewWidth_ = 0;
            clearNativeViewport();
            clearMessage();
        }
#endif
    }
    bool isEconomicTiming() const {return section_==RuntimeSettingsSection::EconomicMarketTiming;}
    bool isPublicReward() const {return section_==RuntimeSettingsSection::PublicReward;}
    unsigned &selectedTiming() {
        if (isPublicReward()) return field == 1 ? draft.rewardRefreshSeconds : draft.rewardMaxObservationAgeSeconds;
        if(isEconomicTiming())return field==0?draft.economicMarketTiming.refreshSeconds:draft.economicMarketTiming.lookbackMinutes;
        if (field == 2) return draft.marketRefresh.maxAttempts;
        if (field == 3) return draft.marketRefresh.maxObservationAgeSeconds;
        return field==0?draft.marketRefresh.latestSeconds:draft.marketRefresh.hourSeconds;
    }
    i18n::MarketTickerSettingsKey timingRange() const {
        using Key=i18n::MarketTickerSettingsKey;
        if (isPublicReward()) return field == 1 ? Key::EconomicRefreshRange : Key::RefreshInvalid;
        if(!isEconomicTiming())return field == 2 ? Key::RefreshAttemptsRange : Key::RefreshInvalid;
        return field==0?Key::EconomicRefreshRange:Key::EconomicLookbackRange;
    }
    std::string marketRefreshField(unsigned index, bool narrow) const {
        using Key = i18n::MarketTickerSettingsKey;
        if (index == 3)
            return i18n::marketTickerSettingsEnglish(narrow ? Key::CompactObservationAge : Key::ObservationAge,
                {{"seconds", std::to_string(draft.marketRefresh.maxObservationAgeSeconds)}});
        if (index == 2)
            return i18n::marketTickerSettingsEnglish(narrow ? Key::RefreshCompactAttempts : Key::RefreshAttempts,
                {{"attempts", std::to_string(draft.marketRefresh.maxAttempts)}});
        return i18n::marketTickerSettingsEnglish(index == 0 ? Key::RefreshLatest : Key::RefreshHour,
            {{"seconds", std::to_string(index == 0 ? draft.marketRefresh.latestSeconds : draft.marketRefresh.hourSeconds)}});
    }
    std::string economicTimingField(unsigned index) const {
        using Key=i18n::MarketTickerSettingsKey;
        return index==0?i18n::marketTickerSettingsEnglish(Key::EconomicRefresh,{{"seconds",std::to_string(draft.economicMarketTiming.refreshSeconds)}}):
            i18n::marketTickerSettingsEnglish(Key::EconomicLookback,{{"minutes",std::to_string(draft.economicMarketTiming.lookbackMinutes)}});
    }
    std::string rewardTimingField(unsigned index, bool narrow) const {
        using Key = i18n::MarketTickerSettingsKey;
        if (index == 1)
            return i18n::marketTickerSettingsEnglish(Key::EconomicRefresh, {{"seconds", std::to_string(draft.rewardRefreshSeconds)}});
        return i18n::marketTickerSettingsEnglish(narrow ? Key::CompactObservationAge : Key::ObservationAge,
            {{"seconds", std::to_string(draft.rewardMaxObservationAgeSeconds)}});
    }
    bool parseTiming(const std::string &text, unsigned &number) const {
        const auto end=text.data()+text.size();
        const auto parsed=std::from_chars(text.data(),end,number);
        if (parsed.ec != std::errc{} || parsed.ptr != end || text.size() > 5) return false;
        if (isPublicReward()) return field == 1 ? validRewardRefreshSeconds(number) : validMarketObservationAgeSeconds(number);
        if (!isEconomicTiming() && field == 2) return validMarketAttempts(number);
        if (!isEconomicTiming() && field == 3) return validMarketObservationAgeSeconds(number);
        const auto minimum=isEconomicTiming()&&field==0?minEconomicMarketRefreshSeconds:minMarketRefreshSeconds;
        const auto maximum=isEconomicTiming()&&field==1?maxPublicWindowMinutes:maxMarketRefreshSeconds;
        return number>=minimum&&number<=maximum;
    }
    static std::string on(bool value) { return i18n::uiFieldEnglish(value?i18n::UiFieldMessageKey::On:i18n::UiFieldMessageKey::Off); }
};

}  // namespace om
