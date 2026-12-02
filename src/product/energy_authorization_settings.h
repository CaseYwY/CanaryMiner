// Native bounded requests only. Opening/editing this page never issues a capture plan or touches storage directly.
#pragma once
#include "energy_authorization_owner.h"
#include "dashboard.h"
#include "energy_authorization_field_messages.h"
#include "energy_authorization_notice_messages.h"
#include "energy_authorization_panel_messages.h"
#include "energy_authorization_value_messages.h"
#include "energy_authorization_private_messages.h"
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
#include "language_preferences.h"
#include "native_review_delivery.h"
#endif
namespace om {
struct EnergyAuthorizationAccess {
    std::function<std::shared_ptr<const EnergyAuthorizationSnapshot>()> snapshot;
    std::function<EnergyHistoryAdmission(uint64_t,uint64_t,const EnergyAuthorizationCommand &)> submit;
    std::function<EnergyHistoryAdmission(uint64_t,uint64_t)> acknowledge;
    std::vector<std::string> selectedDevices; // caller's explicit selection, never discovered by the settings renderer
    bool captureActive=false;
    std::function<std::shared_ptr<const EnergyCaptureSnapshot>()> captureSnapshot;
};
enum class EnergyAuthorizationPanelResult { None,Close,Quit };
enum class EnergyAuthorizationPage { Browse,Edit,Review,Leave };
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
enum class NativeEnergyAuthorizationNotice { None, InputRejected, OwnerUnavailable, ActionUnavailable };
#endif
class EnergyAuthorizationPanel {
   public:
    using NoticeKey=i18n::EnergyAuthorizationNoticeMessageKey;
    bool visible=false,reveal=false,acknowledged=false,replaceInput=true,ackReview=false,manualScroll=false;
    unsigned field=0;
    mutable size_t offset=0;
    uint64_t submittedTicket=0,submittedGeneration=0;
    EnergyAuthorizationPage page=EnergyAuthorizationPage::Browse;
    EnergyCapturePolicy draftPolicy;
    EnergyHistoryLimits draftLimits;
    EnergyAuthorizationCommand reviewedCommand;
    std::shared_ptr<const EnergyAuthorizationSnapshot> current,baseline,reviewed;
    std::string message,input;
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
    std::optional<std::string> renderNative(int columns,int rows,ColorLevel color,const EnergyAuthorizationAccess &access,
                                            const LanguagePreferences &preferences)const;
    uint64_t nativeReviewFrameMarker()const{return visible?nativeReviewDelivery_.marker():0;}
    bool nativeReviewNeedsInputDrain()const{
        if(!nativeReviewFrameMarker())return false;
        if(page!=EnergyAuthorizationPage::Review)return nativeReplacementInputDrain_;
        const bool privateReview=ackReview||reviewedCommand.action!=EnergyAuthorizationAction::Save;
        return nativeReviewActive_&&offset==reviewMaximum_&&(!privateReview||(reveal&&nativePrivateAcknowledged()));
    }
    void observeNativeReviewFrame(uint64_t marker,int columns,int rows){
        nativeReviewDelivery_.observe(marker,columns,rows);
        if(page!=EnergyAuthorizationPage::Review&&nativeReviewDelivery_.delivered())nativeReplacementInputDrain_=false;
    }
    void clearNativeViewport()const{nativeReviewDelivery_.clear();}
#endif
    void open(std::shared_ptr<const EnergyAuthorizationSnapshot> s={}){
        visible=true;reveal=acknowledged=ackReview=manualScroll=false;field=0;offset=0;submittedTicket=submittedGeneration=0;
        page=EnergyAuthorizationPage::Browse;clearNotice();current=std::move(s);resetDraft();
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        nativeReviewActive_=nativeInputRejected_=nativeReplacementInputDrain_=false;
        nativeReviewWidth_=nativeReviewRows_=0;
        clearNativeReview();
#endif
    }
    bool dirty()const{return baseline&&baseline->reply&&baseline->reply->document&&values(draftPolicy,draftLimits)!=values(baseline->reply->document->policy,baseline->reply->document->limits);}
    void resetDraft(){baseline=current;reviewed.reset();if(current&&current->reply&&current->reply->document){draftPolicy=current->reply->document->policy;draftLimits=current->reply->document->limits;}else{draftPolicy={};draftLimits={};}}
    void update(std::shared_ptr<const EnergyAuthorizationSnapshot> s){
        if(page==EnergyAuthorizationPage::Review&&(!s||!reviewed||s->generation!=reviewed->generation||s->revision!=reviewed->revision)){
            leaveReview();notice(NoticeKey::OwnerChanged);
        }
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        if(nativeReviewWidth_!=0&&current!=s&&
           (!current||!s||current->generation!=s->generation||current->revision!=s->revision)){
            reveal=false;
            nativeReplacementInputDrain_=true;
            clearNativeViewport();
        }
#endif
        const bool wasDirty=dirty();current=std::move(s);
        if(submittedTicket&&current&&current->generation==submittedGeneration&&!current->pending&&current->lastTicket==submittedTicket){
            if(current->uncertain)notice(NoticeKey::UnknownOutcome);
            else if(current->reply&&current->reply->status==EnergyAuthorizationStatus::Ok){notice(NoticeKey::ConfirmedSaved);resetDraft();}
            else {
                clearNotice();
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
                if(current->reply)nativeResult_=current->reply->status;
                else nativeSpecialNotice_=NativeEnergyAuthorizationNotice::OwnerUnavailable;
#endif
                message="Request not confirmed: "+std::string(current->reply?status(current->reply->status):"helper unavailable")+". Preserve local stores.";
            }
            submittedTicket=submittedGeneration=0;
        }else{
            if(submittedTicket&&current&&(current->generation!=submittedGeneration||current->lastTicket>submittedTicket)){
                submittedTicket=submittedGeneration=0;
                notice(NoticeKey::OwnerChanged);
            }
            if(!wasDirty&&page!=EnergyAuthorizationPage::Edit&&page!=EnergyAuthorizationPage::Review)resetDraft();
        }
    }
    EnergyAuthorizationPanelResult key(int key,const EnergyAuthorizationAccess &access={},bool nativeReview=false){
        using P=EnergyAuthorizationPage;using A=EnergyAuthorizationAction;
        if(key==3||key=='q'||key=='Q')return EnergyAuthorizationPanelResult::Quit;
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        if(nativeReview&&page!=P::Review){
            if(!nativeReviewDelivery_.delivered())return EnergyAuthorizationPanelResult::None;
            if(nativeReviewWidth_<20||(nativeReviewRows_>0&&nativeReviewRows_<12)){
                if(key!=27)return EnergyAuthorizationPanelResult::None;
                clearNativeViewport();
            }
        }
#endif
        if(page==P::Leave){if(key=='d'||key=='D'){resetDraft();visible=reveal=false;return EnergyAuthorizationPanelResult::Close;}if(key==27)page=P::Browse;return EnergyAuthorizationPanelResult::None;}
        if(page==P::Edit){
            if(key==27){page=P::Browse;notice(NoticeKey::EditCancelled);}
            else if(key=='\r'||key=='\n'){
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
                if(nativeReview&&nativeInputRejected_)return EnergyAuthorizationPanelResult::None;
#endif
                if(input.empty()||input.size()>9)notice(NoticeKey::InvalidInteger);
                else {
                    uint64_t n=0;
                    for(char c:input)n=n*10+static_cast<unsigned>(c-'0');
                    setNumber(n);page=P::Browse;notice(NoticeKey::DraftOnly);
                }
            }
            else if(key==8||key==127){
                if(replaceInput)input.clear();else if(!input.empty())input.pop_back();replaceInput=false;
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
                if(nativeReview){nativeInputRejected_=false;clearNotice();}
#endif
            }
            else if(key>='0'&&key<='9'){
                if(replaceInput)input.clear();
                replaceInput=false;
                if(input.size()<9)input+=static_cast<char>(key);
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
                else if(nativeReview)rejectNativeInput();
#endif
            }
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
            else if(nativeReview&&key>0&&key<=255)rejectNativeInput();
#endif
            return EnergyAuthorizationPanelResult::None;
        }
        if(key=='i'||key=='I'){
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
            if(nativeReview&&(!current||!nativeReviewDelivery_.delivered()))return EnergyAuthorizationPanelResult::None;
#endif
            reveal=!reveal;acknowledged=false;offset=0;
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
            if(nativeReview){
                clearNativeReview();
                // Start a revealed review before its first physical row.
                if(page==P::Review)clearNotice();
            }
#endif
            return EnergyAuthorizationPanelResult::None;
        }
        if(page==P::Review){
            if(key==27){leaveReview();notice(NoticeKey::ReviewCancelled);}
            else if(key==' '){
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
                if(nativeReview){
                    if((ackReview||reviewedCommand.action!=A::Save)&&reveal&&reviewed&&deliveredReviewEnd()){
                        acknowledged=!nativePrivateAcknowledged();
                        nativeAckColumns_=acknowledged?nativeReviewWidth_:0;
                        nativeAckRows_=acknowledged?nativeReviewRows_:0;
                        clearNativeViewport();
                        clearNotice();
                    }
                }else
#endif
                acknowledged=reveal?!acknowledged:false;
            }
            else if(key=='\r'||key=='\n'||(key==kKeyF2&&!nativeReview)){
                const bool privateReview=ackReview||reviewedCommand.action!=A::Save;
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
                if(nativeReview){
                    if(privateReview&&(!reveal||!nativePrivateAcknowledged())){
                        notice(NoticeKey::NeedRevealAck);
                        return EnergyAuthorizationPanelResult::None;
                    }
                    if(!deliveredReviewEnd())return EnergyAuthorizationPanelResult::None;
                }
#endif
                if(privateReview&&(!reveal||!acknowledged))notice(NoticeKey::NeedRevealAck);
                else if(!reviewed)notice(NoticeKey::ReviewUnavailable);
                else{
                    const auto result=ackReview?(access.acknowledge?access.acknowledge(reviewed->generation,reviewed->revision):EnergyHistoryAdmission::NotReady):
                        (access.submit?access.submit(reviewed->generation,reviewed->revision,reviewedCommand):EnergyHistoryAdmission::NotReady);
                    if(result==EnergyHistoryAdmission::Queued&&!ackReview){submittedTicket=reviewed->lastTicket+1;submittedGeneration=reviewed->generation;}
                    notice(result==EnergyHistoryAdmission::Queued?(ackReview?NoticeKey::InspectionAck:NoticeKey::Queued):NoticeKey::ReviewChanged);
                    leaveReview();
                }
            }else {
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
                if(nativeReview)scrollNativeReview(key);else
#endif
                scroll(key);
            }
            return EnergyAuthorizationPanelResult::None;
        }
        if(key==27){if(dirty())page=P::Leave;else{visible=reveal=false;return EnergyAuthorizationPanelResult::Close;}}
        else if(key=='d'||key=='D'){resetDraft();notice(NoticeKey::DraftDiscarded);}
        else if(key=='f'||key=='F'){
            if(dirty())notice(NoticeKey::DiscardBeforeInspect);
            else if(current&&access.submit){EnergyAuthorizationCommand c;c.action=!current->uncertain&&current->reply&&current->reply->document&&current->reply->document->enrollment==EnergyEnrollment::Pending?A::Inspect:A::Load;
                const auto result=access.submit(current->generation,current->revision,c);notice(result==EnergyHistoryAdmission::Queued?NoticeKey::InspectionQueued:NoticeKey::InspectionUnavailable);}
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
            else if(nativeReview)notice(NoticeKey::InspectionUnavailable);
#endif
        }else if(key=='v'||key=='V'||key==kKeyF2)review(A::Save,access,nativeReview);
        else if(key=='e'||key=='E')review(A::Enroll,access,nativeReview);
        else if(key=='c'||key=='C')review(A::Confirm,access,nativeReview);
        else if(key=='a'||key=='A'){
            if(current&&current->uncertain&&current->inspectionAvailable&&access.acknowledge){reviewed=current;beginReview(true,nativeReview);}
            else notice(NoticeKey::NoUnknown);
        }else if(key==kKeyUp||key==kKeyDown){field=(field+(key==kKeyDown?1:13))%14;offset=field;manualScroll=false;}
        else if(key==kKeyPageUp||key==kKeyPageDown){manualScroll=true;scroll(key);}
        else if(key=='\r'||key=='\n'||key==' '){
            if(!editable())notice(NoticeKey::NoEditable);
            else if(field>=6&&baseline->reply->document->enrollment!=EnergyEnrollment::None)notice(NoticeKey::RetentionFixed);
            else if(field==0)draftPolicy.persistenceAuthorized=!draftPolicy.persistenceAuthorized;
            else if(field==11){if(draftLimits.compaction)draftLimits.compaction.reset();else draftLimits.compaction=EnergyCompactionPolicy{};}
            else if(field>=12&&!draftLimits.compaction)notice(NoticeKey::NeedCompaction);
            else {
                page=P::Edit;input=std::to_string(numbers()[field]);replaceInput=true;
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
                if(nativeReview){nativeInputRejected_=false;clearNotice();}
#endif
            }
        }
        return EnergyAuthorizationPanelResult::None;
    }
    std::vector<std::string> lines(const EnergyAuthorizationAccess &access={})const{
        using P=EnergyAuthorizationPage;using PanelKey=i18n::EnergyAuthorizationPanelMessageKey;std::vector<std::string> out={i18n::energyAuthorizationPanelEnglish(PanelKey::Title)};
        using ValueKey=i18n::EnergyAuthorizationValueMessageKey;
        if(!current){out.push_back(i18n::energyAuthorizationPanelEnglish(PanelKey::Unavailable));out.push_back(i18n::energyAuthorizationPanelEnglish(PanelKey::NoRetention));return out;}
        std::string capture=i18n::energyAuthorizationValueEnglish(access.captureActive?ValueKey::CaptureFrozen:ValueKey::CaptureInactive);
        if(access.captureSnapshot){const auto s=access.captureSnapshot();if(s){
            if(s->state==EnergyCaptureState::Collecting)capture=i18n::energyAuthorizationValueEnglish(ValueKey::CaptureFrozen);
            else if(s->state==EnergyCaptureState::Starting)capture=i18n::energyAuthorizationValueEnglish(ValueKey::CaptureStarting);
            else if(s->state==EnergyCaptureState::NeedsReview)capture=i18n::energyAuthorizationValueEnglish(ValueKey::CaptureReview);
            else if(s->state==EnergyCaptureState::Faulted||s->state==EnergyCaptureState::ClockFault)capture=i18n::energyAuthorizationValueEnglish(ValueKey::CaptureUnavailable);
            else capture=i18n::energyAuthorizationValueEnglish(ValueKey::CaptureInactive);}}
        out.push_back(i18n::energyAuthorizationValueEnglish(current->cliNoEnergy?ValueKey::CaptureCli:ValueKey::CurrentCapture,{{"state",capture}}));
        if(current->startupPending)out.push_back(i18n::energyAuthorizationPanelEnglish(PanelKey::StartupPending));
        if(access.selectedDevices.empty())out.push_back(i18n::energyAuthorizationPanelEnglish(PanelKey::NeedSelection));
        out.push_back(i18n::energyAuthorizationPanelEnglish(current->pending?PanelKey::Busy:PanelKey::Idle));
        if(current->reply)out.push_back(i18n::energyAuthorizationValueEnglish(ValueKey::LastResult,{{"state",status(current->reply->status)}}));
        else if(current->state==EnergyAuthorizationOwnerState::Faulted)out.push_back(i18n::energyAuthorizationPanelEnglish(PanelKey::HelperFailed));
        if(current->uncertain)out.push_back(i18n::energyAuthorizationPanelEnglish(PanelKey::UnknownRetained));
        if(page==P::Leave){out.push_back(i18n::energyAuthorizationPanelEnglish(PanelKey::Leave));return out;}
        if(page==P::Edit){out.push_back(i18n::energyAuthorizationValueEnglish(ValueKey::EditInput,{{"field",labels()[field]},{"input",input}}));out.push_back(i18n::energyAuthorizationPanelEnglish(PanelKey::EditGuide));return out;}
        const auto doc=current->reply&&current->reply->document?&*current->reply->document:nullptr;
        out.push_back(i18n::energyAuthorizationValueEnglish(ValueKey::Enrollment,{{"state",i18n::energyAuthorizationValueEnglish(!doc?ValueKey::Unavailable:doc->enrollment==EnergyEnrollment::None?ValueKey::EnrollmentNone:doc->enrollment==EnergyEnrollment::Pending?ValueKey::EnrollmentPending:ValueKey::EnrollmentReady)}}));
        if(page==P::Review){
            out.push_back(i18n::energyAuthorizationPanelEnglish(ackReview?PanelKey::ReviewInspection:reviewedCommand.action==EnergyAuthorizationAction::Enroll?PanelKey::ReviewEnroll:reviewedCommand.action==EnergyAuthorizationAction::Confirm?PanelKey::ReviewConfirm:PanelKey::ReviewSave));
            out.push_back(i18n::energyAuthorizationPanelEnglish(PanelKey::SampleHold));
            out.push_back(i18n::energyAuthorizationPanelEnglish(PanelKey::CompactionExpires));
        }
        const bool reviewValues=page==P::Review&&!ackReview&&(reviewedCommand.action==EnergyAuthorizationAction::Save||reviewedCommand.action==EnergyAuthorizationAction::Enroll);
        const bool originalValues=ackReview&&current->uncertain&&(current->uncertain->action==EnergyAuthorizationAction::Save||current->uncertain->action==EnergyAuthorizationAction::Enroll);
        const auto p=originalValues?current->uncertain->policy:reviewValues?reviewedCommand.policy:draftPolicy;
        const auto l=originalValues?current->uncertain->limits:reviewValues?reviewedCommand.limits:draftLimits;
        const auto v=values(p,l);for(size_t i=0;i<v.size();++i){const bool human=i==0||i==11||(i>=12&&!l.compaction);
            out.push_back(std::string(page==P::Browse&&i==field?"> ":"  ")+i18n::energyAuthorizationValueEnglish(human?ValueKey::FieldHuman:ValueKey::FieldRequest,{{"field",labels()[i]},{"value",v[i]}}));}
        if(!reveal)out.push_back(i18n::energyAuthorizationPanelEnglish(PanelKey::PrivateHidden));
        else{
            using PrivateKey=i18n::EnergyAuthorizationPrivateMessageKey;
            const auto &ids=ackReview&&current->uncertain?current->uncertain->devices:
                page==P::Review&&reviewedCommand.action==EnergyAuthorizationAction::Enroll?reviewedCommand.devices:access.selectedDevices;
            for(size_t i=0;i<ids.size()&&i<64;++i)out.push_back(privateIdentityLine(PrivateKey::SelectedUuid,PrivateKey::SelectedUuidEmpty,ids[i],{{"position",std::to_string(i+1)}}));
            if(doc&&doc->enrollment!=EnergyEnrollment::None){out.push_back(privateIdentityLine(PrivateKey::Namespace,PrivateKey::NamespaceEmpty,doc->privateNamespace));out.push_back(privateIdentityLine(PrivateKey::Scope,PrivateKey::ScopeEmpty,doc->binding.evidence.scope));
                out.push_back(i18n::energyAuthorizationPrivateEnglish(PrivateKey::HistoryBegin,{{"instant",std::to_string(doc->binding.historyBeginUtcMs)}}));out.push_back(privateIdentityLine(PrivateKey::LastSession,PrivateKey::LastSessionEmpty,doc->lastSessionId));
                for(const auto &channel:doc->binding.channels)out.push_back(privateIdentityLine(PrivateKey::Channel,PrivateKey::ChannelEmpty,channel));}
            if(ackReview&&current->uncertain){const auto &r=*current->uncertain;out.push_back(i18n::energyAuthorizationPrivateEnglish(PrivateKey::OriginalAction,{{"action",std::to_string(static_cast<unsigned>(r.action))},{"instant",std::to_string(r.nowUtcMs)}}));out.push_back(privateIdentityLine(PrivateKey::OriginalCas,PrivateKey::OriginalCasEmpty,r.expected));}
        }
        if(page==P::Review&&(ackReview||reviewedCommand.action!=EnergyAuthorizationAction::Save))out.push_back(i18n::energyAuthorizationValueEnglish(acknowledged?ValueKey::AckChecked:ValueKey::AckUnchecked));
        out.push_back(i18n::energyAuthorizationPanelEnglish(PanelKey::NextParent));
        return out;
    }
    std::string render(int columns,int rows,ColorLevel color,const EnergyAuthorizationAccess &access={})const{
        using namespace dash_detail;const size_t width=static_cast<size_t>((std::max)(20,columns)-1);
        using PanelKey=i18n::EnergyAuthorizationPanelMessageKey;
        if(rows>0&&rows<12)return i18n::energyAuthorizationPanelEnglish(PanelKey::ShortTitle)+"\n"+i18n::energyAuthorizationPanelEnglish(PanelKey::ShortResize)+"\n"+i18n::energyAuthorizationPanelEnglish(PanelKey::ShortKeys)+"\n";
        const auto footer=wrapText(i18n::energyAuthorizationPanelEnglish(page==EnergyAuthorizationPage::Review?PanelKey::FooterReview:page==EnergyAuthorizationPage::Edit?PanelKey::FooterEdit:PanelKey::FooterBrowse),width);
        auto note=wrapText(message.empty()?i18n::energyAuthorizationPanelEnglish(PanelKey::LocalDefault):message,width);if(note.size()>2)note.resize(2);
        const auto budget=rows>0?static_cast<size_t>((std::max)(1,rows-static_cast<int>(footer.size()+note.size())-1)):size_t(10000);
        std::vector<std::string> content;for(const auto &line:lines(access))for(const auto &part:wrapText(line,width))content.push_back(part);
        size_t requested=offset;
        if(page==EnergyAuthorizationPage::Browse&&!manualScroll){size_t selected=0;for(size_t i=0;i<content.size();++i)if(content[i].rfind("> ",0)==0){selected=i;break;}
            if(selected>=requested+budget)requested=selected-budget+1;else if(selected<requested)requested=selected;}
        const auto start=(std::min)(requested,content.size()>budget?content.size()-budget:size_t(0));std::string out;
        for(size_t i=start;i<content.size()&&i<start+budget;++i)out+=paint(content[i],content[i].rfind("> ",0)==0?Tone::Canary:Tone::Plain,color)+"\n";
        for(const auto &line:note)out+=line+"\n";
        for(const auto &line:footer)out+=line+"\n";
        return out;
    }
   private:
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
    mutable NativeReviewDelivery nativeReviewDelivery_{NativeReviewDomain::EnergyAuthorization};
    mutable unsigned reviewMaximum_=0;
    mutable int nativeReviewWidth_=0,nativeReviewRows_=0;
    mutable int nativeAckColumns_=0,nativeAckRows_=0;
    bool nativeReviewActive_=false,nativeInputRejected_=false,nativeReplacementInputDrain_=false;
    std::optional<NoticeKey> nativeNotice_;
    std::optional<EnergyAuthorizationStatus> nativeResult_;
    NativeEnergyAuthorizationNotice nativeSpecialNotice_=NativeEnergyAuthorizationNotice::None;

