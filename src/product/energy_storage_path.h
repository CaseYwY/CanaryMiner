#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>

namespace om {

#if defined(_WIN32)
namespace energy_storage_detail {

inline bool ordinaryComponent(std::wstring_view name) {
    if (name.empty() || name == L"." || name == L"..") return true;
    if (name.back() == L'.' || name.back() == L' ' ||
        name.find_first_of(L":<>\"|?*") != std::wstring_view::npos) return false;
    for (const auto ch : name) {
        if (ch < 32) return false;
    }

    std::wstring stem(name.substr(0, name.find(L'.')));
    while (!stem.empty() && stem.back() == L' ') stem.pop_back();
    for (auto &ch : stem) {
        if (ch >= L'a' && ch <= L'z') ch = static_cast<wchar_t>(ch - L'a' + L'A');
    }
    if (stem == L"CON" || stem == L"PRN" || stem == L"AUX" || stem == L"NUL" ||
        stem == L"CLOCK$" || stem == L"CONIN$" || stem == L"CONOUT$") return false;
    if (stem.size() == 4 && (stem.compare(0, 3, L"COM") == 0 || stem.compare(0, 3, L"LPT") == 0)) {
        return std::wstring_view(L"123456789\u00b9\u00b2\u00b3").find(stem.back()) == std::wstring_view::npos;
    }
    return true;
}

} // namespace energy_storage_detail
#endif

// Keep ordinary paths in the helper protocol and on-disk records. Use the
// extended drive-letter form only at local file I/O, where Windows needs it.
inline std::filesystem::path energyStorageIoPath(const std::filesystem::path &path,
                                                std::size_t suffixLength = 0) {
#if defined(_WIN32)
    constexpr std::size_t traditionalPathLimit = 260; // includes the terminating null
    if (path.native().size() + suffixLength < traditionalPathLimit) return path;

    const auto drive = path.root_name().native();
    if (drive.size() != 2 || drive[1] != L':' || !path.has_root_directory()) return path;
    // Extended paths bypass Win32's component cleanup and DOS device aliases.
    for (const auto &part : path.relative_path()) {
        if (!energy_storage_detail::ordinaryComponent(part.native())) return path;
    }
    auto normalized = path.lexically_normal();
    normalized.make_preferred();
    return std::filesystem::path(L"\\\\?\\" + normalized.native());
#else
    (void)suffixLength;
    return path;
#endif
}

inline std::filesystem::path energyStorageDirectoryIoPath(const std::filesystem::path &path) {
    // Legacy CreateDirectory reserves 12 characters for an appended 8.3 name.
    return energyStorageIoPath(path, 12);
}

} // namespace om
