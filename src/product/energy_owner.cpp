#include "energy_owner.h"
#include "electricity.h"
#include "tariff_declaration.h"
#include "native_process_admission.h"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <ctime>

namespace om {
namespace {
constexpr uint64_t lastUtcMs=253402300799999ULL, clockGuardMs=2000;
std::string instant(uint64_t ms) {
    const auto time=static_cast<time_t>(ms/1000); tm g{};
#if defined(_WIN32)
    if(gmtime_s(&g,&time))return "unrepresentable UTC";
#else
    if(!gmtime_r(&time,&g))return "unrepresentable UTC";
#endif
    char text[32]; if(!strftime(text,sizeof(text),"%Y-%m-%dT%H:%M:%SZ",&g))return "unrepresentable UTC"; return text;
}
ExactDecimal decimal(uint64_t value){ExactDecimal d; ExactDecimal::parse(std::to_string(value),&d); return d;}
std::string amount(const ExactDecimal &value) {
    std::string text; if(!value.formatRatio(wattMsPerKwh,6,&text))return "N/A (arithmetic capacity)";
    if(!value.zero()&&(text=="0.000000"||text=="-0.000000"))return value.negative()?">-0.000001":"<0.000001";
    return text;
}
class EnergyOwner final: public SessionEnergySink {
    struct Job {SessionPowerInput input; uint64_t epoch=0;};
    struct Channel {bool seen=false; SessionPowerInput previous; uint64_t epoch=0;};
    struct Model {
        ElectricityPreferences preferences;
        std::optional<TariffPlan> plan;
        std::string planStatus="Loading saved declaration";
        uint64_t baseMono=0, lastMono=0, lastWall=0;
        SessionEnergySnapshot snapshot;
        ExactDecimal energy, cost, rate;
        std::vector<Channel> channels;
    };
    mutable std::mutex mutex_;
    std::mutex lifecycle_;
    std::condition_variable ready_;
    std::deque<Job> queue_;
    std::thread worker_;
    NativeProcessLifetime nativeLife_;bool nativeFaulted_=false;
    std::atomic<bool> cancel_{true};
    bool accepting_=false;
    std::shared_ptr<const SessionEnergySnapshot> published_=std::make_shared<const SessionEnergySnapshot>();
    const std::shared_ptr<const SessionEnergySnapshot> empty_=published_;
    uint64_t generation_=0, epoch_=0, dropped_=0;
    unsigned channels_=0;
    bool nativeCurrent()noexcept{ // mutex held; preserve historical totals, never current sampling authority
        if(!nativeLife_.bound()||nativeLife_.current())return true;
        if(!nativeFaulted_){nativeFaulted_=true;accepting_=false;cancel_=true;dropped_+=queue_.size();queue_.clear();ready_.notify_all();
            try{auto fault=std::make_shared<SessionEnergySnapshot>(*published_);if(fault->state!=SessionEnergyState::Stopped)fault->state=SessionEnergyState::NativeFault;
                ++fault->revision;fault->dropped=dropped_;fault->view.lines.push_back("STOPPED: original native ownership lifetime invalid; no automatic restart.");published_=std::move(fault);
            }catch(...){} }
        return false;
    }
    static EnergyView view(const Model &m) {
        EnergyView v; v.enabled=m.preferences.showEnergy;
        if(!v.enabled)return v;
        const auto &s=m.snapshot;
        if(s.evidence.origin==PowerOrigin::SyntheticFixture)v.lines.push_back("SYNTHETIC FIXTURE - not measured hardware energy.");
        v.lines.push_back("GPU BOARD sample-and-hold ESTIMATE - SESSION ONLY / not whole-PC or incremental mining energy");
        v.lines.push_back("Power source: "+s.evidence.adapter+" | ordinal session scope: "+s.evidence.scope);
        if(s.state==SessionEnergyState::ClockFault)v.lines.push_back("STOPPED: UTC/monotonic clock fault; new explicit parent session required.");
        if(s.state==SessionEnergyState::Capacity)v.lines.push_back("STOPPED: energy arithmetic/processing capacity; no automatic retry.");
        v.lines.push_back("Known covered board energy: "+(s.coveredDeviceMs?amount(m.energy)+" kWh":"N/A (no covered power interval)"));
        v.lines.push_back("Device-time coverage: "+std::to_string(s.coveredDeviceMs)+" / "+std::to_string(s.requestedDeviceMs)+" GPU-ms across "+std::to_string(s.channels)+" selected boards");
        v.lines.push_back("Observed horizon UTC: "+instant(s.beginUtcMs)+" through "+instant(s.throughUtcMs)+" (no tail extrapolation)");
        v.lines.push_back("Includes board idle/display/game/donation power; gaps are not zero. Queue drops/discards: "+std::to_string(s.dropped));
        if(m.preferences.tariffEnabled) {
            const auto &p=m.preferences;
            v.lines.push_back("USER-DECLARED flat ENERGY-ONLY: "+p.ratePerKwh+" "+p.currency+"/kWh | revision "+p.version);
            v.lines.push_back("Country/region: "+p.country+" / "+p.region+" | supplier/product: "+p.supplier+" / "+p.product);
            v.lines.push_back("Declared effective UTC [start,end): "+instant(p.effectiveFromUtc*1000)+" to "+instant(p.effectiveThroughUtc*1000));
            v.lines.push_back("User confirmation UTC: "+instant(p.confirmedUtc*1000)+" (not supplier verification)");
            v.lines.push_back("Known priced board-energy cost: "+(s.pricedDeviceMs?amount(m.cost)+" "+p.currency:"N/A (no covered interval inside the effective version/clock guard)"));
            v.lines.push_back("Priced coverage: "+std::to_string(s.pricedDeviceMs)+" / "+std::to_string(s.coveredDeviceMs)+" covered GPU-ms; reporting clock "+(p.fixedStandardTime?"fixed STANDARD "+std::to_string(p.fixedOffsetSeconds)+" seconds":"explicit UTC"));
            v.lines.push_back("EXCLUDES tiers/TOU/dynamic rates, taxes, fees and shared-meter consequences. Not a utility bill or net profit.");
        } else if(!m.preferences.sessionTariffKey.empty()){
            v.lines.push_back("USER-DECLARED energy-only plan: "+m.preferences.sessionTariffKey);
            if(m.plan){
                const auto &plan=*m.plan;
                v.lines.push_back("Supplier/product: "+plan.supplier+" / "+plan.product);
                ExactDecimal rate;
                int64_t next=lastUtcMs;
                const auto status=tariffUnitRateAt(plan,s.throughUtcMs,s.beginUtcMs,rate,next);
                v.lines.push_back("Unit rate at observed horizon: "+(status==ElectricityStatus::Ok?
                    rate.text()+" "+plan.currency+"/kWh":std::string{"N/A (outside known rate coverage)"}));
            }else v.lines.push_back(m.planStatus);
            v.lines.push_back("Known priced board-energy cost: "+(m.plan&&s.pricedDeviceMs?
                amount(m.cost)+" "+m.plan->currency:"N/A (no priced board energy)"));
            v.lines.push_back("Priced coverage: "+std::to_string(s.pricedDeviceMs)+" / "+std::to_string(s.coveredDeviceMs)+" covered GPU-ms");
        } else v.lines.push_back("Tariff off/unconfigured; no electricity cost estimate.");
        v.lines.push_back("Energy selection "+std::to_string(m.preferences.recordIntervalMs)+" ms; max hold gap "+std::to_string(m.preferences.maximumGapMs)+" ms; mapped UTC +/-2000 ms guard.");
        return v;
    }
    static void priceScheduledHold(Model &m,int64_t begin,int64_t end,const ExactDecimal &watts){
        // Extend the lookup, then take the interior of each uninterrupted identical-price span.
        // Adjacent equal rates and sampling boundaries do not introduce artificial coverage gaps.
        constexpr int64_t guard=clockGuardMs;
        const int64_t limit=(std::min)(end+guard,static_cast<int64_t>(lastUtcMs));
        int64_t cursor=(std::max)(int64_t{0},begin-guard), spanBegin=cursor;
        std::optional<ExactDecimal> previous;
        const auto settle=[&](int64_t through){
            const int64_t duration=(std::min)(end,through-guard)-(std::max)(begin,spanBegin+guard);
            if(!previous||duration<=0)return;
            ExactDecimal energy,charge;
            if(!watts.multiply(decimal(duration),&energy)||!energy.multiply(*previous,&charge)||!m.cost.add(charge,&m.cost))throw 1;
            m.snapshot.pricedDeviceMs+=static_cast<uint64_t>(duration);
        };
        while(cursor<limit){
            int64_t next=limit;
            ExactDecimal rate;
            const bool priced=tariffUnitRateAt(*m.plan,cursor,m.snapshot.beginUtcMs,rate,next)==ElectricityStatus::Ok;
            if(next<=cursor)throw 1;
            if(priced!=previous.has_value()||(priced&&rate.compare(*previous)!=0)){
                settle(cursor);
                if(priced)previous=rate;else previous.reset();
                spanBegin=cursor;
            }
            cursor=next;
        }
        settle(limit);
    }
    void readSessionPlan(Model &m,const std::string &document){
        TariffDeclaration declared;
        JsonValue root;
        if(document.empty()||document.size()>tariffDeclarationMaxBytes||!parseJsonStrict(document,&root,nullptr)||
           !decodeTariffDeclaration(root,&declared,nullptr,[&]{return cancel_.load();})){
            m.planStatus="Saved tariff declaration unavailable or invalid.";return;
        }
        if(declared.plan.key!=m.preferences.sessionTariffKey){m.planStatus="Saved tariff plan key differs from the selected key.";return;}
        if(declared.confirmedUtc>m.snapshot.beginUtcMs/1000||m.preferences.confirmedUtc>m.snapshot.beginUtcMs/1000){
            m.planStatus="Tariff confirmation is after session start.";return;
        }
        const auto &p=declared.plan;
        if(declared.seasonalAllowance||declared.componentMultipliers||p.tiers!=TierMode::None||
           p.rounding!=TariffRounding::FinalDisplayOnly||p.hasDemand()||p.exportPayment||p.restrictedCreditAtClose||
           !p.taxPeriods.empty()||p.minimumCycleSubtotal||!p.cycleCharge.zero()||
           (p.subtotalMultiplier&&p.subtotalMultiplier->compare(decimal(1))!=0)||
           std::any_of(p.revisions.begin(),p.revisions.end(),[](const auto &r){return !r.chargePerCivilDay.zero();})){
            m.planStatus="Selected plan has bill components outside the board energy-only model.";return;
        }
        m.plan=std::move(declared.plan);
    }
    static bool advance(Model &m,const Job &job) {
        const auto &p=job.input;
        if(!p.utcMs||p.utcMs>lastUtcMs||p.monotonicMs<m.baseMono||p.monotonicMs<m.lastMono||p.utcMs<m.lastWall)return false;
        const auto elapsed=p.monotonicMs-m.baseMono;
        if(elapsed>lastUtcMs-m.snapshot.beginUtcMs)return false;
        const auto mapped=m.snapshot.beginUtcMs+elapsed;
        if((p.utcMs>mapped?p.utcMs-mapped:mapped-p.utcMs)>clockGuardMs)return false;
        auto &channel=m.channels[p.channel];
        if(channel.seen&&p.monotonicMs<=channel.previous.monotonicMs)return false;
        if(channel.seen&&channel.epoch==job.epoch&&channel.previous.milliwatts) {
            const auto dt=p.monotonicMs-channel.previous.monotonicMs;
            if(dt<=m.preferences.maximumGapMs) {
                ExactDecimal watts,wattMs,milliScale; ExactDecimal::parse("0.001",&milliScale);
                if(!decimal(*channel.previous.milliwatts).multiply(milliScale,&watts)||!watts.multiply(decimal(dt),&wattMs)||!m.energy.add(wattMs,&m.energy))throw 1;
                m.snapshot.coveredDeviceMs+=dt;
                const auto begin=m.snapshot.beginUtcMs+(channel.previous.monotonicMs-m.baseMono);
                if(m.plan)priceScheduledHold(m,begin,mapped,watts);
                else if(m.preferences.tariffEnabled && begin>=m.preferences.effectiveFromUtc*1000+clockGuardMs &&
                    mapped<=m.preferences.effectiveThroughUtc*1000 && clockGuardMs<=m.preferences.effectiveThroughUtc*1000-mapped) {
                    ExactDecimal priced; if(!wattMs.multiply(m.rate,&priced)||!m.cost.add(priced,&m.cost))throw 1;
                    m.snapshot.pricedDeviceMs+=dt;
                }
            }
        }
        channel.seen=true;channel.previous=p;channel.epoch=job.epoch;
        m.lastMono=p.monotonicMs;m.lastWall=p.utcMs;
        m.snapshot.throughUtcMs=mapped;m.snapshot.throughMonoMs=p.monotonicMs;
        m.snapshot.requestedDeviceMs=elapsed*m.snapshot.channels;
        return true;
    }
    void run(Model model,std::string tariffDocument) noexcept {
        NativeProcessScope original(nativeLife_.epoch());
        try {
            if(!model.preferences.sessionTariffKey.empty()){
                readSessionPlan(model,tariffDocument);
                model.snapshot.view=view(model);
                auto snapshot=std::make_shared<SessionEnergySnapshot>(model.snapshot);
                std::lock_guard<std::mutex> lock(mutex_);
                if(!nativeCurrent()||cancel_)return;
                snapshot->revision=published_->revision+1;published_=std::move(snapshot);
            }
            for(;;) {
                Job job;
                { std::unique_lock<std::mutex> lock(mutex_);ready_.wait_for(lock,std::chrono::milliseconds(25),[&]{return cancel_.load()||!queue_.empty();});if(!nativeCurrent()||cancel_)return;
                    if(queue_.empty())continue;
                    job=queue_.front();queue_.pop_front(); }
                if(!advance(model,job))model.snapshot.state=SessionEnergyState::ClockFault;
                model.snapshot.knownEnergyNumerator=model.energy.text();model.snapshot.knownCostNumerator=model.cost.text();
                {std::lock_guard<std::mutex> lock(mutex_);if(!nativeCurrent()||cancel_)return;
                    if(model.snapshot.state!=SessionEnergyState::Running){accepting_=false;dropped_+=queue_.size();queue_.clear();}
                    model.snapshot.dropped=dropped_;}
                model.snapshot.view=view(model);
                auto next=std::make_shared<SessionEnergySnapshot>(model.snapshot);
                { std::lock_guard<std::mutex> lock(mutex_); if(!nativeCurrent()||cancel_)return;
                  next->revision=published_->revision+1;published_=std::move(next);
                  if(model.snapshot.state!=SessionEnergyState::Running){cancel_=true;return;} }
            }
        } catch(...) {
            try { std::lock_guard<std::mutex> lock(mutex_); if(!nativeCurrent()||cancel_)return;
                accepting_=false;cancel_=true;dropped_+=queue_.size();queue_.clear();ready_.notify_all();
                auto fault=std::make_shared<SessionEnergySnapshot>(*published_);fault->state=SessionEnergyState::Capacity;fault->revision++;fault->dropped=dropped_;
                fault->view.lines.push_back("STOPPED: processing capacity; known prior snapshot retained, no automatic retry.");
                published_=std::move(fault);
            } catch(...) {cancel_=true;}
        }
    }
   public:
    ~EnergyOwner()override{stop();}
    bool start(uint64_t generation,uint64_t utc,uint64_t mono,unsigned channels,const ElectricityPreferences &p,
               PowerOrigin origin,std::string tariffDocument)override {
        std::lock_guard<std::mutex> life(lifecycle_);std::lock_guard<std::mutex> lock(mutex_);
        try{if(!nativeCurrent()||worker_.joinable()||!generation||generation<=generation_||!utc||utc>lastUtcMs||!channels||channels>64||!p.collectEnergy||!electricityPreferencesValid(p)||
            (origin!=PowerOrigin::ObservedTelemetry&&origin!=PowerOrigin::SyntheticFixture))return false;
        if(p.tariffEnabled&&p.confirmedUtc>utc/1000)return false;
        if(!nativeLife_.begin()){nativeCurrent();return false;}
        Model m;m.preferences=p;m.baseMono=m.lastMono=mono;m.lastWall=utc;m.channels.resize(channels);
        if(p.tariffEnabled&&!ExactDecimal::parse(p.ratePerKwh,&m.rate))return false;
        m.snapshot.state=SessionEnergyState::Running;m.snapshot.generation=generation;m.snapshot.channels=channels;
        m.snapshot.evidence={PowerBasis::GpuBoard,origin,"selected-gpu-boards/session-"+std::to_string(generation),origin==PowerOrigin::SyntheticFixture?"fixture.milliwatts":"native-nvml-milliwatts"};
        m.snapshot.beginUtcMs=m.snapshot.throughUtcMs=utc;m.snapshot.throughMonoMs=mono;m.snapshot.view=view(m);
        if(!nativeCurrent()||!nativeLife_.permitted())return false;
        generation_=generation;channels_=channels;epoch_=dropped_=0;cancel_=false;accepting_=true;published_=std::make_shared<const SessionEnergySnapshot>(m.snapshot);
            worker_=std::thread([this,m=std::move(m),doc=std::move(tariffDocument)]()mutable{run(std::move(m),std::move(doc));});return nativeCurrent()&&nativeLife_.permitted();
        } catch(...){accepting_=false;cancel_=true;return false;}
    }
    EnergyAdmission submit(uint64_t generation,SessionPowerInput input)override {
        std::lock_guard<std::mutex> lock(mutex_);
        if(!nativeCurrent()||!nativeLife_.permitted())return EnergyAdmission::Stopped;
        if(generation!=generation_)return EnergyAdmission::StaleGeneration;
        if(cancel_||!accepting_)return EnergyAdmission::Stopped;
        if(input.channel>=channels_)return EnergyAdmission::Invalid;
        if(queue_.size()>=128){++dropped_;++epoch_;return EnergyAdmission::Full;}
        try {queue_.push_back({input,epoch_});ready_.notify_one();return EnergyAdmission::Queued;}catch(...){++dropped_;++epoch_;return EnergyAdmission::Full;}
    }
    void requestStop()override {
        std::lock_guard<std::mutex> lock(mutex_);cancel_=true;accepting_=false;dropped_+=queue_.size();queue_.clear();
        try {auto stopped=std::make_shared<SessionEnergySnapshot>(*published_);stopped->state=SessionEnergyState::Stopped;stopped->dropped=dropped_;stopped->revision++;published_=std::move(stopped);}catch(...){}
        ready_.notify_all();
    }
    void stop()override {std::lock_guard<std::mutex> life(lifecycle_);requestStop();if(worker_.joinable())worker_.join();}
    std::shared_ptr<const SessionEnergySnapshot> snapshot()const override{
        auto &s=*const_cast<EnergyOwner *>(this);std::lock_guard<std::mutex> lock(s.mutex_);s.nativeCurrent();
        if(s.nativeLife_.current()&&!s.nativeLife_.permitted())return s.empty_;
        return s.cancel_&&s.published_->state==SessionEnergyState::Running?s.empty_:s.published_;
    }
};
}
std::unique_ptr<SessionEnergySink> makeSessionEnergyOwner(){return std::make_unique<EnergyOwner>();}
} // namespace om