    bool nativePrivateAcknowledged()const{
        return acknowledged&&nativeAckColumns_>0&&nativeAckColumns_==nativeReviewWidth_&&nativeAckRows_==nativeReviewRows_;
    }
    void setNativeReviewGeometry(int columns,int rows)const{
        if(nativeReviewWidth_!=columns)offset=0;
        if(nativeReviewWidth_!=columns||nativeReviewRows_!=rows)nativeAckColumns_=nativeAckRows_=0;
        nativeReviewWidth_=columns;nativeReviewRows_=rows;
    }
    bool deliveredReviewEnd()const{return nativeReviewDelivery_.canSave(static_cast<unsigned>(offset));}
    void clearNativeReview(){
        clearNativeViewport();
        nativeAckColumns_=nativeAckRows_=0;
        reviewMaximum_=0;
    }
    void rejectNativeInput(){
        nativeInputRejected_=true;
        notice(NoticeKey::InvalidInteger);
        nativeSpecialNotice_=NativeEnergyAuthorizationNotice::InputRejected;
    }
    void scrollNativeReview(int key){
        if(!nativeReviewDelivery_.delivered())return;
        const auto before=offset;
        if(key==kKeyUp||key==kKeyPageUp){if(offset)--offset;}
        else if(key==kKeyDown||key==kKeyPageDown)offset=(std::min)(static_cast<size_t>(reviewMaximum_),offset+1);
        // Even several queued input events can advance only one rendered row.
        if(before!=offset)clearNativeViewport();
    }
#endif
    void clearNotice(){
        message.clear();
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        nativeNotice_.reset();nativeResult_.reset();nativeSpecialNotice_=NativeEnergyAuthorizationNotice::None;
#endif
    }
    void notice(NoticeKey key){
        clearNotice();
        message=i18n::energyAuthorizationNoticeEnglish(key);
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        nativeNotice_=key;
#endif
    }
    void beginReview(bool inspection,[[maybe_unused]] bool nativeReview){
        page=EnergyAuthorizationPage::Review;offset=0;acknowledged=false;ackReview=inspection;
        if(!inspection)clearNotice();
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        nativeReviewActive_=nativeReview;
        if(nativeReview){
            reveal=false;
            nativeReplacementInputDrain_=false;
            clearNativeReview();
            clearNotice();
        }
#endif
    }
    void leaveReview(){
        page=EnergyAuthorizationPage::Browse;reviewed.reset();acknowledged=ackReview=false;offset=0;
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        if(nativeReviewActive_){
            reveal=false;
            nativeReviewActive_=false;
            // Input stamped for the earlier review must not operate on a new
            // owner view or reveal its private data.
            nativeReplacementInputDrain_=true;
            clearNativeReview();
        }
#endif
    }
    bool editable()const{return current&&baseline&&current->reply&&baseline->reply&&baseline->reply->document&&current->reply->token==baseline->reply->token&&!current->pending&&!current->uncertain&&current->state==EnergyAuthorizationOwnerState::Ready;}
    void review(EnergyAuthorizationAction action,const EnergyAuthorizationAccess &access,bool nativeReview){
        if(!editable()){notice(NoticeKey::BaselineUnavailable);return;}
        if(!access.submit){
            notice(NoticeKey::BaselineUnavailable);
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
            if(nativeReview)nativeSpecialNotice_=NativeEnergyAuthorizationNotice::ActionUnavailable;
#endif
            return;
        }
        const auto &d=*baseline->reply->document;
        if(action==EnergyAuthorizationAction::Enroll){
            bool bounded=!access.selectedDevices.empty()&&access.selectedDevices.size()<=64;
            if(bounded)for(const auto &id:access.selectedDevices)if(id.size()!=40)bounded=false;
            if(d.enrollment!=EnergyEnrollment::None||!bounded){notice(NoticeKey::EnrollmentRequired);return;}
        }
        if(action==EnergyAuthorizationAction::Confirm&&(d.enrollment!=EnergyEnrollment::Pending||!current->reply->emptyStoreVerified)){notice(NoticeKey::PendingInspectRequired);return;}
        reviewed=current;reviewedCommand={};reviewedCommand.action=action;
        if(action==EnergyAuthorizationAction::Save||action==EnergyAuthorizationAction::Enroll){reviewedCommand.policy=draftPolicy;reviewedCommand.limits=draftLimits;}
        if(action==EnergyAuthorizationAction::Enroll){reviewedCommand.policy.persistenceAuthorized=false;reviewedCommand.devices=access.selectedDevices;}
        beginReview(false,nativeReview);
    }
    void scroll(int key){if(key==kKeyUp||key==kKeyPageUp){const size_t step=key==kKeyUp?1:5;offset=offset>step?offset-step:0;}
        else if(key==kKeyDown||key==kKeyPageDown)offset=(std::min)(size_t(2048),offset+(key==kKeyDown?1:5));}
    static const std::array<std::string,14> &labels(){
        static const std::array<std::string,14> names=[](){std::array<std::string,14> result;const auto &keys=i18n::energyAuthorizationFieldKeys();
            for(std::size_t i=0;i<result.size();++i){result[i]=i18n::energyAuthorizationFieldEnglish(keys[i]);}return result;}();return names;
    }
    static std::vector<std::string> values(const EnergyCapturePolicy &p,const EnergyHistoryLimits &l){using Key=i18n::EnergyAuthorizationValueMessageKey;return {i18n::energyAuthorizationValueEnglish(p.persistenceAuthorized?Key::On:Key::Off),std::to_string(p.selectionMs),std::to_string(p.maximumGapMs),std::to_string(p.flushMs),std::to_string(p.bufferedReadings),std::to_string(p.batchReadings),
        std::to_string(l.maxBatches),std::to_string(l.maxReadings),std::to_string(l.maxSessions),std::to_string(l.maxWindows),std::to_string(l.maxDatabaseBytes),i18n::energyAuthorizationValueEnglish(l.compaction?Key::On:Key::Off),l.compaction?std::to_string(l.compaction->afterBatches):i18n::energyAuthorizationValueEnglish(Key::Unavailable),l.compaction?std::to_string(l.compaction->maxSegments):i18n::energyAuthorizationValueEnglish(Key::Unavailable)};}
    std::vector<uint64_t> numbers()const{return {0,draftPolicy.selectionMs,draftPolicy.maximumGapMs,draftPolicy.flushMs,draftPolicy.bufferedReadings,draftPolicy.batchReadings,draftLimits.maxBatches,draftLimits.maxReadings,draftLimits.maxSessions,draftLimits.maxWindows,draftLimits.maxDatabaseBytes,0,draftLimits.compaction?draftLimits.compaction->afterBatches:0,draftLimits.compaction?draftLimits.compaction->maxSegments:0};}
    void setNumber(uint64_t n){switch(field){case 1:draftPolicy.selectionMs=static_cast<unsigned>(n);break;case 2:draftPolicy.maximumGapMs=static_cast<unsigned>(n);break;case 3:draftPolicy.flushMs=static_cast<unsigned>(n);break;
        case 4:draftPolicy.bufferedReadings=static_cast<size_t>(n);break;case 5:draftPolicy.batchReadings=static_cast<size_t>(n);break;case 6:draftLimits.maxBatches=static_cast<size_t>(n);break;case 7:draftLimits.maxReadings=static_cast<size_t>(n);break;
        case 8:draftLimits.maxSessions=static_cast<size_t>(n);break;case 9:draftLimits.maxWindows=static_cast<size_t>(n);break;case 10:draftLimits.maxDatabaseBytes=n;break;
        case 12:if(draftLimits.compaction)draftLimits.compaction->afterBatches=static_cast<size_t>(n);break;case 13:if(draftLimits.compaction)draftLimits.compaction->maxSegments=static_cast<size_t>(n);break;default:break;}}
    static std::string safe(const std::string &s){std::string out;for(unsigned char c:s){if(out.size()==128)break;out+=c>=32&&c<=126?static_cast<char>(c):'?';}return out;}
    static std::string privateIdentityLine(i18n::EnergyAuthorizationPrivateMessageKey key,i18n::EnergyAuthorizationPrivateMessageKey empty,const std::string &identity,i18n::MessageArguments arguments={}){
        const auto display=safe(identity);if(!display.empty())arguments.emplace_back("identity",display);
        return i18n::energyAuthorizationPrivateEnglish(display.empty()?empty:key,arguments);
    }
    static i18n::EnergyAuthorizationValueMessageKey statusKey(EnergyAuthorizationStatus s){using Key=i18n::EnergyAuthorizationValueMessageKey;
        switch(s){case EnergyAuthorizationStatus::Ok:return Key::StatusOk;case EnergyAuthorizationStatus::Missing:return Key::StatusMissing;case EnergyAuthorizationStatus::Invalid:return Key::StatusInvalid;case EnergyAuthorizationStatus::Conflict:return Key::StatusConflict;case EnergyAuthorizationStatus::Storage:return Key::StatusStorage;case EnergyAuthorizationStatus::Clock:return Key::StatusClock;case EnergyAuthorizationStatus::Selection:return Key::StatusSelection;case EnergyAuthorizationStatus::Disabled:return Key::StatusDisabled;case EnergyAuthorizationStatus::NeedsReview:return Key::StatusNeedsReview;case EnergyAuthorizationStatus::Entropy:return Key::StatusEntropy;}return Key::StatusUnknown;}
    static std::string status(EnergyAuthorizationStatus s){return i18n::energyAuthorizationValueEnglish(statusKey(s));}
};
} // namespace om
