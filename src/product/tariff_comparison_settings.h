// Read-only scenario calculation from a saved tariff and user-entered power.
#pragma once

#include <array>
#include <memory>
#include <thread>
#include "dashboard.h"
#include "tariff_declaration.h"
#include "tariff_monthly_messages.h"
#include "tariff_comparison_messages.h"
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
#include "language_preferences.h"
#endif

namespace om {

class TariffComparisonSettings {
   public:
    bool visible = false;

    void open(const JsonValue &saved) {
        close();
        visible = true;
        TariffDeclaration checked;
        if (decodeTariffDeclaration(saved, &checked)) {
            declaration_ = std::move(checked);
            end_ = declaration_->opening.cycleEndUtcMs;
        }
    }

    void key(int key, uint64_t nowUtc, [[maybe_unused]] bool native = false) {
        if (key == 27) { close(); return; }
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        if (native) {
            if (!nativeGeometryUsable_) return;
            if (key == kKeyPageUp || key == kKeyPageDown) {
                nativeOffset_ = key == kKeyPageUp ? nativeOffset_ - (std::min)(nativeOffset_, nativePageStep_) :
                    (std::min)(nativeOffset_ + nativePageStep_, nativeMaximum_);
                return;
            }
        }
#endif
        if (!declaration_ || pending()) return;
        if (key == '\t' || key == kKeyUp || key == kKeyDown || key == kKeyBackTab) {
            focus_ = 1 - focus_;
            resetNativeOffset();
        } else if (key == kKeyLeft || key == kKeyRight) {
            if (!declaration_->resetSchedule) return;
            auto cycles = cycles_;
            if (key == kKeyLeft && cycles > 1) --cycles;
            if (key == kKeyRight && cycles < maxTariffComparisonCycles) ++cycles;
            if (cycles != cycles_) {
                end_ = tariffComparisonEnd(*declaration_, cycles);
                cycles_ = cycles;
                clearResult();
            }
        } else if (key == '\r' || key == '\n') {
            calculate(nowUtc);
        } else if (key == 8 || key == 127) {
            auto &value = input_[focus_];
            if (!value.empty()) value.pop_back();
            clearResult();
        } else if (key >= 32 && key <= 255) {
            auto &value = input_[focus_];
            // Keep an invalid byte or overflow marker so a malformed answer cannot become a valid prefix.
            if (value.size() <= (apparentRule() ? inputLimit_ * 2 + 1 : inputLimit_)) value.push_back(key <= 126 ? static_cast<char>(key) : '?');
            clearResult();
        }
    }

    void requestStop() {
        if (job_) job_->cancel.store(true, std::memory_order_relaxed);
    }

    void close() {
        requestStop();
        // Retain the one worker slot. Closing the page must not join a running calculation.
        visible = false;
        declaration_.reset();
        end_.reset();
        cycles_ = 1;
        focus_ = 0;
        input_ = {};
        notice_.reset();
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        nativeGeometryUsable_ = false;
        nativeMaximum_ = 0;
        nativePageStep_ = 1;
#endif
        resetNativeOffset();
    }

#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
    std::optional<std::string> renderNative(int columns, int rows, ColorLevel color,
                                            const LanguagePreferences &preferences) const;
#endif
    std::string render(int columns, int rows, ColorLevel color) const {
        using namespace dash_detail;
        using i18n::tariffComparisonEnglish;
        if ((rows && rows < 12) || columns < 60)
            return tariffComparisonEnglish(Key::ShortTitle) + "\n" + tariffComparisonEnglish(Key::Resize) + "\n" + tariffComparisonEnglish(Key::Back);
        const auto width = static_cast<size_t>(columns - 1);
        std::string out = paint(tariffComparisonEnglish(Key::Title), Tone::Canary, color) + "\n";
        if (!declaration_) {
            return out + tariffComparisonEnglish(Key::NeedDeclaration) + "\n" + tariffComparisonEnglish(Key::Back);
        }
        auto add = [&](const std::string &line) {
            for (const auto &part : wrapText(line, width)) out += part + "\n";
        };
        for (auto row : this->rows()) {
            if (row.status) row.arguments.emplace_back("status", electricityStatusName(*row.status));
            auto line = tariffComparisonEnglish(row.key, row.arguments);
            if (row.focus) line.insert(0, *row.focus ? "> " : "  ");
            if (row.dailyFee) line += " | " + i18n::tariffMonthlyEnglish(i18n::TariffMonthlyMessageKey::FeeLabel);
            add(line);
        }
        // No final LF. At 60 x 12 all 12 rows may already be in use.
        out += tariffComparisonEnglish(Key::Footer);
        return out;
    }

