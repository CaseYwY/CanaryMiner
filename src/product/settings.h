// Keyboard settings state machine + pure renderer. No network, tuning, mining or privileged actions.
#pragma once

#include <functional>
#include <signal.h>
#include <string>
#include <vector>

#include "../core/telemetry.h"
#include "dashboard.h"
#include "ui_preferences.h"
#include "runtime_settings.h"
#include "game_settings.h"
#include "pool_security_settings.h"
#include "language_settings.h"
#include "settings_messages.h"
#include "ui_field_messages.h"
#include "settings_change_messages.h"
#include "settings_action_messages.h"
#include "settings_diagnostic_messages.h"
#include "manual_market_settings.h"
#include "market_readiness_settings.h"
#include "electricity_settings.h"
#include "tariff_settings.h"
#include "credit_review.h"
#include "energy_review.h"
#include "energy_authorization_settings.h"
#include "energy_runtime_access.h"
#include "billing_review.h"
#include "meter_archive_settings.h"
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
#include "native_settings_text.h"
#endif

namespace om {

enum class SettingsPage { Browse, Review, Leave };
enum class SettingsResult { None, Close, Quit, OpenRuntime, OpenManualMarket, OpenElectricity, OpenTariff, OpenGame, OpenPoolSecurity, OpenLanguage };

class SettingsPanel {
   public:
    using Save = std::function<bool(const UiPreferences &, std::string *)>;
    bool visible = false;
    bool groupsFocused = true;
    int group = 0, field = 0;
    int reviewOffset = 0;
    SettingsPage page = SettingsPage::Browse;
    UiPreferences active, draft;
    std::string message;
    RuntimeSettingsPanel runtime;
    GameSettingsPanel game;
    PoolSecuritySettingsPanel poolSecurity;
    LanguageSettingsPanel language;
    ManualMarketSettingsPanel manual;
    MarketReadinessSettings marketReadiness;
    ElectricitySettingsPanel electricity;
    TariffSettingsPanel tariff;
    CreditReviewPanel credit;
    CreditReviewAccess creditAccess; // default empty; this does not construct or activate a credit owner
    EnergyReviewPanel energyReview;
    EnergyReviewAccess energyAccess; // independent, default empty; opening the page is not persistence authorization
    EnergyAuthorizationPanel energyAuthorization;
    EnergyAuthorizationAccess energyAuthorizationAccess; // injected memory-only helper admission; no automatic plan issuance
    BillingReviewPanel billingReview;
    MeterArchiveSettings meterArchive;
    BillingReviewAccess billingAccess; // default empty; caller retains ownership, stop/join is not a renderer operation

    void open(const UiPreferences &value) {
        active = draft = value;
        visible = true;
        groupsFocused = true;
        page = SettingsPage::Browse;
        reviewOffset = 0;
        message.clear();
        runtime.visible = false;
        game.visible = false;
        poolSecurity.visible=false;
        language.visible=false;
        manual.visible = false;
        marketReadiness.visible = false;
        electricity.visible = false;
        tariff.visible = false;
        credit.visible = false;
        energyReview.visible = false;
        energyAuthorization.visible = false;
        billingReview=BillingReviewPanel{};
        meterArchive.close();
    }
    bool dirty() const { return active != draft; }

    static const std::vector<std::string> &groups() {
        // Source extraction only: requested translations remain unactivated in the legacy byte renderer.
        static const std::vector<std::string> names=[](){std::vector<std::string> result;
            for(auto key:i18n::settingsGroupKeys())result.push_back(i18n::settingsEnglish(key));
            return result;}();
        return names;
    }
    int fields() const { return group == 3 ? 7 : group == 2 || group == 8 ? 6 : group == 0 ? 4 :
        (group == 1 || group == 5 || group == 6 || group == 7) ? 1 : group == 9 ? 5 : group == 10 ? 7 : 0; }
    RuntimeSettingsSection runtimeSection() const {
        if (group == 3) {
            if (field == 6) return RuntimeSettingsSection::PublicReward;
            if (field == 5) return RuntimeSettingsSection::MarketDns;
            if (field == 4) return RuntimeSettingsSection::EconomicMarketTiming;
            return field == 3 ? RuntimeSettingsSection::MarketRefresh : RuntimeSettingsSection::PublicTickers;
        }
        return group == 8 ? RuntimeSettingsSection::History : RuntimeSettingsSection::Controls;
    }
    void updateCreditReview(){if(credit.visible&&creditAccess.snapshot)credit.update(creditAccess.snapshot());}
    void updateEnergyReview(){if(energyReview.visible&&energyAccess.snapshot)energyReview.update(energyAccess.snapshot());}
    void updateEnergyAuthorization(){if(energyAuthorization.visible&&energyAuthorizationAccess.snapshot)energyAuthorization.update(energyAuthorizationAccess.snapshot());}
    void updateBillingReview(){if(billingReview.visible)billingReview.sync(billingAccess);}
    void stopBillingReview(){meterArchive.close();billingReview.key(3,billingAccess);}

