#include "product/optimization_schedule.h"
#include "product_test_util.h"
#include <functional>
#include <vector>
using namespace om;
namespace {
using S=OptimizationScheduleState;using O=OptimizationOutcome;using C=OptimizationCompletion;
constexpr int64_t T=1793145600000LL;
constexpr uint64_t startUtcSeconds=static_cast<uint64_t>(T)/1000;
OptimizationTime at(uint64_t elapsed){return {T+static_cast<int64_t>(elapsed),1000+elapsed};}
OptimizationSchedulePolicy policy(){OptimizationSchedulePolicy p;p.enabled=true;p.evaluationMs=10000;p.marketRefreshMs=p.retestReviewMs=60000;p.retryMs=1000;p.operationTimeoutMs=500;p.maximumRetries=2;return p;}
bool empty(const OptimizationSchedulePoll &p){for(const auto &request:p.requests)if(request)return false;return true;}
}
int main(){
    SessionIntent session;const auto token=session.explicitStart();
    {OptimizationSchedule off({},session,token);CHECK(!off.start(at(0))&&off.snapshot().state==S::Disabled&&empty(off.poll(at(1))));}
    {OptimizationSchedule stopped(policy(),session,token);stopped.requestStop();CHECK(!stopped.start(at(0))&&stopped.snapshot().state==S::Stopped);}
    {OptimizationSchedule missing(policy(),session,{});CHECK(!missing.start(at(0))&&missing.snapshot().state==S::Stopped);}
    for(auto change:std::vector<std::function<void(OptimizationSchedulePolicy &)>>{
        [](auto &p){p.marketRefreshMs=59999;},[](auto &p){p.marketRefreshMs=86400001;},[](auto &p){p.evaluationMs=999;},[](auto &p){p.evaluationMs=86400001;},
        [](auto &p){p.retestReviewMs=1;},[](auto &p){p.retestReviewMs=2592000001ULL;},[](auto &p){p.retryMs=999;},[](auto &p){p.retryMs=3600001;},
        [](auto &p){p.operationTimeoutMs=499;},[](auto &p){p.operationTimeoutMs=60001;},[](auto &p){p.maximumRetries=4;},
        [](auto &p){p.marketLookbackMinutes=0;},[](auto &p){p.marketLookbackMinutes=720;},
        [](auto &p){p.marketOperationTimeoutMs=499;},[](auto &p){p.marketOperationTimeoutMs=600001;}}){
        auto p=policy();change(p);OptimizationSchedule invalid(p,session,token);CHECK(!validOptimizationSchedulePolicy(p)&&!invalid.start(at(0))&&invalid.snapshot().state==S::Faulted);}
    // Initial market/evaluation requests have independent flights and schedules. Retesting starts as a later review reminder.
    {OptimizationSchedule q(policy(),session,token);CHECK(q.snapshot().state==S::Dormant&&empty(q.poll(at(0)))&&q.start(at(0))&&!q.start(at(0)));
        auto poll=q.poll(at(0));CHECK(poll.requests[0]&&poll.requests[1]&&!poll.requests[2]);const auto market=*poll.requests[0],eval=*poll.requests[1];
        CHECK(market.generation==token.epoch&&market.sequence!=eval.sequence&&market.deadlineMonoMs==1500&&market.attempt==0);
        CHECK(market.marketWindow&&market.marketWindow->endUtc==startUtcSeconds-60&&
              market.marketWindow->startUtc==market.marketWindow->endUtc-8*3600&&!eval.marketWindow);
        CHECK(empty(q.poll(at(0)))&&q.complete(market,O::Complete,at(50))==C::Accepted&&q.complete(eval,O::Retryable,at(50))==C::Accepted);
        CHECK(q.snapshot().lanes[0].dueMonoMs==61000&&q.snapshot().lanes[1].dueMonoMs==2050&&empty(q.poll(at(1049))));
        poll=q.poll(at(1050));CHECK(poll.requests[1]&&poll.requests[1]->attempt==1&&!poll.requests[0]);const auto retry=*poll.requests[1];
        auto forged=retry;forged.issued.utcMs++;CHECK(q.complete(forged,O::Complete,at(1100))==C::WrongTicket&&q.snapshot().lanes[1].pending);
        CHECK(q.complete(retry,O::Retryable,at(1100))==C::Accepted);poll=q.poll(at(2100));CHECK(poll.requests[1]&&poll.requests[1]->attempt==2);
        CHECK(q.complete(*poll.requests[1],O::Retryable,at(2150))==C::Accepted&&q.snapshot().lanes[1].retriesUsed==0&&q.snapshot().lanes[1].dueMonoMs==11000);
        CHECK(empty(q.poll(at(9999))));poll=q.poll(at(10000));CHECK(poll.requests[1]&&poll.requests[1]->attempt==0);
        CHECK(q.complete(retry,O::Complete,at(10000))==C::WrongTicket&&q.complete(*poll.requests[1],O::Rejected,at(10010))==C::Accepted);
        poll=q.poll(at(60000));CHECK(poll.requests[0]&&poll.requests[1]&&poll.requests[2]);
        CHECK(q.complete(*poll.requests[2],O::Retryable,at(60001))==C::Accepted&&q.snapshot().lanes[2].dueMonoMs==121000&&q.snapshot().lanes[2].retriesUsed==0);}
    // The retry crosses the settlement guard and keeps the target from the original attempt.
    {auto config=policy();config.marketLookbackMinutes=61;config.retryMs=5000;OptimizationSchedule q(config,session,token);
        CHECK(q.start(at(0)));config.marketLookbackMinutes=1;
        const auto market=q.poll(at(4999)).requests[0].value();
        CHECK(market.marketWindow&&market.marketWindow->endUtc==startUtcSeconds-60&&
              market.marketWindow->startUtc==market.marketWindow->endUtc-61*60);
        auto changed=market;changed.marketWindow.value().endUtc+=60;
        CHECK(q.complete(changed,O::Complete,at(5000))==C::WrongTicket&&q.snapshot().lanes[0].pending);
        changed=market;changed.marketWindow.reset();
        CHECK(q.complete(changed,O::Complete,at(5000))==C::WrongTicket);
        CHECK(q.complete(market,O::Retryable,at(5000))==C::Accepted);
        CHECK(!q.poll(at(9999)).requests[0]);const auto retry=q.poll(at(10000)).requests[0].value();
        CHECK(retry.attempt==1&&retry.sequence!=market.sequence&&retry.marketWindow==market.marketWindow);
        CHECK(q.complete(market,O::Complete,at(10001))==C::WrongTicket);
        CHECK(q.complete(retry,O::Complete,at(10001))==C::Accepted);
        const auto almost=q.poll(at(64998));
        CHECK(!almost.requests[0]&&almost.requests[2]&&!almost.requests[2]->marketWindow);
        const auto next=q.poll(at(64999));
        CHECK(next.requests[0]&&next.requests[0]->attempt==0&&next.requests[0]->marketWindow&&
              next.requests[0]->marketWindow->endUtc==startUtcSeconds&&
              next.requests[0]->marketWindow->startUtc==startUtcSeconds-61*60);
    }
    for(unsigned minutes:{1u,719u}){
        auto config=policy();config.marketLookbackMinutes=minutes;OptimizationSchedule q(config,session,token);
        CHECK(q.start(at(5000)));const auto market=q.poll(at(5000)).requests[0];
        CHECK(market&&market->marketWindow&&market->marketWindow->endUtc==startUtcSeconds&&
              market->marketWindow->startUtc==startUtcSeconds-minutes*60);
    }
    {OptimizationSchedulePolicy config;config.enabled=true;OptimizationSchedule q(config,session,token);
        CHECK(q.start(at(5000)));const auto initial=q.poll(at(5000)).requests[0].value();
        CHECK(q.complete(initial,O::Complete,at(5001))==C::Accepted);
        CHECK(!q.poll(at(3604999)).requests[0]);const auto hourly=q.poll(at(3605000)).requests[0];
        CHECK(hourly&&hourly->marketWindow&&hourly->marketWindow->endUtc==startUtcSeconds+3600&&
              hourly->marketWindow->startUtc==startUtcSeconds-7*3600);}
    {auto config=policy();config.marketLookbackMinutes=719;OptimizationSchedule q(config,session,token);
        const OptimizationTime early{43205000,1000};
        CHECK(q.start(early));const auto invalid=q.poll(early);
        CHECK(invalid.state==S::ClockFault&&empty(invalid)&&!q.snapshot().lanes[0].pending);}
    // Expiry revokes a request exactly once, but cannot manufacture reaping or free a slot for overlapping replacement.
    {OptimizationSchedule q(policy(),session,token);CHECK(q.start(at(0)));const auto first=q.poll(at(0));const auto market=*first.requests[0];
        CHECK(q.complete(*first.requests[1],O::Complete,at(1))==C::Accepted);auto p=q.poll(at(499));CHECK(!p.cancellations[0]);
        p=q.poll(at(500));CHECK(p.cancellations[0]&&p.cancellations[0]->sequence==market.sequence&&q.snapshot().lanes[0].pending&&q.snapshot().lanes[0].cancellationRequested);
        CHECK(!q.poll(at(501)).cancellations[0]);p=q.poll(at(200000));CHECK(!p.requests[0]&&q.snapshot().lanes[0].pending->sequence==market.sequence&&p.requests[1]&&p.requests[2]);
        CHECK(q.complete(market,O::Complete,at(200001))==C::Expired&&q.snapshot().lanes[0].lastExpired&&!q.snapshot().lanes[0].pending);
        p=q.poll(at(201001));CHECK(p.requests[0]&&p.requests[0]->attempt==1&&p.requests[0]->sequence!=market.sequence&&
                                  p.requests[0]->marketWindow==market.marketWindow);
        CHECK(q.complete(market,O::Complete,at(201002))==C::WrongTicket);}
    // A completion at/after deadline is expired even if the owner has not polled to discover the timeout.
    {OptimizationSchedule q(policy(),session,token);CHECK(q.start(at(0)));auto p=q.poll(at(0));CHECK(q.complete(*p.requests[0],O::Complete,at(500))==C::Expired);
        const auto next=q.poll(at(1500));CHECK(next.requests[0]&&next.requests[0]->attempt==1);}
    // Unreaped faults all lanes, including a late timed-out flight; no new instance start on this object can restore it.
    {OptimizationSchedule q(policy(),session,token);CHECK(q.start(at(0)));auto p=q.poll(at(0));q.poll(at(500));
        CHECK(q.complete(*p.requests[0],O::Unreaped,at(501))==C::Faulted&&q.snapshot().state==S::Faulted&&q.snapshot().unreaped&&!q.start(at(600)));
        CHECK(empty(q.poll(at(700)))&&q.snapshot().lanes[1].cancellationRequested);}
    // Cancellation settles a flight without retrying it; regular scheduling has no missed-period catch-up burst.
    {auto config=policy();config.maximumRetries=0;config.retestReviewMs=0;OptimizationSchedule q(config,session,token);CHECK(q.start(at(0)));auto p=q.poll(at(0));
        CHECK(q.complete(*p.requests[0],O::Retryable,at(1))==C::Accepted&&q.complete(*p.requests[1],O::Cancelled,at(1))==C::Accepted);
        CHECK(empty(q.poll(at(9999))));p=q.poll(at(86400000));CHECK(p.requests[0]&&p.requests[1]&&!p.requests[2]);
        CHECK(q.complete(*p.requests[1],O::Complete,at(86400001))==C::Accepted&&q.snapshot().lanes[1].dueMonoMs==86411000&&empty(q.poll(at(86400002))));}
    // UTC and monotonic time are anchored together: small per-call errors cannot accumulate into a fresh-looking schedule.
    for(unsigned fault=0;fault<4;++fault){OptimizationSchedule q(policy(),session,token);CHECK(q.start(at(0)));q.poll(at(0));
        auto now=at(1);if(fault==0)now.utcMs=T-1;if(fault==1)now.monotonicMs=999;if(fault==2)now.utcMs+=2001;if(fault==3)now.monotonicMs+=2001;
        const auto p=q.poll(now);CHECK(p.state==S::ClockFault&&empty(p)&&p.cancellations[0]&&p.cancellations[1]&&!q.start(at(10)));}
    {OptimizationSchedule q(policy(),session,token);CHECK(q.start(at(0)));q.poll({T+1000,1000});q.poll({T+2000,1000});
        CHECK(q.poll({T+2001,1000}).state==S::ClockFault);}
    {auto config=policy();config.retestReviewMs=0;OptimizationSchedule q(config,session,token);OptimizationTime now{T,UINT64_MAX-100};CHECK(q.start(now));
        const auto p=q.poll(now);CHECK(p.state==S::ClockFault&&empty(p));}
    {auto config=policy();config.retestReviewMs=0;config.evaluationMs=120000;
        OptimizationSchedule q(config,session,token);const OptimizationTime now{T,UINT64_MAX-100000};
        CHECK(q.start(now));const auto p=q.poll(now);
        CHECK(p.state==S::ClockFault&&empty(p)&&!p.cancellations[0]&&!q.snapshot().lanes[0].pending);}
    // Stop precedes clock/fault/result activity and a new explicit session cannot revive old tickets.
    {OptimizationSchedule q(policy(),session,token);CHECK(q.start(at(0)));const auto p=q.poll(at(0));session.stop();const auto stopped=q.poll(at(1));
        CHECK(stopped.state==S::Stopped&&empty(stopped)&&stopped.cancellations[0]&&stopped.cancellations[1]);
        CHECK(q.complete(*p.requests[0],O::Unreaped,at(2))==C::Stopped&&q.snapshot().unreaped&&q.snapshot().state==S::Stopped);
        session.explicitStart();CHECK(empty(q.poll(at(3)))&&!q.start(at(3))&&q.complete(*p.requests[1],O::Complete,at(4))==C::Stopped);}
    {SessionIntent fresh;const auto t=fresh.explicitStart();OptimizationSchedule q(policy(),fresh,t);CHECK(q.start(at(0)));q.poll({T-1,1000});fresh.stop();CHECK(q.poll(at(0)).state==S::Stopped);}
    return finishTests("optimization schedule");
}