   private:
    using Key = i18n::TariffComparisonMessageKey;
    struct Row {
        Key key;
        i18n::MessageArguments arguments{};
        std::optional<ElectricityStatus> status{};
        std::optional<bool> focus{};
        bool dailyFee=false;
    };
    struct Job {
        std::atomic<bool> cancel{false}, done{false};
        std::thread worker;
        std::vector<Row> results;
        ~Job() {
            cancel.store(true, std::memory_order_relaxed);
            if (worker.joinable()) worker.join();
        }
    };

    static constexpr size_t inputLimit_ = 20;
    static constexpr size_t amountTextLimit_ = 48;  // at most two lines per result at 60 columns
    std::optional<TariffDeclaration> declaration_;
    std::optional<int64_t> end_;
    unsigned cycles_ = 1;
    size_t focus_ = 0;
    std::array<std::string, 2> input_;
    std::optional<Key> notice_;
    std::shared_ptr<Job> job_;
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
    mutable size_t nativeOffset_=0, nativeMaximum_=0, nativePageStep_=1;
    mutable bool nativeGeometryUsable_=false;
#endif

    void resetNativeOffset() {
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
        nativeOffset_ = 0;
#endif
    }

    std::vector<Row> rows() const {
        if (!declaration_) return {{Key::NeedDeclaration}};
        const auto &declaration = *declaration_;
        const bool currentJob = job_ && !job_->cancel.load(std::memory_order_relaxed);
        std::vector<Row> content;
        if (end_) content.push_back({Key::Span, {{"begin", std::to_string(declaration.opening.throughUtcMs)},
                                               {"end", std::to_string(*end_)}}});
        else content.push_back({Key::EndUnavailable});
        const bool net = declaration.plan.exportPayment.has_value();
        const bool independent = declaration.plan.demandReset.has_value();
        Row instruction{independent ? Key::IndependentDemand : net ? Key::NetInstruction : Key::Instruction};
        if (declaration.resetSchedule) {
            instruction.key = independent ? Key::IndependentDemandCycles : net ? Key::NetCycles : Key::Cycles;
            instruction.arguments = {{"count", std::to_string(cycles_)}, {"max", std::to_string(maxTariffComparisonCycles)}};
        }
        instruction.dailyFee = declaration.dailyFeeAllocation() == DailyFeeAllocation::ProrateByCycleMinutes;
        content.push_back(std::move(instruction));
        if (const auto *rule = apparentRule()) {
            content.push_back({Key::WithoutApparent, {{"power", input_[0]}}, {}, focus_ == 0});
            content.push_back({Key::WithApparent, {{"power", input_[1]}}, {}, focus_ == 1});
            if (!currentJob && !notice_) content.push_back({rule->powerFactorVaPlaces ? Key::ApparentFactorInput : Key::ApparentInput});
        } else {
            const bool signedDemand = net && independent;
            const auto without = signedDemand ? Key::WithoutSignedWatts : net ? Key::WithoutNetWatts : Key::WithoutWatts;
            const auto with = signedDemand ? Key::WithSignedWatts : net ? Key::WithNetWatts : Key::WithWatts;
            content.push_back({without, {{"watts", input_[0]}}, {}, focus_ == 0});
            content.push_back({with, {{"watts", input_[1]}}, {}, focus_ == 1});
        }
        // The worker's result storage is readable only after acquiring its completion flag.
        if (currentJob) {
            if (busy()) content.push_back({Key::Pending});
            else if (job_->results.empty()) content.push_back({Key::Failed});
            else content.insert(content.end(), job_->results.begin(), job_->results.end());
        } else if (notice_) content.push_back({*notice_});
        return content;
    }

    const DemandChargeRule *apparentRule() const {
        return declaration_ ? declaration_->plan.apparentDemandRule() : nullptr;
    }

    static bool parsePower(const std::string &text, ExactDecimal &value, bool signedNet=false) {
        if (text.empty() || text.size()>inputLimit_) return false;
        const bool plus=signedNet&&text.front()=='+';
        const size_t first=(plus||(signedNet&&text.front()=='-'))?1:0;
        if (text.find_first_not_of("0123456789.",first)!=std::string::npos) return false;
        return ExactDecimal::parse(plus?text.substr(1):text,&value);
    }