    SettingsResult key(int key, const Save &save, const RuntimeSettingsPanel::Save &runtimeSave = {}, const ManualMarketSettingsPanel::Save &manualSave = {}, uint64_t nowUtc = 0, const ElectricitySettingsPanel::Save &electricitySave = {}, const TariffSettingsPanel::Save &tariffSave = {}, const GameSettingsPanel::Save &gameSave = {}, const PoolSecuritySettingsPanel::Save &poolSave = {},const LanguageSettingsPanel::Save &languageSave={}) {
        const auto result=routeKey(key,save,runtimeSave,manualSave,nowUtc,electricitySave,tariffSave,gameSave,poolSave,languageSave);
        if(result==SettingsResult::Quit)stopBillingReview();
        return result;
    }
    SettingsResult routeKey(int key,const Save &save,const RuntimeSettingsPanel::Save &runtimeSave,const ManualMarketSettingsPanel::Save &manualSave,uint64_t nowUtc,const ElectricitySettingsPanel::Save &electricitySave,const TariffSettingsPanel::Save &tariffSave,const GameSettingsPanel::Save &gameSave,const PoolSecuritySettingsPanel::Save &poolSave,const LanguageSettingsPanel::Save &languageSave){
        if(language.visible)return language.key(key,languageSave)==LanguageSettingsResult::Quit?SettingsResult::Quit:SettingsResult::None;
        if(poolSecurity.visible)return poolSecurity.key(key,poolSave)==PoolSecuritySettingsResult::Quit?SettingsResult::Quit:SettingsResult::None;
        if(game.visible)return game.key(key,gameSave)==GameSettingsResult::Quit?SettingsResult::Quit:SettingsResult::None;
        if(meterArchive.visible)return meterArchive.key(key)?SettingsResult::Quit:SettingsResult::None;
        if(billingReview.visible)return billingReview.key(key,billingAccess)==BillingReviewResult::Quit?SettingsResult::Quit:SettingsResult::None;
        if(energyAuthorization.visible){updateEnergyAuthorization();return energyAuthorization.key(key,energyAuthorizationAccess)==EnergyAuthorizationPanelResult::Quit?SettingsResult::Quit:SettingsResult::None;}
        if(energyReview.visible){updateEnergyReview();return energyReview.key(key,energyAccess)==EnergyReviewResult::Quit?SettingsResult::Quit:SettingsResult::None;}
        if(tariff.visible)return tariff.key(key,tariffSave,nowUtc)==TariffSettingsResult::Quit?SettingsResult::Quit:SettingsResult::None;
        if(credit.visible){updateCreditReview();return credit.key(key,creditAccess)==CreditReviewResult::Quit?SettingsResult::Quit:SettingsResult::None;}
        if (electricity.visible) return electricity.key(key,electricitySave,nowUtc) == ElectricitySettingsResult::Quit ? SettingsResult::Quit : SettingsResult::None;
        if (manual.visible) return manual.key(key, manualSave, nowUtc) == ManualMarketSettingsResult::Quit ? SettingsResult::Quit : SettingsResult::None;
        if (marketReadiness.visible) {
            if (key == 3 || key == 'q' || key == 'Q') return SettingsResult::Quit;
            marketReadiness.key(key);
            return SettingsResult::None;
        }
        if (runtime.visible) return runtime.key(key, runtimeSave) == RuntimeSettingsResult::Quit ? SettingsResult::Quit : SettingsResult::None;
        if (key == 3 || key == 'q' || key == 'Q') return SettingsResult::Quit;
        if (page == SettingsPage::Leave) {
            if (key == 'd' || key == 'D') { draft = active; visible = false; return SettingsResult::Close; }
            if (key == 27 || key == 'c' || key == 'C') { page = SettingsPage::Browse; return SettingsResult::None; }
            if (key == '\r' || key == '\n' || key == kKeyF2) page = SettingsPage::Review;
            return SettingsResult::None;
        }
        if (page == SettingsPage::Review) {
            if (key == 27) { page = SettingsPage::Browse; message.clear(); }
            else if (key == kKeyUp || key == kKeyPageUp) reviewOffset = std::max(0, reviewOffset - (key == kKeyUp ? 1 : 5));
            else if (key == kKeyDown || key == kKeyPageDown)
                reviewOffset = std::min(std::max(0, static_cast<int>(changes().size()) - 1), reviewOffset + (key == kKeyDown ? 1 : 5));
            else if (key == '\r' || key == '\n' || key == kKeyF2) {
                std::string error;
                if (save && save(draft, &error)) {
                    active = draft;
                    message = i18n::settingsEnglish(i18n::SettingsMessageKey::Saved);
                    page = SettingsPage::Browse;
                } else message = error.empty() ? i18n::settingsEnglish(i18n::SettingsMessageKey::SaveFailed) : error;
            }
            return SettingsResult::None;
        }
        if (key == 27) {
            if (dirty()) page = SettingsPage::Leave;
            else { visible = false; return SettingsResult::Close; }
        } else if (key == kKeyF2 || key == 'v' || key == 'V') {
            page = SettingsPage::Review;
            reviewOffset = 0;
        } else if (key == '\t' || key == kKeyBackTab) {
            groupsFocused = !groupsFocused;
        } else if (key == kKeyLeft || key == kKeyRight) {
            group = (group + (key == kKeyRight ? 1 : static_cast<int>(groups().size()) - 1)) % static_cast<int>(groups().size());
            field = 0;
        } else if (key == kKeyUp || key == kKeyDown) {
            const int count = groupsFocused ? static_cast<int>(groups().size()) : fields();
            int &index = groupsFocused ? group : field;
            if (count) index = (index + (key == kKeyDown ? 1 : count - 1)) % count;
            if (groupsFocused) field = 0;
        } else if (key == '\r' || key == '\n' || key == ' ') {
            if (groupsFocused) groupsFocused = false;
            else if (group == 1 || (group == 8 && field == 1)) return SettingsResult::OpenRuntime;
            else if (group == 3 && field == 0) return SettingsResult::OpenManualMarket;
            else if (group == 3 && field == 1) marketReadiness.open();
            else if (group == 3 && field >= 2) return SettingsResult::OpenRuntime;
            else if (group == 5) return SettingsResult::OpenGame;
            else if (group == 6) return SettingsResult::OpenPoolSecurity;
            else if (group == 7) return SettingsResult::OpenLanguage;
            else if (group == 2 && field == 5) meterArchive.open();
            else if ((group==2&&field==4)||(group==8&&field==5)) billingReview.open(billingAccess.snapshot?billingAccess.snapshot():nullptr);
            else if ((group==2&&field==3)||(group==8&&field==4)) energyAuthorization.open(energyAuthorizationAccess.snapshot?energyAuthorizationAccess.snapshot():nullptr);
            else if ((group==2&&field==2)||(group==8&&field==3)) energyReview.open(energyAccess.snapshot?energyAccess.snapshot():nullptr);
            else if (group == 2) return field==0?SettingsResult::OpenElectricity:SettingsResult::OpenTariff;
            else if (group == 8 && field == 2) credit.open(creditAccess.snapshot?creditAccess.snapshot():nullptr);
            else change();
        }
        return SettingsResult::None;
    }

