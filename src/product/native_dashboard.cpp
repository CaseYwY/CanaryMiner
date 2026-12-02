#include "native_dashboard.h"
#include "console_output_protocol.h"
#include "native_settings_text.h"

#include <unicode/utf8.h>

namespace om {
namespace {

using namespace dash_detail;

// Leave room for the footer and the supervisor's erase-to-end sequences.
constexpr auto dashboardBodyByteLimit = consoleOutputLimit - 16384;

std::size_t dashboardPageStart(const std::vector<std::string_view> &body, std::size_t end, std::size_t rows) {
    auto start = end;
    std::size_t bytes = 0;
    while (start > 0 && end - start < rows && body[start - 1].size() + 1 <= dashboardBodyByteLimit - bytes)
        bytes += body[--start].size() + 1;
    return start;
}

const char *zh(DashLabel key) {
    return dashboardLabel(true, key);
}

// Device names and worker output are display data. Preserve printable UTF-8; a malformed byte or
// terminal control cannot take down the localized frame or send commands to the console.
std::string dashboardDisplayText(std::string_view text, std::size_t limit) {
    std::string out;
    const auto end = static_cast<int32_t>(std::min(text.size(), limit + 4));
    out.reserve(std::min(text.size(), limit));
    int32_t at = 0;
    while (at < end) {
        const auto begin = at;
        UChar32 ch;
        U8_NEXT(reinterpret_cast<const uint8_t *>(text.data()), at, end, ch);
        const auto chunk = !terminalDisplayScalarSafe(static_cast<std::uint32_t>(ch)) ? std::string_view("?") :
            text.substr(static_cast<std::size_t>(begin), static_cast<std::size_t>(at - begin));
        if (chunk.size() > limit - out.size()) {
            at = begin;
            break;
        }
        out.append(chunk);
    }
    if (static_cast<std::size_t>(at) < text.size() && limit >= 3) {
        auto retained = static_cast<int32_t>(out.size());
        while (static_cast<std::size_t>(retained) > limit - 3)
            U8_BACK_1(reinterpret_cast<const uint8_t *>(out.data()), 0, retained);
        out.resize(static_cast<std::size_t>(retained));
        out += "...";
    }
    return out;
}

void appendDashboardLine(const NativeSettingsText &layout, std::vector<std::string> &rows, const Line &line,
                         std::size_t width) {
    constexpr std::size_t limit = 2000;
    std::vector<TerminalSegment> segments;
    std::string plain;
    for (const auto &seg : line) {
        const auto text = dashboardDisplayText(seg.text, limit - plain.size());
        plain += text;
        const auto atom = seg.atomic && text.size() <= width ? TerminalTextAtom::LeftToRight : TerminalTextAtom::None;
        segments.emplace_back(TerminalTextSpan(text, {}, false, atom,
            TerminalTextRecovery::UnicodeOnly), seg.tone);
    }
    // A grapheme can cross a style boundary. Retry that row without styles.
    if (!layout.append(rows, std::move(segments)) && !layout.append(rows, std::move(plain))) rows.emplace_back("?");
}

std::vector<std::string> dashboardActions(const NativeSettingsText &layout, const DashModel &m, const DashView &view) {
    std::vector<std::string> rows;
    layout.appendControls(rows, {{"[Q]", zh(DashLabel::QuitKey)}, {"[S]", zh(DashLabel::SettingsKey)},
                                {"[M]", zh(DashLabel::MainKey)}});
    if (view.options.detailsEnabled && view.options.logEnabled) {
        layout.appendControls(rows, {{"[D]", zh(DashLabel::DetailsKey)}, {"[L]", zh(DashLabel::LogKey)}});
    } else if (view.options.detailsEnabled) {
        layout.appendControls(rows, {{"[D]", zh(DashLabel::DetailsKey)}});
    } else if (view.options.logEnabled) {
        layout.appendControls(rows, {{"[L]", zh(DashLabel::LogKey)}});
    }
    if (m.forceResumeActive || m.forceResumeAvailable)
        layout.appendControls(rows, {{"[R]", zh(m.forceResumeActive ? DashLabel::CancelForceResume : DashLabel::ForceResume)}});
    return rows;
}

struct DashboardFooter {
    std::vector<std::string> rows;
    std::size_t counterRows = 0;
    std::size_t bodyRows = 0;
};

DashboardFooter dashboardFooter(const NativeSettingsText &layout, const DashView &view, bool scrollHeld,
                                const std::vector<std::string> &title, const std::string &dataAge,
                                std::size_t limitRows, std::size_t actionRows) {
    DashboardFooter footer;
    if (actionRows >= limitRows) return footer;
    if (view.page == DashPage::Log)
        layout.append(footer.rows, std::string(zh(DashLabel::WorkerOutput)) + " | " +
            zh(view.logFrozen ? DashLabel::Frozen : scrollHeld ? DashLabel::ScrollHeld : DashLabel::Following), Tone::Dark);
    layout.append(footer.rows, dataAge, Tone::Dark);

    // Always allow a body row. Show the title here only if all of its rows fit.
    footer.counterRows = std::min<std::size_t>(2, limitRows - actionRows - 1);
    const auto footerRoom = limitRows - actionRows - footer.counterRows - 1;
    if (footer.rows.size() < footerRoom && title.size() <= footerRoom - footer.rows.size())
        footer.rows.insert(footer.rows.end(), title.begin(), title.end());
    footer.rows.resize(std::min(footer.rows.size(), footerRoom));
    footer.bodyRows = limitRows - actionRows - footer.rows.size() - footer.counterRows;
    return footer;
}

} // namespace

std::optional<std::string> renderChineseDashboard(const DashModel &input, DashView &view,
                                                  const LanguagePreferences &preferences,
                                                  NativeDashboardLogLayout *logLayout) {
    if (!canRenderChineseSettings(preferences)) return std::nullopt;
    const auto limitRows = static_cast<std::size_t>(view.rows > 0 ? std::clamp(view.rows - 1, 1, 256) : 256);
    if (view.columns < 4) {
        view.localizedPageRows = 1;
        view.localizedPreviousRows = 1;
        return std::string("Q");
    }
    const int columns = std::min(view.columns, 240);
    const std::size_t width = static_cast<std::size_t>(columns - 1);
    const NativeSettingsText layout(preferences, columns, view.color);
    const auto m = dashboardModelForView(input, view);
    auto actions = dashboardActions(layout, m, view);
    std::vector<std::string> follow;
    const bool canFollow = view.page == DashPage::Log && view.options.logFollow;
    if (canFollow) layout.appendControls(follow, {{"[F]", zh(DashLabel::FollowKey)}});
    if (canFollow && view.logScrollHeld) actions.insert(actions.end(), follow.begin(), follow.end());
    if (actions.empty()) actions.emplace_back("[Q]");
    if (actions.size() >= limitRows || width < 19) {
        std::string compact;
        for (std::size_t i = 0; i < std::min(actions.size(), limitRows); ++i) {
            if (i != 0) compact += '\n';
            compact += actions[i];
        }
        view.localizedPageRows = 1;
        view.localizedPreviousRows = 1;
        return compact;
    }

    const auto content = view.page == DashPage::Details ? detailsPage(m, width, view.options, true) :
        view.page == DashPage::Log ? logPage(view.logFrozen ? view.frozenLog : m.logEntries, width, view.options, true) :
        mainPage(m, width, view.showEvents, view.options.showDonationLink, true);
    std::vector<std::string> fixedRows;
    if (view.page != DashPage::Main) appendDashboardLine(layout, fixedRows, titleLine(m, true), width);
    if (view.page == DashPage::Log) appendDashboardLine(layout, fixedRows, content.front(), width);
    else for (const auto &line : content) appendDashboardLine(layout, fixedRows, line, width);
    std::vector<std::string_view> body;
    for (const auto &row : fixedRows) body.push_back(row);

    NativeDashboardLogLayout::RecordRows current;
    if (view.page == DashPage::Log) {
        const TerminalTextPolicy policy{TerminalTextOrder::Logical, TerminalTextDirection::Auto,
            preferences.ambiguousCells, preferences.emojiCells, width};
        if (logLayout && (logLayout->columns_ != columns || logLayout->color_ != view.color ||
                          logLayout->ambiguousCells_ != policy.ambiguousCells || logLayout->emojiCells_ != policy.emojiCells)) {
            logLayout->records_.clear();
            logLayout->columns_ = columns;
            logLayout->color_ = view.color;
            logLayout->ambiguousCells_ = policy.ambiguousCells;
            logLayout->emojiCells_ = policy.emojiCells;
        }
        for (auto line = content.begin() + 1; line != content.end(); ++line) {
            std::string text;
            for (const auto &seg : *line) text += seg.text;
            auto key = std::make_pair(line->front().tone, std::move(text));
            auto record = current.find(key);
            if (record == current.end() && logLayout) {
                auto previous = logLayout->records_.extract(key);
                if (!previous.empty()) record = current.insert(std::move(previous)).position;
            }
            if (record == current.end()) {
                std::vector<std::string> rows;
                if (!wrapLogicalTerminalRecord(dashboardDisplayText(key.second, terminalRecordByteLimit), policy, &rows))
                    rows.emplace_back("?");
                for (auto &row : rows) row = paintLiteral(row, key.first, view.color);
                record = current.emplace(std::move(key), std::move(rows)).first;
            }
            for (const auto &row : record->second) body.push_back(row);
        }
    }
    // Swapping preserves views into the selected records through frame assembly.
    if (logLayout) logLayout->records_.swap(current);

    double age = -1;
    for (const auto &g : m.gpus) age = std::max(age, g.sampleAgeS);
    const auto dataAge = std::string(zh(DashLabel::DataAge)) + " " +
        (age < 0 ? zh(DashLabel::Unavailable) : fixed(age, 1) + "s") + " | " + zh(DashLabel::DataIntervals);
    std::vector<std::string> title;
    appendDashboardLine(layout, title, titleLine(m, true), width);
    const auto footer = dashboardFooter(layout, view, view.logScrollHeld, title, dataAge, limitRows, actions.size());
    const auto budget = footer.bodyRows;
    const auto lastPage = dashboardPageStart(body, body.size(), budget);
    const auto from = dashboardFirstRow(view, body.size(), body.size() - lastPage);
    // The held frame adds [F] and can wrap a different number of log status rows.
    const auto previousBudget = canFollow && !view.logScrollHeld
        ? dashboardFooter(layout, view, true, title, dataAge, limitRows, actions.size() + follow.size()).bodyRows : budget;
    const auto previousPage = dashboardPageStart(body, from, previousBudget);
    view.localizedPreviousRows = static_cast<int>(std::max<std::size_t>(1, from - previousPage));

    auto to = from;
    std::string frame;
    while (to < std::min(body.size(), from + budget) && body[to].size() + 1 <= dashboardBodyByteLimit - frame.size()) {
        frame += body[to++];
        frame += '\n';
    }
    view.localizedPageRows = static_cast<int>(std::max<std::size_t>(1, to - from));
    if (footer.counterRows) {
        std::vector<std::string> counter;
        const auto range = std::to_string(body.empty() ? 0 : from + 1) + "-" + std::to_string(to) + "/" + std::to_string(body.size());
        layout.append(counter, std::string(zh(DashLabel::Rows)) + " " + range, Tone::Dark);
        if (!counter.empty()) frame += counter.front() + '\n';
    }
    if (footer.counterRows == 2) frame += "Up/Down PgUp/PgDn\n";
    for (const auto &row : footer.rows) frame += row + '\n';
    for (const auto &row : actions) frame += row + '\n';
    if (!frame.empty()) frame.pop_back();
    return frame;
}

} // namespace om