    bool busy() const { return job_ && !job_->done.load(std::memory_order_acquire); }
    bool pending() const { return busy() && !job_->cancel.load(std::memory_order_relaxed); }
    void clearResult() {
        if (!busy()) job_.reset();
        notice_.reset();
        resetNativeOffset();
    }

    void calculate(uint64_t nowUtc) {
        if (busy()) {
            notice_ = Key::RetryAfterCancel;
            return;
        }
        clearResult();
        if (!end_) {
            notice_ = Key::EndUnavailable;
            return;
        }
        std::array<ExactDecimal, 2> watts;
        std::array<std::optional<ExactDecimal>, 2> apparentVa;
        const auto *rule = apparentRule();
        const bool net=declaration_->plan.exportPayment.has_value();
        for (size_t i = 0; i < watts.size(); ++i) {
            const auto &value = input_[i];
            if (!rule) {
                if (parsePower(value,watts[i],net)) continue;
                notice_ = net ? Key::NeedNetWatts : Key::NeedWatts;
                return;
            }
            const auto separator = value.find_first_of("/@");
            ExactDecimal inputPower, va;
            if (separator == std::string::npos || !parsePower(value.substr(0, separator), watts[i]) ||
                !parsePower(value.substr(separator + 1), inputPower)) {
                notice_ = rule->powerFactorVaPlaces ? Key::NeedApparentFactor : Key::NeedApparent;
                return;
            }
            if (value[separator] == '/' && inputPower.compare(watts[i]) >= 0) va = std::move(inputPower);
            else if (value[separator] != '@' || !apparentDemandFromPowerFactor(*rule, watts[i], inputPower, va)) {
                notice_ = rule->powerFactorVaPlaces ? Key::NeedApparentFactor : Key::NeedApparent;
                return;
            }
            apparentVa[i] = std::move(va);
        }
        const auto &d = *declaration_;
        if (!nowUtc || nowUtc < d.confirmedUtc || nowUtc > 253402300799ULL) {
            notice_ = Key::Clock;
            return;
        }
        try {
            auto owned = std::make_shared<Job>();
            auto *job = owned.get();
            // The worker owns an immutable copy of the reviewed inputs and original decision time.
            job->worker = std::thread([job, d, watts, apparentVa, cycles = cycles_, decision = static_cast<int64_t>(nowUtc * 1000)] {
                try {
                    auto result = evaluate(d, watts, apparentVa, cycles, decision, job->cancel);
                    if (!job->cancel.load(std::memory_order_relaxed)) job->results = std::move(result);
                } catch (...) {}  // No partial comparison is published if evaluation fails.
                job->done.store(true, std::memory_order_release);
            });
            job_ = std::move(owned);
        } catch (...) {
            notice_ = Key::Failed;
        }
    }

    static std::vector<Row> evaluate(const TariffDeclaration &d, const std::array<ExactDecimal, 2> &watts,
                                             const std::array<std::optional<ExactDecimal>, 2> &apparentVa,
                                             unsigned cycles, int64_t decision, const std::atomic<bool> &cancel) {
        const auto result = compareTariffCycles(d, watts, cycles, decision, &cancel, apparentVa);
        if (result.status != ElectricityStatus::Ok) {
            const auto cycle = std::to_string(result.failedCycle);
            if (result.splitsChargedDay) return {{Key::ChargedDay, {{"cycle", cycle}}}};
            if (cycles > 1 && result.failedCycle)
                return {{Key::CycleStatus, {{"cycle", cycle}}, result.status}};
            return {{Key::ModelStatus, {}, result.status}};
        }
        std::string baseCharge, withCharge, change;
        if (!result.withoutMining.format(6, &baseCharge) ||
            !result.withMining.format(6, &withCharge) ||
            !result.difference.format(6, &change) ||
            baseCharge.size() > amountTextLimit_ || withCharge.size() > amountTextLimit_ ||
            change.size() > amountTextLimit_) {
            return {{Key::DisplayRange}};
        }
        const bool net=d.plan.exportPayment.has_value();
        const auto withoutKey=d.plan.restrictedCreditAtClose?Key::WithoutCreditCharge:net?Key::WithoutNetCharge:Key::WithoutCharge;
        const auto withKey=d.plan.restrictedCreditAtClose?Key::WithCreditCharge:net?Key::WithNetCharge:Key::WithCharge;
        return {{withoutKey, {{"amount", baseCharge}, {"currency", d.plan.currency}}},
                {withKey, {{"amount", withCharge}, {"currency", d.plan.currency}}},
                {Key::Difference, {{"amount", change}, {"currency", d.plan.currency}}}};
    }
};

}  // namespace om