    std::vector<std::string> changes() const {
        using ChangeKey=i18n::SettingsChangeMessageKey;
        std::vector<std::string> result;
        if (active.refreshMs != draft.refreshMs) result.push_back(i18n::settingsChangeEnglish(ChangeKey::Refresh,std::to_string(active.refreshMs),std::to_string(draft.refreshMs)+" ms"));
        if (active.color != draft.color) result.push_back(i18n::settingsChangeEnglish(ChangeKey::Color,on(active.color),on(draft.color)));
        if (active.showEvents != draft.showEvents) result.push_back(i18n::settingsChangeEnglish(ChangeKey::Events,on(active.showEvents),on(draft.showEvents)));
        if (active.hideWorker != draft.hideWorker) result.push_back(i18n::settingsChangeEnglish(ChangeKey::HideWorker,on(active.hideWorker),on(draft.hideWorker)));
        if (active.showDonationLink != draft.showDonationLink)
            result.push_back(i18n::settingsChangeEnglish(ChangeKey::DonationLink,on(active.showDonationLink),on(draft.showDonationLink)));
        const std::pair<ChangeKey, std::pair<bool, bool>> switches[] = {
            {ChangeKey::DetailsPage, {active.detailsEnabled, draft.detailsEnabled}}, {ChangeKey::LogPage, {active.logEnabled, draft.logEnabled}},
            {ChangeKey::DetailsIdentity, {active.detailsIdentity, draft.detailsIdentity}}, {ChangeKey::DetailsPool, {active.detailsPool, draft.detailsPool}},
            {ChangeKey::DetailsRestarts, {active.detailsRestarts, draft.detailsRestarts}}, {ChangeKey::DetailsErrors, {active.detailsErrors, draft.detailsErrors}},
            {ChangeKey::UnclassifiedLogs, {active.logUnclassified, draft.logUnclassified}}, {ChangeKey::LogTimestamps, {active.logTimestamps, draft.logTimestamps}},
            {ChangeKey::IsoUtcTime, {active.logIsoTime, draft.logIsoTime}}, {ChangeKey::LogFollow, {active.logFollow, draft.logFollow}}};
        for (const auto &item : switches) if (item.second.first != item.second.second)
            result.push_back(i18n::settingsChangeEnglish(item.first,on(item.second.first),on(item.second.second)));
        if (active.logSeverity != draft.logSeverity) result.push_back(i18n::settingsChangeEnglish(ChangeKey::LogLevel,level(active.logSeverity),level(draft.logSeverity)));
        if (active.logRows != draft.logRows) result.push_back(i18n::settingsChangeEnglish(ChangeKey::LogRecords,std::to_string(active.logRows),std::to_string(draft.logRows)));
        return result;
    }

