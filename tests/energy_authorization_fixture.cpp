// Test-only selected UUIDs and clock. No GPU discovery, mining, sensor calls or production-path selection.
#include "product/settings_command.h"
#include "product_test_util.h"
#include <algorithm>
#include <csignal>
using namespace om;
static volatile sig_atomic_t stopped=0;
static void stop(int){stopped=1;}
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
namespace {
int nativeReview() {
    constexpr int columns=116, rows=57;
    const std::vector<std::string> original{
        "GPU-aaaaaaaa-0000-0000-0000-000000000001",
        "GPU-bbbbbbbb-0000-0000-0000-000000000002",
    };
    const std::string replacement="GPU-cccccccc-0000-0000-0000-000000000003";
    auto initial=std::make_shared<EnergyAuthorizationSnapshot>();
    initial->state=EnergyAuthorizationOwnerState::Ready;
    initial->generation=7;
    initial->revision=13;
    initial->lastTicket=8;
    initial->reply.emplace();
    initial->reply->status=EnergyAuthorizationStatus::Missing;
    initial->reply->token="absent";
    initial->reply->document.emplace();
    EnergyAuthorizationAccess access;
    access.selectedDevices=original;
    unsigned submissions=0;
    access.submit=[&](uint64_t generation,uint64_t revision,const EnergyAuthorizationCommand &command) {
        ++submissions;
        CHECK(generation==7&&revision==13);
        CHECK(command.action==EnergyAuthorizationAction::Enroll&&command.devices==original);
        CHECK(!command.policy.persistenceAuthorized);
        return EnergyHistoryAdmission::Queued;
    };
    LanguagePreferences language;
    language.language="zh-Hans";
    language.textOrder=TerminalTextOrder::Logical;
    EnergyAuthorizationPanel panel;
    const auto key=[&](int input){return panel.key(input,access,true);};
    const auto render=[&] {
        auto frame=panel.renderNative(columns,rows,ColorLevel::None,access,language);
        CHECK(frame.has_value());
        return frame.value_or(std::string{});
    };
    const auto present=[&] {
        const auto frame=render();
        const auto marker=panel.nativeReviewFrameMarker();
        CHECK(marker!=0);
        panel.observeNativeReviewFrame(marker,columns,rows);
        return frame;
    };
    const auto open=[&] { panel.open(initial); present(); };
    panel.open(initial);
    key('i');
    CHECK(!panel.reveal);
    present();
    key('e');
    CHECK(panel.page==EnergyAuthorizationPage::Review&&panel.reviewedCommand.devices==original);
    access.selectedDevices={replacement};
    CHECK(present().find(original.front())==std::string::npos);
    key('i');
    const auto revealed=render();
    CHECK(revealed.find(original[0])!=std::string::npos&&revealed.find(original[1])!=std::string::npos);
    CHECK(revealed.find(replacement)==std::string::npos);
    const auto display=panel.nativeReviewFrameMarker();
    CHECK(display!=0&&!panel.nativeReviewNeedsInputDrain());
    panel.observeNativeReviewFrame(display,columns-1,rows);
    key(' ');
    CHECK(!panel.acknowledged);
    panel.observeNativeReviewFrame(display,columns,rows);
    key(' ');
    CHECK(panel.acknowledged&&!panel.nativeReviewNeedsInputDrain());
    key('\r');
    CHECK(!submissions&&panel.page==EnergyAuthorizationPage::Review);
    auto resized=panel.renderNative(columns,rows+1,ColorLevel::None,access,language);
    CHECK(resized.has_value()&&resized->find(u8"[Space] 确认")!=std::string::npos&&!panel.nativeReviewNeedsInputDrain());
    panel.observeNativeReviewFrame(panel.nativeReviewFrameMarker(),columns,rows+1);
    key('\r');
    CHECK(!submissions&&panel.page==EnergyAuthorizationPage::Review);
    render();
    panel.observeNativeReviewFrame(panel.nativeReviewFrameMarker(),columns,rows);
    key(' ');
    render();
    const auto confirmedDisplay=panel.nativeReviewFrameMarker();
    CHECK(confirmedDisplay!=0&&confirmedDisplay!=display&&panel.nativeReviewNeedsInputDrain());
    panel.observeNativeReviewFrame(confirmedDisplay,columns,rows);
    key(kKeyF2);
    CHECK(!submissions&&panel.page==EnergyAuthorizationPage::Review);
    key('\r');
    CHECK(submissions==1&&panel.submittedTicket==9&&panel.submittedGeneration==7);
    CHECK(!panel.nativeReviewNeedsInputDrain());

    open();
    key(' ');
    key('v');
    CHECK(panel.page==EnergyAuthorizationPage::Review&&!panel.nativeReviewNeedsInputDrain());
    key('\r');
    CHECK(submissions==1);
    CHECK(present().find(u8"[Enter] 提交")!=std::string::npos&&panel.nativeReviewNeedsInputDrain());
    key(27);

    access.selectedDevices=original;
    open();
    key('e');
    present();
    key('i');
    render();
    const auto stale=panel.nativeReviewFrameMarker();
    panel.observeNativeReviewFrame(stale,columns,rows);
    key(' ');
    CHECK(panel.acknowledged);
    auto changed=std::make_shared<EnergyAuthorizationSnapshot>(*initial);
    ++changed->revision;
    panel.update(changed);
    CHECK(panel.page==EnergyAuthorizationPage::Browse&&!panel.reveal&&!panel.acknowledged);
    panel.observeNativeReviewFrame(stale,columns,rows);
    key(27);
    key(' ');
    key('i');
    key('\r');
    CHECK(panel.visible&&panel.page==EnergyAuthorizationPage::Browse&&!panel.draftPolicy.persistenceAuthorized&&!panel.reveal);
    CHECK(render().find(original.front())==std::string::npos);
    const auto freshBrowse=panel.nativeReviewFrameMarker();
    CHECK(freshBrowse!=0&&freshBrowse!=stale);
    panel.observeNativeReviewFrame(freshBrowse,columns,rows);
    auto replaced=std::make_shared<EnergyAuthorizationSnapshot>(*changed);
    ++replaced->generation;
    panel.update(replaced);
    key(27);
    key('i');
    key(' ');
    CHECK(panel.visible&&!panel.reveal&&!panel.draftPolicy.persistenceAuthorized);
    render();
    const auto currentBrowse=panel.nativeReviewFrameMarker();
    CHECK(currentBrowse!=0&&currentBrowse!=freshBrowse);
    panel.observeNativeReviewFrame(freshBrowse,columns,rows);
    key('\r');
    CHECK(!panel.draftPolicy.persistenceAuthorized);
    panel.observeNativeReviewFrame(currentBrowse,columns,rows);
    key(' ');
    CHECK(panel.draftPolicy.persistenceAuthorized&&!panel.reveal);
    CHECK(submissions==1);

    open();
    key('i');
    CHECK(panel.reveal&&render().find(original.front())!=std::string::npos);
    panel.update(changed);
    key('i');
    CHECK(!panel.reveal&&render().find(original.front())==std::string::npos);
    CHECK(panel.nativeReviewNeedsInputDrain());

    open();
    const auto previouslyHidden=panel.nativeReviewFrameMarker();
    panel.update(replaced);
    key('i');
    CHECK(!panel.reveal);
    render();
    const auto nowHidden=panel.nativeReviewFrameMarker();
    CHECK(nowHidden!=0&&nowHidden!=previouslyHidden&&panel.nativeReviewNeedsInputDrain());
    panel.observeNativeReviewFrame(previouslyHidden,columns,rows);
    key('i');
    CHECK(!panel.reveal&&panel.nativeReviewNeedsInputDrain());
    panel.observeNativeReviewFrame(nowHidden,columns,rows);
    CHECK(!panel.nativeReviewNeedsInputDrain());
    key('i');
    CHECK(panel.reveal);

    open();
    key('e');
    render();
    panel.update({});
    CHECK(key(27)==EnergyAuthorizationPanelResult::None&&panel.visible);
    render();
    const auto unavailableBrowse=panel.nativeReviewFrameMarker();
    CHECK(unavailableBrowse!=0);
    panel.observeNativeReviewFrame(unavailableBrowse,columns,rows);
    key('i');
    CHECK(!panel.reveal);
    CHECK(key(27)==EnergyAuthorizationPanelResult::Close&&!panel.visible);

    panel.open(initial);
    auto small=panel.renderNative(columns,10,ColorLevel::None,access,language);
    CHECK(small.has_value()&&small->find("[Esc]")!=std::string::npos&&panel.nativeReviewFrameMarker()!=0);
    panel.observeNativeReviewFrame(panel.nativeReviewFrameMarker(),columns,10);
    key('i');
    CHECK(!panel.reveal);
    CHECK(key(27)==EnergyAuthorizationPanelResult::Close);

    std::vector<std::string> fullSelection;
    for(unsigned i=1;i<=64;++i){
        char suffix[13];
        std::snprintf(suffix,sizeof(suffix),"%012x",i);
        fullSelection.emplace_back("GPU-dddddddd-0000-0000-0000-"+std::string(suffix));
    }
    std::vector<bool> displayed(fullSelection.size());
    unsigned fullSubmissions=0;
    access.selectedDevices=fullSelection;
    access.submit=[&](uint64_t generation,uint64_t revision,const EnergyAuthorizationCommand &command) {
        ++fullSubmissions;
        CHECK(generation==7&&revision==13);
        CHECK(command.action==EnergyAuthorizationAction::Enroll&&command.devices==fullSelection);
        return EnergyHistoryAdmission::Queued;
    };
    constexpr int shortRows=18;
    const auto renderShort=[&]{
        auto frame=panel.renderNative(columns,shortRows,ColorLevel::None,access,language);
        CHECK(frame.has_value());
        return frame.value_or(std::string{});
    };
    open();
    key('e');
    CHECK(renderShort().find("GPU-dddddddd")==std::string::npos);
    panel.observeNativeReviewFrame(panel.nativeReviewFrameMarker(),columns,shortRows);
    access.selectedDevices={replacement};
    key('i');
    bool reachedEnd=false;
    for(unsigned i=0;i<256;++i){
        const auto frame=renderShort();
        CHECK(frame.find(replacement)==std::string::npos);
        const auto marker=panel.nativeReviewFrameMarker();
        CHECK(marker!=0);
        panel.observeNativeReviewFrame(marker,columns,shortRows);
        for(size_t j=0;j<fullSelection.size();++j)
            displayed[j]=displayed[j]||frame.find(fullSelection[j])!=std::string::npos;
        if(frame.find(u8"[授权审阅结束]")!=std::string::npos){
            reachedEnd=true;
            break;
        }
        const auto offset=panel.offset;
        key(kKeyPageDown);
        key(kKeyPageDown);
        CHECK(panel.offset==offset+1);
    }
    CHECK(reachedEnd&&std::all_of(displayed.begin(),displayed.end(),[](bool value){return value;}));
    CHECK(fullSubmissions==0&&!panel.acknowledged);
    key(' ');
    CHECK(panel.acknowledged);
    renderShort();
    panel.observeNativeReviewFrame(panel.nativeReviewFrameMarker(),columns,shortRows);
    key('\r');
    CHECK(fullSubmissions==1);
    return finishTests("native authorization uses frozen private selection and live delivered review authority");
}
} // namespace
#endif
int main(int argc,char **argv){
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
    if(argc==2&&std::string_view(argv[1])=="--native-review-test")return nativeReview();
#endif
    const bool unknownEnrollment=argc==4&&std::string_view(argv[3])=="--unknown-enroll";
    if(argc!=3&&!unknownEnrollment)return 2;
#if defined(_WIN32)
    if(!_isatty(_fileno(stdin))||!_isatty(_fileno(stdout)))return 2;
#else
    if(!isatty(STDIN_FILENO)||!isatty(STDOUT_FILENO))return 2;
#endif
    const auto root=std::filesystem::absolute(argv[2]);std::signal(SIGINT,stop);std::signal(SIGTERM,stop);
    const auto file=root/(unknownEnrollment?"fixture-exit-created.json":"energy-persistence.json");
    EnergyAuthorizationOwner owner(std::filesystem::absolute(argv[1]),file,false,5000,[]{return 1800000100000LL;});
    if(!owner.start(1))return 3;
    EnergyAuthorizationAccess access;access.snapshot=[&]{return owner.snapshot();};access.submit=[&](uint64_t g,uint64_t r,const EnergyAuthorizationCommand &c){return owner.submit(g,r,c);};
    access.acknowledge=[&](uint64_t g,uint64_t r){return owner.acknowledgeInspection(g,r);};
    access.selectedDevices={"GPU-aaaaaaaa-0000-0000-0000-000000000001","GPU-bbbbbbbb-0000-0000-0000-000000000002"};
    LanguageSettingsContext language;
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
    if(!LanguagePreferencesStore(root/"language-preferences.json").load(&language.requested,nullptr)){
        owner.stop();return 3;
    }
#endif
    const auto result=runSettingsCommand(root.u8string(),&stopped,false,false,{},{},access,{},{},{},language);
    owner.stop();
    return result;
}
