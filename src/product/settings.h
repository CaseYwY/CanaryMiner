// Keyboard settings state machine + pure renderer. No network, tuning, mining or privileged actions.
#pragma once

#include <functional>
#include <signal.h>
#include <string>
#include <variant>
#include <vector>

#include "../core/telemetry.h"
#include "dashboard.h"
#include "preference_save_notice.h"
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
using DisplaySaveNotice = PreferenceSaveNotice;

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
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
    DisplaySaveNotice displaySaveNotice = DisplaySaveNotice::None;
    bool runtimeLoadUnavailable = false;
    bool manualLoadUnavailable = false;
    bool electricityLoadUnavailable = false;
    bool tariffLoadUnavailable = false;
    bool gameLoadUnavailable = false;
    bool poolLoadUnavailable = false;
#endif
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
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        displaySaveNotice = DisplaySaveNotice::None;
        runtimeLoadUnavailable = false;
        manualLoadUnavailable = false;
        electricityLoadUnavailable = false;
        tariffLoadUnavailable = false;
        gameLoadUnavailable = false;
        poolLoadUnavailable = false;
#endif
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

#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
    uint64_t nativeReviewFrameMarker() const {
        if (poolSecurity.visible) return poolSecurity.nativeMigrationFrameMarker();
        if (energyAuthorization.visible) return energyAuthorization.nativeReviewFrameMarker();
        if (tariff.visible) return tariff.nativeReviewFrameMarker();
        if (manual.visible) return manual.nativeReviewFrameMarker();
        if (electricity.visible) return electricity.nativeReviewFrameMarker();
        if (runtime.visible && nativeRuntimeSettingsSection(runtime.section())) return runtime.nativeReviewFrameMarker();
        return 0;
    }
    bool nativeReviewNeedsInputDrain() const {
        if(poolSecurity.visible)return false;
        if(energyAuthorization.visible)return energyAuthorization.nativeReviewNeedsInputDrain();
        return tariff.visible&&tariff.nativeReviewNeedsInputDrain();
    }
    void observeNativeReviewFrame(uint64_t marker, int columns, int rows) {
        if (poolSecurity.visible) poolSecurity.observeNativeMigrationFrame(marker, columns, rows);
        else if (energyAuthorization.visible) energyAuthorization.observeNativeReviewFrame(marker, columns, rows);
        else if (tariff.visible) tariff.observeNativeReviewFrame(marker, columns, rows);
        else if (manual.visible) manual.observeNativeReviewFrame(marker, columns, rows);
        else if (electricity.visible) electricity.observeNativeReviewFrame(marker, columns, rows);
        else if (runtime.visible && nativeRuntimeSettingsSection(runtime.section()))
            runtime.observeNativeReviewFrame(marker, columns, rows);
    }