    std::string render(int columns, int rows, ColorLevel color,
                       [[maybe_unused]] const LanguageSettingsContext *presentation = nullptr) const {
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        const bool nativeTerminal = presentation && presentation->nativeTerminal;
        const bool chinese = nativeTerminal && canRenderChineseSettings(presentation->requested);
        if (language.visible) {
            if (chinese) {
                if (auto localized = language.renderNative(columns, rows, color)) return std::move(*localized);
            }
            return language.render(columns, rows, color, nativeTerminal);
        }
#else
        if (language.visible) return language.render(columns, rows, color);
#endif
        if(poolSecurity.visible)return poolSecurity.render(columns,rows,color);
        if(game.visible)return game.render(columns,rows,color);
        if(meterArchive.visible)return meterArchive.render(columns,rows,color);
        if(billingReview.visible)return billingReview.render(columns,rows,color);
        if(energyAuthorization.visible)return energyAuthorization.render(columns,rows,color,energyAuthorizationAccess);
        if(energyReview.visible)return energyReview.render(columns,rows,color);
        if(tariff.visible)return tariff.render(columns,rows,color);
        if(credit.visible)return credit.render(columns,rows,color);
        if (electricity.visible) return electricity.render(columns,rows,color);
        if (manual.visible) return manual.render(columns, rows, color);
        if (marketReadiness.visible) return marketReadiness.render(columns, rows, color);
        if (runtime.visible) return runtime.render(columns, rows, color);
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        if (chinese) {
            if (auto localized = renderNative(columns, rows, color, presentation->requested)) return std::move(*localized);
        }
#endif
        using namespace dash_detail;
        const size_t width = static_cast<size_t>(std::max(20, columns) - 1);
        const bool compact = rows > 0 && rows < 20;
        using ShellKey=i18n::SettingsMessageKey;
        if (rows > 0 && rows < 12) return i18n::settingsEnglish(ShellKey::ShortTitle)+"\n"+i18n::settingsEnglish(ShellKey::ShortResize)+"\n"+i18n::settingsEnglish(ShellKey::ShortKeys)+"\n";
        const std::string footer = i18n::settingsEnglish(page==SettingsPage::Review?ShellKey::FooterReview:ShellKey::FooterBrowse);
        const auto footerRows = wrapText(footer, width);
        const size_t budget = rows > 0 ? static_cast<size_t>(std::max(1, rows - static_cast<int>(footerRows.size()) - 2)) : 1000;
        std::vector<Line> body;
        body.push_back(one(i18n::settingsEnglish(ShellKey::Title) + (dirty()?i18n::settingsEnglish(ShellKey::UnsavedSuffix):std::string{}), Tone::Canary));
        if (!compact) {
            body.push_back(one(i18n::settingsEnglish(ShellKey::SeparateSaves), Tone::Plain));
            body.push_back(one(""));
        }
        if (page == SettingsPage::Review) {
            const auto diff = changes();
            body.push_back(one(i18n::settingsEnglishField(ShellKey::ReviewHeading,std::to_string(diff.size())), Tone::Canary));
            if (diff.empty()) body.push_back(one(i18n::settingsEnglish(ShellKey::NoChanges)));
            const size_t start = diff.empty() ? 0 : std::min(static_cast<size_t>(reviewOffset), diff.size() - 1);
            for (size_t i = start; i < diff.size(); ++i)
                for (const auto &line : wrapText(diff[i], width)) body.push_back(one(line));
            body.push_back(one(i18n::settingsEnglish(ShellKey::Untouched)));
        } else if (page == SettingsPage::Leave) {
            body.push_back(one(i18n::settingsEnglish(ShellKey::Unsaved), Tone::Canary));
            body.push_back(one(i18n::settingsEnglish(ShellKey::LeaveKeys)));
        } else {
            const auto content = fieldsText(width);
            if (width >= 80 && !compact) {
                const size_t count = std::max(groups().size(), content.size());
                for (size_t i = 0; i < count; ++i) {
                    const bool selected = static_cast<int>(i) == group;
                    Line line;
                    const std::string label = i < groups().size() ? std::string(selected ? "> " : "  ") + groups()[i] : "";
                    line.push_back({padRight(label, 24), selected ? Tone::Canary : Tone::Plain});
                    if (i < content.size()) line.push_back(content[i]);
                    body.push_back(line);
                }
            } else {
                body.push_back(one(i18n::settingsEnglishField(ShellKey::GroupHeading,groups()[group]), Tone::Canary));
                const size_t available = budget > body.size() + 1 ? budget - body.size() - 1 : 1;
                const size_t start = !groupsFocused && static_cast<size_t>(field) >= available ? static_cast<size_t>(field) - available + 1 : 0;
                for (size_t i = start; i < content.size() && i < start + available; ++i) body.push_back(Line{content[i]});
            }
            body.push_back(one(i18n::settingsEnglish(groupsFocused?ShellKey::FocusGroups:ShellKey::FocusFields), Tone::Plain));
        }
        if (body.size() > budget) body.resize(budget);
        std::string output;
        for (const auto &line : body) output += paintLine(fitLine(line, width), color) + "\n";
        const std::string note = message.empty() ? i18n::settingsEnglish(ShellKey::PrivacyNote) : message;
        output += paint(clip(note, width), Tone::Plain, color) + "\n";
        for (const auto &line : footerRows) output += paint(line, Tone::Plain, color) + "\n";
        return output;
    }

