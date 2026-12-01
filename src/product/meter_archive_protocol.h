#pragma once
#include "local_task_process.h"
#include "utf8_validation.h"
#include <algorithm>
#include <charconv>
#include <string_view>

namespace om::meter_archive {
inline constexpr char requestPrefix[] = "CM-METER-OPEN-1\n";
inline constexpr char linkedRequestPrefix[] = "CM-METER-OPEN-2\n";
inline constexpr char reportPrefix[] = "CM-METER-REPORT-1\n";
inline constexpr char unavailable[] = "CM-METER-UNAVAILABLE-1\n";
inline constexpr size_t pathLimit = 4096;
inline constexpr auto frameProfile = LocalTaskFrameProfile::MeterArchive;

struct Selection {
    std::string current, previous;
};

inline bool validPathText(std::string_view text) {
    if (text.empty() || text.size() > pathLimit || !validUtf8(text)) return false;
    for (size_t i = 0; i < text.size(); ++i) {
        const auto c = static_cast<unsigned char>(text[i]);
        // U+0080 through U+009F have the UTF-8 prefix C2. validUtf8 checked its continuation.
        if (c < 32 || c == 127 || (c == 0xc2 && static_cast<unsigned char>(text[i + 1]) <= 0x9f)) return false;
    }
    return true;
}

inline bool decodePath(std::string_view filename, std::filesystem::path &path) {
    if (!validPathText(filename)) return false;
    auto selected = std::filesystem::u8path(filename.begin(), filename.end());
    if (!localTaskPath(selected) || selected.extension() != ".cmr") return false;
    path = std::move(selected);
    return true;
}

inline bool decodeRequest(const std::string &wire, uint64_t &parent, std::filesystem::path &path,
                          std::filesystem::path &previous) {
    const std::string_view bytes(wire);
    constexpr size_t begin = sizeof(requestPrefix) - 1;
    static_assert(sizeof(requestPrefix) == sizeof(linkedRequestPrefix));
    const bool linked = bytes.substr(0, begin) == linkedRequestPrefix;
    if (!linked && bytes.substr(0, begin) != requestPrefix) return false;
    const auto end = bytes.find('\n', begin);
    if (end == bytes.npos || end == begin || bytes[begin] == '0') return false;
    uint32_t pid = 0;
    const auto parsed = std::from_chars(bytes.data() + begin, bytes.data() + end, pid);
    if (parsed.ec != std::errc{} || parsed.ptr != bytes.data() + end || !pid) return false;
    const auto filenames = bytes.substr(end + 1);
    const auto separator = filenames.find('\n');
    if (linked != (separator != filenames.npos)) return false;
    std::filesystem::path currentPath, previousPath;
    if (!decodePath(filenames.substr(0, separator), currentPath)) return false;
    if (linked && (!decodePath(filenames.substr(separator + 1), previousPath) || currentPath == previousPath)) return false;
    parent = pid;
    path = std::move(currentPath);
    previous = std::move(previousPath);
    return true;
}

inline bool validReport(std::string_view text) {
    return !text.empty() && text.size() <= localTaskFrameLimits(frameProfile).response - (sizeof(reportPrefix) - 1) &&
           std::all_of(text.begin(), text.end(), [](unsigned char c) {
               return c == '\n' || (c >= 32 && c < 127);
           });
}
}  // namespace om::meter_archive
