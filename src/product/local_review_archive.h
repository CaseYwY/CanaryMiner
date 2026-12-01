#pragma once

#include "local_export_name.h"
#include "local_review_input.h"

#include <charconv>
#include <csignal>
#include <cstdint>
#include <functional>
#if defined(__linux__)
#include <linux/fs.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace om::local_review_archive {

inline bool readArchiveNumber(const std::string &bytes, size_t &offset, int64_t limit, int64_t &out) {
    const auto end = bytes.find('\n', offset);
    if (end == std::string::npos || end == offset || end - offset > 15 ||
        bytes[offset] < '1' || bytes[offset] > '9')
        return false;
    const auto *last = bytes.data() + end;
    const auto parsed = std::from_chars(bytes.data() + offset, last, out);
    if (parsed.ec != std::errc{} || parsed.ptr != last || out > limit) return false;
    offset = end + 1;
    return true;
}

inline bool readArchivePart(const std::string &bytes, size_t &offset, size_t limit, std::string &out) {
    int64_t length = 0;
    if (!readArchiveNumber(bytes, offset, static_cast<int64_t>(limit), length) ||
        static_cast<size_t>(length) > bytes.size() - offset)
        return false;
    out = bytes.substr(offset, static_cast<size_t>(length));
    offset += static_cast<size_t>(length);
    return true;
}

enum class ReviewSave { Written, Unavailable, Stopped, Uncertain };
enum class ReviewPublication { HardLink, AtomicMove };

// A synced sibling is published exclusively. The CLI requires a trusted local working directory.
template<class Stopped>
inline ReviewSave saveWhileActive(const std::string &name, std::string_view extension, const std::string &bytes,
                                  size_t maxBytes, const Stopped &stopped,
                                  const std::function<bool()> &beforePublish = {},
                                  ReviewPublication publication = ReviewPublication::HardLink) {
    if (!localExportName(name, extension) || bytes.size() > maxBytes)
        return ReviewSave::Unavailable;
    if (stopped()) return ReviewSave::Stopped;
    const auto path = localReviewPath(std::filesystem::path(name));
    if (!path) return ReviewSave::Unavailable;

#if defined(_WIN32)
    (void)publication;
    auto temporary = *path;
    temporary += L".tmp";
    const auto file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                  FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE) return ReviewSave::Unavailable;
    DWORD written = 0;
    bool ok = GetFileType(file) == FILE_TYPE_DISK &&
              WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) &&
              written == bytes.size() && FlushFileBuffers(file);
    if (!CloseHandle(file)) ok = false;
    const bool cancelled = stopped() || (ok && beforePublish && !beforePublish());
    if (ok && !cancelled && MoveFileExW(temporary.c_str(), path->c_str(), MOVEFILE_WRITE_THROUGH))
        return ReviewSave::Written;
    if (!DeleteFileW(temporary.c_str())) return ReviewSave::Uncertain;
    return cancelled ? ReviewSave::Stopped : ReviewSave::Unavailable;
#else
    const auto temporary = name + ".tmp";
    const int directory = ::open(path->parent_path().c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (directory < 0) return ReviewSave::Unavailable;
    const int file = ::openat(directory, temporary.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (file < 0) {
        ::close(directory);
        return ReviewSave::Unavailable;
    }

    size_t offset = 0;
    while (offset < bytes.size() && !stopped()) {
        const auto written = ::write(file, bytes.data() + offset, bytes.size() - offset);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) break;
        offset += static_cast<size_t>(written);
    }
    const bool complete = offset == bytes.size() && fsync(file) == 0;
    const bool closed = ::close(file) == 0;
    const bool cancelled = stopped() || (complete && closed && beforePublish && !beforePublish());
    const bool ready = complete && closed && !cancelled;
    bool moved = false;
#if defined(__linux__) && defined(SYS_renameat2)
    if (ready && publication == ReviewPublication::AtomicMove)
        moved = ::syscall(SYS_renameat2, directory, temporary.c_str(), directory, name.c_str(), RENAME_NOREPLACE) == 0;
#endif
    const bool published = moved || (ready && publication == ReviewPublication::HardLink &&
                                     ::linkat(directory, temporary.c_str(), directory, name.c_str(), 0) == 0);
    const bool removed = moved || ::unlinkat(directory, temporary.c_str(), 0) == 0;
    const bool synced = !published || fsync(directory) == 0;
    ::close(directory);
    if (!removed || !synced) return ReviewSave::Uncertain;
    if (published) return ReviewSave::Written;
    return cancelled ? ReviewSave::Stopped : ReviewSave::Unavailable;
#endif
}

inline ReviewSave save(const std::string &name, std::string_view extension, const std::string &bytes,
                       size_t maxBytes, const volatile sig_atomic_t *stop) {
    return saveWhileActive(name, extension, bytes, maxBytes, [stop] { return stop && *stop; });
}

}  // namespace om::local_review_archive
