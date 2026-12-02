#pragma once
#include "dashboard.h"
#include "electricity_preferences.h"
#include "electricity_field_messages.h"
#include "electricity_notice_messages.h"
#include "electricity_panel_messages.h"
#include "electricity_value_messages.h"
#include "electricity_context_messages.h"
#include "electricity_tariff_messages.h"
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
#include "language_preferences.h"
#include "native_review_delivery.h"
#include "preference_save_notice.h"
#endif
#include <functional>
namespace om {
enum class ElectricitySettingsResult { None, Close, Quit };
enum class ElectricitySettingsPage { Browse, Edit, TariffKey, Review, Leave };
struct ElectricitySettingsContext {bool running=false,cliNoEnergy=false;ElectricityPreferences effective;};
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
enum class NativeElectricityNotice {
    None, ConflictBaselineAccepted, ClockUnavailable, ActionUnavailable, NewVersionRequired,
};
#endif
class ElectricitySettingsPanel {
   public:
    using Save=std::function<bool(ElectricityPreferences &,std::string *)>;
    using NoticeKey=i18n::ElectricityNoticeMessageKey;
    using PanelKey=i18n::ElectricityPanelMessageKey;
    bool visible=false,replaceInput=true,inputRejected=false;
    unsigned field=0;
    mutable unsigned reviewOffset=0;
    ElectricityPreferences active,draft;ElectricitySettingsContext context;
    ElectricitySettingsPage page=ElectricitySettingsPage::Browse;std::string input,message;
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
    PreferenceSaveNotice saveNotice=PreferenceSaveNotice::None;
    std::optional<std::string> renderNative(int columns,int rows,ColorLevel color,const LanguagePreferences &language)const;
    uint64_t nativeReviewFrameMarker()const{return visible?nativeReviewDelivery_.marker():0;}
    void observeNativeReviewFrame(uint64_t marker,int columns,int rows){nativeReviewDelivery_.observe(marker,columns,rows);}
    void clearNativeViewport()const{nativeReviewDelivery_.clear();}
    void confirmConflictBaseline(){nativeSpecialNotice_=NativeElectricityNotice::ConflictBaselineAccepted;}
    void rejectNativeSave(NativeElectricityNotice notice){nativeSpecialNotice_=notice;}
    void recordNativeSaveNotice(PreferenceSaveNotice notice){
        // A known rejection consumes the owner's review token. Navigation
        // within this draft cannot authorize another write.
        if(notice==PreferenceSaveNotice::Rejected)nativeReopenRequired_=true;
        saveNotice=nativeReopenRequired_?PreferenceSaveNotice::Rejected:notice;
    }
#endif
    void open(ElectricityPreferences p,ElectricitySettingsContext c){
        active=draft=std::move(p);context=std::move(c);visible=true;field=reviewOffset=0;page=ElectricitySettingsPage::Browse;
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        clearNativeViewport();
        nativeReviewWidth_=0;
        nativeReopenRequired_=false;
#endif
        clearNotice();
    }
    void confirmSaved(ElectricityPreferences p){
        active=draft=std::move(p);
        page=ElectricitySettingsPage::Browse;
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        clearNativeViewport();
        nativeReopenRequired_=false;
#endif
        clearNotice();
        notice(NoticeKey::Saved);
    }
    bool dirty()const{return active!=draft;}
    static bool unsignedNumber(const std::string &s,uint64_t *value){
        if(s.empty()||s.size()>12||(s.size()>1&&s.front()=='0'))return false;
        uint64_t n=0;for(char c:s){if(c<'0'||c>'9')return false;n=n*10+static_cast<unsigned>(c-'0');}if(n>253402300799ULL)return false;*value=n;return true;
    }
    ElectricitySettingsResult key(int key,const Save &save,uint64_t now,[[maybe_unused]] bool nativeReview=false){
        if(key==3)return ElectricitySettingsResult::Quit;
        if(page==ElectricitySettingsPage::Edit||page==ElectricitySettingsPage::TariffKey){
            if(key==27){page=ElectricitySettingsPage::Browse;clearNotice();}
            else if(key=='\r'||key=='\n'){
                if(nativeReview&&inputRejected)return ElectricitySettingsResult::None;
                if(page==ElectricitySettingsPage::TariffKey){
                    if(inputRejected||!electricityLabel(input,128)){notice(PanelKey::PlanKeyInvalid);return ElectricitySettingsResult::None;}
                    draft.sessionTariffKey=input;
                    if(!input.empty())draft.tariffEnabled=false;
                    page=ElectricitySettingsPage::Browse;clearNotice();
                }else if(applyInput()){page=ElectricitySettingsPage::Browse;clearNotice();}
            }
            else if(key==8||key==127){if(replaceInput)input.clear();else if(!input.empty())input.pop_back();replaceInput=false;inputRejected=false;}
            else if(key>=32&&key<=126){if(replaceInput){input.clear();if(!nativeReview)inputRejected=false;}replaceInput=false;
                if(input.size()<(page==ElectricitySettingsPage::TariffKey?128u:64u))input+=static_cast<char>(key);
                else {
                    inputRejected=true;
                    if(page==ElectricitySettingsPage::TariffKey)notice(PanelKey::PlanKeyTooLong);
                    else notice(NoticeKey::InputTooLong);
                }}
            else if((key>=128&&key<=255) || (nativeReview&&key>0&&key<32)){
                inputRejected=true;notice(NoticeKey::NonAscii);
            }
            return ElectricitySettingsResult::None;
        }
        if(key=='q'||key=='Q')return ElectricitySettingsResult::Quit;
        if(page==ElectricitySettingsPage::Leave){
            if(key=='d'||key=='D'){draft=active;visible=false;return ElectricitySettingsResult::Close;}
            if(key==27)page=ElectricitySettingsPage::Browse;
            else if(key=='\r'||key=='\n'||key==kKeyF2)beginReview(nativeReview,false);
        }else if(page==ElectricitySettingsPage::Review){
            if(key==27){
                page=ElectricitySettingsPage::Browse;
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
                if(nativeReview){clearNativeViewport();clearNotice();}
#endif
            }
            else if(key==kKeyUp||key==kKeyPageUp){
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
                if(nativeReview&&!nativeReviewDelivery_.delivered())return ElectricitySettingsResult::None;
#endif
                if(reviewOffset)--reviewOffset;
            }
            else if(key==kKeyDown||key==kKeyPageDown){
                unsigned maximum=256;
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
                if(nativeReview){
                    if(!nativeReviewDelivery_.delivered())return ElectricitySettingsResult::None;
                    maximum=reviewMaximum_;
                }
#endif
                reviewOffset=(std::min)(maximum,reviewOffset+1);
            }
            else if(key=='\r'||key=='\n'||key==kKeyF2){
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
                if(nativeReview&&(nativeReopenRequired_||!nativeReviewDelivery_.canSave(reviewOffset)))
                    return ElectricitySettingsResult::None;
                if(nativeReview)clearNotice();
#endif
                auto candidate=draft;std::string error;SessionTariffProblem problem{};
                ElectricityValidationError validation=ElectricityValidationError::None;
                if(!confirmElectricityPreferences(&candidate,now,&error,&problem,&validation)){
                    switch(problem){
                        case SessionTariffProblem::InvalidKey:notice(PanelKey::PlanKeyInvalid);break;
                        case SessionTariffProblem::ConflictingSources:notice(PanelKey::PlanConflict);break;
                        case SessionTariffProblem::MissingConfirmation:notice(PanelKey::PlanConfirmation);break;
                        case SessionTariffProblem::None:message=error;break;
                    }
                    focusProblem();
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
                    nativeValidationError_=validation;
                    clearNativeViewport();
                } else if(nativeReview&&electricityDeclarationNeedsNewVersion(active,candidate)) {
                    // Use the same saved-baseline rule as the store before
                    // submitting. A failed store write would be unconfirmed.
                    page=ElectricitySettingsPage::Browse;
                    field=10;
                    nativeSpecialNotice_=NativeElectricityNotice::NewVersionRequired;
                    clearNativeViewport();
#endif
                } else if(save&&save(candidate,&error)) {
                    confirmSaved(std::move(candidate));
                } else {
                    if(error.empty())notice(NoticeKey::SaveFailed);
                    else message=error;
                }
            }
        }else if(key==27){if(dirty())page=ElectricitySettingsPage::Leave;else{visible=false;return ElectricitySettingsResult::Close;}}
        else if(key=='v'||key=='V'||key==kKeyF2)beginReview(nativeReview,true);
        else if(key=='t'||key=='T'){input=draft.sessionTariffKey;replaceInput=true;inputRejected=false;clearNotice();page=ElectricitySettingsPage::TariffKey;}
        else if(key==kKeyDown||key=='\t')field=(field+1)%17;
        else if(key==kKeyUp||key==kKeyBackTab)field=(field+16)%17;
        else if((key=='n'||key=='N')&&field==15){
            if(now&&now<=253402300799ULL){
                draft.effectiveFromUtc=now;
                clearNotice();
                notice(NoticeKey::StampedNow);
            }
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
            else if(nativeReview){
                clearNotice();
                nativeSpecialNotice_=NativeElectricityNotice::ClockUnavailable;
            }
#endif
        }
        else if(key==' '||key=='\r'||key=='\n'){
            clearNotice();
            if(field==0)draft.collectEnergy=!draft.collectEnergy;else if(field==1)draft.showEnergy=!draft.showEnergy;
            else if(field==4){draft.tariffEnabled=!draft.tariffEnabled;if(draft.tariffEnabled)draft.sessionTariffKey.clear();}
            else if(field==5)draft.exclusionsAcknowledged=!draft.exclusionsAcknowledged;
            else if(field==13){draft.fixedStandardTime=!draft.fixedStandardTime;if(!draft.fixedStandardTime)draft.fixedOffsetSeconds=0;}
            else{input=value(draft,field,false);replaceInput=true;inputRejected=false;page=ElectricitySettingsPage::Edit;}
        }
        return ElectricitySettingsResult::None;
    }
    std::string render(int columns,int rows,ColorLevel color)const{
        using namespace dash_detail;const size_t width=static_cast<size_t>(std::max(20,columns)-1);
        using PanelKey=i18n::ElectricityPanelMessageKey;
        using ValueKey=i18n::ElectricityValueMessageKey;
        using ContextKey=i18n::ElectricityContextMessageKey;
        if(rows>0&&rows<12)return i18n::electricityPanelEnglish(PanelKey::ShortTitle)+"\n"+i18n::electricityPanelEnglish(PanelKey::ShortResize)+"\n"+i18n::electricityPanelEnglish(PanelKey::ShortKeys)+"\n";
        const bool editing=page==ElectricitySettingsPage::Edit||page==ElectricitySettingsPage::TariffKey;
        const auto footerKey=editing?PanelKey::FooterEdit:page==ElectricitySettingsPage::Review?PanelKey::FooterReview:
            page==ElectricitySettingsPage::Browse?PanelKey::FooterBrowseWithPlan:PanelKey::FooterBrowse;
        const auto footer=wrapText(i18n::electricityPanelEnglish(footerKey),width);
        const auto notice=wrapText(message.empty()?i18n::electricityPanelEnglish(draft.sessionTariffKey.empty()?PanelKey::LocalDefaults:PanelKey::PlanDefaults):message,width);
        const size_t budget=rows>0?static_cast<size_t>(std::max(1,rows-static_cast<int>(footer.size()+notice.size())-1)):1000;
        std::vector<std::string> body={i18n::electricityPanelEnglish(PanelKey::Title)+(dirty()?i18n::electricityPanelEnglish(PanelKey::UnsavedSuffix):std::string{})};
        if(page==ElectricitySettingsPage::TariffKey){
            body.push_back(input.empty()?i18n::electricityPanelEnglish(PanelKey::PlanKeyEmpty):i18n::electricityContextEnglish(ContextKey::PlanKey,{{"plan",input}}));
            body.push_back(i18n::electricityPanelEnglish(PanelKey::PlanGuide));
            body.push_back(i18n::electricityPanelEnglish(PanelKey::PlanScope));
        }else if(page==ElectricitySettingsPage::Edit){
            body.push_back(i18n::electricityValueEnglish(ValueKey::EditHeading,{{"field",label(field)}}));body.push_back(i18n::electricityValueEnglish(ValueKey::EditInput,{{"input",input}}));
            body.push_back(i18n::electricityPanelEnglish(field==12?PanelKey::RateGuide:field>=6&&field<=11?PanelKey::IdentityGuide:field==14?PanelKey::OffsetGuide:field>=15?PanelKey::UtcGuide:PanelKey::IntervalGuide));
            body.push_back(i18n::electricityPanelEnglish(PanelKey::EditorKeys));
        }else if(page==ElectricitySettingsPage::Review){
            body.push_back(i18n::electricityPanelEnglish(PanelKey::ReviewHeading));
            if(active.sessionTariffKey!=draft.sessionTariffKey){
                if(draft.sessionTariffKey.empty())body.push_back(i18n::electricityContextEnglish(ContextKey::PlanDisabled,{{"plan",active.sessionTariffKey}}));
                else if(active.sessionTariffKey.empty())body.push_back(i18n::electricityContextEnglish(ContextKey::PlanEnabled,{{"plan",draft.sessionTariffKey}}));
                else body.push_back(i18n::electricityContextEnglish(ContextKey::PlanChanged,{{"old_plan",active.sessionTariffKey},{"plan",draft.sessionTariffKey}}));
            }
            for(unsigned i=0;i<17;++i)if(value(active,i)!=value(draft,i))body.push_back(fieldChange(active,draft,i));
            if(!dirty())body.push_back(i18n::electricityPanelEnglish(PanelKey::NoChanges));
            body.push_back(i18n::electricityPanelEnglish(PanelKey::Activation));
            if(draft.sessionTariffKey.empty()){
                body.push_back(i18n::electricityContextEnglish(ContextKey::ModelBasis,{{"clock",value(draft,13)},{"offset",value(draft,14)}}));
                body.push_back(effectiveLine(draft));
            }else body.push_back(i18n::electricityContextEnglish(ContextKey::PlanNext,{{"plan",draft.sessionTariffKey}}));
            if(context.cliNoEnergy)body.push_back(i18n::electricityPanelEnglish(PanelKey::CliWins));
            body.push_back(i18n::electricityContextEnglish(context.running&&context.effective.collectEnergy&&!context.cliNoEnergy?ContextKey::SessionOn:ContextKey::SessionOff));
            body.push_back(currentTariff());
            body.push_back(i18n::electricityPanelEnglish(PanelKey::SeparateDrafts));
            if(draft.sessionTariffKey.empty())body.push_back(i18n::electricityPanelEnglish(PanelKey::Exclusions));
            body.push_back(i18n::electricityPanelEnglish(PanelKey::NoPermission));
        }else if(page==ElectricitySettingsPage::Leave){body.push_back(i18n::electricityPanelEnglish(PanelKey::LeaveTitle));body.push_back(i18n::electricityPanelEnglish(PanelKey::LeaveKeys));}
        else{
            body.push_back(i18n::electricityContextEnglish(ContextKey::FieldPosition,{{"position",std::to_string(field+1)}}));
            body.push_back("> "+fieldValue(draft,field));
            if(!draft.sessionTariffKey.empty())body.push_back(i18n::electricityContextEnglish(ContextKey::PlanBrowse,{{"plan",draft.sessionTariffKey}}));
            for(unsigned i=field+1;i<17&&i<field+7;++i)body.push_back("  "+fieldValue(draft,i));
            body.push_back(i18n::electricityContextEnglish(context.cliNoEnergy?ContextKey::CollectionCli:context.running&&context.effective.collectEnergy?ContextKey::CollectionOn:ContextKey::CollectionOff));
            body.push_back(currentTariff());
            body.push_back(i18n::electricityPanelEnglish(PanelKey::NoInference));
        }
        std::vector<std::string> lines;for(const auto &line:body)for(const auto &part:wrapText(line,width))lines.push_back(part);
        if(page==ElectricitySettingsPage::Review&&lines.size()>budget){const auto offset=std::min(static_cast<size_t>(reviewOffset),lines.size()-std::min(budget,lines.size()));lines.erase(lines.begin(),lines.begin()+offset);}
        if(lines.size()>budget)lines.resize(budget);
        std::string text;for(size_t i=0;i<lines.size();++i)text+=paint(lines[i],i?Tone::Plain:Tone::Canary,color)+"\n";
        for(const auto &line:notice)text+=line+"\n";
        for(const auto &line:footer)text+=line+"\n";
        return text;
    }
   private:
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
    NativeReviewDelivery nativeReviewDelivery_{NativeReviewDomain::Electricity};
    mutable unsigned reviewMaximum_=0;
    mutable int nativeReviewWidth_=0;
    bool nativeReopenRequired_=false;
    std::optional<NoticeKey> nativeNotice_;
    std::optional<PanelKey> nativePanelNotice_;
    NativeElectricityNotice nativeSpecialNotice_=NativeElectricityNotice::None;
    ElectricityValidationError nativeValidationError_=ElectricityValidationError::None;
#endif
    void notice(NoticeKey key){
        message=i18n::electricityNoticeEnglish(key);
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        nativeNotice_=key;
        nativePanelNotice_.reset();
#endif
    }
    void notice(PanelKey key){
        message=i18n::electricityPanelEnglish(key);
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        nativePanelNotice_=key;
        nativeNotice_.reset();
#endif
    }
    void clearNotice(){
        message.clear();
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        nativeNotice_.reset();
        nativePanelNotice_.reset();
        nativeSpecialNotice_=NativeElectricityNotice::None;
        nativeValidationError_=ElectricityValidationError::None;
        saveNotice=nativeReopenRequired_?PreferenceSaveNotice::Rejected:PreferenceSaveNotice::None;
#endif
    }
    void beginReview([[maybe_unused]] bool nativeReview,bool resetLegacyOffset){
        page=ElectricitySettingsPage::Review;
        if(resetLegacyOffset)reviewOffset=0;
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        if(nativeReview){
            reviewOffset=0;
            nativeReviewWidth_=0;
            clearNativeViewport();
            clearNotice();
        }
#endif
    }
    static std::string effectiveLine(const ElectricityPreferences &p){using Key=i18n::ElectricityContextMessageKey;
        const bool from=p.effectiveFromUtc!=0,through=p.effectiveThroughUtc!=0;
        const auto key=from?(through?Key::EffectiveBoth:Key::EffectiveFrom):(through?Key::EffectiveThrough:Key::EffectiveUnset);
        i18n::MessageArguments arguments;
        if(from)arguments.emplace_back("from",utcIsoClock(static_cast<time_t>(p.effectiveFromUtc)));
        if(through)arguments.emplace_back("through",utcIsoClock(static_cast<time_t>(p.effectiveThroughUtc)));
        return i18n::electricityContextEnglish(key,arguments);
    }
    std::string currentTariff()const{
        const auto &p=context.effective;
        if(context.running&&p.collectEnergy&&!p.sessionTariffKey.empty()&&!context.cliNoEnergy)
            return i18n::electricityContextEnglish(i18n::ElectricityContextMessageKey::PlanCurrent,{{"plan",p.sessionTariffKey}});
        if(!(context.running&&p.collectEnergy&&p.tariffEnabled&&!context.cliNoEnergy))return i18n::electricityTariffEnglish(i18n::ElectricityTariffMessageKey::Off);
        const bool rate=!p.ratePerKwh.empty(),currency=!p.currency.empty(),version=!p.version.empty();
        i18n::MessageArguments arguments;
        if(rate)arguments.emplace_back("rate",p.ratePerKwh);
        if(currency)arguments.emplace_back("currency",p.currency);
        if(version)arguments.emplace_back("version",p.version);
        return i18n::electricityTariffEnglish(i18n::electricityTariffPresenceKey(rate,currency,version),arguments);
    }
    static std::string label(unsigned f){const auto &keys=i18n::electricityFieldKeys();return i18n::electricityFieldEnglish(f<keys.size()?keys[f]:i18n::ElectricityFieldMessageKey::Count);}
    static std::string value(const ElectricityPreferences &p,unsigned f,bool display=true){
        using Key=i18n::ElectricityValueMessageKey;
        std::string text;
        if(f==0||f==1||f==4||f==5)return i18n::electricityValueEnglish((f==0?p.collectEnergy:f==1?p.showEnergy:f==4?p.tariffEnabled:p.exclusionsAcknowledged)?Key::On:Key::Off);
        if(f==2)return std::to_string(p.recordIntervalMs);
        if(f==3)return std::to_string(p.maximumGapMs);
        if(f>=6&&f<=12){const std::string *values[]={&p.country,&p.region,&p.supplier,&p.product,&p.version,&p.currency,&p.ratePerKwh};text=*values[f-6];return display&&text.empty()?i18n::electricityValueEnglish(Key::NotSupplied):text;}
        if(f==13)return i18n::electricityValueEnglish(p.fixedStandardTime?Key::FixedClock:Key::ExplicitUtc);
        if(f==14)return std::to_string(p.fixedOffsetSeconds);
        return std::to_string(f==15?p.effectiveFromUtc:p.effectiveThroughUtc);
    }
    static bool humanField(unsigned f){return f==0||f==1||f==4||f==5||f==13;}
    static bool missingDeclaration(const ElectricityPreferences &p,unsigned f){return f>=6&&f<=12&&value(p,f,false).empty();}
    static std::string fieldValue(const ElectricityPreferences &p,unsigned f){using Key=i18n::ElectricityValueMessageKey;
        if(missingDeclaration(p,f))return i18n::electricityValueEnglish(Key::MissingFieldValue,{{"field",label(f)}});
        return i18n::electricityValueEnglish(humanField(f)?Key::HumanFieldValue:Key::FieldValue,{{"field",label(f)},{"value",value(p,f)}});
    }
    static std::string fieldChange(const ElectricityPreferences &a,const ElectricityPreferences &b,unsigned f){using Key=i18n::ElectricityValueMessageKey;
        const bool beforeMissing=missingDeclaration(a,f),afterMissing=missingDeclaration(b,f);
        const auto key=humanField(f)?Key::HumanFieldChange:beforeMissing?Key::FieldAfterOnly:afterMissing?Key::FieldBeforeOnly:Key::FieldChange;
        i18n::MessageArguments arguments={{"field",label(f)}};
        if(!beforeMissing)arguments.emplace_back("before",value(a,f));
        if(!afterMissing)arguments.emplace_back("after",value(b,f));
        return i18n::electricityValueEnglish(key,arguments);
    }
    bool applyInput(){
        if(inputRejected){notice(NoticeKey::RejectedInput);return false;}
        if(field>=6&&field<=11){
            if(!electricityLabel(input)){notice(NoticeKey::InvalidLabel);return false;}
            if(field==11&&!input.empty()&&(input.size()!=3||input.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ")!=std::string::npos)){notice(NoticeKey::InvalidCurrency);return false;}
            std::string *values[]={&draft.country,&draft.region,&draft.supplier,&draft.product,&draft.version,&draft.currency};*values[field-6]=input;return true;
        }
        if(field==12){std::string normalized;if(!input.empty()&&!canonicalElectricityRate(input,&normalized)){notice(NoticeKey::InvalidRate);return false;}draft.ratePerKwh=normalized;return true;}
        uint64_t number=0;const bool negative=field==14&&!input.empty()&&input.front()=='-';const auto digits=negative?input.substr(1):input;
        if(!unsignedNumber(digits,&number)){notice(NoticeKey::InvalidInteger);return false;}
        if(field==2||field==3){if(number<500||number>60000){notice(NoticeKey::InvalidInterval);return false;}(field==2?draft.recordIntervalMs:draft.maximumGapMs)=static_cast<unsigned>(number);}
        else if(field==14){if(number>64800||number%60||(!draft.fixedStandardTime&&number)){notice(NoticeKey::InvalidOffset);return false;}draft.fixedOffsetSeconds=static_cast<int>(number)*(negative?-1:1);}
        else (field==15?draft.effectiveFromUtc:draft.effectiveThroughUtc)=number;
        return true;
    }
    void focusProblem(){page=ElectricitySettingsPage::Browse;if(draft.maximumGapMs<draft.recordIntervalMs){field=3;return;}if((draft.tariffEnabled||!draft.sessionTariffKey.empty())&&!draft.exclusionsAcknowledged){field=5;return;}if(draft.tariffEnabled){for(unsigned i=6;i<=12;++i)if(value(draft,i,false).empty()){field=i;return;}if(!draft.effectiveFromUtc||draft.effectiveThroughUtc<=draft.effectiveFromUtc)field=15;}}
};
} // namespace om