   private:
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
    std::optional<std::string> renderNative(int columns, int rows, ColorLevel color, const LanguagePreferences &) const;
#endif
    static std::string on(bool value) { return i18n::uiFieldEnglish(value?i18n::UiFieldMessageKey::On:i18n::UiFieldMessageKey::Off); }
    static std::string level(unsigned value) { return i18n::uiFieldEnglish(value==1?i18n::UiFieldMessageKey::Warnings:value==2?i18n::UiFieldMessageKey::Errors:i18n::UiFieldMessageKey::All); }
    void change() {
        message.clear();
        if (group == 8) draft.hideWorker = !draft.hideWorker;
        else if (group == 0) {
            if (field == 0) {
                const unsigned choices[] = {100, 250, 500, 1000};
                for (size_t i = 0; i < 4; ++i) if (draft.refreshMs == choices[i]) { draft.refreshMs = choices[(i + 1) % 4]; break; }
            } else if (field == 1) draft.color = !draft.color;
            else if (field == 2) draft.showEvents = !draft.showEvents;
            else if (field == 3) draft.showDonationLink = !draft.showDonationLink;
        } else if (group == 9) {
            bool *values[] = {&draft.detailsEnabled, &draft.detailsIdentity, &draft.detailsPool, &draft.detailsRestarts, &draft.detailsErrors};
            *values[field] = !*values[field];
        } else if (group == 10) {
            if (field == 0) draft.logEnabled = !draft.logEnabled;
            else if (field == 1) draft.logSeverity = (draft.logSeverity + 1) % 3;
            else if (field == 2) draft.logUnclassified = !draft.logUnclassified;
            else if (field == 3) {
                const unsigned choices[] = {25, 50, 100, 200};
                for (size_t i = 0; i < 4; ++i) if (draft.logRows == choices[i]) { draft.logRows = choices[(i + 1) % 4]; break; }
            } else if (field == 4) draft.logTimestamps = !draft.logTimestamps;
            else if (field == 5) draft.logIsoTime = !draft.logIsoTime;
            else if (field == 6) draft.logFollow = !draft.logFollow;
            else message = i18n::settingsActionEnglish(i18n::SettingsActionMessageKey::RawDrain);
        } else message = i18n::settingsActionEnglish(i18n::SettingsActionMessageKey::NotChanged);
    }
    std::vector<dash_detail::Seg> fieldsText(size_t width) const {
        using namespace dash_detail;
        using FieldKey=i18n::UiFieldMessageKey;
        using ActionKey=i18n::SettingsActionMessageKey;
        std::vector<Seg> result;
        auto row = [&](int index, const std::string &text) {
            result.push_back({std::string(!groupsFocused && field == index ? "> " : "  ") + text,
                              !groupsFocused && field == index ? Tone::Canary : Tone::Plain});
        };
        auto toggle = [&](int index, FieldKey key, bool value) { row(index, i18n::uiFieldEnglish(key,value?"x":" ")); };
        if (group == 0) {
            row(0, i18n::uiFieldEnglish(FieldKey::Refresh,std::to_string(draft.refreshMs)+" ms"));
            toggle(1,FieldKey::Color,draft.color);
            toggle(2,FieldKey::Events,draft.showEvents);
            toggle(3,FieldKey::DonationLink,draft.showDonationLink);
            result.push_back({"", Tone::Plain});
            result.push_back({i18n::uiFieldEnglish(FieldKey::SamplingNotice), Tone::Plain});
            result.push_back({i18n::uiFieldEnglish(FieldKey::IntensityNotice), Tone::Plain});
        } else if (group == 8) {
            row(0, i18n::settingsActionEnglish(ActionKey::HideWorker,draft.hideWorker?"x":" "));
            row(1, i18n::settingsActionEnglish(ActionKey::HistoryDefaults));
            row(2, i18n::settingsActionEnglish(ActionKey::CreditStatus));
            row(3, i18n::settingsActionEnglish(ActionKey::EnergyStatus));
            row(4, i18n::settingsActionEnglish(ActionKey::EnergyAuthorization));
            row(5, i18n::settingsActionEnglish(ActionKey::BillingReview));
            result.push_back({i18n::settingsActionEnglish(ActionKey::PrivacyPresentation), Tone::Plain});
            result.push_back({i18n::settingsActionEnglish(ActionKey::PrivacyNotAnonymized), Tone::Plain});
        } else if (group == 1) {
            row(0, i18n::settingsActionEnglish(ActionKey::HostWait));
            result.push_back({i18n::settingsActionEnglish(ActionKey::ManualControls), Tone::Plain});
            result.push_back({i18n::settingsActionEnglish(ActionKey::NextStart), Tone::Plain});
        } else if (group == 3) {
            row(0, i18n::settingsActionEnglish(ActionKey::ManualReferences));
            row(1, i18n::marketReadinessEnglish(i18n::MarketReadinessMessageKey::Entry));
            row(2, i18n::marketTickerSettingsEnglish(i18n::MarketTickerSettingsKey::Entry));
            row(3, i18n::marketTickerSettingsEnglish(i18n::MarketTickerSettingsKey::RefreshEntry));
            using TickerKey=i18n::MarketTickerSettingsKey;
            row(4, i18n::marketTickerSettingsEnglish(width<34?TickerKey::EconomicTimingCompact:TickerKey::EconomicTimingEntry));
            row(5, i18n::marketTickerSettingsEnglish(width<34?TickerKey::DnsTitleCompact:TickerKey::DnsEntry));
            row(6, i18n::marketTickerSettingsEnglish(width<34?TickerKey::RewardCompactTitle:TickerKey::RewardEntry));
            result.push_back({i18n::settingsActionEnglish(ActionKey::DeclaredMarket), Tone::Plain});
            result.push_back({i18n::settingsActionEnglish(ActionKey::NoMarket), Tone::Plain});
        } else if (group == 5) {
            row(0,i18n::settingsActionEnglish(ActionKey::GameDefaults));
            result.push_back({i18n::settingsActionEnglish(ActionKey::GameConfigured),Tone::Plain});
            result.push_back({i18n::settingsActionEnglish(ActionKey::GameRefusal),Tone::Plain});
        } else if(group==6){
            row(0,i18n::settingsActionEnglish(ActionKey::PoolDeclarations));
            result.push_back({i18n::settingsActionEnglish(ActionKey::PoolConsent),Tone::Plain});
            result.push_back({i18n::settingsActionEnglish(ActionKey::PoolRefusal),Tone::Plain});
        } else if(group==7){
            row(0,i18n::settingsActionEnglish(ActionKey::LanguageRequests));
            result.push_back({i18n::settingsActionEnglish(ActionKey::LanguageSeparate),Tone::Plain});
            result.push_back({i18n::settingsActionEnglish(ActionKey::LanguageEffective),Tone::Plain});
        } else if (group == 2) {
            row(0,i18n::settingsActionEnglish(ActionKey::SessionEnergy));
            row(1,i18n::settingsActionEnglish(ActionKey::CombinedTariff));
            row(2,i18n::settingsActionEnglish(ActionKey::EnergyRecovery));
            row(3,i18n::settingsActionEnglish(ActionKey::EnergyAuthorization));
            row(4,i18n::settingsActionEnglish(ActionKey::BillingReview));
            row(5,"Open saved meter bill [Enter]");
            if (field == 5) {
                result.push_back({"Verify one local archive to review whole-meter charges.", Tone::Plain});
            } else {
                result.push_back({i18n::settingsActionEnglish(ActionKey::EnergyNextStart),Tone::Plain});
                result.push_back({i18n::settingsActionEnglish(ActionKey::EnergyNotWhole),Tone::Plain});
            }
        } else if (group == 9) {
            toggle(0, FieldKey::DetailsPage, draft.detailsEnabled);
            toggle(1, FieldKey::DeviceIdentity, draft.detailsIdentity);
            toggle(2, FieldKey::PoolState, draft.detailsPool);
            toggle(3, FieldKey::Restarts, draft.detailsRestarts);
            toggle(4, FieldKey::LastError, draft.detailsErrors);
            result.push_back({i18n::uiFieldEnglish(FieldKey::SafetyNotice), Tone::Plain});
        } else if (group == 10) {
            toggle(0, FieldKey::LogPage, draft.logEnabled);
            row(1, i18n::uiFieldEnglish(FieldKey::Severity,level(draft.logSeverity)));
            toggle(2, FieldKey::IncludeUnclassified, draft.logUnclassified);
            row(3, i18n::uiFieldEnglish(FieldKey::Records,std::to_string(draft.logRows)));
            toggle(4, FieldKey::ObservedTime, draft.logTimestamps);
            row(5, i18n::uiFieldEnglish(FieldKey::TimeFormat,draft.logIsoTime?"ISO UTC":"UTC HH:MM:SS"));
            toggle(6, FieldKey::Follow, draft.logFollow);
            result.push_back({i18n::uiFieldEnglish(FieldKey::RawSeverity), Tone::Plain});
            result.push_back({i18n::uiFieldEnglish(FieldKey::FreezeNotice), Tone::Plain});
        } else {
            result.push_back({i18n::settingsActionEnglish(ActionKey::Unimplemented), Tone::Plain});
            result.push_back({i18n::settingsActionEnglish(ActionKey::NoActionable), Tone::Plain});
            result.push_back({i18n::settingsActionEnglish(ActionKey::SafetyRequired), Tone::Plain});
            result.push_back({i18n::settingsActionEnglish(ActionKey::Roadmap), Tone::Plain});
        }
        return result;
    }
};

inline std::string settingsFrameBytes(const std::string &text) {
    std::string out;
    for (char ch : text) {
        if (ch == '\n') out += "\x1b[K";
        out += ch;
    }
    return "\x1b[H" + out + "\x1b[K\x1b[J";
}

inline void printSettingsFrame(const std::string &text) {
    printf("%s", settingsFrameBytes(text).c_str()); // standalone preview only; live entries use ConsoleOutput
    fflush(stdout);
}

inline void openRuntimeControls(SettingsPanel *panel, RuntimePreferencesStore *store, const RuntimeContext &context) {
    if (!store) { panel->message = i18n::settingsDiagnosticEnglish(i18n::SettingsDiagnosticMessageKey::RuntimeNoTarget); return; }
    RuntimePreferences configured;
    std::string error;
    if (!store->load(&configured, &error)) { panel->message = i18n::settingsDiagnosticEnglishPrefix(i18n::SettingsDiagnosticMessageKey::RuntimeError) + error; return; }
    panel->runtime.open(configured, context, panel->runtimeSection());
}

inline void openManualMarketControls(SettingsPanel *panel, ManualMarketStore *store, const ManualMarketContext &context) {
    if (!store) { panel->message = i18n::settingsDiagnosticEnglish(i18n::SettingsDiagnosticMessageKey::ManualNoTarget); return; }
    ManualMarketPreferences configured; std::string error;
    if (!store->load(&configured,&error)) { panel->message = i18n::settingsDiagnosticEnglishPrefix(i18n::SettingsDiagnosticMessageKey::ManualError)+error; return; }
    panel->manual.open(configured,context);
}
inline void openGameControls(SettingsPanel *panel,GamePreferencesStore *store,const GameSettingsContext &context){
    if(!store){panel->message=i18n::settingsDiagnosticEnglish(i18n::SettingsDiagnosticMessageKey::GameNoTarget);return;}
    GamePreferences value;std::string error;
    if(!store->load(&value,&error)){panel->message=i18n::settingsDiagnosticEnglishPrefix(i18n::SettingsDiagnosticMessageKey::GameError)+error;return;}
    panel->game.open(std::move(value),context);
}
inline void openPoolSecurityControls(SettingsPanel *panel,PoolSecurityPreferencesStore *store,const PoolSecuritySettingsContext &context){
    if(!store){panel->message=i18n::settingsDiagnosticEnglish(i18n::SettingsDiagnosticMessageKey::PoolNoTarget);return;}
    PoolSecurityPreferences value;std::string error;
    if(!store->load(&value,&error)){panel->message=i18n::settingsDiagnosticEnglishPrefix(i18n::SettingsDiagnosticMessageKey::PoolError)+error;return;}
    panel->poolSecurity.open(std::move(value),context);
}
inline void openLanguageControls(SettingsPanel *panel,LanguagePreferencesStore *store,const LanguageSettingsContext &context){
    if(!store){panel->message=i18n::settingsDiagnosticEnglish(i18n::SettingsDiagnosticMessageKey::LanguageNoTarget);return;}
    LanguagePreferences value;std::string error;
    if(!store->load(&value,&error)){panel->message=i18n::settingsDiagnosticEnglishPrefix(i18n::SettingsDiagnosticMessageKey::LanguageError)+error;return;}
    panel->language.open(std::move(value),context);
}
inline void openElectricityControls(SettingsPanel *panel,ElectricityPreferencesStore *store,const ElectricitySettingsContext &context) {
    if(!store){panel->message=i18n::settingsDiagnosticEnglish(i18n::SettingsDiagnosticMessageKey::ElectricityNoTarget);return;}
    ElectricityPreferences p;std::string error;
    if(!store->load(&p,&error)){panel->message=i18n::settingsDiagnosticEnglishPrefix(i18n::SettingsDiagnosticMessageKey::ElectricityError)+error;return;}
    panel->electricity.open(p,context);
}
inline void openTariffControls(SettingsPanel *panel,TariffDeclarationStore *store){
    if(!store){panel->message=i18n::settingsDiagnosticEnglish(i18n::SettingsDiagnosticMessageKey::TariffNoTarget);return;}
    JsonValue value;std::string error;
    if(!store->load(&value,&error)){panel->message=i18n::settingsDiagnosticEnglishPrefix(i18n::SettingsDiagnosticMessageKey::TariffError)+error;return;}
    panel->tariff.open(std::move(value));
}

}  // namespace om
