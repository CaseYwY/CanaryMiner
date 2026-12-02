#pragma once
#include "dashboard.h"
#include "tariff_store.h"
#include "tariff_notice_messages.h"
#include "tariff_panel_messages.h"
#include "tariff_hint_messages.h"
#include "tariff_context_messages.h"
#include "tariff_value_messages.h"
#include "tariff_review_messages.h"
#include "tariff_diagnostic_source.h"
#include "tariff_error_messages.h"
#include "tariff_comparison_settings.h"
#include "tariff_monthly_messages.h"
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
#include "language_preferences.h"
#include "native_review_delivery.h"
#include "preference_save_notice.h"
#include <memory>
#endif
#include <functional>
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
#define CANARY_TARIFF_EDITOR_NOTE(source, translated) EditorMessage{source, translated}
#else
#define CANARY_TARIFF_EDITOR_NOTE(source, translated) EditorMessage{source}
#endif
namespace om {
class NativeSettingsText;
enum class TariffSettingsResult { None, Close, Quit };
enum class TariffSettingsPage { Browse, Edit, Review, Leave, Remove };
class TariffSettingsPanel {
   public:
    using Save=std::function<bool(const JsonValue &,std::string *)>;
    bool visible=false,replaceInput=true,inputRejected=false;
    JsonValue active,draft;
    TariffSettingsPage page=TariffSettingsPage::Browse;
    std::vector<size_t> route;
    size_t field=0;
    mutable size_t reviewOffset=0;
    std::string input,message;std::vector<std::string> review;
    void open(JsonValue value){
        active=draft=std::move(value);route.clear();field=reviewOffset=0;visible=true;page=TariffSettingsPage::Browse;
        clearNotice();review.clear();comparison_.close();
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        clearNativeReviewFrame();
        nativeReviewBody_.reset();
        nativeReviewWidth_=nativeReviewRows_=0;
        nativeReviewMaximum_=0;
        nativeReplacementPending_=nativeReopenRequired_=false;
        nativeSaveNotice=PreferenceSaveNotice::None;
#endif
    }
    void confirmSaved(JsonValue value){
        active=draft=std::move(value);
        page=TariffSettingsPage::Browse;
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        nativeReopenRequired_=false;
        nativeSaveNotice=PreferenceSaveNotice::None;
        nativeReplacementPending_=true;
        clearNativeReviewFrame();
        nativeReviewBody_.reset();
#endif
        notice(i18n::TariffNoticeMessageKey::SavedOffline);
    }
    bool comparisonVisible() const { return comparison_.visible; }
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
    PreferenceSaveNotice nativeSaveNotice=PreferenceSaveNotice::None;
    std::optional<std::string> renderNative(int columns,int rows,ColorLevel color,const LanguagePreferences &preferences) const;
    uint64_t nativeReviewFrameMarker()const{return visible&&!comparisonVisible()?nativeReviewDelivery_.marker():0;}
    bool nativeReviewNeedsInputDrain()const{
        if(!nativeReviewFrameMarker())return false;
        return page==TariffSettingsPage::Review?nativeReviewCanPrompt():nativeReplacementPending_;
    }
    void observeNativeReviewFrame(uint64_t marker,int columns,int rows){
        nativeReviewDelivery_.observe(marker,columns,rows);
        if(page!=TariffSettingsPage::Review&&nativeReviewDelivery_.delivered())nativeReplacementPending_=false;
    }
    void clearNativeReviewFrame()const{nativeReviewDelivery_.clear();}
    void recordNativeSaveNotice(PreferenceSaveNotice result){
        if(result==PreferenceSaveNotice::Rejected)nativeReopenRequired_=true;
        nativeSaveNotice=nativeReopenRequired_?PreferenceSaveNotice::Rejected:result;
        if(result!=PreferenceSaveNotice::None)clearNativeReviewFrame();
    }
#endif
    void stopComparison(){comparison_.requestStop();}
    bool dirty()const{return tariffJson(active)!=tariffJson(draft);}
    std::string path()const{
        const auto *v=&draft;std::string s;
        for(size_t i:route){if(v->isObject()){if(!s.empty())s+='.';s+=v->members[i].first;v=&v->members[i].second;}else{s+="["+std::to_string(i)+"]";v=&v->items[i];}}
        return s;
    }
    TariffSettingsResult key(int key,const Save &save,uint64_t now,[[maybe_unused]] bool nativeReview=false){
        using NoticeKey=i18n::TariffNoticeMessageKey;
        if(key==3){stopComparison();return TariffSettingsResult::Quit;}
        if(comparison_.visible) {
            if(key=='q'||key=='Q'){stopComparison();return TariffSettingsResult::Quit;}
            comparison_.key(key,now,nativeReview);
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
            if(nativeReview&&!comparison_.visible){
                nativeReplacementPending_=true;
                clearNativeReviewFrame();
            }
#endif
            return TariffSettingsResult::None;
        }
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        if(nativeReview&&page!=TariffSettingsPage::Review&&nativeReplacementPending_&&!nativeReviewDelivery_.delivered()&&
           key!='q'&&key!='Q')return TariffSettingsResult::None;
        if(nativeReview&&!nativeReviewGeometryUsable()){
            if(key=='q'||key=='Q')return TariffSettingsResult::Quit;
            if(key!=27)return TariffSettingsResult::None;
        }
#endif
        if(page==TariffSettingsPage::Edit){
            if(key==27){page=TariffSettingsPage::Browse;clearNotice();}
            else if(key=='\r'||key=='\n'){
                if(inputRejected){message=editorText(NoticeKey::InputRejected);return TariffSettingsResult::None;}
                auto *v=selected();if(!v)return TariffSettingsResult::None;
                const auto name=selectedName();
                const auto location=path();
                const bool changed=v->text!=input;
                if(location=="plan.tier_registers"){
                    if(renameTierRegister(*v))page=TariffSettingsPage::Browse;
                    return TariffSettingsResult::None;
                }
                if(location=="opening.tier_register_kwh"){
                    v->text=input;
                    page=TariffSettingsPage::Browse;
                    message=changed&&clearMidcycleSubtotal()
                        ?editorText(CANARY_TARIFF_EDITOR_NOTE("Opening register changed. Re-enter the subtotal and verify total imported kWh.", u8"\u671f\u521d\u5bc4\u5b58\u5668\u5df2\u66f4\u6539\u3002\u8bf7\u91cd\u65b0\u586b\u5199\u5c0f\u8ba1\uff0c\u5e76\u6838\u5bf9\u603b\u8fdb\u53e3\u7535\u91cf\u3002"))
                        :editorText(CANARY_TARIFF_EDITOR_NOTE("Review the opening register balances and their sum against imported kWh.", u8"\u8bf7\u6838\u5bf9\u5404\u671f\u521d\u5bc4\u5b58\u5668\u4f59\u989d\u53ca\u5176\u603b\u548c\u4e0e\u8fdb\u53e3\u7535\u91cf\u662f\u5426\u4e00\u81f4\u3002"));
                    return TariffSettingsResult::None;
                }
                if(separateTiers() && (name=="base_tier_register" || name=="tier_register") && !knownTierRegister(input)){
                    message=editorText(CANARY_TARIFF_EDITOR_NOTE("Choose an ID from plan.tier_registers.", u8"\u8bf7\u4ece plan.tier_registers \u4e2d\u9009\u62e9\u4e00\u4e2a\u6807\u8bc6\u3002"));
                    return TariffSettingsResult::None;
                }
                if(separateTiers() && ((location=="plan" && name=="tiers" && input!="progressive") ||
                    (revision() && name=="time_mode" && input!="calendar"))){
                    message=editorText(CANARY_TARIFF_EDITOR_NOTE("Independent registers require progressive tiers and calendar rates.", u8"\u72ec\u7acb\u5bc4\u5b58\u5668\u8981\u6c42\u7d2f\u8fdb\u9636\u68af\u548c\u65e5\u5386\u8d39\u7387\u3002"));
                    return TariffSettingsResult::None;
                }
                const bool changedChargeKey=changed&&name=="key"&&!v->text.empty()&&route.size()==2&&
                    location.rfind("demand_charges[",0)==0;
                const bool changedPeakKey=changed&&name=="key"&&route.size()==3&&location.rfind("opening.demand_peaks[",0)==0;
                auto *keyOpening=changedChargeKey?uniqueChargeOpening(v->text):changedPeakKey?node():nullptr;
                const bool openingChanged=changed&&location=="opening";
                const bool changedDemandMonth=changed&&independentDemand()&&
                    (location=="demand_reset_policy"||location=="demand_reset_policy.clock"||
                     (openingChanged&&(name=="cycle_begin_utc_ms"||name=="through_utc_ms"||name=="scope"||name=="adapter")));
                const bool components=requiresPricedOpeningReview();
                const bool changedOpeningPoint=openingChanged&&(seasonal()||components)&&
                    (name=="through_utc_ms"||name=="cycle_begin_utc_ms");
                const bool changedAllowance=changed&&(seasonRow()||(openingChanged&&seasonal()&&name=="cycle_end_utc_ms"));
                const bool changedMeterBinding=openingChanged&&components&&(name=="scope"||name=="adapter");
                const bool changedDemandWindow=changed&&location=="demand_charge"&&(name=="window_minutes"||name=="offset_minutes");
                const bool changedHistoryBasis=changed&&ratchet()&&
                    (changedMeterBinding||changedDemandWindow||(!independentDemand()&&
                     (location=="reset_policy.clock"||(location=="reset_policy"&&name=="monthly_day")||
                      (openingChanged&&name=="cycle_begin_utc_ms"))));
                const bool changedPlanSubtotal=location=="plan"&&(name=="tiers"||name=="cycle_charge"||name=="currency");
                const bool changedExportCurrency=changed&&location=="plan"&&name=="currency"&&exports(draft);
                const bool changedCreditBinding=changed&&restrictedCredit(draft)&&
                    ((location=="plan"&&name=="currency")||changedMeterBinding||changedOpeningPoint);
                const bool changedComponents=changed&&components&&(revision()||changedPlanSubtotal);
                const bool changedRateClock=changed&&location=="plan.clock"&&
                    (name=="zone"||((seasonal()||components)&&(name=="kind"||name=="fixed_offset_seconds")));
                if(input.empty()&&(name=="minimum_cycle_subtotal"||name=="through_kwh"||name=="date"||name=="power_factor_va_places"))*v={};
                else if(v->isNumber()||name=="power_factor_va_places"){
                    JsonValue number;if(!parseJsonStrict(input,&number,nullptr)||!number.isNumber()||input.find_first_not_of("-0123456789")!=std::string::npos){message=editorText(NoticeKey::IntegerOnly);return TariffSettingsResult::None;}
                    *v=std::move(number);
                }else{v->type=JsonValue::Type::String;v->text=input;}
                page=TariffSettingsPage::Browse;message=editorText(NoticeKey::DraftOnly);
                if(changedOpeningPoint){
                    clearDraftOpeningAmounts();
                    message=exports(draft)?editorText(CANARY_TARIFF_EDITOR_NOTE("Opening time changed. Re-enter the import, export and other opening amounts.", u8"\u671f\u521d\u65f6\u95f4\u5df2\u66f4\u6539\u3002\u8bf7\u91cd\u65b0\u586b\u5199\u671f\u521d\u8fdb\u53e3\u3001\u51fa\u53e3\u53ca\u5176\u4ed6\u91d1\u989d\u3002")):
                        demand()?editorText(CANARY_TARIFF_EDITOR_NOTE("Opening time changed. Re-enter the import, subtotal and demand peak.", u8"\u671f\u521d\u65f6\u95f4\u5df2\u66f4\u6539\u3002\u8bf7\u91cd\u65b0\u586b\u5199\u671f\u521d\u8fdb\u53e3\u7535\u91cf\u3001\u5c0f\u8ba1\u548c\u9700\u91cf\u5cf0\u503c\u3002")):
                        seasonal()?editorText(i18n::TariffMonthlyMessageKey::SeasonalOpeningPoint):
                        editorText(CANARY_TARIFF_EDITOR_NOTE("Opening time changed. Re-enter the imported quantity and subtotal.", u8"\u671f\u521d\u65f6\u95f4\u5df2\u66f4\u6539\u3002\u8bf7\u91cd\u65b0\u586b\u5199\u671f\u521d\u8fdb\u53e3\u7535\u91cf\u548c\u5c0f\u8ba1\u3002"));
                }else if(changedMeterBinding){
                    clearDraftOpeningAmounts();
                    message=exports(draft)?editorText(CANARY_TARIFF_EDITOR_NOTE("Meter binding changed. Re-enter the import, export and other opening amounts.", u8"\u7535\u8868\u7ed1\u5b9a\u5df2\u66f4\u6539\u3002\u8bf7\u91cd\u65b0\u586b\u5199\u671f\u521d\u8fdb\u53e3\u3001\u51fa\u53e3\u53ca\u5176\u4ed6\u91d1\u989d\u3002")):
                        demand()?editorText(CANARY_TARIFF_EDITOR_NOTE("Meter binding changed. Re-enter the import, subtotal and demand peak.", u8"\u7535\u8868\u7ed1\u5b9a\u5df2\u66f4\u6539\u3002\u8bf7\u91cd\u65b0\u586b\u5199\u671f\u521d\u8fdb\u53e3\u7535\u91cf\u3001\u5c0f\u8ba1\u548c\u9700\u91cf\u5cf0\u503c\u3002")):
                        editorText(CANARY_TARIFF_EDITOR_NOTE("Meter binding changed. Re-enter the imported quantity and subtotal.", u8"\u7535\u8868\u7ed1\u5b9a\u5df2\u66f4\u6539\u3002\u8bf7\u91cd\u65b0\u586b\u5199\u671f\u521d\u8fdb\u53e3\u7535\u91cf\u548c\u5c0f\u8ba1\u3002"));
                }else if(changedRateClock&&clearMidcycleSubtotal())
                    message=editorText(CANARY_TARIFF_EDITOR_NOTE("Rate clock changed. Re-enter the opening subtotal using the new clock.", u8"\u8d39\u7387\u65f6\u949f\u5df2\u66f4\u6539\u3002\u8bf7\u6309\u65b0\u65f6\u949f\u91cd\u65b0\u586b\u5199\u671f\u521d\u5c0f\u8ba1\u3002"));
                else if(changedAllowance)reviewChangedSeasonalAllowance();
                else if(changedDemandWindow)reviewChangedDemandWindow();
                else if(changedComponents)reviewChangedComponents();
                if (changed && (demandPeriodRow() || (changedRateClock && (scheduledDemand() || concurrentDemand()))))
                    reviewChangedDemandPeriods();
                if(changedChargeKey||changedPeakKey){
                    reviewChangedDemandPeriods(keyOpening);
                    message=editorText(CANARY_TARIFF_EDITOR_NOTE("Demand key changed. Review the opening peak, tax base and historical values.", u8"\u9700\u91cf\u952e\u5df2\u66f4\u6539\u3002\u8bf7\u6838\u5bf9\u671f\u521d\u5cf0\u503c\u3001\u8ba1\u7a0e\u57fa\u7840\u548c\u5386\u53f2\u503c\u3002"));
                }
                if(changed&&inConcurrentRule()){
                    if(name=="window_minutes"||name=="offset_minutes"||name=="power_factor_va_places")
                        reviewChangedDemandPeriods();
                    if(name=="rate_per_kw"||name=="rate_per_kva"||name=="fraction"||name=="lookback_months")clearDemandTaxBase();
                    if(name=="lookback_months"){
                        auto *state=selectedDemandOpening();
                        if(auto *history=state?member(*state,"history"):nullptr)history->items.clear();
                    }
                }
                if(changed&&(location.find(".contracted_capacity")!=std::string::npos||
                    (location=="demand_charge"&&anyDemandRule("contracted_capacity")&&
                     (name=="rate_per_kw"||name=="rate_per_kva"))))
                    clearDemandTaxBase();
                if(changedHistoryBasis&&clearDemandHistory())
                    message+=editorSuffix(CANARY_TARIFF_EDITOR_NOTE(" Re-enter the prior monthly peaks for the new basis.", u8"\u8bf7\u6309\u65b0\u4f9d\u636e\u91cd\u65b0\u586b\u5199\u6b64\u524d\u5404\u6708\u7684\u5cf0\u503c\u3002"));
                if(changedDemandMonth){
                    clearIndependentDemandOpening();
                    message=editorText(CANARY_TARIFF_EDITOR_NOTE("Demand opening changed. Re-enter the monthly import, peaks and posted demand fees.", u8"\u9700\u91cf\u671f\u521d\u5df2\u66f4\u6539\u3002\u8bf7\u91cd\u65b0\u586b\u5199\u6bcf\u6708\u8fdb\u53e3\u7535\u91cf\u3001\u5cf0\u503c\u548c\u5df2\u8ba1\u9700\u91cf\u8d39\u7528\u3002"));
                }
                if(changed&&(location=="opening.demand_billing"||
                    (location=="plan"&&name=="currency"&&independentDemand()))){
                    if(location=="plan")
                        member(*member(*member(draft,"opening"),"demand_billing"),"posted_subtotal")->text.clear();
                    clearDemandTaxBase();
                }
                if(openingChanged&&name=="imported_kwh"&&restrictedCredit(draft)){
                    member(*member(draft,"restricted_credit"),"accrued_import_subtotal")->text.clear();
                    message+=editorSuffix(CANARY_TARIFF_EDITOR_NOTE(" Re-enter the opening import energy subtotal.", u8"\u8bf7\u91cd\u65b0\u586b\u5199\u671f\u521d\u8fdb\u53e3\u7535\u80fd\u5c0f\u8ba1\u3002"));
                }
                if(changedCreditBinding){
                    auto &credit=*member(draft,"restricted_credit");
                    for(auto &lot:member(credit,"lots")->items)member(lot,"amount")->text.clear();
                    message+=editorSuffix(CANARY_TARIFF_EDITOR_NOTE(" Review the credit balance for the new opening or currency.", u8"\u8bf7\u6309\u65b0\u7684\u671f\u521d\u6216\u5e01\u79cd\u6838\u5bf9\u62b5\u6263\u4f59\u989d\u3002"));
                }
                if(changedExportCurrency){
                    auto &opening=*member(draft,"opening");
                    if(opening.find("through_utc_ms")->text!=opening.find("cycle_begin_utc_ms")->text){
                        member(opening,"accrued_export_payment")->text.clear();
                        message+=editorSuffix(CANARY_TARIFF_EDITOR_NOTE(" Re-enter the accrued export payment in the new currency.", u8"\u8bf7\u4ee5\u65b0\u5e01\u79cd\u91cd\u65b0\u586b\u5199\u7d2f\u8ba1\u51fa\u53e3\u7ed3\u7b97\u91d1\u989d\u3002"));
                    }
                }
                if(changed && separateTiers() && openingChanged && name=="imported_kwh" && clearMidcycleSubtotal())
                    message=editorText(CANARY_TARIFF_EDITOR_NOTE("Import changed. Check each register balance and re-enter the opening subtotal.", u8"\u8fdb\u53e3\u7535\u91cf\u5df2\u66f4\u6539\u3002\u8bf7\u6838\u5bf9\u5404\u5bc4\u5b58\u5668\u4f59\u989d\uff0c\u5e76\u91cd\u65b0\u586b\u5199\u671f\u521d\u5c0f\u8ba1\u3002"));
                if(changed && separateTiers() && (changedRateClock || tierAssignmentField(location,name)))
                    reviewTierGrouping();
            }else if(key==8||key==127){if(replaceInput)input.clear();else if(!input.empty())input.pop_back();replaceInput=false;inputRejected=false;}
            else if(key>=32&&key<=126){if(replaceInput){input.clear();inputRejected=false;}replaceInput=false;if(input.size()<128)input+=static_cast<char>(key);else{inputRejected=true;message=editorText(NoticeKey::TooLong);}}
            else if(key>=128&&key<=255){inputRejected=true;message=editorText(NoticeKey::AsciiOnly);}
            return TariffSettingsResult::None;
        }
        if(key=='q'||key=='Q')return TariffSettingsResult::Quit;
        if(page==TariffSettingsPage::Remove){
            if(key==27)page=TariffSettingsPage::Browse;
            else if(key=='\r'||key=='\n'){
                auto *v=node();
                const bool rateRows=requiresPricedOpeningReview()&&(revision()||path()=="plan.revisions");
                if(v->isArray()&&field<v->items.size()){
                    if(path()=="plan.tier_registers" && !removeTierBalance(v->items[field].text)){
                        page=TariffSettingsPage::Browse;
                        return TariffSettingsResult::None;
                    }
                    v->items.erase(v->items.begin()+field);
                    if(field&&field==v->items.size())--field;
                }
                page=TariffSettingsPage::Browse;message=editorText(NoticeKey::Removed);
                if(collectionName()=="seasons")reviewChangedSeasonalAllowance();
                if(collectionName()=="eligible_periods")reviewChangedDemandPeriods();
                if(collectionName()=="demand_charges"){
                    clearDemandTaxBase();
                    refreshClockContract();
                }
                if(rateRows){
                    refreshClockContract();
                    reviewChangedComponents();
                    if(separateTiers()&&(collectionName()=="calendar"||collectionName()=="revisions"))reviewTierGrouping();
                }
            }
        }else if(page==TariffSettingsPage::Leave){
            if(key==27)page=TariffSettingsPage::Browse;
            else if(key=='d'||key=='D'){draft=active;visible=false;return TariffSettingsResult::Close;}
            else if(key=='\r'||key=='\n'||key==kKeyF2)beginReview(nativeReview);
        }else if(page==TariffSettingsPage::Review){
            if(key==27){
                leaveReview(nativeReview);
            }else if(key==kKeyUp||key==kKeyPageUp||key==kKeyDown||key==kKeyPageDown){
                const bool forward=key==kKeyDown||key==kKeyPageDown;
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
                if(nativeReview){
                    if(!nativeReviewDelivery_.delivered())return TariffSettingsResult::None;
                    const size_t step=(key==kKeyPageUp||key==kKeyPageDown)?nativeReviewPageStep_:1;
                    const size_t previous=reviewOffset;
                    reviewOffset=forward?(std::min)(nativeReviewMaximum_,reviewOffset+step):reviewOffset-(std::min)(reviewOffset,step);
                    if(reviewOffset!=previous)clearNativeReviewFrame();
                    return TariffSettingsResult::None;
                }
#endif
                if(forward)++reviewOffset;
                else if(reviewOffset) --reviewOffset;
            }
            else if(key=='\r'||key=='\n'||key==kKeyF2){
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
                if(nativeReview&&(!nativeReviewCanPrompt()||!nativeReviewDelivery_.canSave(static_cast<unsigned>(reviewOffset))))
                    return TariffSettingsResult::None;
#endif
                auto candidate=draft;for(auto &m:candidate.members)if(m.first=="confirmed_utc"){m.second.type=JsonValue::Type::Number;m.second.text=std::to_string(now);}
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
                if(nativeReview&&tariffJson(candidate).size()>=tariffDeclarationMaxBytes){
                    showProblem({"","Declaration exceeds 64 KiB.",TariffProblemKind::Oversized,{},{}});
                    leaveReview(true);
                    return TariffSettingsResult::None;
                }
#endif
                TariffDeclaration checked;TariffProblem error;
                if(!decodeTariffDeclaration(candidate,&checked,&error)){
                    showProblem(error);leaveReview(nativeReview);
                }
                else if(save&&save(candidate,&message))confirmSaved(std::move(candidate));
                else if(message.empty())notice(NoticeKey::SaveUnavailable);
                else message=i18n::tariffErrorEnglish(i18n::TariffErrorMessageKey::Raw,{{"reason",message}});
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
                if(nativeReview)clearNativeReviewFrame();
#endif
            }
        }else if(key==27){
            if(!route.empty()){field=route.back();route.pop_back();}
            else if(dirty())page=TariffSettingsPage::Leave;
            else{visible=false;return TariffSettingsResult::Close;}
        }else if(key=='v'||key=='V'||key==kKeyF2)beginReview(nativeReview);
        else if(key=='p'||key=='P')comparison_.open(active);
        else if((key=='i'||key=='I')&&onTierToggle())toggleTierRegisters();
        else if(separateTiers()&&incompatibleTierShortcut(key))
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Switch to shared tiers before adding this billing rule.", u8"\u6dfb\u52a0\u8fd9\u6761\u8ba1\u8d39\u89c4\u5219\u524d\uff0c\u8bf7\u5207\u6362\u4e3a\u5171\u7528\u9636\u68af\u3002"));
        else if((key=='m'||key=='M')&&onCyclePolicy())toggleCyclePolicy(TariffResetCadence::Monthly);
        else if((key=='y'||key=='Y')&&onCyclePolicy())toggleCyclePolicy(TariffResetCadence::Annual);
        else if((key=='b'||key=='B')&&onCyclePolicy())toggleCyclePolicy(TariffResetCadence::Bimonthly);
        else if((key=='a'||key=='A')&&onSeasonalToggle())toggleSeasonalAllowance();
        else if((key=='c'||key=='C')&&onComponentToggle())toggleComponentMultiplier();
        else if((key=='d'||key=='D')&&onDemandToggle())toggleDemandCharge();
        else if((key=='n'||key=='N')&&onConcurrentDemandToggle())toggleConcurrentDemand();
        else if((key=='w'||key=='W')&&onDemandResetToggle())toggleIndependentDemand();
        else if((key=='r'||key=='R')&&onRatchetToggle())toggleRatchet();
        else if((key=='h'||key=='H')&&onRatchetToggle())toggleDemandPeriods();
        else if((key=='c'||key=='C')&&onContractedDemandToggle())toggleContractedDemand();
        else if((key=='e'||key=='E')&&path()=="plan.export_payment")toggleExportSchedule();
        else if((key=='e'||key=='E')&&onExportToggle())toggleExportPayment();
        else if((key=='u'||key=='U')&&onRestrictedCreditToggle())toggleRestrictedCredit();
        else if((key=='j'||key=='J')&&onTaxAllocation())toggleTaxAllocation();
        else if((key=='t'||key=='T')&&onTaxToggle())toggleTaxPeriods();
        else if((key=='k'||key=='K')&&onRatchetToggle())toggleDemandUnit();
        else if((key=='f'||key=='F')&&onCyclePolicy()&&recurring()&&!bimonthly())toggleDailyFeeAllocation();
        else if((key=='z'||key=='Z')&&onTariffClock())toggleNamedClock();
        else if((key=='g'||key=='G')&&recurring())deriveCycle();
        else if(key==kKeyDown||key=='\t'){const auto n=count();if(n)field=(field+1)%n;}
        else if(key==kKeyUp||key==kKeyBackTab){const auto n=count();if(n)field=(field+n-1)%n;}
        else if((key=='a'||key=='A')&&node()->isArray()){
            const auto collection=collectionName();
            if(collection=="tier_registers"){addTierRegister();return TariffSettingsResult::None;}
            const size_t bound=collection=="lots"?maxRestrictedCreditLots:collection=="demand_history"||collection=="history"?12:
                collection=="demand_charges"||collection=="demand_peaks"?maxDemandCharges:
                collection=="tax_periods"||collection=="tax_segments"?maxTaxPeriods:collection=="rules"||collection=="prior_taxes"?maxTaxRules:
                collection=="components"||collection=="included_in"?taxComponentCount:
                collection=="eligible_periods"?maxDemandPeriods:
                collection=="revisions"||collection=="seasons"?16:collection=="dynamic"?256:32;
            if(count()>=bound||tariffJson(draft).size()>tariffDeclarationMaxBytes-1024)message=editorText(NoticeKey::Capacity);
            else{
                auto value=tariffRowTemplate(collection,componentRevision(),
                    collection=="history"?namedHistoryUsesKva():apparentDemand());
                if(value.isObject()||value.isString()){
                    if(separateTiers() && (collection=="calendar" || collection=="revisions")){
                        const auto &id=draft.find("plan")->find("tier_registers")->items.front();
                        if(collection=="revisions")member(value,"time_mode")->text="calendar";
                        value.members.emplace_back(collection=="calendar"?"tier_register":"base_tier_register",id);
                    }
                    node()->items.push_back(std::move(value));
                    field=count()-1;
                    message=editorText(NoticeKey::AddedBlank);
                    if(collection=="seasons")reviewChangedSeasonalAllowance();
                    if(collection=="eligible_periods")reviewChangedDemandPeriods();
                    if(collection=="demand_charges")clearDemandTaxBase();
                    if(requiresPricedOpeningReview()&&(revision()||collection=="revisions"))reviewChangedComponents();
                    if(separateTiers()&&(collection=="calendar"||collection=="revisions"))reviewTierGrouping();
                }
            }
        }else if((key=='x'||key=='X')&&node()->isArray()&&count())page=TariffSettingsPage::Remove;
        else if(key=='\r'||key=='\n'||key==' '){
            auto *v=selected();if(!v)return TariffSettingsResult::None;
            if(v->isObject()||v->isArray()){route.push_back(field);field=0;clearNotice();}
            else if(path()=="plan"&&selectedName()=="rounding")toggleMeterRounding(*v);
            else if(taxRuleRow()&&selectedName()=="kind")toggleTaxKind();
            else if(readOnly(selectedName()))message=editorText(NoticeKey::FixedContract);
            else if(v->isBool()){
                v->boolean=!v->boolean;
                if(demandPeriodRow())reviewChangedDemandPeriods();
            }
            else{input=v->type==JsonValue::Type::Null?"":v->text;replaceInput=true;inputRejected=false;page=TariffSettingsPage::Edit;clearNotice();}
        }
        return TariffSettingsResult::None;
    }
    std::string render(int columns,int rows,ColorLevel color)const{
        if(comparison_.visible)return comparison_.render(columns,rows,color);
        using namespace dash_detail;const size_t width=static_cast<size_t>(std::max(20,columns)-1);
        using PanelKey=i18n::TariffPanelMessageKey;
        using ContextKey=i18n::TariffContextMessageKey;
        if(rows>0&&rows<12)return i18n::tariffPanelEnglish(PanelKey::ShortTitle)+"\n"+i18n::tariffPanelEnglish(PanelKey::ShortResize)+"\n"+i18n::tariffPanelEnglish(PanelKey::ShortKeys)+"\n";
        std::string shortcuts;
        if(page==TariffSettingsPage::Browse){
            using Key=i18n::TariffMonthlyMessageKey;
            if(onTierToggle())shortcuts+="[I] Shared/independent tier registers ";
            if(onCyclePolicy()){
                shortcuts+=i18n::tariffMonthlyEnglish(Key::Toggle)+" "+i18n::tariffMonthlyEnglish(Key::AnnualToggle)+" "+
                    i18n::tariffMonthlyEnglish(Key::BimonthlyToggle)+" ";
                if(recurring()&&!bimonthly())shortcuts+=i18n::tariffMonthlyEnglish(Key::FeeToggle)+" ";
            }
            if(onSeasonalToggle())shortcuts+=i18n::tariffMonthlyEnglish(Key::SeasonalToggle)+" ";
            if(onComponentToggle())shortcuts+="[C] Component multiplier ";
            if(onDemandToggle())shortcuts+="[D] Demand charge ";
            if(onConcurrentDemandToggle())shortcuts+="[N] Concurrent demand charges ";
            if(onExportToggle())shortcuts+="[E] Export payment ";
            if(path()=="plan.export_payment")shortcuts+="[E] Fixed/scheduled export ";
            if(onRestrictedCreditToggle())shortcuts+="[U] Restricted credit ";
            if(onTaxToggle())shortcuts+="[T] Ordered taxes ";
            if(onTaxAllocation())shortcuts+="[J] Tax period allocation ";
            if(onRatchetToggle())shortcuts+="[R] Historical demand floor [K] kW/kVA [H] Eligible periods ";
            if(onContractedDemandToggle())shortcuts+="[C] Contracted capacity ";
            if(onDemandResetToggle())shortcuts+="[W] Demand month ";
            if(recurring())shortcuts+=i18n::tariffMonthlyEnglish(Key::Derive)+" ";
            if(onTariffClock()&&civilNamedTimeAvailable())shortcuts+="[Z] Named/UTC clock ";
            shortcuts+=i18n::tariffComparisonEnglish(i18n::TariffComparisonMessageKey::Hint)+" ";
        }
        const auto footer=wrapText(shortcuts+i18n::tariffPanelEnglish(page==TariffSettingsPage::Edit?PanelKey::FooterEdit:page==TariffSettingsPage::Review?PanelKey::FooterReview:PanelKey::FooterBrowse),width);
        auto notice=wrapText(message.empty()?i18n::tariffPanelEnglish(PanelKey::OfflineDefault):message,width);
        // Reserve focus/editor space even for multi-line validation messages on a 60x12 terminal.
        if(notice.size()>3)notice.resize(3);
        const size_t budget=rows>0?static_cast<size_t>(std::max(1,rows-static_cast<int>(footer.size()+notice.size())-1)):10000;
        std::vector<std::string> body;
        if(page==TariffSettingsPage::Edit){const auto heading=field>=count()?i18n::tariffContextEnglish(ContextKey::EditBlank):node()->isObject()?
            i18n::tariffContextEnglish(ContextKey::EditField,{{"field",selectedName()}}):i18n::tariffContextEnglish(ContextKey::EditRow,{{"position",std::to_string(field)}});
            body={heading,i18n::tariffContextEnglish(ContextKey::EditInput,{{"input",input}}),hint(selectedName()),i18n::tariffPanelEnglish(PanelKey::EditorKeys)};}
        else if(page==TariffSettingsPage::Review)body=review;
        else if(page==TariffSettingsPage::Leave)body={i18n::tariffPanelEnglish(PanelKey::LeaveTitle),i18n::tariffPanelEnglish(PanelKey::LeaveKeys)};
        else if(page==TariffSettingsPage::Remove)body={i18n::tariffContextEnglish(ContextKey::RemoveRow,{{"position",std::to_string(field)}}),i18n::tariffPanelEnglish(PanelKey::RemoveKeys),i18n::tariffPanelEnglish(PanelKey::RemovePreserve)};
        else{
            // Focus first: path is secondary so deep nesting cannot push the selected control off screen.
            const auto *v=node();const auto n=count();
            if(!n)body.push_back(i18n::tariffPanelEnglish(PanelKey::EmptyTable));
            for(size_t i=field;i<n&&i<field+6;++i){using ValueKey=i18n::TariffValueMessageKey;const bool object=v->isObject();const auto &value=object?v->members[i].second:v->items[i];
                i18n::MessageArguments arguments=object?i18n::MessageArguments{{"field",v->members[i].first}}:i18n::MessageArguments{{"position",std::to_string(i)}};ValueKey key;
                if(value.isObject())key=object?ValueKey::FieldFields:ValueKey::RowFields;
                else if(value.isArray()){key=object?ValueKey::FieldRows:ValueKey::RowRows;arguments.emplace_back("count",std::to_string(value.items.size()));}
                else{key=object?(readOnly(v->members[i].first)?ValueKey::FieldJsonFixed:ValueKey::FieldJson):ValueKey::RowJson;arguments.emplace_back("value",tariffJson(value));}
                body.push_back(std::string(i==field?"> ":"  ")+i18n::tariffValueEnglish(key,arguments));}
            const auto routePath=path();body.push_back(routePath.empty()?i18n::tariffContextEnglish(ContextKey::RootPath):i18n::tariffContextEnglish(ContextKey::Path,{{"path",routePath}}));
            body.push_back(i18n::tariffContextEnglish(ContextKey::FieldPosition,{{"position",std::to_string(n?field+1:0)},{"count",std::to_string(n)}}));
        }
        std::vector<std::string> lines;for(const auto &s:body)for(const auto &part:wrapText(s,width))lines.push_back(part);
        if(page==TariffSettingsPage::Review&&lines.size()>budget){const auto offset=std::min(reviewOffset,lines.size()-budget);lines.erase(lines.begin(),lines.begin()+offset);}
        if(lines.size()>budget)lines.resize(budget);
        std::string text=paint(i18n::tariffPanelEnglish(PanelKey::Title)+(dirty()?i18n::tariffPanelEnglish(PanelKey::UnsavedSuffix):std::string{}),Tone::Canary,color)+"\n";
        for(const auto &s:lines)text+=s+"\n";
        for(const auto &s:notice)text+=s+"\n";
        for(const auto &s:footer)text+=s+"\n";
        return text;
    }
   private:
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
    struct NativeReviewBody {
        std::size_t columns;
        unsigned ambiguousCells,emojiCells;
        ColorLevel color;
        bool dirty;
        std::vector<std::string> rows;
    };
    mutable std::shared_ptr<const NativeReviewBody> nativeReviewBody_;
    mutable NativeReviewDelivery nativeReviewDelivery_{NativeReviewDomain::Tariff};
    mutable size_t nativeReviewMaximum_=0;
    mutable size_t nativeReviewPageStep_=1;
    mutable int nativeReviewWidth_=0,nativeReviewRows_=0;
    bool nativeReplacementPending_=false,nativeReopenRequired_=false;
    std::optional<i18n::TariffNoticeMessageKey> nativeNotice_;
    std::optional<i18n::TariffMonthlyMessageKey> nativeMonthlyNotice_;
    std::optional<TariffProblem> nativeProblem_;
    const char *nativeAdvisory_=nullptr;
    std::string nativeAdvisorySuffix_;
    bool appendNativeNotice(const NativeSettingsText &,std::vector<std::string> &) const;
    bool appendNativeReview(const NativeSettingsText &,std::vector<std::string> &) const;
    bool appendNativeProblem(const NativeSettingsText &,std::vector<std::string> &) const;
    bool nativeReviewCanPrompt()const{
        return nativeReviewGeometryUsable()&&!nativeReopenRequired_&&nativeSaveNotice!=PreferenceSaveNotice::Unconfirmed&&
            reviewOffset==nativeReviewMaximum_;
    }
    bool nativeReviewGeometryUsable()const{return nativeReviewWidth_>=60&&(nativeReviewRows_==0||nativeReviewRows_>=12);}
    void prepareNativeReviewFrame(int columns,int rows) const {
        if(nativeReviewWidth_!=columns||nativeReviewRows_!=rows){
            reviewOffset=0;
            clearNativeReviewFrame();
        }
        nativeReviewWidth_=columns;nativeReviewRows_=rows;
    }
#endif
    void leaveReview([[maybe_unused]] bool nativeReview){
        page=TariffSettingsPage::Browse;
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        nativeReviewBody_.reset();
        if(nativeReview){nativeReplacementPending_=true;clearNativeReviewFrame();}
#endif
    }
    struct EditorMessage{
        const char *source;
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        const char *translated;
#endif
    };
    void clearNativeNotice(){
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        nativeNotice_.reset();nativeMonthlyNotice_.reset();nativeProblem_.reset();nativeAdvisory_=nullptr;
        nativeAdvisorySuffix_.clear();
#endif
    }
    void clearNotice(){message.clear();clearNativeNotice();}
    std::string editorText(i18n::TariffNoticeMessageKey key){
        clearNativeNotice();
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        nativeNotice_=key;
#endif
        return i18n::tariffNoticeEnglish(key);
    }
    std::string editorText(i18n::TariffMonthlyMessageKey key){
        clearNativeNotice();
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        nativeMonthlyNotice_=key;
#endif
        return i18n::tariffMonthlyEnglish(key);
    }
    const char *editorText(EditorMessage text){
        clearNativeNotice();
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        nativeAdvisory_=text.translated;
#endif
        return text.source;
    }
    const char *editorSuffix(EditorMessage text){
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        nativeAdvisorySuffix_+=text.translated;
#endif
        return text.source;
    }
    void notice(i18n::TariffNoticeMessageKey key){message=editorText(key);}
    TariffComparisonSettings comparison_;
    JsonValue *node(){auto *v=&draft;for(size_t i:route)v=v->isObject()?&v->members[i].second:&v->items[i];return v;}
    const JsonValue *node()const{return const_cast<TariffSettingsPanel *>(this)->node();}
    size_t count()const{const auto *v=node();return v->isObject()?v->members.size():v->items.size();}
    JsonValue *selected(){if(field>=count())return nullptr;auto *v=node();return v->isObject()?&v->members[field].second:&v->items[field];}
    std::string selectedName()const{if(field>=count())return "";const auto *v=node();return v->isObject()?v->members[field].first:i18n::tariffContextEnglish(i18n::TariffContextMessageKey::RowName,{{"position",std::to_string(field)}});}
    std::string collectionName()const{const auto s=path();const auto at=s.rfind('.');return at==std::string::npos?s:s.substr(at+1);}
    bool recurring()const{const auto *policy=draft.find("reset_policy");return policy&&policy->isObject();}
    bool onTierToggle()const{return path()=="plan"&&selectedName()=="tiers";}
    bool separateTiers()const{return draft.find("plan")&&draft.find("plan")->find("tier_registers");}
    TariffResetCadence cadence()const{
        const auto *policy=draft.find("reset_policy");
        if(policy&&policy->find("bimonthly_start_month"))return TariffResetCadence::Bimonthly;
        if(policy&&policy->find("annual_month"))return TariffResetCadence::Annual;
        return TariffResetCadence::Monthly;
    }
    bool annual()const{return cadence()==TariffResetCadence::Annual;}
    bool bimonthly()const{return cadence()==TariffResetCadence::Bimonthly;}
    bool onCyclePolicy()const{return route.empty()&&selectedName()=="reset_policy";}
    bool seasonal()const{return draft.find("seasonal_allowance")!=nullptr;}
    bool onSeasonalToggle()const{return onCyclePolicy()||(route.empty()&&selectedName()=="seasonal_allowance");}
    static bool hasComponents(const JsonValue &value){
        const auto *plan=value.find("plan");
        const auto *revisions=plan?plan->find("revisions"):nullptr;
        return revisions&&std::any_of(revisions->items.begin(),revisions->items.end(),[](const JsonValue &row){
            return row.find("component_multiplier")!=nullptr;
        });
    }
    static bool hasDemand(const JsonValue &value){return value.find("demand_charge")||value.find("demand_charges");}
    bool demand()const{return hasDemand(draft);}
    bool concurrentDemand()const{return draft.find("demand_charges")!=nullptr;}
    bool anyDemandRule(const char *field)const{
        if(const auto *rule=draft.find("demand_charge"))return rule->find(field)!=nullptr;
        const auto *charges=draft.find("demand_charges");
        return charges&&std::any_of(charges->items.begin(),charges->items.end(),[&](const auto &item){
            return item.find("rule")->find(field)!=nullptr;
        });
    }
    bool ratchet()const{
        return anyDemandRule("ratchet");
    }
    bool apparentDemand()const{
        return anyDemandRule("power_factor_va_places");
    }
    const char *openingPeakField()const{return apparentDemand()?"peak_demand_kva":"peak_demand_kw";}
    static const JsonValue *exportRule(const JsonValue &value){
        const auto *plan=value.find("plan");
        return plan?plan->find("export_payment"):nullptr;
    }
    static bool exports(const JsonValue &value){return exportRule(value)!=nullptr;}
    bool onExportToggle()const{
        return (route.empty()&&selectedName()=="plan")||(path()=="plan"&&selectedName()=="export_payment");
    }
    static bool restrictedCredit(const JsonValue &value){return value.find("restricted_credit")!=nullptr;}
    static bool hasTaxes(const JsonValue &value){
        const auto *plan=value.find("plan");
        return plan&&plan->find("tax_periods");
    }
    static bool hasSegmentedTaxes(const JsonValue &value){
        const auto *plan=value.find("plan");
        return plan&&plan->find("tax_allocation");
    }
    bool onTaxAllocation()const{
        return path()=="plan"&&(selectedName()=="tax_periods"||selectedName()=="tax_allocation");
    }
    bool onTaxToggle()const{
        return (route.empty()&&selectedName()=="plan")||(path()=="plan"&&selectedName()=="tax_periods");
    }
    bool taxRuleRow()const{return route.size()==5&&path().rfind("plan.tax_periods[",0)==0&&path().find(".rules[")!=std::string::npos;}
    bool onRestrictedCreditToggle()const{
        return route.empty()&&(selectedName()=="plan"||selectedName()=="restricted_credit");
    }
    bool inConcurrentRule()const{return route.size()>=3&&draft.members[route[0]].first=="demand_charges"&&path().find(".rule")!=std::string::npos;}
    bool onRatchetToggle()const{return (route.empty()&&selectedName()=="demand_charge")||
        (route.size()==3&&inConcurrentRule());}
    bool onContractedDemandToggle()const{return onRatchetToggle()||path()=="demand_charge";}
    bool scheduledDemand()const{
        const auto *rule=draft.find("demand_charge");
        return rule&&rule->find("eligible_periods");
    }
    bool demandPeriodRow()const{return path().find(".eligible_periods[")!=std::string::npos;}
    bool onDemandToggle()const{return !concurrentDemand()&&(onCyclePolicy()||(route.empty()&&selectedName()=="demand_charge"));}
    bool onConcurrentDemandToggle()const{return route.empty()&&
        (selectedName()=="demand_charges"||selectedName()=="demand_charge"||onCyclePolicy());}
    bool independentDemand()const{return draft.find("demand_reset_policy")!=nullptr;}
    bool onDemandResetToggle()const{return (route.empty()&&
        (selectedName()=="demand_charge"||selectedName()=="demand_charges"||selectedName()=="demand_reset_policy"))||
        path()=="demand_reset_policy";}
    bool requiresPricedOpeningReview()const{
        return separateTiers()||(active.find("plan")&&active.find("plan")->find("tier_registers"))||
            demand()||hasDemand(active)||hasComponents(active)||hasComponents(draft)||exports(active)||exports(draft)||
            restrictedCredit(active)||restrictedCredit(draft)||hasTaxes(active)||hasTaxes(draft);
    }
    const JsonValue *revision()const{
        if(route.size()<3||draft.members[route[0]].first!="plan")return nullptr;
        const auto &collection=draft.members[route[0]].second.members[route[1]];
        return collection.first=="revisions"?&collection.second.items[route[2]]:nullptr;
    }
    bool componentRevision()const{
        const auto *row=revision();
        return row&&row->find("component_multiplier");
    }
    bool onComponentToggle()const{
        return route.size()==3&&selectedName()=="base_rate_per_kwh"&&revision();
    }
    bool seasonRow()const{return path().rfind("seasonal_allowance.seasons[",0)==0;}
    bool onTariffClock()const{
        const auto at=path();
        return selectedName()=="clock"&&(at=="plan"||at=="reset_policy"||at=="demand_reset_policy");
    }
    static bool named(const JsonValue *clock){
        const auto *kind=clock?clock->find("kind"):nullptr;
        return kind&&kind->text=="named_iana";
    }
    bool readOnly(const std::string &s)const{
        if(path()=="opening.tier_register_kwh")return false;
        if(s=="kind"&&named(node()))return true;
        if(s=="rounding")return path()!="plan";
        if(s=="cycle_begin_utc_ms"||s=="cycle_end_utc_ms")return path()=="opening"&&recurring();
        return s=="schema_version"||s=="confirmed_utc"||s=="reset_policy"||s=="daily_fee_allocation"||s=="tax_allocation"||s=="basis"||s=="origin"||s=="time_database_version";
    }
    static JsonValue *member(JsonValue &object,const std::string &name){
        for(auto &m:object.members)if(m.first==name)return &m.second;
        return nullptr;
    }
    static void eraseField(JsonValue &object,const char *name){
        object.members.erase(std::remove_if(object.members.begin(),object.members.end(),
            [&](const auto &entry){return entry.first==name;}),object.members.end());
    }
    static JsonValue registerText(std::string value){
        JsonValue result;
        result.type=JsonValue::Type::String;
        result.text=std::move(value);
        return result;
    }
    JsonValue &tierBalances(){return *member(*member(draft,"opening"),"tier_register_kwh");}
    bool knownTierRegister(const std::string &id)const{
        const auto &ids=draft.find("plan")->find("tier_registers")->items;
        return std::any_of(ids.begin(),ids.end(),[&](const auto &item){return item.text==id;});
    }
    bool incompatibleTierShortcut(int key)const{
        switch(key){
        case 'A': case 'a': return onSeasonalToggle();
        case 'B': case 'b': return onCyclePolicy();
        case 'D': case 'd': return onDemandToggle();
        case 'N': case 'n': return onConcurrentDemandToggle();
        case 'T': case 't': return onTaxToggle();
        case 'E': case 'e': return onExportToggle();
        case 'U': case 'u': return onRestrictedCreditToggle();
        default: return false;
        }
    }
    bool tierAssignmentField(const std::string &location,const std::string &name)const{
        if(!revision())return false;
        if(name=="base_tier_register"||name=="tier_register")return true;
        if(route.size()==3)return name=="begin_utc_ms"||name=="end_utc_ms"||name=="published_utc_ms";
        return location.find(".calendar[")!=std::string::npos && name!="key" && name!="rate_per_kwh" && name!="multiplier";
    }
    void reviewTierGrouping(){
        if(!clearMidcycleSubtotal())return;
        for(auto &entry:tierBalances().members)entry.second.text.clear();
        message=editorText(CANARY_TARIFF_EDITOR_NOTE("Tier grouping changed. Re-enter each opening register balance and the subtotal.", u8"\u9700\u91cf\u5206\u6863\u7684\u5bc4\u5b58\u5668\u5206\u7ec4\u5df2\u66f4\u6539\u3002\u8bf7\u91cd\u65b0\u586b\u5199\u5404\u671f\u521d\u4f59\u989d\u548c\u5c0f\u8ba1\u3002"));
    }
    template<class Callback> void visitTierBindings(Callback visit){
        for(auto &revision:member(*member(draft,"plan"),"revisions")->items){
            visit(*member(revision,"base_tier_register"));
            for(auto &period:member(revision,"calendar")->items)visit(*member(period,"tier_register"));
        }
    }
    bool renameTierRegister(JsonValue &id){
        if(id.text==input){message=editorText(CANARY_TARIFF_EDITOR_NOTE("Register ID retained.", u8"\u5df2\u4fdd\u7559\u5bc4\u5b58\u5668\u6807\u8bc6\u3002"));return true;}
        if(!validTierRegisterKey(input)||knownTierRegister(input)){
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Use a distinct ID of 1 to 64 letters, digits, underscores or hyphens.", u8"\u8bf7\u4f7f\u7528\u552f\u4e00\u6807\u8bc6\uff0c\u957f\u5ea6\u4e3a 1 \u81f3 64 \u4e2a\u5b57\u7b26\uff0c\u4ec5\u9650\u5b57\u6bcd\u3001\u6570\u5b57\u3001\u4e0b\u5212\u7ebf\u548c\u8fde\u5b57\u7b26\u3002"));
            return false;
        }
        visitTierBindings([&](JsonValue &binding){if(binding.text==id.text)binding.text=input;});
        for(auto &entry:tierBalances().members)if(entry.first==id.text)entry.first=input;
        id.text=input;
        message=editorText(CANARY_TARIFF_EDITOR_NOTE("Register renamed in its opening balance and all tariff periods.", u8"\u5bc4\u5b58\u5668\u6807\u8bc6\u5df2\u5728\u671f\u521d\u4f59\u989d\u548c\u6240\u6709\u8d39\u7387\u65f6\u6bb5\u4e2d\u540c\u6b65\u66f4\u65b0\u3002"));
        return true;
    }
    void addTierRegister(){
        if(count()>=maxTierRegisters||tariffJson(draft).size()>tariffDeclarationMaxBytes-1024){
            message=editorText(i18n::TariffNoticeMessageKey::Capacity);return;
        }
        size_t n=1;
        std::string id;
        do{id="register-"+std::to_string(n++);}while(knownTierRegister(id));
        node()->items.push_back(registerText(id));
        tierBalances().members.emplace_back(id,registerText("0"));
        field=count()-1;
        message=editorText(CANARY_TARIFF_EDITOR_NOTE("Register added with zero opening kWh. Enter its ID and assign its tariff periods.", u8"\u65b0\u589e\u5bc4\u5b58\u5668\u7684\u671f\u521d\u7535\u91cf\u4e3a 0 kWh\u3002\u8bf7\u586b\u5199\u6807\u8bc6\u5e76\u5206\u914d\u5bf9\u5e94\u65f6\u6bb5\u3002"));
    }
    static bool blankOrZeroBalance(const JsonValue &value){
        ExactDecimal balance;
        return value.text.empty()||(ExactDecimal::parse(value.text,&balance)&&balance.zero());
    }
    bool removeTierBalance(const std::string &id){
        if(count()<=2){message=editorText(CANARY_TARIFF_EDITOR_NOTE("Keep at least two independent registers.", u8"\u8bf7\u81f3\u5c11\u4fdd\u7559\u4e24\u4e2a\u72ec\u7acb\u5bc4\u5b58\u5668\u3002"));return false;}
        bool bound=false;
        visitTierBindings([&](const JsonValue &binding){if(binding.text==id)bound=true;});
        if(bound){message=editorText(CANARY_TARIFF_EDITOR_NOTE("Reassign the periods and fallback that use this register before removal.", u8"\u5220\u9664\u524d\u8bf7\u91cd\u65b0\u5206\u914d\u4f7f\u7528\u6b64\u5bc4\u5b58\u5668\u7684\u65f6\u6bb5\u548c\u5907\u7528\u89c4\u5219\u3002"));return false;}
        if(!blankOrZeroBalance(*tierBalances().find(id))){message=editorText(CANARY_TARIFF_EDITOR_NOTE("Clear the register's opening balance before removal.", u8"\u5220\u9664\u524d\u8bf7\u6e05\u9664\u8be5\u5bc4\u5b58\u5668\u7684\u671f\u521d\u4f59\u989d\u3002"));return false;}
        eraseField(tierBalances(),id.c_str());
        return true;
    }
    void toggleTierRegisters(){
        auto &plan=*member(draft,"plan"), &opening=*member(draft,"opening");
        auto &revisions=member(plan,"revisions")->items;
        if(separateTiers()){
            for(const auto &entry:tierBalances().members)if(!blankOrZeroBalance(entry.second)){
                message=editorText(CANARY_TARIFF_EDITOR_NOTE("Clear nonzero opening register balances before switching to shared tiers.", u8"\u5207\u6362\u81f3\u5171\u7528\u9636\u68af\u524d\uff0c\u8bf7\u6e05\u9664\u975e\u96f6\u7684\u671f\u521d\u5bc4\u5b58\u5668\u4f59\u989d\u3002"));return;
            }
            for(auto &revision:revisions){
                eraseField(revision,"base_tier_register");
                for(auto &period:member(revision,"calendar")->items)eraseField(period,"tier_register");
            }
            eraseField(opening,"tier_register_kwh");
            eraseField(plan,"tier_registers");
            message=clearMidcycleSubtotal()?editorText(CANARY_TARIFF_EDITOR_NOTE("Shared tiers. Re-enter the opening subtotal.", u8"\u5df2\u91c7\u7528\u5171\u7528\u9636\u68af\u3002\u8bf7\u91cd\u65b0\u586b\u5199\u671f\u521d\u5c0f\u8ba1\u3002")):editorText(CANARY_TARIFF_EDITOR_NOTE("Shared progressive tiers.", u8"\u5df2\u91c7\u7528\u5171\u7528\u7d2f\u8fdb\u9636\u68af\u3002"));
        }else{
            if(plan.find("tiers")->text!="progressive" || plan.find("rounding")->text!=finalDisplayRounding ||
               bimonthly()||seasonal()||demand()||exports(draft)||restrictedCredit(draft)||hasTaxes(draft)||
               revisions.empty()||std::any_of(revisions.begin(),revisions.end(),[](const auto &row){
                   return row.find("time_mode")->text!="calendar";
               })){
                message=editorText(CANARY_TARIFF_EDITOR_NOTE("Use progressive calendar rates and final-display rounding without averaging, allowances, demand, taxes or credits.", u8"\u8bf7\u4f7f\u7528\u7d2f\u8fdb\u65e5\u5386\u8d39\u7387\u5e76\u4ec5\u5728\u6700\u7ec8\u663e\u793a\u65f6\u820d\u5165\u3002\u8bf7\u5148\u79fb\u9664\u5e73\u5747\u8ba1\u8d39\u3001\u989d\u5ea6\u3001\u9700\u91cf\u3001\u7a0e\u8d39\u53ca\u62b5\u6263\u89c4\u5219\u3002"));return;
            }
            for(auto &revision:revisions){
                revision.members.emplace_back("base_tier_register",registerText("base"));
                for(auto &period:member(revision,"calendar")->items)
                    period.members.emplace_back("tier_register",registerText("period"));
            }
            JsonValue ids,balances;
            ids.type=JsonValue::Type::Array;
            balances.type=JsonValue::Type::Object;
            for(const std::string id:{"base","period"}){
                ids.items.push_back(registerText(id));
                balances.members.emplace_back(id,registerText("0"));
            }
            plan.members.emplace_back("tier_registers",std::move(ids));
            opening.members.emplace_back("tier_register_kwh",std::move(balances));
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Independent tiers. Review the base and calendar register assignments.", u8"\u5df2\u91c7\u7528\u72ec\u7acb\u9636\u68af\u3002\u8bf7\u6838\u5bf9\u57fa\u7840\u8d39\u7387\u548c\u65e5\u5386\u65f6\u6bb5\u7684\u5bc4\u5b58\u5668\u5206\u914d\u3002"));
            reviewTierGrouping();
        }
        refreshClockContract();
    }
    JsonValue *namedDemandOpening(const std::string &key){
        auto *peaks=member(*member(draft,"opening"),"demand_peaks");
        if(!peaks||key.empty())return nullptr;
        JsonValue *match=nullptr;
        for(auto &item:peaks->items){
            if(item.find("key")->text!=key)continue;
            if(match)return nullptr;
            match=&item;
        }
        return match;
    }
    JsonValue *uniqueChargeOpening(const std::string &key){
        const auto &items=draft.find("demand_charges")->items;
        const auto count=std::count_if(items.begin(),items.end(),[&](const auto &item){return item.find("key")->text==key;});
        return count==1?namedDemandOpening(key):nullptr;
    }
    JsonValue *selectedDemandOpening(){
        if(!inConcurrentRule())return nullptr;
        const auto &item=draft.find("demand_charges")->items[route[1]];
        return uniqueChargeOpening(item.find("key")->text);
    }
    bool namedHistoryUsesKva()const{
        if(route.size()!=4||!draft.find("demand_charges"))return false;
        const auto &row=draft.find("opening")->find("demand_peaks")->items[route[2]];
        const auto &key=row.find("key")->text;
        const auto &items=draft.find("demand_charges")->items;
        const auto item=std::find_if(items.begin(),items.end(),
            [&](const auto &charge){return charge.find("key")->text==key;});
        return item!=items.end()&&item->find("rule")->find("rate_per_kva");
    }
    void clearDemandTaxBase(){
        auto &opening=*member(draft,"opening");
        if(opening.find("through_utc_ms")->text!=opening.find("cycle_begin_utc_ms")->text)
            if(auto *tax=member(opening,"tax_bases"))member(*tax,"demand")->text.clear();
    }
    void refreshClockContract(){
        auto *schema=member(draft,"schema_version");
        auto *opening=member(draft,"opening");
        const auto *plan=draft.find("plan");
        const auto *policy=draft.find("reset_policy");
        if(!schema||!opening||!plan||!policy)return;
        const bool namedRate=named(plan->find("clock"));
        const bool namedReset=named(policy->find("clock"));
        const auto *payment=exportRule(draft);
        schema->text=separateTiers()?"21":independentDemand()?"20":anyDemandRule("contracted_capacity")?"19":concurrentDemand()?"18":scheduledDemand()?"17":hasSegmentedTaxes(draft)?"16":hasTaxes(draft)?"15":restrictedCredit(draft)?"13":payment?(payment->find("dynamic")?"14":"12"):apparentDemand()?"11":ratchet()?"10":demand()?"9":hasComponents(draft)?"8":seasonal()?"7":bimonthly()?"6":annual()?"5":namedRate||namedReset?"4":!recurring()?"1":
            policy->find("daily_fee_allocation")?"3":"2";
        if(auto *version=member(*opening,"time_database_version"))
            version->text=namedRate?tariffTzdbVersion:"explicit-fixed-clock";
        if(auto *billing=member(*opening,"demand_billing"))
            member(*billing,"time_database_version")->text=named(draft.find("demand_reset_policy")->find("clock"))?
                tariffTzdbVersion:"explicit-fixed-clock";
    }
    void toggleNamedClock(){
        if(!civilNamedTimeAvailable()){
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Reviewed tariff time data unavailable.", u8"\u5df2\u5ba1\u9605\u7684\u7535\u4ef7\u65f6\u949f\u6570\u636e\u4e0d\u53ef\u7528\u3002"));
            return;
        }
        auto *clock=selected();
        if(!clock||!clock->isObject())return;
        const bool rate=path()=="plan";
        const bool demandClock=path()=="demand_reset_policy";
        if(named(clock)){
            parseJsonStrict(R"({"kind":"utc","fixed_offset_seconds":0})",clock,nullptr);
        }else{
            parseJsonStrict(R"({"kind":"named_iana","zone":"","time_database_version":""})",clock,nullptr);
            member(*clock,"time_database_version")->text=tariffTzdbVersion;
        }
        refreshClockContract();
        if(demandClock){
            clearIndependentDemandOpening();
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Demand clock changed. Re-enter the monthly import, peaks and posted demand fees.", u8"\u9700\u91cf\u65f6\u949f\u5df2\u66f4\u6539\u3002\u8bf7\u91cd\u65b0\u586b\u5199\u6bcf\u6708\u8fdb\u53e3\u7535\u91cf\u3001\u5cf0\u503c\u548c\u5df2\u8ba1\u9700\u91cf\u8d39\u7528\u3002"));
        }else if(!rate&&!independentDemand()&&clearDemandHistory()){
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Draft reset clock changed. Derive the cycle and re-enter the prior monthly peaks.", u8"\u8349\u7a3f\u7684\u91cd\u7f6e\u65f6\u949f\u5df2\u66f4\u6539\u3002\u8bf7\u63a8\u7b97\u5468\u671f\u5e76\u91cd\u65b0\u586b\u5199\u6b64\u524d\u5404\u6708\u7684\u5cf0\u503c\u3002"));
        }else if(rate&&clearMidcycleSubtotal()){
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Rate clock changed. Re-enter the opening subtotal using the new clock.", u8"\u8d39\u7387\u65f6\u949f\u5df2\u66f4\u6539\u3002\u8bf7\u6309\u65b0\u65f6\u949f\u91cd\u65b0\u586b\u5199\u671f\u521d\u5c0f\u8ba1\u3002"));
        }else{
            message=rate?editorText(CANARY_TARIFF_EDITOR_NOTE("Draft rate clock changed. Review the zone and opening.", u8"\u8349\u7a3f\u7684\u8d39\u7387\u65f6\u949f\u5df2\u66f4\u6539\u3002\u8bf7\u6838\u5bf9\u65f6\u533a\u53ca\u671f\u521d\u3002")):editorText(CANARY_TARIFF_EDITOR_NOTE("Draft reset clock changed. Derive and review the billing cycle.", u8"\u8349\u7a3f\u7684\u91cd\u7f6e\u65f6\u949f\u5df2\u66f4\u6539\u3002\u8bf7\u63a8\u7b97\u5e76\u5ba1\u9605\u8ba1\u8d39\u5468\u671f\u3002"));
        }
        if(rate&&(scheduledDemand()||concurrentDemand()))reviewChangedDemandPeriods();
        if(rate&&separateTiers())reviewTierGrouping();
    }
    void toggleCyclePolicy(TariffResetCadence selectedCadence){
        using Key=i18n::TariffMonthlyMessageKey;
        auto *policy=selected();
        const auto *plan=draft.find("plan");
        const auto *clock=plan?plan->find("clock"):nullptr;
        if(!policy||!clock)return;
        const auto previousCadence=cadence();
        if(ratchet()&&!independentDemand()){
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Remove the historical demand floor before changing the monthly reset type.", u8"\u66f4\u6539\u6bcf\u6708\u91cd\u7f6e\u7c7b\u578b\u524d\uff0c\u8bf7\u79fb\u9664\u5386\u53f2\u9700\u91cf\u4e0b\u9650\u3002"));
            return;
        }
        const bool useAnnual=selectedCadence==TariffResetCadence::Annual;
        const bool useBimonthly=selectedCadence==TariffResetCadence::Bimonthly;
        if(useBimonthly&&demand()){
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Demand charge requires a cycle without two-month averaging.", u8"\u9700\u91cf\u6536\u8d39\u8981\u6c42\u5468\u671f\u91c7\u7528\u975e\u53cc\u6708\u5e73\u5747\u89c4\u5219\u3002"));
            return;
        }
        if(useBimonthly&&seasonal()){
            message=editorText(Key::SeasonalConflict);
            return;
        }
        const bool wasBimonthly=previousCadence==TariffResetCadence::Bimonthly;
        const bool wasAnnual=previousCadence==TariffResetCadence::Annual;
        if(recurring()&&previousCadence==selectedCadence){
            const bool hadAllocation=policy->find("daily_fee_allocation")!=nullptr;
            *policy=JsonValue{};
            policy->type=JsonValue::Type::String;
            policy->text="explicit_cycle_only";
            refreshClockContract();
            if(wasBimonthly)reviewChangedPeriod(Key::BimonthlyChanged);
            else if(wasAnnual)reviewChangedPeriod(Key::AnnualChanged);
            else if(hadAllocation)reviewChangedDailyFeeRule();
            else message=editorText(i18n::TariffNoticeMessageKey::DraftOnly);
            return;
        }
        JsonValue day;
        day.type=JsonValue::Type::Number;
        day.text="0";
        const auto *oldDay=policy->find(wasAnnual?"annual_day":wasBimonthly?"bimonthly_day":"monthly_day");
        if(oldDay)day=*oldDay;
        const auto *oldClock=policy->find("clock");
        JsonValue replacement;
        replacement.type=JsonValue::Type::Object;
        if(useAnnual||useBimonthly){
            JsonValue month;
            month.type=JsonValue::Type::Number;
            month.text="0";
            replacement.members.emplace_back(useAnnual?"annual_month":"bimonthly_start_month",std::move(month));
        }
        replacement.members.emplace_back(useAnnual?"annual_day":useBimonthly?"bimonthly_day":"monthly_day",std::move(day));
        replacement.members.emplace_back("clock",oldClock?*oldClock:*clock);
        const auto *allocation=policy->find("daily_fee_allocation");
        if(!useBimonthly&&allocation)replacement.members.emplace_back("daily_fee_allocation",*allocation);
        *policy=std::move(replacement);
        refreshClockContract();
        if(useBimonthly)reviewChangedPeriod(Key::BimonthlyEnabled);
        else if(wasBimonthly)reviewChangedPeriod(Key::BimonthlyChanged);
        else if(wasAnnual||useAnnual)reviewChangedPeriod(useAnnual?Key::AnnualEnabled:Key::AnnualChanged);
        else message=editorText(Key::Enabled);
    }
    void toggleComponentMultiplier(){
        auto &row=*node();
        const bool remove=componentRevision();
        const auto removeField=[](JsonValue &object,const std::string &name){
            object.members.erase(std::remove_if(object.members.begin(),object.members.end(),
                [&](const auto &entry){return entry.first==name;}),object.members.end());
        };
        JsonValue blank;
        blank.type=JsonValue::Type::String;
        if(remove)removeField(row,"component_multiplier");
        else{
            JsonValue rule;
            parseJsonStrict(R"({"rate_per_kwh":"","base_multiplier":""})",&rule,nullptr);
            if(row.find("time_mode")->text=="dynamic")member(rule,"base_multiplier")->text="0";
            row.members.emplace_back("component_multiplier",std::move(rule));
        }
        for(const auto *collection:{"calendar","dynamic"}){
            for(auto &entry:member(row,collection)->items){
                if(remove)removeField(entry,"multiplier");
                else entry.members.emplace_back("multiplier",blank);
            }
        }
        refreshClockContract();
        message=remove?editorText(CANARY_TARIFF_EDITOR_NOTE("Draft component multiplier removed. Review the remaining unit rates.", u8"\u8349\u7a3f\u7684\u5206\u9879\u500d\u7387\u5df2\u79fb\u9664\u3002\u8bf7\u6838\u5bf9\u5269\u4f59\u5355\u4f4d\u8d39\u7387\u3002")):
            editorText(CANARY_TARIFF_EDITOR_NOTE("Enter the multiplied part and each factor. Review existing unit rates as the unscaled part.", u8"\u8bf7\u586b\u5199\u4e58\u4ee5\u500d\u7387\u7684\u90e8\u5206\u548c\u5404\u500d\u7387\u3002\u8bf7\u6838\u5bf9\u73b0\u6709\u5355\u4f4d\u8d39\u7387\u4f5c\u4e3a\u56fa\u5b9a\u90e8\u5206\u3002"));
        reviewChangedComponents();
    }
    void reviewChangedComponents(){
        if(clearMidcycleSubtotal())message=editorText(CANARY_TARIFF_EDITOR_NOTE("Tariff changed. Re-enter the opening subtotal using the revised rules.", u8"\u7535\u4ef7\u5df2\u66f4\u6539\u3002\u8bf7\u6309\u4fee\u8ba2\u540e\u7684\u89c4\u5219\u91cd\u65b0\u586b\u5199\u671f\u521d\u5c0f\u8ba1\u3002"));
    }
    void clearIndependentDemandOpening(){
        auto &opening=*member(draft,"opening");
        if(auto *billing=member(opening,"demand_billing")){
            member(*billing,"imported_kwh")->text.clear();
            member(*billing,"posted_subtotal")->text.clear();
        }
        if(auto *peak=member(opening,openingPeakField()))peak->text.clear();
        if(auto *peaks=member(opening,"demand_peaks"))
            for(auto &state:peaks->items)member(state,"peak")->text.clear();
        clearDemandHistory();
        clearDemandTaxBase();
    }
    void eraseIndependentDemand(){
        eraseField(*member(draft,"opening"),"demand_billing");
        eraseField(draft,"demand_reset_policy");
    }
    void clearDemandRates(){
        const auto clear=[&](JsonValue &rule){
            member(rule,rule.find("rate_per_kva")?"rate_per_kva":"rate_per_kw")->text.clear();
            if(auto *contract=member(rule,"contracted_capacity"))member(*contract,"rate_per_unit")->text.clear();
        };
        if(auto *rule=member(draft,"demand_charge"))clear(*rule);
        if(auto *charges=member(draft,"demand_charges"))
            for(auto &charge:charges->items)clear(*member(charge,"rule"));
    }
    void toggleIndependentDemand(){
        if(independentDemand()){
            if(ratchet()&&(!recurring()||annual()||bimonthly())){
                message=editorText(CANARY_TARIFF_EDITOR_NOTE("Remove the historical demand floor before returning to this supply cycle.", u8"\u6062\u590d\u6b64\u4f9b\u7535\u5468\u671f\u524d\uff0c\u8bf7\u79fb\u9664\u5386\u53f2\u9700\u91cf\u4e0b\u9650\u3002"));
                return;
            }
            clearIndependentDemandOpening();
            eraseIndependentDemand();
            focus(concurrentDemand()?"demand_charges":"demand_charge");
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Demand uses the supply cycle. Re-enter the rates, opening peaks and any demand tax base.", u8"\u9700\u91cf\u6309\u4f9b\u7535\u5468\u671f\u8ba1\u8d39\u3002\u8bf7\u91cd\u65b0\u586b\u5199\u8d39\u7387\u3001\u671f\u521d\u5cf0\u503c\u548c\u9700\u91cf\u8ba1\u7a0e\u57fa\u7840\u3002"));
        }else{
            JsonValue reset,billing;
            parseJsonStrict(R"({"monthly_day":0,"clock":{"kind":"utc","fixed_offset_seconds":0}})",&reset,nullptr);
            parseJsonStrict(R"({"imported_kwh":"","posted_subtotal":"","time_database_version":""})",&billing,nullptr);
            member(draft,"opening")->members.emplace_back("demand_billing",std::move(billing));
            draft.members.emplace_back("demand_reset_policy",std::move(reset));
            clearIndependentDemandOpening();
            focus("demand_reset_policy");
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Enter the demand reset day and clock. Re-enter rates and opening demand amounts for this schedule.", u8"\u8bf7\u586b\u5199\u9700\u91cf\u91cd\u7f6e\u65e5\u548c\u65f6\u949f\uff0c\u5e76\u6309\u6b64\u65e5\u7a0b\u91cd\u65b0\u586b\u5199\u8d39\u7387\u548c\u671f\u521d\u9700\u91cf\u3002"));
        }
        clearDemandRates();
        refreshClockContract();
    }
    void toggleDemandCharge(){
        if(bimonthly()){
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Demand charge requires a cycle without two-month averaging.", u8"\u9700\u91cf\u6536\u8d39\u8981\u6c42\u5468\u671f\u91c7\u7528\u975e\u53cc\u6708\u5e73\u5747\u89c4\u5219\u3002"));
            return;
        }
        auto &opening=*member(draft,"opening");
        if(demand()){
            opening.members.erase(std::remove_if(opening.members.begin(),opening.members.end(),[](const auto &entry){
                return entry.first=="peak_demand_kw"||entry.first=="peak_demand_kva"||entry.first=="demand_history";
            }),opening.members.end());
            draft.members.erase(std::remove_if(draft.members.begin(),draft.members.end(),[](const auto &entry){
                return entry.first=="demand_charge";
            }),draft.members.end());
            if(independentDemand()){
                eraseIndependentDemand();
                clearDemandTaxBase();
            }
            focus("reset_policy");
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Demand charge removed from the draft. Review the opening before saving.", u8"\u9700\u91cf\u6536\u8d39\u5df2\u4ece\u8349\u7a3f\u79fb\u9664\u3002\u4fdd\u5b58\u524d\u8bf7\u6838\u5bf9\u671f\u521d\u3002"));
        }else{
            JsonValue rule, peak;
            parseJsonStrict(R"({"window_minutes":0,"offset_minutes":0,"published_utc_ms":0,"rate_per_kw":""})",&rule,nullptr);
            peak.type=JsonValue::Type::String;
            opening.members.emplace_back("peak_demand_kw",std::move(peak));
            draft.members.emplace_back("demand_charge",std::move(rule));
            focus("demand_charge");
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Enter the aligned window, price and established peak. The opening subtotal excludes demand.", u8"\u8bf7\u586b\u5199\u5bf9\u9f50\u7684\u7a97\u53e3\u3001\u8d39\u7387\u548c\u5df2\u786e\u5b9a\u7684\u5cf0\u503c\u3002\u671f\u521d\u5c0f\u8ba1\u4e0d\u542b\u9700\u91cf\u8d39\u3002"));
        }
        refreshClockContract();
    }
    void toggleConcurrentDemand(){
        if(bimonthly()){
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Demand charges require a cycle without two-month averaging.", u8"\u591a\u9879\u9700\u91cf\u6536\u8d39\u8981\u6c42\u5468\u671f\u91c7\u7528\u975e\u53cc\u6708\u5e73\u5747\u89c4\u5219\u3002"));
            return;
        }
        auto &opening=*member(draft,"opening");
        if(const auto *charges=draft.find("demand_charges")){
            if(charges->items.size()>1){
                message=editorText(CANARY_TARIFF_EDITOR_NOTE("Remove unneeded charge and opening rows before returning to a single charge.", u8"\u6062\u590d\u4e3a\u5355\u9879\u6536\u8d39\u524d\uff0c\u8bf7\u79fb\u9664\u591a\u4f59\u7684\u6536\u8d39\u884c\u548c\u671f\u521d\u884c\u3002"));
                return;
            }
            std::optional<JsonValue> rule;
            if(!charges->items.empty()){
                const auto &item=charges->items.front();
                auto *state=namedDemandOpening(item.find("key")->text);
                if(!state){
                    message=editorText(CANARY_TARIFF_EDITOR_NOTE("Match the remaining charge key in the opening peaks before converting.", u8"\u8f6c\u6362\u524d\uff0c\u8bf7\u4f7f\u5269\u4f59\u6536\u8d39\u952e\u4e0e\u671f\u521d\u5cf0\u503c\u4e2d\u7684\u952e\u4e00\u81f4\u3002"));
                    return;
                }
                rule=*item.find("rule");
                const auto peak=*state->find("peak");
                const auto *history=state->find("history");
                const auto retainedHistory=history?std::optional<JsonValue>{*history}:std::nullopt;
                opening.members.emplace_back(rule->find("rate_per_kva")?"peak_demand_kva":"peak_demand_kw",peak);
                if(retainedHistory)opening.members.emplace_back("demand_history",*retainedHistory);
            }
            eraseField(opening,"demand_peaks");
            eraseField(draft,"demand_charges");
            if(rule)draft.members.emplace_back("demand_charge",std::move(*rule));
            else eraseIndependentDemand();
            focus(rule?"demand_charge":"reset_policy");
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Review the remaining demand charge before saving.", u8"\u4fdd\u5b58\u524d\u8bf7\u6838\u5bf9\u5269\u4f59\u7684\u9700\u91cf\u6536\u8d39\u3002"));
        }else{
            JsonValue newCharges,peaks;
            newCharges.type=peaks.type=JsonValue::Type::Array;
            for(const auto *key:{"demand-1","demand-2"}){
                auto &item=newCharges.items.emplace_back(tariffRowTemplate("demand_charges"));
                auto &state=peaks.items.emplace_back(tariffRowTemplate("demand_peaks"));
                member(item,"key")->text=member(state,"key")->text=key;
            }
            if(const auto *existing=draft.find("demand_charge")){
                *member(newCharges.items.front(),"rule")=*existing;
                *member(peaks.items.front(),"peak")=*opening.find(openingPeakField());
                if(const auto *history=opening.find("demand_history"))
                    peaks.items.front().members.emplace_back("history",*history);
                eraseField(opening,"peak_demand_kw");
                eraseField(opening,"peak_demand_kva");
                eraseField(opening,"demand_history");
            }
            opening.members.emplace_back("demand_peaks",std::move(peaks));
            eraseField(draft,"demand_charge");
            draft.members.emplace_back("demand_charges",std::move(newCharges));
            focus("demand_charges");
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Enter each rule and its matching opening peak. Use new plan and opening keys.", u8"\u8bf7\u9010\u6761\u586b\u5199\u89c4\u5219\u548c\u5bf9\u5e94\u7684\u671f\u521d\u5cf0\u503c\uff0c\u5e76\u66f4\u6362\u65b9\u6848\u952e\u548c\u671f\u521d\u952e\u3002"));
        }
        clearDemandTaxBase();
        refreshClockContract();
    }
    void toggleDemandPeriods(){
        const bool namedRule=inConcurrentRule();
        auto &rule=namedRule?*node():*member(draft,"demand_charge");
        const auto existing=std::find_if(rule.members.begin(),rule.members.end(),[](const auto &entry){
            return entry.first=="eligible_periods";
        });
        if(existing!=rule.members.end()){
            rule.members.erase(existing);
            if(namedRule&&field>=rule.members.size())field=rule.members.size()-1;
        }
        else {
            JsonValue periods;
            periods.type=JsonValue::Type::Array;
            periods.items.push_back(tariffRowTemplate("eligible_periods"));
            rule.members.emplace_back("eligible_periods",std::move(periods));
            if(namedRule)field=rule.members.size()-1;
            else focus("demand_charge.eligible_periods");
        }
        refreshClockContract();
        reviewChangedDemandPeriods();
    }
    void reviewChangedDemandPeriods(JsonValue *editedOpening=nullptr){
        message=editorText(CANARY_TARIFF_EDITOR_NOTE("Draft demand periods changed. Review the local times and masks.", u8"\u8349\u7a3f\u7684\u9700\u91cf\u65f6\u6bb5\u5df2\u66f4\u6539\u3002\u8bf7\u6838\u5bf9\u5f53\u5730\u65f6\u95f4\u548c\u65f6\u6bb5\u63a9\u7801\u3002"));
        auto &opening=*member(draft,"opening");
        const bool midcycle=independentDemand()||opening.find("through_utc_ms")->text!=opening.find("cycle_begin_utc_ms")->text;
        bool historyCleared=false;
        if(concurrentDemand()){
            auto clear=[&](JsonValue &state){
                if(midcycle)member(state,"peak")->text.clear();
                auto *history=member(state,"history");
                if(history&&!history->items.empty()){
                    history->items.clear();
                    historyCleared=true;
                }
            };
            if(!editedOpening&&inConcurrentRule())editedOpening=selectedDemandOpening();
            if(editedOpening)clear(*editedOpening);
            else{
                for(auto &state:member(opening,"demand_peaks")->items)clear(state);
            }
        }else{
            if(midcycle)member(opening,openingPeakField())->text.clear();
            historyCleared=clearDemandHistory();
        }
        if(midcycle){
            clearDemandTaxBase();
            message+=editorSuffix(CANARY_TARIFF_EDITOR_NOTE(" Re-enter the established peak and any demand tax base.", u8"\u8bf7\u91cd\u65b0\u586b\u5199\u5df2\u786e\u5b9a\u7684\u5cf0\u503c\u548c\u9700\u91cf\u8ba1\u7a0e\u57fa\u7840\u3002"));
        }
        if(historyCleared)message+=editorSuffix(CANARY_TARIFF_EDITOR_NOTE(" Re-enter the prior monthly peaks.", u8"\u8bf7\u91cd\u65b0\u586b\u5199\u6b64\u524d\u5404\u6708\u7684\u5cf0\u503c\u3002"));
    }
    void toggleRestrictedCredit(){
        if(hasTaxes(draft)){
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Remove ordered taxes to add restricted credit.", u8"\u6dfb\u52a0\u53d7\u9650\u62b5\u6263\u524d\uff0c\u8bf7\u79fb\u9664\u6709\u5e8f\u7a0e\u8d39\u89c4\u5219\u3002"));
            return;
        }
        if(exports(draft)||apparentDemand()){
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Restricted credit requires a plan without separate export payments or kVA demand.", u8"\u53d7\u9650\u62b5\u6263\u8981\u6c42\u65b9\u6848\u4e0d\u4f7f\u7528\u72ec\u7acb\u51fa\u53e3\u7ed3\u7b97\u6216 kVA \u9700\u91cf\u3002"));
            return;
        }
        if(restrictedCredit(draft)){
            draft.members.erase(std::remove_if(draft.members.begin(),draft.members.end(),[](const auto &entry){
                return entry.first=="restricted_credit";
            }),draft.members.end());
            focus("plan");
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Restricted credit removed from the draft.", u8"\u53d7\u9650\u62b5\u6263\u5df2\u4ece\u8349\u7a3f\u79fb\u9664\u3002"));
        }else{
            JsonValue credit;
            parseJsonStrict(R"({"accrued_import_subtotal":"","lots":[]})",&credit,nullptr);
            draft.members.emplace_back("restricted_credit",std::move(credit));
            focus("restricted_credit");
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Enter the opening import subtotal and unused credit lots.", u8"\u8bf7\u586b\u5199\u671f\u521d\u8fdb\u53e3\u7535\u80fd\u5c0f\u8ba1\u548c\u672a\u7528\u62b5\u6263\u6279\u6b21\u3002"));
        }
        refreshClockContract();
    }
    static void clearTaxBases(JsonValue &opening){
        if(auto *bases=member(opening,"tax_bases"))
            for(auto &field:bases->members)field.second.text.clear();
        if(auto *segments=member(opening,"tax_segments"))segments->items.clear();
    }
    void toggleTaxAllocation(){
        auto &plan=*member(draft,"plan");
        auto &opening=*member(draft,"opening");
        const bool segmented=hasSegmentedTaxes(draft);
        const auto *through=opening.find("through_utc_ms");
        const auto *begin=opening.find("cycle_begin_utc_ms");
        const bool midcycle=begin->text!=through->text;
        JsonValue bases;
        if(segmented){
            plan.members.erase(std::remove_if(plan.members.begin(),plan.members.end(),[](const auto &entry){
                return entry.first=="tax_allocation";
            }),plan.members.end());
            parseJsonStrict(R"({"energy":"0","daily_fee":"0","cycle_fee":"0","demand":"0","billed_kwh":"0"})",&bases,nullptr);
        }else{
            JsonValue allocation;
            parseJsonStrict(R"("service_and_cycle_close")",&allocation,nullptr);
            plan.members.emplace_back("tax_allocation",std::move(allocation));
            parseJsonStrict("[]",&bases,nullptr);
        }
        const std::string field=segmented?"tax_bases":"tax_segments";
        for(auto &entry:opening.members){
            if(entry.first==(segmented?"tax_segments":"tax_bases")){
                entry={field,std::move(bases)};
                break;
            }
        }
        if(midcycle&&segmented)clearTaxBases(opening);
        refreshClockContract();
        focus(midcycle?"opening."+field:"plan.tax_periods");
        message=segmented?editorText(CANARY_TARIFF_EDITOR_NOTE("Use one tax period per cycle. Review the opening tax bases.", u8"\u6bcf\u4e2a\u5468\u671f\u4f7f\u7528\u4e00\u4e2a\u7a0e\u671f\u3002\u8bf7\u6838\u5bf9\u671f\u521d\u8ba1\u7a0e\u57fa\u7840\u3002")):
            editorText(CANARY_TARIFF_EDITOR_NOTE("Allocate taxes by service time. Demand and minimum adjustments use the closing period.", u8"\u6309\u4f9b\u7535\u65f6\u6bb5\u5206\u914d\u7a0e\u8d39\u3002\u9700\u91cf\u8d39\u548c\u6700\u4f4e\u6536\u8d39\u8c03\u6574\u91c7\u7528\u7ed3\u7b97\u65f6\u7684\u7a0e\u671f\u3002"));
    }
    void toggleTaxPeriods(){
        if(restrictedCredit(draft)){
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Remove restricted credit to add ordered taxes.", u8"\u6dfb\u52a0\u6709\u5e8f\u7a0e\u8d39\u89c4\u5219\u524d\uff0c\u8bf7\u79fb\u9664\u53d7\u9650\u62b5\u6263\u3002"));
            return;
        }
        auto &plan=*member(draft,"plan");
        auto &opening=*member(draft,"opening");
        if(hasTaxes(draft)){
            plan.members.erase(std::remove_if(plan.members.begin(),plan.members.end(),[](const auto &entry){
                return entry.first=="tax_periods"||entry.first=="tax_allocation";
            }),plan.members.end());
            opening.members.erase(std::remove_if(opening.members.begin(),opening.members.end(),[](const auto &entry){
                return entry.first=="tax_bases"||entry.first=="tax_segments";
            }),opening.members.end());
            focus("plan");
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Ordered taxes removed from the draft.", u8"\u6709\u5e8f\u7a0e\u8d39\u5df2\u4ece\u8349\u7a3f\u79fb\u9664\u3002"));
        }else{
            JsonValue periods,bases;
            parseJsonStrict("[]",&periods,nullptr);
            parseJsonStrict(R"({"energy":"0","daily_fee":"0","cycle_fee":"0","demand":"0","billed_kwh":"0"})",&bases,nullptr);
            plan.members.emplace_back("tax_periods",std::move(periods));
            opening.members.emplace_back("tax_bases",std::move(bases));
            const bool midcycle=opening.find("cycle_begin_utc_ms")->text!=opening.find("through_utc_ms")->text;
            if(midcycle)clearTaxBases(opening);
            focus("plan.tax_periods");
            message=midcycle?editorText(CANARY_TARIFF_EDITOR_NOTE("Enter the tax periods and the reviewed opening tax bases. Use a subtotal multiplier of 1.", u8"\u8bf7\u586b\u5199\u7a0e\u671f\u548c\u5df2\u5ba1\u9605\u7684\u671f\u521d\u8ba1\u7a0e\u57fa\u7840\u3002\u5c0f\u8ba1\u500d\u7387\u4f7f\u7528 1\u3002")):
                editorText(CANARY_TARIFF_EDITOR_NOTE("Enter the tax periods. Use a subtotal multiplier of 1 with ordered taxes.", u8"\u8bf7\u586b\u5199\u5404\u7a0e\u671f\u3002\u6709\u5e8f\u7a0e\u8d39\u7684\u5c0f\u8ba1\u500d\u7387\u4f7f\u7528 1\u3002"));
        }
        refreshClockContract();
    }
    void toggleTaxKind(){
        auto &row=*node();
        auto &kind=*member(row,"kind");
        if(kind.text=="imported_kwh"){
            kind.text="billed_kwh";
        }else{
            JsonValue replacement;
            if(kind.text=="fraction")
                parseJsonStrict(R"({"key":"","kind":"imported_kwh","rate":"","included":false})",&replacement,nullptr);
            else replacement=tariffRowTemplate("rules");
            *member(replacement,"key")=*row.find("key");
            *member(replacement,"rate")=*row.find("rate");
            row=std::move(replacement);
        }
        message=editorText(CANARY_TARIFF_EDITOR_NOTE("Review the tax rate and bases for this tax kind.", u8"\u8bf7\u6838\u5bf9\u8fd9\u79cd\u7a0e\u7684\u7a0e\u7387\u548c\u8ba1\u7a0e\u57fa\u7840\u3002"));
    }
    void toggleExportPayment(){
        if(restrictedCredit(draft)){
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Remove restricted credit to add a separate export payment.", u8"\u6dfb\u52a0\u72ec\u7acb\u51fa\u53e3\u7ed3\u7b97\u524d\uff0c\u8bf7\u79fb\u9664\u53d7\u9650\u62b5\u6263\u3002"));
            return;
        }
        if(apparentDemand()){
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Use kW demand to add a separate export payment. Apparent demand requires its own evidence.", u8"\u72ec\u7acb\u51fa\u53e3\u7ed3\u7b97\u4f7f\u7528 kW \u9700\u91cf\u3002\u89c6\u5728\u529f\u7387\u9700\u91cf\u987b\u6709\u5355\u72ec\u4f9d\u636e\u3002"));
            return;
        }
        auto &plan=*member(draft,"plan");
        auto &opening=*member(draft,"opening");
        if(exports(draft)){
            plan.members.erase(std::remove_if(plan.members.begin(),plan.members.end(),[](const auto &entry){
                return entry.first=="export_payment";
            }),plan.members.end());
            opening.members.erase(std::remove_if(opening.members.begin(),opening.members.end(),[](const auto &entry){
                return entry.first=="exported_kwh"||entry.first=="accrued_export_payment";
            }),opening.members.end());
            focus("plan");
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Export payment removed from the draft.", u8"\u51fa\u53e3\u7ed3\u7b97\u5df2\u4ece\u8349\u7a3f\u4e2d\u79fb\u9664\u3002"));
        }else{
            JsonValue payment, quantity;
            parseJsonStrict(R"({"rate_per_kwh":"","published_utc_ms":0})",&payment,nullptr);
            quantity.type=JsonValue::Type::String;
            plan.members.emplace_back("export_payment",std::move(payment));
            opening.members.emplace_back("exported_kwh",quantity);
            opening.members.emplace_back("accrued_export_payment",std::move(quantity));
            focus("plan.export_payment");
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Enter the export rate, opening export quantity and payment already earned.", u8"\u8bf7\u586b\u5199\u51fa\u53e3\u8d39\u7387\u3001\u671f\u521d\u51fa\u53e3\u7535\u91cf\u548c\u5df2\u7d2f\u8ba1\u7684\u7ed3\u7b97\u91d1\u989d\u3002"));
        }
        refreshClockContract();
    }
    void toggleExportSchedule(){
        auto *payment=node();
        const bool wasScheduled=payment->find("dynamic")!=nullptr;
        JsonValue replacement;
        parseJsonStrict(wasScheduled?R"({"rate_per_kwh":"","published_utc_ms":0})":R"({"dynamic":[]})",
                        &replacement,nullptr);
        *payment=std::move(replacement);
        field=0;
        refreshClockContract();
        message=wasScheduled?editorText(CANARY_TARIFF_EDITOR_NOTE("Enter a new fixed export rate and publication time.", u8"\u8bf7\u586b\u5199\u65b0\u7684\u56fa\u5b9a\u51fa\u53e3\u8d39\u7387\u53ca\u53d1\u5e03\u65f6\u95f4\u3002")):
            editorText(CANARY_TARIFF_EDITOR_NOTE("Add export rate rows in UTC order and enter their publication times.", u8"\u8bf7\u6309 UTC \u987a\u5e8f\u6dfb\u52a0\u51fa\u53e3\u8d39\u7387\uff0c\u5e76\u586b\u5199\u5404\u53d1\u5e03\u65f6\u95f4\u3002"));
    }
    void toggleContractedDemand(){
        const auto rulePath=inConcurrentRule()?path():"demand_charge";
        auto &rule=inConcurrentRule()?*node():*member(draft,"demand_charge");
        const char *rateField=rule.find("rate_per_kva")?"rate_per_kva":"rate_per_kw";
        member(rule,rateField)->text.clear();
        if(rule.find("contracted_capacity")){
            eraseField(rule,"contracted_capacity");
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Enter the rate applied to the full billable peak.", u8"\u8bf7\u586b\u5199\u9002\u7528\u4e8e\u5168\u90e8\u8ba1\u8d39\u5cf0\u503c\u7684\u8d39\u7387\u3002"));
        }else{
            JsonValue contract;
            parseJsonStrict(R"({"capacity":"","rate_per_unit":""})",&contract,nullptr);
            rule.members.emplace_back("contracted_capacity",std::move(contract));
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Enter the excess demand rate, contracted capacity and capacity rate.", u8"\u8bf7\u586b\u5199\u8d85\u7ea6\u9700\u91cf\u8d39\u7387\u3001\u7ea6\u5b9a\u5bb9\u91cf\u548c\u5bb9\u91cf\u8d39\u7387\u3002"));
        }
        focus(rulePath+"."+rateField);
        clearDemandTaxBase();
        refreshClockContract();
    }
    void toggleDemandUnit(){
        if(restrictedCredit(draft)){
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Remove restricted credit to use apparent-power demand.", u8"\u6309\u89c6\u5728\u529f\u7387\u8ba1\u8d39\u524d\uff0c\u8bf7\u79fb\u9664\u53d7\u9650\u62b5\u6263\u3002"));
            return;
        }
        if(exports(draft)){
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Remove the separate export payment to use apparent-power demand.", u8"\u6309\u89c6\u5728\u529f\u7387\u8ba1\u8d39\u524d\uff0c\u8bf7\u79fb\u9664\u72ec\u7acb\u51fa\u53e3\u7ed3\u7b97\u3002"));
            return;
        }
        const bool namedRule=inConcurrentRule();
        auto *state=namedRule?selectedDemandOpening():nullptr;
        if(namedRule&&!state){
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Enter a matching opening peak key before changing the demand unit.", u8"\u66f4\u6539\u9700\u91cf\u5355\u4f4d\u524d\uff0c\u8bf7\u586b\u5199\u5339\u914d\u7684\u671f\u521d\u5cf0\u503c\u952e\u3002"));
            return;
        }
        auto &rule=namedRule?*node():*member(draft,"demand_charge");
        auto &opening=*member(draft,"opening");
        const bool useApparent=!rule.find("rate_per_kva");
        const auto replaceEmptyField=[](JsonValue &object,const char *oldField,const char *newField){
            for(auto &entry:object.members){
                if(entry.first!=oldField)continue;
                entry.first=newField;
                entry.second.text.clear();
                break;
            }
        };
        replaceEmptyField(rule,useApparent?"rate_per_kw":"rate_per_kva",useApparent?"rate_per_kva":"rate_per_kw");
        if(auto *contract=member(rule,"contracted_capacity")){
            member(*contract,"capacity")->text.clear();
            member(*contract,"rate_per_unit")->text.clear();
            clearDemandTaxBase();
        }
        if(namedRule)member(*state,"peak")->text.clear();
        else replaceEmptyField(opening,openingPeakField(),useApparent?"peak_demand_kva":"peak_demand_kw");
        if(useApparent)rule.members.emplace_back("power_factor_va_places",JsonValue{});
        else rule.members.erase(std::remove_if(rule.members.begin(),rule.members.end(),[](const auto &entry){
            return entry.first=="power_factor_va_places";
        }),rule.members.end());
        bool clearedHistory=false;
        if(namedRule){
            if(auto *history=member(*state,"history")){
                clearedHistory=!history->items.empty();
                history->items.clear();
            }
            clearDemandTaxBase();
        }else clearedHistory=clearDemandHistory();
        refreshClockContract();
        message=editorText(CANARY_TARIFF_EDITOR_NOTE("Demand unit changed. Enter the price and opening peak in the new unit.", u8"\u9700\u91cf\u5355\u4f4d\u5df2\u66f4\u6539\u3002\u8bf7\u6309\u65b0\u5355\u4f4d\u586b\u5199\u8d39\u7387\u548c\u671f\u521d\u5cf0\u503c\u3002"));
        if(clearedHistory)message+=editorSuffix(CANARY_TARIFF_EDITOR_NOTE(" Re-enter the prior monthly peaks.", u8"\u8bf7\u91cd\u65b0\u586b\u5199\u6b64\u524d\u5404\u6708\u7684\u5cf0\u503c\u3002"));
    }
    void toggleRatchet(){
        if(!independentDemand()&&(!recurring()||annual()||bimonthly())){
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Historical demand floor requires a monthly reset policy.", u8"\u5386\u53f2\u9700\u91cf\u4e0b\u9650\u8981\u6c42\u6bcf\u6708\u91cd\u7f6e\u89c4\u5219\u3002"));
            return;
        }
        const bool namedRule=inConcurrentRule();
        auto *state=namedRule?selectedDemandOpening():member(draft,"opening");
        if(!state){
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Enter a matching opening peak key before changing the historical floor.", u8"\u66f4\u6539\u5386\u53f2\u9700\u91cf\u4e0b\u9650\u524d\uff0c\u8bf7\u586b\u5199\u5339\u914d\u7684\u671f\u521d\u5cf0\u503c\u952e\u3002"));
            return;
        }
        auto &rule=namedRule?*node():*member(draft,"demand_charge");
        const char *historyField=namedRule?"history":"demand_history";
        if(rule.find("ratchet")){
            eraseField(rule,"ratchet");
            eraseField(*state,historyField);
            if(namedRule&&field>=rule.members.size())field=rule.members.size()-1;
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Historical demand floor removed from the draft.", u8"\u5386\u53f2\u9700\u91cf\u4e0b\u9650\u5df2\u4ece\u8349\u7a3f\u79fb\u9664\u3002"));
        }else{
            JsonValue setting,history;
            parseJsonStrict(R"({"lookback_months":0,"fraction":""})",&setting,nullptr);
            history.type=JsonValue::Type::Array;
            rule.members.emplace_back("ratchet",std::move(setting));
            if(!state->find(historyField))state->members.emplace_back(historyField,std::move(history));
            if(namedRule)field=rule.members.size()-1;
            else focus("demand_charge.ratchet");
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Enter the fraction and lookback length. Enter one actual peak for each prior month.", u8"\u8bf7\u586b\u5199\u6bd4\u4f8b\u548c\u56de\u6eaf\u6708\u6570\uff0c\u5e76\u586b\u5199\u6b64\u524d\u6bcf\u6708\u7684\u5b9e\u6d4b\u5cf0\u503c\u3002"));
        }
        if(namedRule)clearDemandTaxBase();
        refreshClockContract();
    }
    bool clearDemandHistory(){
        auto *opening=member(draft,"opening");
        auto *history=opening?member(*opening,"demand_history"):nullptr;
        bool cleared=false;
        const auto clear=[&](JsonValue *rows) {
            if(rows&&!rows->items.empty()){rows->items.clear();cleared=true;}
        };
        clear(history);
        if(auto *peaks=opening?member(*opening,"demand_peaks"):nullptr)
            for(auto &state:peaks->items)clear(member(state,"history"));
        return cleared;
    }
    void reviewChangedDemandWindow(){
        auto &opening=*member(draft,"opening");
        if(independentDemand()||opening.find("through_utc_ms")->text!=opening.find("cycle_begin_utc_ms")->text){
            member(opening,openingPeakField())->text.clear();
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Demand window changed. Re-enter the opening peak using the new window.", u8"\u9700\u91cf\u7a97\u53e3\u5df2\u66f4\u6539\u3002\u8bf7\u6309\u65b0\u7a97\u53e3\u91cd\u65b0\u586b\u5199\u671f\u521d\u5cf0\u503c\u3002"));
        }
    }
    void toggleSeasonalAllowance(){
        using Key=i18n::TariffMonthlyMessageKey;
        if(bimonthly()){
            message=editorText(Key::SeasonalConflict);
            return;
        }
        if(seasonal()){
            const auto existing=std::find_if(draft.members.begin(),draft.members.end(),[](const auto &entry){
                return entry.first=="seasonal_allowance";
            });
            draft.members.erase(existing);
            focus("reset_policy");
            message=editorText(i18n::TariffNoticeMessageKey::DraftOnly);
        }else{
            JsonValue allowance;
            parseJsonStrict(R"({"published_utc_ms":0,"seasons":[]})",&allowance,nullptr);
            draft.members.emplace_back("seasonal_allowance",std::move(allowance));
            focus("seasonal_allowance");
            message=editorText(Key::SeasonalEnabled);
        }
        refreshClockContract();
        reviewChangedSeasonalAllowance();
    }
    void reviewChangedSeasonalAllowance(){
        if(clearMidcycleSubtotal())message=editorText(i18n::TariffMonthlyMessageKey::SeasonalOpening);
    }
    void clearDraftOpeningAmounts(){
        if(auto *opening=member(draft,"opening")){
            if(auto *registers=member(*opening,"tier_register_kwh"))
                for(auto &entry:registers->members)entry.second.text.clear();
            for(const auto *amount:{"imported_kwh","accrued_subtotal","exported_kwh","accrued_export_payment",openingPeakField()})
                if(auto *value=member(*opening,amount))value->text.clear();
            if(auto *peaks=member(*opening,"demand_peaks"))
                for(auto &state:peaks->items)member(state,"peak")->text.clear();
            clearTaxBases(*opening);
        }
        if(independentDemand())clearIndependentDemandOpening();
        if(auto *credit=member(draft,"restricted_credit"))member(*credit,"accrued_import_subtotal")->text.clear();
    }
    void reviewChangedPeriod(i18n::TariffMonthlyMessageKey notice){
        clearDraftOpeningAmounts();
        message=editorText(notice);
    }
    void toggleDailyFeeAllocation(){
        auto *policy=selected();
        if(!policy||!policy->isObject())return;
        const auto allocation=std::find_if(policy->members.begin(),policy->members.end(),[](const auto &entry){
            return entry.first=="daily_fee_allocation";
        });
        if(allocation==policy->members.end()){
            JsonValue value;
            value.type=JsonValue::Type::String;
            value.text="prorate_by_cycle_minutes";
            policy->members.emplace_back("daily_fee_allocation",std::move(value));
        }else{
            policy->members.erase(allocation);
        }
        refreshClockContract();
        reviewChangedDailyFeeRule();
    }
    bool clearMidcycleSubtotal(){
        auto *opening=member(draft,"opening");
        const auto *begin=opening?opening->find("cycle_begin_utc_ms"):nullptr;
        const auto *through=opening?opening->find("through_utc_ms"):nullptr;
        auto *subtotal=opening?member(*opening,"accrued_subtotal"):nullptr;
        if(!begin||!through||!subtotal||begin->text==through->text)return false;
        subtotal->text.clear();
        clearTaxBases(*opening);
        if(auto *credit=member(draft,"restricted_credit"))member(*credit,"accrued_import_subtotal")->text.clear();
        return true;
    }
    void toggleMeterRounding(JsonValue &rounding){
        if(separateTiers()){message=editorText(CANARY_TARIFF_EDITOR_NOTE("Independent registers require final-display rounding.", u8"\u72ec\u7acb\u5bc4\u5b58\u5668\u8981\u6c42\u4ec5\u5728\u6700\u7ec8\u663e\u793a\u65f6\u820d\u5165\u3002"));return;}
        rounding.text=rounding.text==meterHalfHourRounding?finalDisplayRounding:meterHalfHourRounding;
        if(clearMidcycleSubtotal()){
            focus("opening.accrued_subtotal");
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Rounding changed. Re-enter the opening subtotal.", u8"\u820d\u5165\u89c4\u5219\u5df2\u66f4\u6539\u3002\u8bf7\u91cd\u65b0\u586b\u5199\u671f\u521d\u5c0f\u8ba1\u3002"));
        }else{
            message=rounding.text==meterHalfHourRounding
                ?editorText(CANARY_TARIFF_EDITOR_NOTE("Half-hour rounding requires complete cumulative meter readings.", u8"\u534a\u5c0f\u65f6\u820d\u5165\u9700\u8981\u5b8c\u6574\u7684\u7d2f\u79ef\u7535\u8868\u8bfb\u6570\u3002"))
                :editorText(CANARY_TARIFF_EDITOR_NOTE("Draft uses display-only rounding.", u8"\u8349\u7a3f\u4ec5\u5728\u663e\u793a\u6700\u7ec8\u503c\u65f6\u820d\u5165\u3002"));
        }
    }
    void reviewChangedDailyFeeRule(){
        if(clearMidcycleSubtotal())message=editorText(i18n::TariffMonthlyMessageKey::FeeOpeningRequired);
        else message=editorText(i18n::TariffNoticeMessageKey::DraftOnly);
    }
    void deriveCycle(){
        using Key=i18n::TariffMonthlyMessageKey;
        auto *opening=member(draft,"opening");
        if(!opening)return;
        auto *begin=member(*opening,"cycle_begin_utc_ms");
        auto *end=member(*opening,"cycle_end_utc_ms");
        const auto *through=opening->find("through_utc_ms");
        const auto *quantity=opening->find("imported_kwh");
        const auto *registers=opening->find("tier_register_kwh");
        const bool retainedRegisters=registers&&std::any_of(registers->members.begin(),registers->members.end(),
            [](const auto &entry){return !entry.second.text.empty();});
        const auto *subtotal=opening->find("accrued_subtotal");
        const auto *peak=opening->find(openingPeakField());
        const auto *peaks=opening->find("demand_peaks");
        const bool retainedPeaks=peaks&&std::any_of(peaks->items.begin(),peaks->items.end(),
            [](const auto &state){return !state.find("peak")->text.empty();});
        const auto *demandBilling=opening->find("demand_billing");
        const bool retainedDemandFees=demandBilling&&!demandBilling->find("posted_subtotal")->text.empty();
        const auto *exported=opening->find("exported_kwh");
        const auto *exportPayment=opening->find("accrued_export_payment");
        const auto *credit=draft.find("restricted_credit");
        const auto *creditSubtotal=credit?credit->find("accrued_import_subtotal"):nullptr;
        const auto *tax=opening->find("tax_bases");
        const auto *segments=opening->find("tax_segments");
        const bool retainedTax=(segments&&!segments->items.empty())||(tax&&std::any_of(tax->members.begin(),tax->members.end(),[](const auto &entry){
            return !entry.second.text.empty();
        }));
        if(!begin||!end||!through||!quantity||!subtotal)return;
        TariffCycleBounds bounds;
        TariffProblem error;
        if(!deriveTariffRecurringCycle(*draft.find("reset_policy"),*through,bounds,&error)){
            showProblem(error);
            return;
        }
        auto beginText=std::to_string(bounds.beginUtcMs);
        if(begin->text!=beginText&&(!quantity->text.empty()||!subtotal->text.empty()||(peak&&!peak->text.empty())||retainedPeaks||
                                  (exported&&!exported->text.empty())||
                                  (exportPayment&&!exportPayment->text.empty())||
                                  (creditSubtotal&&!creditSubtotal->text.empty())||retainedTax||retainedDemandFees||retainedRegisters)){
            if(!quantity->text.empty())focus("opening.imported_kwh");
            else if(!subtotal->text.empty())focus("opening.accrued_subtotal");
            else if(exported&&!exported->text.empty())focus("opening.exported_kwh");
            else if(exportPayment&&!exportPayment->text.empty())focus("opening.accrued_export_payment");
            else if(creditSubtotal&&!creditSubtotal->text.empty())focus("restricted_credit.accrued_import_subtotal");
            else if(retainedRegisters)focus("opening.tier_register_kwh");
            else if(retainedTax)focus(segments?"opening.tax_segments":"opening.tax_bases");
            else if(retainedPeaks)focus("opening.demand_peaks");
            else if(retainedDemandFees)focus("opening.demand_billing.posted_subtotal");
            else focus(std::string("opening.")+openingPeakField());
            message=retainedRegisters?editorText(CANARY_TARIFF_EDITOR_NOTE("Clear the opening amounts and each register balance before changing the cycle start.", u8"\u66f4\u6539\u5468\u671f\u8d77\u70b9\u524d\uff0c\u8bf7\u6e05\u9664\u671f\u521d\u91d1\u989d\u548c\u5404\u5bc4\u5b58\u5668\u4f59\u989d\u3002")):
                tax||segments?editorText(CANARY_TARIFF_EDITOR_NOTE("Clear the opening amounts and tax bases before changing the cycle start.", u8"\u66f4\u6539\u5468\u671f\u8d77\u70b9\u524d\uff0c\u8bf7\u6e05\u9664\u671f\u521d\u91d1\u989d\u548c\u8ba1\u7a0e\u57fa\u7840\u3002")):
                credit?editorText(CANARY_TARIFF_EDITOR_NOTE("Clear the opening amounts, including the import energy subtotal, before changing the cycle start.", u8"\u66f4\u6539\u5468\u671f\u8d77\u70b9\u524d\uff0c\u8bf7\u6e05\u9664\u5305\u62ec\u8fdb\u53e3\u7535\u80fd\u5c0f\u8ba1\u5728\u5185\u7684\u671f\u521d\u91d1\u989d\u3002")):
                exported?editorText(CANARY_TARIFF_EDITOR_NOTE("Clear the opening amounts, including accrued export, before changing the cycle start.", u8"\u66f4\u6539\u5468\u671f\u8d77\u70b9\u524d\uff0c\u8bf7\u6e05\u9664\u5305\u62ec\u7d2f\u8ba1\u51fa\u53e3\u7ed3\u7b97\u5728\u5185\u7684\u671f\u521d\u91d1\u989d\u3002")):
                peak||retainedPeaks||retainedDemandFees?editorText(CANARY_TARIFF_EDITOR_NOTE("Clear the opening import, subtotal, demand peaks and any posted demand fees before changing the cycle start.", u8"\u66f4\u6539\u5468\u671f\u8d77\u70b9\u524d\uff0c\u8bf7\u6e05\u9664\u671f\u521d\u8fdb\u53e3\u7535\u91cf\u3001\u5c0f\u8ba1\u3001\u9700\u91cf\u5cf0\u503c\u548c\u5df2\u8ba1\u9700\u91cf\u8d39\u3002")):
                editorText(Key::RetainAmounts);
            return;
        }
        auto endText=std::to_string(bounds.endUtcMs);
        const auto *policy=draft.find("reset_policy");
        const bool clearedHistory=begin->text!=beginText&&!independentDemand()&&clearDemandHistory();
        const bool proratedEndChanged=end->text!=endText&&policy->find("daily_fee_allocation");
        const bool seasonalEndChanged=end->text!=endText&&seasonal();
        begin->text=std::move(beginText);
        end->text=std::move(endText);
        if(seasonalEndChanged&&clearMidcycleSubtotal()){
            focus("opening.accrued_subtotal");
            message=editorText(Key::SeasonalOpening);
            return;
        }
        if(proratedEndChanged&&clearMidcycleSubtotal()){
            focus("opening.accrued_subtotal");
            message=editorText(CANARY_TARIFF_EDITOR_NOTE("Cycle end changed. Re-enter the subtotal with the new daily-fee allocation.", u8"\u5468\u671f\u7ed3\u675f\u65f6\u95f4\u5df2\u66f4\u6539\u3002\u8bf7\u6309\u65b0\u7684\u65e5\u8d39\u5206\u644a\u89c4\u5219\u91cd\u65b0\u586b\u5199\u5c0f\u8ba1\u3002"));
            return;
        }
        focus("opening.cycle_begin_utc_ms");
        message=clearedHistory?editorText(CANARY_TARIFF_EDITOR_NOTE("Cycle derived. Re-enter the prior monthly peaks.", u8"\u5468\u671f\u5df2\u63a8\u7b97\u3002\u8bf7\u91cd\u65b0\u586b\u5199\u6b64\u524d\u5404\u6708\u7684\u5cf0\u503c\u3002")):
            editorText(Key::Derived);
    }
    std::string hint(const std::string &s
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
                     ,bool chinese=false
#endif
                     )const{
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
#define CANARY_TARIFF_HINT(source, translated) (chinese ? (translated) : (source))
#else
#define CANARY_TARIFF_HINT(source, translated) (source)
#endif
        const auto location=path();
        if(location=="opening.tier_register_kwh")return CANARY_TARIFF_HINT(
            "Enter nonnegative opening kWh for this register. All balances must sum to imported kWh.",
            u8"\u586b\u5199\u6b64\u5bc4\u5b58\u5668\u7684\u671f\u521d\u7535\u91cf\uff0c\u5355\u4f4d\u4e3a kWh\uff0c\u4e14\u5fc5\u987b\u4e3a\u975e\u8d1f\u503c\u3002\u5404\u5bc4\u5b58\u5668\u4f59\u989d\u4e4b\u548c\u5fc5\u987b\u7b49\u4e8e\u8fdb\u53e3\u7535\u91cf\u3002");
        if(location=="plan.tier_registers")return CANARY_TARIFF_HINT(
            "Rename this ID to update its opening balance key and every tariff period that uses it.",
            u8"\u91cd\u547d\u540d\u4f1a\u66f4\u65b0\u6b64\u5bc4\u5b58\u5668\u7684\u671f\u521d\u4f59\u989d\u6807\u8bc6\uff0c\u4ee5\u53ca\u6240\u6709\u5f15\u7528\u5b83\u7684\u8d39\u7387\u65f6\u6bb5\u3002");
        if(s=="base_tier_register"||s=="tier_register")return CANARY_TARIFF_HINT(
            "Enter a register ID from plan.tier_registers.",u8"\u586b\u5199 plan.tier_registers \u4e2d\u7684\u4e00\u4e2a\u5bc4\u5b58\u5668\u6807\u8bc6\u3002");
        using HintKey=i18n::TariffHintMessageKey;
        using Key=i18n::TariffMonthlyMessageKey;
        const auto monthly=[&](Key key){return CANARY_TARIFF_HINT(i18n::tariffMonthlyEnglish(key),std::string(i18n::tariffMonthlyChinese(key)));};
        const auto common=[&](HintKey key){return CANARY_TARIFF_HINT(i18n::tariffHintEnglish(key),std::string(i18n::tariffHintMessage("zh-Hans",key).text));};
        if(s=="monthly_day"||s=="annual_day"||s=="bimonthly_day")return monthly(Key::Day);
        if(s=="annual_month")return monthly(Key::AnnualMonth);
        if(s=="bimonthly_start_month")return monthly(Key::BimonthlyMonth);
        if(seasonal()&&s=="through_kwh")return monthly(Key::SeasonalBand);
        if(s=="minimum_cycle_subtotal"||s=="through_kwh"){
            const auto optional=common(HintKey::OptionalDecimal);
            return bimonthly()?monthly(Key::MonthlyAmount)+" "+optional:optional;
        }
        if(bimonthly()&&s=="cycle_charge")return monthly(Key::MonthlyAmount);
        if(s=="tiers")return common(HintKey::Tiers);
        if(s=="time_mode")return common(HintKey::TimeMode);
        if(s=="window_minutes")return CANARY_TARIFF_HINT("Choose 5 to 60 minutes. The window must divide one hour.",
            u8"\u8bf7\u9009\u62e9 5 \u5230 60 \u5206\u949f\u3002\u7a97\u53e3\u957f\u5ea6\u5fc5\u987b\u80fd\u6574\u9664\u4e00\u5c0f\u65f6\u3002");
        if(s=="offset_minutes")return CANARY_TARIFF_HINT("Enter the UTC grid offset in minutes, smaller than the window.",
            u8"\u586b\u5199 UTC \u65f6\u95f4\u7f51\u683c\u7684\u504f\u79fb\u5206\u949f\u6570\uff0c\u987b\u5c0f\u4e8e\u7a97\u53e3\u957f\u5ea6\u3002");
        if(s=="accrued_import_subtotal")return CANARY_TARIFF_HINT(
            "Enter signed import energy charges only, before the multiplier. Enter zero at cycle start.",
            u8"\u4ec5\u586b\u5199\u4e58\u6570\u5e94\u7528\u524d\u7684\u8fdb\u53e3\u7535\u91cf\u8d39\u7528\uff0c\u53ef\u4e3a\u8d1f\u6570\u3002\u5468\u671f\u8d77\u70b9\u586b\u96f6\u3002");
        if(s=="expires_utc_ms")return CANARY_TARIFF_HINT("Enter the absolute UTC ms expiry. List lots in increasing expiry order.",
            u8"\u586b\u5199\u5230\u671f\u65f6\u523b\uff0c\u4f7f\u7528 UTC \u6beb\u79d2\u65f6\u95f4\u6233\u3002\u6309\u5230\u671f\u65f6\u95f4\u4ece\u65e9\u5230\u665a\u5217\u51fa\u5404\u7b14\u4f59\u989d\u3002");
        if(s=="amount"&&location.rfind("restricted_credit.lots[",0)==0)
            return CANARY_TARIFF_HINT("Enter the positive unused balance at the opening, in the plan currency.",
                u8"\u6309\u8ba1\u5212\u5e01\u79cd\u586b\u5199\u671f\u521d\u672a\u7528\u4f59\u989d\uff0c\u91d1\u989d\u5fc5\u987b\u4e3a\u6b63\u6570\u3002");
        if(s=="exported_kwh")return CANARY_TARIFF_HINT(
            "Enter nonnegative exported energy since the cycle start. Enter zero at the start.",
            u8"\u586b\u5199\u5468\u671f\u8d77\u70b9\u4ee5\u6765\u7684\u975e\u8d1f\u5916\u9001\u7535\u91cf\u3002\u5468\u671f\u8d77\u70b9\u586b\u96f6\u3002");
        if(s=="accrued_export_payment")return CANARY_TARIFF_HINT(
            "Enter the accrued export payment in the plan currency. Use a negative amount for a net export charge under scheduled rates. Enter zero without prior exports.",
            u8"\u6309\u8ba1\u5212\u5e01\u79cd\u586b\u5199\u7d2f\u8ba1\u5916\u9001\u6b3e\u9879\u3002\u6309\u65f6\u6bb5\u8d39\u7387\u8ba1\u7b97\u4e3a\u51c0\u652f\u51fa\u65f6\u586b\u8d1f\u6570\u3002\u65e0\u5386\u53f2\u5916\u9001\u7535\u91cf\u65f6\u586b\u96f6\u3002");
        if(s=="rate_per_kwh"&&location.rfind("plan.export_payment.dynamic[",0)==0)
            return CANARY_TARIFF_HINT("Enter the amount per exported kWh in the plan currency. A negative rate charges for exports.",
                u8"\u6309\u8ba1\u5212\u5e01\u79cd\u586b\u5199\u6bcf kWh \u7684\u5916\u9001\u6b3e\u9879\u3002\u8d1f\u8d39\u7387\u8868\u793a\u5916\u9001\u9700\u8981\u4ed8\u8d39\u3002");
        if(location=="plan.export_payment"&&s=="rate_per_kwh")return CANARY_TARIFF_HINT(
            "Enter the separate payment per exported kWh in the plan currency.",u8"\u6309\u8ba1\u5212\u5e01\u79cd\u586b\u5199\u6bcf kWh \u7684\u72ec\u7acb\u5916\u9001\u6b3e\u9879\u3002");
        if(s=="rate_per_kw"||s=="rate_per_kva"){
            const std::string when=independentDemand()?CANARY_TARIFF_HINT(" for each demand month.",u8"\uff0c\u6bcf\u4e2a\u9700\u91cf\u6708\u8ba1\u7b97\u4e00\u6b21\u3002"):
                CANARY_TARIFF_HINT(" for this cycle.",u8"\uff0c\u6309\u5f53\u524d\u5468\u671f\u8ba1\u7b97\u3002");
            if(node()->find("contracted_capacity"))
                return CANARY_TARIFF_HINT("Enter the rate per demand unit above the contracted capacity",u8"\u586b\u5199\u8d85\u8fc7\u5408\u540c\u5bb9\u91cf\u90e8\u5206\u7684\u5355\u4f4d\u9700\u91cf\u8d39\u7387")+when;
            return std::string(CANARY_TARIFF_HINT("Enter the price per ",u8"\u586b\u5199\u8ba1\u8d39\u9700\u91cf\u6bcf "))+(s=="rate_per_kw"?"kW":"kVA")+
                CANARY_TARIFF_HINT(" of the billable demand",u8" \u7684\u8d39\u7387")+when;
        }
        if(s=="capacity"&&location.find(".contracted_capacity")!=std::string::npos)
            return CANARY_TARIFF_HINT("Enter the positive contracted capacity in this rule's demand unit.",
                u8"\u6309\u672c\u89c4\u5219\u7684\u9700\u91cf\u5355\u4f4d\u586b\u5199\u5408\u540c\u5bb9\u91cf\uff0c\u6570\u503c\u5fc5\u987b\u4e3a\u6b63\u3002");
        if(s=="rate_per_unit"&&location.find(".contracted_capacity")!=std::string::npos)
            return independentDemand()?CANARY_TARIFF_HINT("Enter the charge per contracted demand unit for each demand month.",
                u8"\u586b\u5199\u6bcf\u4e2a\u9700\u91cf\u6708\u7684\u5355\u4f4d\u5408\u540c\u9700\u91cf\u8d39\u7528\u3002"):
                CANARY_TARIFF_HINT("Enter the charge per contracted demand unit for the whole cycle.",u8"\u586b\u5199\u6574\u4e2a\u5468\u671f\u7684\u5355\u4f4d\u5408\u540c\u9700\u91cf\u8d39\u7528\u3002");
        if(s=="power_factor_va_places")return CANARY_TARIFF_HINT(
            "Leave blank for measured VA only. Enter 0 to 18 decimals for power-factor conversion.",
            u8"\u7559\u7a7a\u65f6\u76f4\u63a5\u4f7f\u7528\u5b9e\u6d4b VA\u3002\u6309\u529f\u7387\u56e0\u6570\u6362\u7b97\u65f6\u586b\u5199 0 \u5230 18 \u4f4d\u5c0f\u6570\u3002");
        if(s=="lookback_months")return CANARY_TARIFF_HINT("Enter one to twelve completed monthly cycles.",u8"\u586b\u5199 1 \u5230 12 \u4e2a\u5df2\u7ed3\u675f\u7684\u6708\u5ea6\u5468\u671f\u3002");
        if(s=="fraction")return CANARY_TARIFF_HINT("Enter a positive fraction up to one. For 80 percent, use 0.8.",
            u8"\u586b\u5199\u5927\u4e8e\u96f6\u4e14\u4e0d\u8d85\u8fc7 1 \u7684\u6bd4\u4f8b\u300280% \u586b 0.8\u3002");
        if((s=="peak_kw"||s=="peak_kva")&&collectionName().rfind("demand_history[",0)==0)
            return CANARY_TARIFF_HINT("Enter the actual measured peak, before applying any historical floor.",
                u8"\u586b\u5199\u5e94\u7528\u5386\u53f2\u9700\u91cf\u4e0b\u9650\u524d\u7684\u5b9e\u6d4b\u5cf0\u503c\u3002");
        if(location=="opening.demand_billing"&&s=="imported_kwh")return CANARY_TARIFF_HINT(
            "Enter imported kWh since the open demand month began. Use zero at a demand reset.",
            u8"\u586b\u5199\u5f53\u524d\u9700\u91cf\u6708\u4ee5\u6765\u7684\u8fdb\u53e3\u7535\u91cf\uff0c\u5355\u4f4d\u4e3a kWh\u3002\u9700\u91cf\u91cd\u7f6e\u65f6\u586b\u96f6\u3002");
        if(location=="opening.demand_billing"&&s=="posted_subtotal")return CANARY_TARIFF_HINT(
            "Enter closed demand charges already posted to this supply cycle, before taxes or multiplier.",
            u8"\u586b\u5199\u5df2\u8ba1\u5165\u5f53\u524d\u4f9b\u7535\u5468\u671f\u7684\u5df2\u7ed3\u7b97\u9700\u91cf\u8d39\u7528\uff0c\u4f7f\u7528\u5e94\u7528\u7a0e\u9879\u548c\u4e58\u6570\u524d\u7684\u91d1\u989d\u3002");
        if((s=="peak_demand_kw"||s=="peak_demand_kva")&&independentDemand())
            return CANARY_TARIFF_HINT("Enter the open demand month's established peak. Use zero at a demand reset.",
                u8"\u586b\u5199\u5f53\u524d\u9700\u91cf\u6708\u7684\u5df2\u786e\u8ba4\u5cf0\u503c\u3002\u9700\u91cf\u91cd\u7f6e\u65f6\u586b\u96f6\u3002");
        if(s=="peak_demand_kw"||s=="peak_demand_kva")return CANARY_TARIFF_HINT(
            "Enter the established average-window peak. Use zero at cycle start.",u8"\u586b\u5199\u5df2\u786e\u8ba4\u7684\u5e73\u5747\u7a97\u53e3\u5cf0\u503c\u3002\u5468\u671f\u8d77\u70b9\u586b\u96f6\u3002");
        if(s=="accrued_subtotal"&&demand())return CANARY_TARIFF_HINT(
            "Enter accrued energy and fees before demand or the subtotal multiplier.",u8"\u586b\u5199\u8ba1\u5165\u9700\u91cf\u548c\u5c0f\u8ba1\u4e58\u6570\u524d\u7684\u7d2f\u8ba1\u7535\u91cf\u8d39\u7528\u53ca\u5176\u4ed6\u8d39\u7528\u3002");
        if(s=="base_multiplier")return CANARY_TARIFF_HINT("Enter the fallback factor as a nonnegative decimal. Use 0 in dynamic mode.",
            u8"\u586b\u5199\u975e\u8d1f\u5341\u8fdb\u5236\u56de\u9000\u4e58\u6570\u3002\u52a8\u6001\u6a21\u5f0f\u4e0b\u586b 0\u3002");
        if(s=="multiplier")return CANARY_TARIFF_HINT("Enter the nonnegative factor for the multiplied part of the unit rate.",
            u8"\u586b\u5199\u5355\u4f4d\u8d39\u7387\u4e2d\u9700\u8981\u4e58\u4ee5\u7cfb\u6570\u7684\u90e8\u5206\u6240\u7528\u7684\u975e\u8d1f\u4e58\u6570\u3002");
        if(componentRevision()&&(s=="base_rate_per_kwh"||s=="rate_per_kwh")){
            if(collectionName()=="component_multiplier")return CANARY_TARIFF_HINT(
                "Enter the sum per kWh of the charges that use the factor.",u8"\u586b\u5199\u5e94\u7528\u4e58\u6570\u7684\u5404\u9879\u8d39\u7528\u4e4b\u548c\uff0c\u6309\u6bcf kWh \u8ba1\u3002");
            if(location.find(".bands[")==std::string::npos)
                return CANARY_TARIFF_HINT("Enter the sum per kWh of the charges excluded from the factor.",
                    u8"\u586b\u5199\u4e0d\u5e94\u7528\u4e58\u6570\u7684\u5404\u9879\u8d39\u7528\u4e4b\u548c\uff0c\u6309\u6bcf kWh \u8ba1\u3002");
        }
        if(s=="kind")return common(HintKey::ClockKind);
        if(s=="zone")return CANARY_TARIFF_HINT("Enter an IANA zone from the reviewed time database, for example America/New_York.",
            u8"\u586b\u5199\u5df2\u5ba1\u67e5\u65f6\u533a\u6570\u636e\u5e93\u4e2d\u7684 IANA \u65f6\u533a\uff0c\u5982 America/New_York\u3002");
        if(s=="date")return common(HintKey::Date);
        if(s.find("utc_ms")!=std::string::npos)return common(HintKey::UtcMs);
        if(s=="imported_kwh"||s=="accrued_subtotal")return common(HintKey::Opening);
        if(s.find("mask")!=std::string::npos)return common(HintKey::Mask);
        if(s=="fixed_offset_seconds")return common(HintKey::FixedOffset);
        if(s.find("minute")!=std::string::npos)return common(HintKey::Minute);
        return common(HintKey::Default);
#undef CANARY_TARIFF_HINT
    }
    bool findPath(JsonValue &v,const std::string &current,const std::string &wanted,std::vector<size_t> &found,size_t &selectedField){
        if(!v.isObject()&&!v.isArray())return false;
        const size_t n=v.isObject()?v.members.size():v.items.size();
        for(size_t i=0;i<n;++i){const auto next=v.isObject()?(current.empty()?"":current+".")+v.members[i].first:current+"["+std::to_string(i)+"]";
            if(next==wanted){selectedField=i;return true;}
            found.push_back(i);auto &child=v.isObject()?v.members[i].second:v.items[i];if(findPath(child,next,wanted,found,selectedField))return true;found.pop_back();}
        return false;
    }
    void focus(const std::string &wanted){std::vector<size_t> found;size_t f=0;if(findPath(draft,"",wanted,found,f)){route=std::move(found);field=f;}}
    void showProblem(const TariffProblem &error){
        clearNotice();
        using Key=i18n::TariffErrorMessageKey;
        i18n::MessageArguments arguments={{"reason",tariffDiagnosticReasonEnglish(error)}};
        if(!error.path.empty())arguments.emplace_back("path",error.path);
        message=i18n::tariffErrorEnglish(error.path.empty()?Key::OriginalRoot:Key::OriginalPath,arguments);
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        nativeProblem_=error;
#endif
        focus(error.path);
    }
    static std::vector<std::string> reviewLines(const JsonValue &before,const JsonValue &after){
        using Key=i18n::TariffReviewMessageKey;std::vector<std::string> lines;
        for(const auto &record:tariffDeclarationChangeRecords(before,after)){const bool rows=record.kind==TariffDeclarationChange::Kind::RowCount;i18n::MessageArguments arguments;
            if(!record.path.empty())arguments.emplace_back("path",record.path);
            arguments.emplace_back("before",rows?std::to_string(record.beforeRows):record.beforeJson);arguments.emplace_back("after",rows?std::to_string(record.afterRows):record.afterJson);
            lines.push_back(i18n::tariffReviewEnglish(rows?(record.path.empty()?Key::RowsRoot:Key::Rows):(record.path.empty()?Key::ValueRoot:Key::Value),arguments));
        }
        return lines;
    }
    void beginReview([[maybe_unused]] bool nativeReview){
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        nativeReviewBody_.reset();
        if(nativeReview&&tariffJson(draft).size()>tariffDeclarationMaxBytes){
            showProblem({"","Declaration exceeds 64 KiB.",TariffProblemKind::Oversized,{},{}});
            leaveReview(true);
            return;
        }
#endif
        using PanelKey=i18n::TariffPanelMessageKey;
        using MonthlyKey=i18n::TariffMonthlyMessageKey;
        const bool prorated=recurring()&&draft.find("reset_policy")->find("daily_fee_allocation");
        const bool contracted=anyDemandRule("contracted_capacity");
        const bool separateDemand=independentDemand();
        const auto cycleReview=bimonthly()?MonthlyKey::BimonthlyReview:annual()?MonthlyKey::AnnualReview:MonthlyKey::Review;
        review={i18n::tariffPanelEnglish(PanelKey::ReviewHeading),i18n::tariffPanelEnglish(PanelKey::NoActivation),
            i18n::tariffPanelEnglish(PanelKey::DeclaredForecast),recurring()?i18n::tariffMonthlyEnglish(cycleReview):i18n::tariffPanelEnglish(PanelKey::ResetLimit),
            exports(draft)?"Restricted export credits, eligibility and rollover are outside this separate-payment rule.":
                demand()?(separateDemand?"Demand uses complete UTC-grid windows and its own monthly reset.":
                    "Demand uses complete UTC-grid windows and the supply cycle's reset."):
                hasSegmentedTaxes(draft)?"Tax periods must cover the supply cycle without gaps.":
                hasTaxes(draft)?"Each supply cycle needs one published tax period. Restricted closing credits use a separate declaration.":
                prorated?i18n::tariffMonthlyEnglish(MonthlyKey::ProratedExclusions):i18n::tariffPanelEnglish(PanelKey::Excludes),
            i18n::tariffPanelEnglish(PanelKey::NoZeroFill),
            i18n::tariffPanelEnglish(PanelKey::FullCycle),i18n::tariffPanelEnglish(PanelKey::ChangesHeading)};
        if(seasonal())review.insert(review.begin()+4,i18n::tariffMonthlyEnglish(MonthlyKey::SeasonalReview));
        if(ratchet())review.insert(review.begin()+4,
            "Billable demand is the larger of this month's actual peak and the fraction of the prior maximum.");
        if(restrictedCredit(draft))review.insert(review.begin()+4,
            "Restricted credit offsets import energy at closing. Balances expire at their absolute UTC instants.");
        if(const auto *payment=exportRule(draft))review.insert(review.begin()+4,payment->find("dynamic")?
            "Export uses declared UTC rates. A negative rate charges for exports. Supply charges use imported energy.":
            "Export is paid separately. The declared rate applies after the opening. Supply charges use imported energy.");
        if(apparentDemand())review.insert(review.begin()+4,
            "Demand uses kVA and requires whole-meter apparent-power evidence. Energy uses active import in kWh.");
        if(concurrentDemand())review.insert(review.begin()+4,
            "Each charge has its own peak and opening key. The opening subtotal excludes all demand charges.");
        else if(demand()&&!contracted&&!separateDemand)review.insert(review.begin()+4,
            "Peak demand is charged once per cycle. The opening subtotal excludes it. Review the plan and opening keys.");
        if(contracted&&!separateDemand)review.insert(review.begin()+4,
            "Contracted capacity is charged for the whole cycle. The demand rate applies to billable demand above capacity. The opening subtotal excludes these charges.");
        if(separateTiers())review.insert(review.begin()+4,
            "Progressive bands accumulate independently for each assigned register. Their opening kWh sum to the meter's imported kWh.");
        if(separateDemand)review.insert(review.begin()+4,
            "Demand charges post at each demand month close. The opening subtotal excludes them. Open peaks carry across a supply reset.");
        if(separateDemand&&contracted)review.insert(review.begin()+4,
            "Each demand month has its own contracted capacity fee and any excess above the contract.");
        if(scheduledDemand())review.insert(review.begin()+4,
            "Demand uses only eligible periods in the plan clock, aligned to the UTC demand windows.");
        if(hasComponents(draft))review.insert(review.begin()+4,
            "Unit rate = unscaled part + multiplied part x factor. Use new plan and opening keys after a rate change.");
        if(hasTaxes(draft))review.insert(review.begin()+4,
            "Ordered taxes use the declared charge bases and prior added taxes. Included components keep their entered amounts.");
        if(hasSegmentedTaxes(draft))review.insert(review.begin()+4,
            "Energy and fixed fees use their service periods. Demand and minimum adjustments use the closing tax period.");
        if(prorated)review.insert(review.begin()+4,i18n::tariffMonthlyEnglish(MonthlyKey::FeeReview));
        const auto *plan=draft.find("plan");
        const auto *rounding=plan?plan->find("rounding"):nullptr;
        if(rounding&&rounding->text==meterHalfHourRounding)
            review.insert(review.begin()+4,"Meter register only. Rate each complete UTC half hour after 0.01 kWh half-even rounding.");
        const auto diff=reviewLines(active,draft);review.insert(review.end(),diff.begin(),diff.end());
        if(diff.empty())review.push_back(i18n::tariffPanelEnglish(PanelKey::NoChanges));
        const auto complete=reviewLines({},draft);review.insert(review.end(),complete.begin(),complete.end());
        review.push_back(i18n::tariffPanelEnglish(PanelKey::ConfirmationOnly));
        page=TariffSettingsPage::Review;reviewOffset=0;clearNotice();
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        nativeReplacementPending_=false;
        clearNativeReviewFrame();
#endif
    }
};
} // namespace om
#undef CANARY_TARIFF_EDITOR_NOTE
