#pragma once
#include "meter_archive_protocol.h"

namespace om {

inline std::string absoluteMeterArchivePath(const std::string &selected) {
    if (!meter_archive::validPathText(selected)) return {};
    std::error_code error;
    const auto path = std::filesystem::absolute(std::filesystem::u8path(selected), error);
    if (error || !localTaskPath(path) || path.extension() != ".cmr") return {};
    auto filename = path.u8string();
    return meter_archive::validPathText(filename) ? std::move(filename) : std::string{};
}

// Only an explicit submission from Settings starts this installed, read-only helper.
inline std::function<std::string(const meter_archive::Selection &, const std::atomic<bool> &)>
makeMeterArchiveRead(const std::filesystem::path &module) {
    if (!localTaskPath(module)) return {};
    return [module](const meter_archive::Selection &selected, const std::atomic<bool> &cancel) -> std::string {
        if (cancel.load()) return {};
        const auto current = absoluteMeterArchivePath(selected.current);
        if (current.empty()) return {};
        const bool linked = !selected.previous.empty();
        const auto prefix = linked ? meter_archive::linkedRequestPrefix : meter_archive::requestPrefix;
        auto request = prefix + std::to_string(localTaskProcessId()) + "\n" + current;
        if (linked) {
            const auto previous = absoluteMeterArchivePath(selected.previous);
            if (previous.empty() || current == previous) return {};
            request += "\n" + previous;
        }
        LocalTaskProcess child(module);
        auto result = child.run(request, cancel, 30000, meter_archive::frameProfile);
        constexpr size_t prefixLength = sizeof(meter_archive::reportPrefix) - 1;
        if (cancel.load() || result.status != LocalTaskStatus::Ok ||
            result.response.compare(0, prefixLength, meter_archive::reportPrefix) != 0) return {};
        result.response.erase(0, prefixLength);
        return meter_archive::validReport(result.response) ? std::move(result.response) : std::string{};
    };
}
}  // namespace om
