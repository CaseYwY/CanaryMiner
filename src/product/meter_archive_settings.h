#pragma once

#include "dashboard.h"
#include "meter_archive_protocol.h"
#include "native_process_admission.h"

#include <atomic>
#include <functional>
#include <memory>
#include <thread>

namespace om {

using MeterArchiveRead = std::function<std::string(const meter_archive::Selection &, const std::atomic<bool> &)>;

class MeterArchiveSettings {
public:
    bool visible = false;
    MeterArchiveRead read;

    void open() {
        close();
        visible = true;
    }

    void openSelected(std::string path, std::string previous = {}) {
        open();
        selection_ = {std::move(path), std::move(previous)};
        page_ = Page::Selected;
    }

    void close() {
        if (job_) job_->cancel.store(true);
        visible = false;
        resetPage();
        // Keep a cancelled worker in the one slot until it returns. Closing never joins it.
        poll();
    }

    void poll() {
        if (!job_ || !job_->done.load(std::memory_order_acquire)) return;
        if (visible && page_ == Page::Reading && !job_->cancel.load()) {
            report_ = std::move(job_->result);
            page_ = report_.empty() ? Page::Failed : Page::Ready;
        }
        job_.reset();
    }

    // True requests the normal session stop. An editor owns all printable keys, including q/Q.
    bool key(int key) {
        poll();
        if (key == 3 || (!editing() && (key == 'q' || key == 'Q'))) {
            close();
            return true;
        }
        if (editing()) {
            edit(key);
        } else if (key == 27) {
            close();
        } else if (page_ == Page::Selected && (key == '\r' || key == '\n')) {
            submit();
        } else if ((key == 'p' || key == 'P') &&
                   (page_ == Page::Ready || page_ == Page::Selected || page_ == Page::Failed)) {
            openSelected(std::move(selection_.current));
            page_ = Page::EditPrevious;
        } else if (key == 'o' || key == 'O' || (page_ == Page::Initial && (key == '\r' || key == '\n'))) {
            open();
            page_ = Page::Edit;
        } else if (page_ == Page::Ready) {
            if (key == 'i' || key == 'I') {
                reveal_ = !reveal_;
                scroll_ = 0;
                rows_.clear();
            } else if (reveal_) {
                const size_t step = key == kKeyPageUp || key == kKeyPageDown ? 5 : 1;
                if (key == kKeyUp || key == kKeyPageUp) scroll_ -= (std::min)(scroll_, step);
                else if (key == kKeyDown || key == kKeyPageDown) scroll_ += (std::min)(maxScroll_ - scroll_, step);
                else if (key == 't' || key == 'T') scroll_ = 0;
                else if (key == 'b' || key == 'B') scroll_ = maxScroll_;
            }
        }
        return false;
    }

    std::string render(int columns, int height, ColorLevel color) const {
        using namespace dash_detail;
        const size_t width = columns > 0 ? static_cast<size_t>((std::max)(1, columns - 1)) : 79;
        std::string out = paint(clip("Saved meter bill", width), Tone::Canary, color) + "\n";
        auto add = [&](const std::string &line) {
            for (const auto &part : wrapText(line, width)) out += part + "\n";
        };
        if ((columns > 0 && columns < 32) || (height > 0 && height < 12)) {
            if (height != 1) out += clip("Resize to 32x12. ^C stops.", width) + "\n";
            return out;
        }
        if (editing()) {
            const bool previous = page_ == Page::EditPrevious;
            const auto &path = previous ? selection_.previous : selection_.current;
            add(previous ? "Previous archive path (.cmr)" : "Archive path (.cmr)");
            add("ASCII path; spaces are allowed.");
            add(previous ? "Unicode: settings --meter-review FILE --previous-cycle FILE" :
                           "Unicode: settings --meter-review FILE");
            if (!previous && reveal_) out += path.substr(path.size() > width ? path.size() - width : 0) + "\n";
            else add("Path hidden (" + std::to_string(path.size()) + " characters)");
            if (invalid_) add("Invalid path. Esc cancels this entry.");
            else if (waiting_) add("Previous read stopping. Try Enter again.");
            add(previous ? "[Enter] Verify both archives  [Esc] Cancel  [^C] Stop" :
                           "[Enter] Verify  [F2] Show/hide path  [Esc] Cancel  [^C] Stop");
        } else if (page_ == Page::Ready) {
            add("Verified report ready");
            if (!reveal_) add("Private report hidden");
            const auto footer = wrapText("[I] Show/hide  [Arrows/Pg] Scroll  [T/B] Top/end  [P] Select previous bill  [O] Open another archive  [Esc] Back  [Q/^C] Stop", width);
            if (reveal_) {
                const size_t budget = height > 0 ? static_cast<size_t>(height) - 2 - footer.size() : 24;
                renderReport(out, width, budget);
            }
            for (const auto &line : footer) out += line + "\n";
        } else {
            if (page_ == Page::Initial) {
                add("Review a saved meter bill (.cmr).");
                add("After verification, P selects a previous bill.");
                add("[Enter] Enter archive path");
            } else if (page_ == Page::Selected) {
                if (selection_.previous.empty()) {
                    add("Selected archive path is hidden");
                    add("[Enter] Verify selected archive");
                } else {
                    add("Selected archive paths are hidden");
                    add("[Enter] Verify both archives");
                }
                if (waiting_) add("Previous read stopping. Try Enter again.");
                add("[P] Select previous bill  [O] Enter another path");
            } else if (page_ == Page::Reading) {
                add("Reading saved meter bill");
            } else {
                add("Could not verify the saved meter bill");
                add("[P] Select previous bill  [O] Open another archive");
            }
            add("[Esc] Back  [Q/^C] Stop");
        }
        return out;
    }

private:
    enum class Page { Initial, Selected, Edit, EditPrevious, Reading, Failed, Ready };
    struct Job {
        std::atomic<bool> cancel{false}, done{false};
        std::string result;
        std::thread worker;
        ~Job() {
            cancel.store(true);
            if (worker.joinable()) worker.join();
        }
    };
    Page page_ = Page::Initial;
    bool reveal_ = false, invalid_ = false, waiting_ = false;
    meter_archive::Selection selection_;
    std::string report_;
    std::shared_ptr<Job> job_;
    mutable std::vector<size_t> rows_;
    mutable size_t width_ = 0, scroll_ = 0, maxScroll_ = 0;