#endif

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

    SettingsResult key(int key, const Save &save, const RuntimeSettingsPanel::Save &runtimeSave = {}, const ManualMarketSettingsPanel::Save &manualSave = {}, uint64_t nowUtc = 0, const ElectricitySettingsPanel::Save &electricitySave = {}, const TariffSettingsPanel::Save &tariffSave = {}, const GameSettingsPanel::Save &gameSave = {}, const PoolSecuritySettingsPanel::Save &poolSave = {}, const LanguageSettingsPanel::Save &languageSave = {},
                       const LanguageSettingsContext *presentation = nullptr) {
        const auto result=routeKey(key,save,runtimeSave,manualSave,nowUtc,electricitySave,tariffSave,gameSave,poolSave,languageSave,presentation);
        if(result==SettingsResult::Quit)stopBillingReview();
        return result;
    }
    SettingsResult routeKey(int key,const Save &save,const RuntimeSettingsPanel::Save &runtimeSave,const ManualMarketSettingsPanel::Save &manualSave,uint64_t nowUtc,const ElectricitySettingsPanel::Save &electricitySave,const TariffSettingsPanel::Save &tariffSave,const GameSettingsPanel::Save &gameSave,const PoolSecuritySettingsPanel::Save &poolSave,const LanguageSettingsPanel::Save &languageSave,
                            [[maybe_unused]] const LanguageSettingsContext *presentation = nullptr) {
        const auto nativeReview = [&] {
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
            return presentation && presentation->nativeTerminal && canRenderChineseSettings(presentation->requested);
#else
            return false;
#endif
        };
        if(language.visible)return language.key(key,languageSave)==LanguageSettingsResult::Quit?SettingsResult::Quit:SettingsResult::None;
        if (poolSecurity.visible) {
            const bool localized = nativeReview();
            const auto result = poolSecurity.key(key, poolSave, localized);
            if (localized && result == PoolSecuritySettingsResult::Close) message.clear();
            return result == PoolSecuritySettingsResult::Quit ? SettingsResult::Quit : SettingsResult::None;
        }
        if (game.visible) {
            const bool localized = nativeReview();
            const auto result = game.key(key, gameSave, localized);
            // The bridge mirrors Game notices to the parent for the legacy renderer. A closed
            // localized editor must not leave a stale pending notice in the root panel.
            if (localized && result == GameSettingsResult::Close) message.clear();
            return result == GameSettingsResult::Quit ? SettingsResult::Quit : SettingsResult::None;
        }
        if(meterArchive.visible)return meterArchive.key(key)?SettingsResult::Quit:SettingsResult::None;
        if(billingReview.visible)return billingReview.key(key,billingAccess)==BillingReviewResult::Quit?SettingsResult::Quit:SettingsResult::None;
        if (energyAuthorization.visible) {
            updateEnergyAuthorization();
            return energyAuthorization.key(key, energyAuthorizationAccess, nativeReview()) == EnergyAuthorizationPanelResult::Quit
                ? SettingsResult::Quit : SettingsResult::None;
        }
        if(energyReview.visible){updateEnergyReview();return energyReview.key(key,energyAccess)==EnergyReviewResult::Quit?SettingsResult::Quit:SettingsResult::None;}
        if(tariff.visible){
            const bool localized=nativeReview();
            const auto result=tariff.key(key,tariffSave,nowUtc,localized);
            if(localized&&result==TariffSettingsResult::Close)message.clear();
            return result==TariffSettingsResult::Quit?SettingsResult::Quit:SettingsResult::None;
        }
        if(credit.visible){updateCreditReview();return credit.key(key,creditAccess)==CreditReviewResult::Quit?SettingsResult::Quit:SettingsResult::None;}
        if (electricity.visible) {
            const bool localized = nativeReview();
            const auto result = electricity.key(key, electricitySave, nowUtc, localized);
            if (localized && result == ElectricitySettingsResult::Close) message.clear();
            return result == ElectricitySettingsResult::Quit ? SettingsResult::Quit : SettingsResult::None;
        }
        if (manual.visible) {
            const bool localized = nativeReview();
            const auto result = manual.key(key, manualSave, nowUtc, localized);
            if (localized && result == ManualMarketSettingsResult::Close) message.clear();
            return result == ManualMarketSettingsResult::Quit ? SettingsResult::Quit : SettingsResult::None;
        }
        if (marketReadiness.visible) {
            if (key == 3 || key == 'q' || key == 'Q') return SettingsResult::Quit;
            marketReadiness.key(key, nativeReview());
            return SettingsResult::None;
        }
        if (runtime.visible) {
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
            const bool localized = nativeReview() && nativeRuntimeSettingsSection(runtime.section());
#else
            constexpr bool localized = false;
#endif
            const auto result = runtime.key(key, runtimeSave, localized);
            if (localized && result == RuntimeSettingsResult::Close) message.clear();
            return result == RuntimeSettingsResult::Quit ? SettingsResult::Quit : SettingsResult::None;
        }
        if (key == 3 || key == 'q' || key == 'Q') return SettingsResult::Quit;
        if (page == SettingsPage::Leave) {
            if (key == 'd' || key == 'D') { draft = active; visible = false; return SettingsResult::Close; }
            if (key == 27 || key == 'c' || key == 'C') { page = SettingsPage::Browse; return SettingsResult::None; }
            if (key == '\r' || key == '\n' || key == kKeyF2) page = SettingsPage::Review;
            return SettingsResult::None;
        }
        if (page == SettingsPage::Review) {
            const int pageStep = nativeReview() ? 1 : 5;
            if (key == 27) { page = SettingsPage::Browse; message.clear(); }
            else if (key == kKeyUp || key == kKeyPageUp) reviewOffset = std::max(0, reviewOffset - (key == kKeyUp ? 1 : pageStep));
            else if (key == kKeyDown || key == kKeyPageDown)
                reviewOffset = std::min(std::max(0, static_cast<int>(displayChanges().size()) - 1), reviewOffset + (key == kKeyDown ? 1 : pageStep));
            else if (key == '\r' || key == '\n' || key == kKeyF2) {
                std::string error;
                if (save && save(draft, &error)) {
                    active = draft;
                    message = i18n::settingsEnglish(i18n::SettingsMessageKey::Saved);
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
                    displaySaveNotice = DisplaySaveNotice::None;
#endif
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
        std::vector<std::string> result;
        for (const auto &change : displayChanges()) {
            result.push_back(i18n::settingsChangeEnglish(change.key,
                englishChangeValue(change.key, change.before, false), englishChangeValue(change.key, change.after, true)));
        }
        return result;
    }

  private:
    struct DisplayChange {
        i18n::SettingsChangeMessageKey key;
        unsigned before, after;
    };

    std::vector<DisplayChange> displayChanges() const {
        using ChangeKey=i18n::SettingsChangeMessageKey;
        const DisplayChange candidates[] = {
            {ChangeKey::Refresh, active.refreshMs, draft.refreshMs},
            {ChangeKey::Color, active.color, draft.color},
            {ChangeKey::Events, active.showEvents, draft.showEvents},
            {ChangeKey::HideWorker, active.hideWorker, draft.hideWorker},
            {ChangeKey::DonationLink, active.showDonationLink, draft.showDonationLink},
            {ChangeKey::DetailsPage, active.detailsEnabled, draft.detailsEnabled},
            {ChangeKey::LogPage, active.logEnabled, draft.logEnabled},
            {ChangeKey::DetailsIdentity, active.detailsIdentity, draft.detailsIdentity},
            {ChangeKey::DetailsPool, active.detailsPool, draft.detailsPool},
            {ChangeKey::DetailsRestarts, active.detailsRestarts, draft.detailsRestarts},
            {ChangeKey::DetailsErrors, active.detailsErrors, draft.detailsErrors},
            {ChangeKey::UnclassifiedLogs, active.logUnclassified, draft.logUnclassified},
            {ChangeKey::LogTimestamps, active.logTimestamps, draft.logTimestamps},
            {ChangeKey::IsoUtcTime, active.logIsoTime, draft.logIsoTime},
            {ChangeKey::LogFollow, active.logFollow, draft.logFollow},
            {ChangeKey::LogLevel, active.logSeverity, draft.logSeverity},
            {ChangeKey::LogRecords, active.logRows, draft.logRows}};
        std::vector<DisplayChange> result;
        for (const auto &change : candidates)
            if (change.before != change.after) result.push_back(change);
        return result;
    }

  public:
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
        if (poolSecurity.visible) {
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
            if (chinese) {
                if (auto localized = poolSecurity.renderNative(columns, rows, color, presentation->requested))
                    return std::move(*localized);
            }
            poolSecurity.clearNativeViewport();
#endif
            return poolSecurity.render(columns, rows, color);
        }
        if (game.visible) {
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
            if (chinese) {
                if (auto localized = game.renderNative(columns, rows, color, presentation->requested))
                    return std::move(*localized);
            }
#endif
            return game.render(columns, rows, color);
        }
        if(meterArchive.visible)return meterArchive.render(columns,rows,color);
        if(billingReview.visible)return billingReview.render(columns,rows,color);
        if (energyAuthorization.visible) {
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
            if (chinese) {
                if (auto localized = energyAuthorization.renderNative(columns, rows, color, energyAuthorizationAccess,
                                                                      presentation->requested))
                    return std::move(*localized);
                energyAuthorization.clearNativeViewport();
                return u8"能耗授权\n请放大终端。\n[Q] 停止\n";
            }
            energyAuthorization.clearNativeViewport();
#endif
            return energyAuthorization.render(columns, rows, color, energyAuthorizationAccess);
        }
        if(energyReview.visible)return energyReview.render(columns,rows,color);
        if(tariff.visible){
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
            if(chinese){
                if(auto localized=tariff.renderNative(columns,rows,color,presentation->requested))return std::move(*localized);
                tariff.clearNativeReviewFrame();
                return u8"\u7535\u4ef7\u7533\u62a5\n\u8bf7\u653e\u5927\u7ec8\u7aef\u3002\n[Q] \u505c\u6b62\n";
            }
            tariff.clearNativeReviewFrame();
#endif
            return tariff.render(columns,rows,color);
        }
        if(credit.visible)return credit.render(columns,rows,color);
        if (electricity.visible) {
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
            if (chinese) {
                if (auto localized = electricity.renderNative(columns, rows, color, presentation->requested))
                    return std::move(*localized);
            }
            electricity.clearNativeViewport();
#endif
            return electricity.render(columns, rows, color);
        }
        if (manual.visible) {
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
            if (chinese) {
                if (auto localized = manual.renderNative(columns, rows, color, presentation->requested))
                    return std::move(*localized);
            }
            manual.clearNativeViewport();
#endif
            return manual.render(columns, rows, color);
        }
        if (marketReadiness.visible) {
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
            if (chinese) {
                if (auto localized = marketReadiness.renderNative(columns, rows, color, presentation->requested))
                    return std::move(*localized);
            }
#endif
            return marketReadiness.render(columns, rows, color);
        }
        if (runtime.visible) {
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
            if (chinese && nativeRuntimeSettingsSection(runtime.section())) {
                if (auto localized = runtime.renderNative(columns, rows, color, presentation->requested))
                    return std::move(*localized);
            }
            runtime.clearNativeViewport();
#endif
            return runtime.render(columns, rows, color);
        }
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
    static i18n::UiFieldMessageKey severityKey(unsigned value) {
        using Key = i18n::UiFieldMessageKey;
        return value == 1 ? Key::Warnings : value == 2 ? Key::Errors : Key::All;
    }
    static std::string englishChangeValue(i18n::SettingsChangeMessageKey key, unsigned value, bool after) {
        using ChangeKey = i18n::SettingsChangeMessageKey;
        using FieldKey = i18n::UiFieldMessageKey;
        if (key == ChangeKey::Refresh) return std::to_string(value) + (after ? " ms" : "");
        if (key == ChangeKey::LogRecords) return std::to_string(value);
        return i18n::uiFieldEnglish(key == ChangeKey::LogLevel ? severityKey(value) : value ? FieldKey::On : FieldKey::Off);
    }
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
    using DisplayFieldKey = std::variant<std::monostate, i18n::UiFieldMessageKey, i18n::SettingsActionMessageKey>;
    struct DisplayField {
        int index;
        DisplayFieldKey key;
        std::string value{};
    };

    std::vector<DisplayField> displayFields() const {
        using FieldKey = i18n::UiFieldMessageKey;
        using ActionKey = i18n::SettingsActionMessageKey;
        const auto mark = [](bool value) { return value ? "x" : " "; };
        switch (group) {
            case 0:
                return {{0, FieldKey::Refresh, std::to_string(draft.refreshMs) + " ms"},
                        {1, FieldKey::Color, mark(draft.color)}, {2, FieldKey::Events, mark(draft.showEvents)},
                        {3, FieldKey::DonationLink, mark(draft.showDonationLink)}, {-1, std::monostate{}},
                        {-1, FieldKey::SamplingNotice}, {-1, FieldKey::IntensityNotice}};
            case 8:
                return {{0, ActionKey::HideWorker, mark(draft.hideWorker)}, {1, ActionKey::HistoryDefaults},
                        {2, ActionKey::CreditStatus}, {3, ActionKey::EnergyStatus}, {4, ActionKey::EnergyAuthorization},
                        {5, ActionKey::BillingReview}, {-1, ActionKey::PrivacyPresentation}, {-1, ActionKey::PrivacyNotAnonymized}};
            case 9:
                return {{0, FieldKey::DetailsPage, mark(draft.detailsEnabled)}, {1, FieldKey::DeviceIdentity, mark(draft.detailsIdentity)},
                        {2, FieldKey::PoolState, mark(draft.detailsPool)}, {3, FieldKey::Restarts, mark(draft.detailsRestarts)},
                        {4, FieldKey::LastError, mark(draft.detailsErrors)}, {-1, FieldKey::SafetyNotice}};
            case 10:
                return {{0, FieldKey::LogPage, mark(draft.logEnabled)}, {1, FieldKey::Severity},
                        {2, FieldKey::IncludeUnclassified, mark(draft.logUnclassified)},
                        {3, FieldKey::Records, std::to_string(draft.logRows)}, {4, FieldKey::ObservedTime, mark(draft.logTimestamps)},
                        {5, FieldKey::TimeFormat, draft.logIsoTime ? "ISO UTC" : "UTC HH:MM:SS"},
                        {6, FieldKey::Follow, mark(draft.logFollow)}, {-1, FieldKey::RawSeverity}, {-1, FieldKey::FreezeNotice}};
            default:
                return {};
        }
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
        const auto display = displayFields();
        if (!display.empty()) {
            for (const auto &item : display) {
                std::string text;
                if (const auto *key = std::get_if<FieldKey>(&item.key))
                    text = i18n::uiFieldEnglish(*key, *key == FieldKey::Severity
                        ? i18n::uiFieldEnglish(severityKey(draft.logSeverity)) : item.value);
                else if (const auto *key = std::get_if<ActionKey>(&item.key))
                    text = i18n::settingsActionEnglish(*key, item.value);
                if (item.index >= 0) row(item.index, text);
                else result.push_back({std::move(text), Tone::Plain});
            }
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
