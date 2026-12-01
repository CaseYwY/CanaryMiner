#include "market_ticker_review.h"
#include "hash.h"
#include "json_dom.h"
#include "local_review_archive.h"
#include "market_asset_evidence.h"
#include "market_data.h"
#include "market_public_sample.h"
#include "public_json_process.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#if defined(_WIN32)
#include <shellapi.h>
#endif

namespace om {
namespace {

constexpr size_t maxTickerFileBytes=64*1024;
constexpr uint64_t maxUtc=253402300799ULL;
constexpr size_t tickerBodyBytes=1024*1024, tickerReportBytes=8192;
constexpr size_t tickerArchiveBytes=2*tickerBodyBytes+maxMarketAssetBodyBytes+tickerReportBytes+1024;
constexpr uint64_t maxCaptureMs=120000;
constexpr MarketFreshnessPolicy tickerCaptureV1Policy{120000,30000,false};
constexpr std::string_view tickerArchiveHeader="CANARY-MARKET-TICKER-REVIEW-1\n";
constexpr std::string_view tradeArchiveHeader="CANARY-MARKET-TRADE-REVIEW-1\n";
constexpr std::string_view tickerSampleHeader="CANARY-MARKET-TICKER-SAMPLE-1\n";
constexpr std::string_view tradeSampleHeader="CANARY-MARKET-TRADE-SAMPLE-1\n";
constexpr std::string_view tickerEvidenceHeader="CANARY-MARKET-TICKER-REVIEW-2\n";
constexpr std::string_view tradeEvidenceHeader="CANARY-MARKET-TRADE-REVIEW-2\n";
constexpr std::string_view tickerSampleEvidenceHeader="CANARY-MARKET-TICKER-SAMPLE-2\n";
constexpr std::string_view tradeSampleEvidenceHeader="CANARY-MARKET-TRADE-SAMPLE-2\n";
constexpr std::string_view tickerDnsEvidenceHeader="CANARY-MARKET-TICKER-REVIEW-3\n";
constexpr std::string_view tradeDnsEvidenceHeader="CANARY-MARKET-TRADE-REVIEW-3\n";
constexpr std::string_view tickerSampleDnsEvidenceHeader="CANARY-MARKET-TICKER-SAMPLE-3\n";
constexpr std::string_view tradeSampleDnsEvidenceHeader="CANARY-MARKET-TRADE-SAMPLE-3\n";

std::optional<std::filesystem::path> reviewFile(MarketTickerAction action, int argc, const char *const *argv) {
    if (argc!=4) return {};
#if defined(_WIN32)
    (void)argv;
    int count=0;
    struct NativeArguments {
        LPWSTR *values=nullptr;
        ~NativeArguments() { if (values) LocalFree(values); }
    } arguments{CommandLineToArgvW(GetCommandLineW(),&count)};
    const auto *a=arguments.values;
    if (!a || count!=argc || std::wstring_view(a[1])!=L"market-tickers" ||
        std::wstring_view(a[2])!=(action==MarketTickerAction::OpenReview?L"--open-review":L"--file") ||
        !a[3][0] || a[3][0]==L'-') return {};
    return std::filesystem::path(a[3]);
#else
    if (std::string_view(argv[1])!="market-tickers" ||
        std::string_view(argv[2])!=(action==MarketTickerAction::OpenReview?"--open-review":"--file") ||
        !argv[3][0] || argv[3][0]=='-') return {};
    return std::filesystem::path(argv[3]);
#endif
}

struct DeclaredObservation {
    uint64_t utc=0;
    const std::string *body=nullptr;
};

bool readObservation(const JsonValue *record,DeclaredObservation &out) {
    if (!record) return true;
    const auto *at=record->find("observed_utc"), *body=record->find("response_json");
    if (!record->isObject() || record->members.size()!=2 || !at || !at->asUint64(&out.utc) ||
        !out.utc || !body || !body->isString() || body->text.empty()) return false;
    out.body=&body->text;
    return true;
}

MarketDataResult<MarketQuote> declaredQuote(const DeclaredObservation &observation,PublicFeed feed,uint64_t cutoff) {
    if (!observation.body) return {};
    MarketParseContext context;
    context.request.feed=feed;
    context.receivedUtc=cutoff;
    context.generation=1;
    context.origin=MarketOrigin::DeclaredPayload;
    return parseMarketQuote({PublicHttpsStatus::Ok,200,*observation.body,observation.utc},context);
}

const char *gateAssetProblem(const JsonValue *record,uint64_t quoteUtc,uint64_t cutoff,DeclaredObservation &asset) {
    if (!record) return "metadata not supplied";
    if (!readObservation(record,asset) || !boundedPublicJson(*asset.body,maxMarketAssetBodyBytes)) return "invalid metadata record";
    if (asset.utc>cutoff) return "metadata observed after cutoff";
    if (asset.utc>quoteUtc) return "metadata observed after quote";
    if (cutoff-asset.utc>declaredTickerV1Policy.maxObservationAgeMs/1000) return "metadata outside declared age limit";
    if (!marketIdentityMatches(PublicFeed::GatePearlAsset,*asset.body)) return "asset metadata does not match Pearl mainnet";
    return nullptr;
}

void appendQuote(std::string &report,const char *label,const JsonValue *record,
                 const MarketDataResult<MarketQuote> &quote,const std::optional<ExactDecimal> &fresh,
                 const std::optional<uint64_t> &age) {
    report+=std::string(label)+": ";
    if (!record) report+="N/A (source not supplied)";
    else if (!quote.value) report+="N/A ("+std::string(marketDataStatusName(quote.status))+")";
    else {
        report+=fresh ? fresh->text() : "N/A (outside declared age limit)";
        report+=" | declared observation UTC "+std::to_string(quote.value->observation.observedUtc);
        if (age) report+=" | age at cutoff "+std::to_string(*age/1000)+" s";
    }
    report+='\n';
}

int reportError(const char *message,int code=3) {
    std::fprintf(stderr,"market-tickers: %s\n",message);
    return code;
}

PublicQuoteReport renderTickerCapture(const PublicTickerCapture &capture, std::string &report, bool sample) {
    using market_detail::marketSampleClockContinuous;
    const auto &gate=capture.gate, &kraken=capture.kraken;
    const market_detail::MarketSampleClock started{0,capture.startedUtc}, first{gate.elapsedMs,gate.receivedUtc},
        second{kraken.elapsedMs,kraken.receivedUtc}, cutoff{capture.elapsedMs,capture.cutoffUtc};
    if (!capture.startedUtc || capture.elapsedMs>maxCaptureMs ||
        gate.sentUtc<capture.startedUtc || gate.sentUtc>gate.receivedUtc ||
        kraken.sentUtc<gate.receivedUtc || kraken.sentUtc>kraken.receivedUtc ||
        !marketSampleClockContinuous(started,started,first) ||
        !marketSampleClockContinuous(started,first,second) ||
        !marketSampleClockContinuous(started,second,cutoff))
        return PublicQuoteReport::InvalidClock;
    const auto parse=[&](const PublicTickerReceipt &receipt, PublicFeed feed) {
        const MarketParseContext context{{feed},receipt.sentUtc,receipt.elapsedMs,1,MarketOrigin::ProviderResponse,
                                         MarketMinuteConvention::Unqualified,receipt.receivedUtc};
        return parseMarketQuote(receipt.response,context);
    };
    const auto pearl=parse(gate,PublicFeed::GatePearlTicker), fx=parse(kraken,PublicFeed::KrakenUsdtTicker);
    const auto latest=latestMarketReference(pearl.value?&*pearl.value:nullptr,fx.value?&*fx.value:nullptr,
                                            capture.cutoffUtc,capture.elapsedMs,tickerCaptureV1Policy);
    if (!latest.tokenUsd && !sample) return PublicQuoteReport::Incomplete;
    report=sample ? "Historical public ticker sample (ages at capture)\n" :
                    "Historical public ticker capture (ages at capture)\n";
    report+="Capture UTC "+std::to_string(capture.cutoffUtc)+" | no trade-event timestamps or current freshness claim\n";
    const auto append=[&](const char *label,const MarketDataResult<MarketQuote> &parsed,const PublicTickerReceipt &receipt,
                          const std::optional<ExactDecimal> &fresh) {
        report+=std::string(label)+": ";
        if (parsed.value) {
            const auto &quote=*parsed.value;
            report+=quote.last.text()+" | observed UTC "+std::to_string(quote.observation.observedUtc)+" | age at capture "+
                std::to_string(capture.cutoffUtc-quote.observation.observedUtc)+" s";
            if (!fresh) report+=" | outside age limit";
        } else {
            const auto *reason=parsed.status==MarketDataStatus::Transport ?
                publicHttpsStatusName(receipt.response.status) : marketDataStatusName(parsed.status);
            report+="N/A ("+std::string(reason)+")";
        }
        report+='\n';
        if (sample) appendPublicQuoteReceipt(report,receipt,false);
        else report+="  Request start UTC "+std::to_string(receipt.sentUtc)+" | receipt UTC "+
            std::to_string(receipt.receivedUtc)+'\n';
    };
    append("Gate Pearl mainnet PRL/USDT",pearl,gate,latest.tokenUsdt);
    append("Kraken USDT/USD",fx,kraken,latest.usdtUsd);
    report+="PRL/USD reference at capture: ";
    if (latest.tokenUsd) {
        report+=latest.tokenUsd->text()+'\n';
        return PublicQuoteReport::Complete;
    }
    const auto *unavailable="requires both valid, fresh observations";
    if (latest.usdStatus==MarketFreshness::Skew) unavailable="observations or receipts more than 30 s apart";
    else if (latest.tokenUsdt && latest.usdtUsd) unavailable="combined price exceeds arithmetic capacity";
    report+="N/A ("+std::string(unavailable)+")\n";
    return PublicQuoteReport::Incomplete;
}

PublicQuoteReport renderCapture(const PublicTickerCapture &capture,std::string &report,bool sample,bool evidence) {
    const auto result = capture.trades ? renderPublicTradeSample(capture,report,sample) : renderTickerCapture(capture,report,sample);
    if (evidence && result != PublicQuoteReport::InvalidClock) {
        const uint64_t unit = capture.trades ? 1000 : 1;
        if (!market_detail::appendMarketAssetEvidence(report, "Gate Pearl asset", PublicFeed::GatePearlAsset,
                capture.gate.response, capture.gate.sentUtc / unit, capture.gate.receivedUtc / unit))
            return PublicQuoteReport::InvalidEvidence;
        market_detail::appendMarketDnsEvidence(report, capture.dnsSelection);
    }
    return result;
}

void encodeTickerReceipt(std::string &bytes,const PublicTickerReceipt &receipt) {
    bytes+=std::to_string(receipt.sentUtc)+'\n'+std::to_string(receipt.response.observedUtc)+'\n'+
        std::to_string(receipt.receivedUtc)+'\n'+std::to_string(receipt.elapsedMs+1)+'\n'+
        std::to_string(receipt.response.body.size())+'\n'+receipt.response.body;
}

bool decodeTickerReceipt(const std::string &bytes,size_t &offset,PublicTickerReceipt &receipt,bool trades) {
    using local_review_archive::readArchiveNumber;
    int64_t sent=0, observed=0, received=0, elapsed=0;
    std::string body;
    const auto clockLimit=trades ? market_detail::maxMarketUtcMs : maxUtc;
    if (!readArchiveNumber(bytes,offset,clockLimit,sent) || !readArchiveNumber(bytes,offset,maxUtc,observed) ||
        !readArchiveNumber(bytes,offset,clockLimit,received) || !readArchiveNumber(bytes,offset,maxCaptureMs+1,elapsed) ||
        !local_review_archive::readArchivePart(bytes,offset,trades?maxPublicTradeBodyBytes:tickerBodyBytes,body)) return false;
    receipt={static_cast<uint64_t>(sent),static_cast<uint64_t>(received),static_cast<uint64_t>(elapsed-1),
             {PublicHttpsStatus::Ok,200,std::move(body),static_cast<uint64_t>(observed)}};
    return true;
}

constexpr size_t responseWireOverhead=128;

bool encodeSampleReceipt(std::string &bytes,const PublicTickerReceipt &receipt,size_t bodyLimit) {
    std::string wire;
    if (receipt.response.status==PublicHttpsStatus::Unreaped || receipt.response.body.size()>bodyLimit ||
        !encodePublicJsonResponse(receipt.response,&wire) || wire.size()>bodyLimit+responseWireOverhead)
        return false;
    bytes+=std::to_string(receipt.sentUtc)+'\n'+std::to_string(receipt.receivedUtc)+'\n'+
        std::to_string(receipt.elapsedMs+1)+'\n'+std::to_string(wire.size())+'\n'+wire;
    return true;
}

bool decodeSampleReceipt(const std::string &bytes,size_t &offset,PublicTickerReceipt &receipt,bool trades) {
    using local_review_archive::readArchiveNumber;
    const auto clockLimit=trades ? market_detail::maxMarketUtcMs : maxUtc;
    const auto bodyLimit=trades ? maxPublicTradeBodyBytes : tickerBodyBytes;
    int64_t sent=0,received=0,elapsed=0;
    std::string wire,canonical;
    PublicJsonResponse response;
    if (!readArchiveNumber(bytes,offset,clockLimit,sent) || !readArchiveNumber(bytes,offset,clockLimit,received) ||
        !readArchiveNumber(bytes,offset,maxCaptureMs+1,elapsed) ||
        !local_review_archive::readArchivePart(bytes,offset,bodyLimit+responseWireOverhead,wire) ||
        !decodePublicJsonResponse(wire,bodyLimit,&response) || response.status==PublicHttpsStatus::Unreaped ||
        !encodePublicJsonResponse(response,&canonical) || canonical!=wire)
        return false;
    receipt={static_cast<uint64_t>(sent),static_cast<uint64_t>(received),static_cast<uint64_t>(elapsed-1),
             std::move(response)};
    return true;
}

const char *replayTickerCapture(const std::string &bytes,uint64_t nowMs,std::string &report) {
    using local_review_archive::readArchiveNumber;
    const auto raw=std::string_view(bytes);
    struct Format {
        std::string_view header;
        bool trades, sample, evidence;
        bool dnsRecorded = false;
    };
    constexpr Format formats[] = {
        {tickerArchiveHeader, false, false, false}, {tradeArchiveHeader, true, false, false},
        {tickerSampleHeader, false, true, false}, {tradeSampleHeader, true, true, false},
        {tickerEvidenceHeader, false, false, true}, {tradeEvidenceHeader, true, false, true},
        {tickerSampleEvidenceHeader, false, true, true}, {tradeSampleEvidenceHeader, true, true, true},
        {tickerDnsEvidenceHeader, false, false, true, true}, {tradeDnsEvidenceHeader, true, false, true, true},
        {tickerSampleDnsEvidenceHeader, false, true, true, true}, {tradeSampleDnsEvidenceHeader, true, true, true, true},
    };
    const auto format = std::find_if(std::begin(formats), std::end(formats), [&](const Format &candidate) {
        return raw.substr(0, candidate.header.size()) == candidate.header;
    });
    if (format == std::end(formats)) return "ticker review archive unavailable or invalid";
    const auto [header, trades, sample, evidence, dnsRecorded] = *format;
    auto offset=header.size();
    const auto clockLimit=trades ? market_detail::maxMarketUtcMs : maxUtc;
    int64_t started=0, cutoff=0, elapsed=0;
    PublicTickerCapture capture;
    capture.trades=trades;
    std::string savedReport;
    const auto readReceipt=sample ? decodeSampleReceipt : decodeTickerReceipt;
    if (!readArchiveNumber(bytes,offset,clockLimit,started) || !readArchiveNumber(bytes,offset,clockLimit,cutoff) ||
        !readArchiveNumber(bytes,offset,maxCaptureMs+1,elapsed) ||
        (dnsRecorded && !market_detail::readMarketDnsEvidence(bytes,offset,capture.dnsSelection)) ||
        !readReceipt(bytes,offset,capture.gate,trades) || !readReceipt(bytes,offset,capture.kraken,trades) ||
        (!evidence && capture.gate.response.status == PublicHttpsStatus::AssetObservation) ||
        capture.kraken.response.status == PublicHttpsStatus::AssetObservation ||
        (evidence && !market_detail::readMarketAssetEvidence(bytes, offset, maxUtc, capture.gate.response)) ||
        !local_review_archive::readArchivePart(bytes,offset,tickerReportBytes,savedReport) ||
        bytes.size()-offset!=65 || bytes.back()!='\n' ||
        bytes.compare(offset,64,sha256Hex(bytes.substr(0,offset)))!=0)
        return "ticker review archive unavailable or invalid";
    capture.startedUtc=static_cast<uint64_t>(started);
    capture.cutoffUtc=static_cast<uint64_t>(cutoff);
    capture.elapsedMs=static_cast<uint64_t>(elapsed-1);
    const auto now=trades ? nowMs : nowMs/1000;
    const auto *invalid=trades ? "invalid times or incomplete fresh trade pair at capture" :
                                 "invalid times or incomplete fresh ticker pair at capture";
    if (!now || now>clockLimit || capture.cutoffUtc>now) return invalid;
    const auto rendered=renderCapture(capture,report,sample,evidence);
    if (rendered == PublicQuoteReport::InvalidEvidence) return "saved Gate asset metadata evidence is invalid";
    if (rendered==PublicQuoteReport::InvalidClock || (!sample && rendered!=PublicQuoteReport::Complete)) return invalid;
    return report==savedReport?nullptr:"saved ticker report differs from the recalculated report";
}

int writeTickerReport(const std::string &report) {
    return std::fwrite(report.data(),1,report.size(),stdout)==report.size() && std::fflush(stdout)==0 ? 0 : 1;
}

}  // namespace

void appendPublicQuoteReceipt(std::string &report,const PublicTickerReceipt &receipt,bool trades) {
    const char *unit=trades ? " UTC ms " : " UTC ";
    report+="  Request start"+std::string(unit)+std::to_string(receipt.sentUtc)+" | receipt"+unit+
        std::to_string(receipt.receivedUtc);
    if (receipt.response.httpStatus && receipt.response.status!=PublicHttpsStatus::Ok)
        report+=" | HTTP "+std::to_string(receipt.response.httpStatus);
    if (receipt.response.retryAfterSeconds)
        report+=" | Retry-After "+std::to_string(receipt.response.retryAfterSeconds)+" s";
    report+='\n';
}

int savePublicTickerReview(const std::string &name, const PublicTickerCapture &capture,
                           const NativeProcessLifetime &lifetime, const volatile sig_atomic_t *stop,
                           bool saveIncomplete) {
    using local_review_archive::ReviewSave;
    const auto stopped=[&] { return market_detail::marketSampleStopped(stop) || !lifetime.permitted(); };
    const auto interrupted=[&] {
        return lifetime.permitted()?reportError("sample cancelled",130):reportError("helper ownership uncertain");
    };
    if (stopped()) return interrupted();
    std::string report;
    const auto bodyLimit=capture.trades ? maxPublicTradeBodyBytes : tickerBodyBytes;
    const auto rendered=renderCapture(capture,report,saveIncomplete,true);
    const bool valid=capture.gate.response.body.size()<=bodyLimit && capture.kraken.response.body.size()<=bodyLimit &&
        rendered!=PublicQuoteReport::InvalidClock && (saveIncomplete || rendered==PublicQuoteReport::Complete) &&
        report.size()<=tickerReportBytes;
    if (stopped()) return interrupted();
    if (rendered == PublicQuoteReport::InvalidEvidence) return reportError("could not save quote: invalid Gate asset metadata evidence");
    if (!valid && saveIncomplete) return reportError("could not save quote sample: invalid clocks or responses");
    if (!valid) return reportError(capture.trades ? "could not save trade review: both valid, fresh, aligned trades required" :
        "could not save ticker review: both valid, fresh, aligned observations required");
    if (capture.dnsSelection == market_detail::MarketDnsSelection::Unrecorded)
        return reportError("could not save quote: missing DNS selection");
    std::string bytes(saveIncomplete ? (capture.trades ? tradeSampleDnsEvidenceHeader : tickerSampleDnsEvidenceHeader) :
                                        (capture.trades ? tradeDnsEvidenceHeader : tickerDnsEvidenceHeader));
    bytes+=std::to_string(capture.startedUtc)+'\n'+std::to_string(capture.cutoffUtc)+'\n'+
        std::to_string(capture.elapsedMs+1)+'\n'+std::to_string(static_cast<unsigned>(capture.dnsSelection))+'\n';
    if (saveIncomplete) {
        if (!encodeSampleReceipt(bytes,capture.gate,bodyLimit) || !encodeSampleReceipt(bytes,capture.kraken,bodyLimit))
            return reportError("could not save quote sample: invalid response receipt");
    } else {
        encodeTickerReceipt(bytes,capture.gate);
        encodeTickerReceipt(bytes,capture.kraken);
    }
    market_detail::encodeMarketAssetEvidence(bytes, capture.gate.response);
    bytes+=std::to_string(report.size())+'\n'+report;
    const auto state=local_review_archive::saveWhileActive(name,tickerReviewExtension,
        bytes+sha256Hex(bytes)+'\n',tickerArchiveBytes,stopped);
    if (state==ReviewSave::Stopped) return interrupted();
    if (state==ReviewSave::Uncertain)
        return reportError("archive publication or cleanup is uncertain; inspect the review and its temporary file");
    if (state!=ReviewSave::Written) return reportError("could not create the new ticker archive; any existing archive was preserved");
    if (const auto written=writeTickerReport(report)) return written;
    return rendered==PublicQuoteReport::Complete ? 0 : 3;
}

int commandTickerFile(MarketTickerAction action,int argc,const char *const *argv,const volatile sig_atomic_t *stop) {
    const auto stopped=[&] { return stop && *stop; };
    const auto cancelled=[] { return reportError("review cancelled",130); };
    if (stopped()) return cancelled();
    try {
        const auto path=reviewFile(action,argc,argv);
        if (!path) return reportError("invalid arguments; use market-tickers --help",2);
        std::string text;
        const bool open=action==MarketTickerAction::OpenReview;
        const auto read=readLocalReviewInput(*path,open?tickerArchiveBytes:maxTickerFileBytes,text);
        if (stopped()) return cancelled();
        if (!read) return reportError("input file unavailable, oversized or unsuitable");
        const auto nowMs=market_detail::marketUtcClockMs();
        if (open) {
            std::string report;
            const auto *problem=replayTickerCapture(text,nowMs,report);
            if (stopped()) return cancelled();
            if (problem) return reportError(problem);
            return writeTickerReport(report);
        }

        JsonValue root;
        if (!parseJsonStrict(text,&root,nullptr,{maxTickerFileBytes,64}) || !root.isObject())
            return reportError("invalid ticker review document");
        const auto *version=root.find("schema_version"), *asOf=root.find("as_of_utc");
        const auto *gate=root.find("gate"), *kraken=root.find("kraken"), *asset=root.find("gate_asset");
        uint64_t schema=0, cutoff=0;
        if (!version || !version->asUint64(&schema) || (schema!=1 && schema!=2) || !asOf || !asOf->asUint64(&cutoff) ||
            !cutoff || cutoff>maxUtc || (!gate && !kraken) || (asset && (schema!=2 || !gate)) ||
            root.members.size()!=2u+static_cast<unsigned>(gate!=nullptr)+static_cast<unsigned>(kraken!=nullptr)+static_cast<unsigned>(asset!=nullptr))
            return reportError("invalid ticker review document");
        const auto now=nowMs/1000;
        if (!now || now>maxUtc || cutoff>now)
            return reportError("declared review cutoff is in the future or local UTC is unavailable");
        DeclaredObservation gateQuote,krakenQuote;
        if (!readObservation(gate,gateQuote) || gateQuote.utc>cutoff)
            return reportError("invalid Gate observation record");
        if (!readObservation(kraken,krakenQuote) || krakenQuote.utc>cutoff)
            return reportError("invalid Kraken observation record");
        auto pearl=declaredQuote(gateQuote,PublicFeed::GatePearlTicker,cutoff);
        const auto fx=declaredQuote(krakenQuote,PublicFeed::KrakenUsdtTicker,cutoff);
        std::string identityLine;
        if (schema==2 && gate) {
            DeclaredObservation metadata;
            identityLine="Declared Gate asset identity: ";
            if (const auto *problem=gateAssetProblem(asset,gateQuote.utc,cutoff,metadata)) {
                pearl={MarketDataStatus::Identity,std::nullopt};
                identityLine+="N/A ("+std::string(problem)+")\n";
            } else {
                identityLine+="checked | declared metadata observation UTC "+std::to_string(metadata.utc)+"\n";
            }
        }
        const auto latest=declaredMarketReference(pearl.value ? &*pearl.value : nullptr,
                                                   fx.value ? &*fx.value : nullptr,cutoff);
        std::string report="Historical ticker review from declared payloads (offline)\n";
        report+="Declared cutoff UTC "+std::to_string(cutoff)+" | no trade-event timestamps or current freshness claim\n";
        report+="Displayed prices use the declared providers' last-trade values.\n";
        report+=identityLine;
        appendQuote(report,"Declared Gate Pearl mainnet PRL/USDT",gate,pearl,latest.tokenUsdt,latest.tokenObservationAgeMs);
        appendQuote(report,"Declared Kraken USDT/USD",kraken,fx,latest.usdtUsd,latest.fxObservationAgeMs);
        report+="Declared PRL/USD reference at cutoff: ";
        if (latest.tokenUsd) report+=latest.tokenUsd->text();
        else if (latest.usdStatus==MarketFreshness::Skew)
            report+="N/A (observations more than "+std::to_string(declaredTickerV1Policy.maxCrossFeedSkewMs/1000)+" s apart)";
        else
            report+="N/A (requires both valid observations within "+
                std::to_string(declaredTickerV1Policy.maxObservationAgeMs/1000)+" s of cutoff)";
        report+='\n';
        if (stopped()) return cancelled();
        if (const auto write=writeTickerReport(report)) return write;
        return latest.tokenUsd ? 0 : 3;
    } catch (...) {
        return stopped() ? cancelled() : reportError("could not review ticker file");
    }
}

}  // namespace om