    void resetPage() {
        page_ = Page::Initial;
        reveal_ = invalid_ = waiting_ = false;
        selection_ = {};
        report_.clear();
        rows_.clear();
        width_ = scroll_ = maxScroll_ = 0;
    }

    bool editing() const { return page_ == Page::Edit || page_ == Page::EditPrevious; }

    void edit(int key) {
        const bool previous = page_ == Page::EditPrevious;
        auto &path = previous ? selection_.previous : selection_.current;
        if (key == 27) {
            if (previous) openSelected(std::move(selection_.current));
            else resetPage();
        } else if (key == kKeyF2 && !previous) reveal_ = !reveal_;
        else if (key == '\r' || key == '\n') {
            if (!invalid_ && !path.empty()) submit();
        } else if (key == 8 || key == 127) {
            if (!path.empty()) path.pop_back();
        } else if (key >= 32 && key <= 126) {
            if (path.size() < meter_archive::pathLimit) path += static_cast<char>(key);
            else invalid_ = true;
        } else if (key > 0 && key < 256) {
            invalid_ = true; // Never submit a prefix or silently drop an unrepresentable byte.
        }
    }

    void submit() {
        if (job_) {
            waiting_ = true;
            return;
        }
        reveal_ = false;
        page_ = Page::Failed;
        if (!read) return;
        try {
            auto owned = std::make_shared<Job>();
            auto *job = owned.get();
            const auto epoch = nativeProcessAdmissionEpoch();
            job->worker = std::thread([job, reader = read, selection = selection_, epoch] {
                NativeProcessScope original(epoch);
                try {
                    if (nativeProcessEpochCurrent(epoch) && !job->cancel.load()) {
                        auto report = reader(selection, job->cancel);
                        if (!job->cancel.load() && nativeProcessEpochCurrent(epoch) && meter_archive::validReport(report))
                            job->result = std::move(report);
                    }
                } catch (...) {} // A private path or error never enters terminal diagnostics.
                job->done.store(true, std::memory_order_release);
            });
            job_ = std::move(owned);
            page_ = Page::Reading;
        } catch (...) {} // Keep the generic failure visible even when a thread cannot start.
    }

    void renderReport(std::string &out, size_t width, size_t budget) const {
        const bool atEnd = maxScroll_ && scroll_ == maxScroll_;
        if (width != width_ || rows_.empty()) {
            rows_.clear();
            for (size_t pos = 0; pos < report_.size();) {
                const auto end = report_.find('\n', pos);
                const auto limit = end == std::string::npos ? report_.size() : end;
                if (pos == limit) rows_.push_back(pos);
                for (; pos < limit; pos += (std::min)(width, limit - pos)) rows_.push_back(pos);
                pos = limit + 1;
            }
            width_ = width;
        }
        maxScroll_ = rows_.size() > budget ? rows_.size() - budget : 0;
        scroll_ = atEnd ? maxScroll_ : (std::min)(scroll_, maxScroll_);
        for (size_t i = scroll_; i < rows_.size() && i - scroll_ < budget; ++i) {
            const auto pos = rows_[i];
            const auto next = i + 1 < rows_.size() ? rows_[i + 1] : report_.size();
            const auto size = next - pos;
            out.append(report_, pos, size && report_[next - 1] == '\n' ? size - 1 : size);
            out += '\n';
        }
    }
};

} // namespace om
