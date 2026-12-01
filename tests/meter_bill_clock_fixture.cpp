// Test-only clock and publication interleavings for recurring meter reviews.
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dlfcn.h>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace {
bool watchClockLifted = false;
bool watchClockLiftUsed = false;
bool archiveFlushed = false;
std::atomic_bool successorPublishedOnInput{false};

void replaceStagedInput(const char *path) {
    const auto held = std::string(path) + ".held";
    if (std::rename(held.c_str(), path) != 0) std::abort();
}

void waitForRemoval(const std::string &path) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (::access(path.c_str(), F_OK) == 0) {
        if (std::chrono::steady_clock::now() >= deadline) std::abort();
        ::usleep(1000);
    }
}
}

extern "C" int clock_gettime(clockid_t clock, struct timespec *value) noexcept {
    static const auto realClock = reinterpret_cast<decltype(&clock_gettime)>(dlsym(RTLD_NEXT, "clock_gettime"));
    const char *boundary = std::getenv("CANARY_TEST_SUCCESSOR_CUTOFF_MS");
    if (clock != CLOCK_REALTIME || !boundary) {
        const auto result = realClock ? realClock(clock, value) : -1;
        if (result == 0 && clock == CLOCK_REALTIME) {
            int liftMs = watchClockLifted ? 2500 : 0;
            if (const auto *parent = std::getenv("CANARY_TEST_LIFT_RATE_PARENT_SAMPLES")) {
                static const bool isParent = [parent] {
                    char executable[4096];
                    const auto count = ::readlink("/proc/self/exe", executable, sizeof(executable) - 1);
                    if (count < 0) return false;
                    executable[count] = '\0';
                    const auto *basename = std::strrchr(executable, '/');
                    return basename && std::strcmp(basename + 1, parent) == 0;
                }();
                if (isParent) {
                    static unsigned parentSamples = 0;
                    ++parentSamples;
                    // Intake, outer entry, five nested samples for a Go capture, outer completion.
                    if (parentSamples == 2 || parentSamples == 8) liftMs = 2000;
                }
            }
            value->tv_sec += liftMs / 1000;
            value->tv_nsec += (liftMs % 1000) * 1000000L;
            if (value->tv_nsec >= 1000000000L) {
                ++value->tv_sec;
                value->tv_nsec -= 1000000000L;
            }
        }
        return result;
    }
    const auto cutoff = std::atoll(boundary);
    if (cutoff <= 0) return -1;
    static unsigned realtimeSamples = 0;
    const bool elapsed = std::getenv("CANARY_TEST_SUCCESSOR_CLOCK_ADVANCE") && realtimeSamples >= 2;
    const bool regressed = (archiveFlushed && !std::getenv("CANARY_TEST_REPLACE_STAGED_ON_FSYNC")) ||
        (std::getenv("CANARY_TEST_COMPARISON_CLOCK_REGRESSION") && realtimeSamples >= 2);
    ++realtimeSamples;
    const auto ms = regressed ? cutoff - 6000 : elapsed ? cutoff : cutoff - 1;
    value->tv_sec = static_cast<time_t>(ms / 1000);
    value->tv_nsec = static_cast<long>(ms % 1000) * 1000000;
    return 0;
}

extern "C" int fsync(int fd) {
    static const auto realSync = reinterpret_cast<decltype(&fsync)>(dlsym(RTLD_NEXT, "fsync"));
    const auto result = realSync ? realSync(fd) : -1;
    const auto *target = std::getenv("CANARY_TEST_ARCHIVE_TEMP_ON_FSYNC");
    const auto *failingDirectory = std::getenv("CANARY_TEST_STOP_AND_FAIL_DIRECTORY_SYNC");
    if (result == 0 && (target || failingDirectory)) {
        const auto handle = "/proc/self/fd/" + std::to_string(fd);
        char path[4096];
        const auto count = ::readlink(handle.c_str(), path, sizeof(path) - 1);
        if (count >= 0) {
            path[count] = '\0';
            if (failingDirectory && std::strcmp(path, failingDirectory) == 0) {
                std::raise(SIGINT);
                errno = EIO;
                return -1;
            }
            if (target && std::strcmp(path, target) == 0) {
                archiveFlushed = true;
                const auto *input = std::getenv("CANARY_TEST_REPLACE_STAGED_ON_FSYNC");
                if (input && !std::getenv("CANARY_TEST_CHAIN_READ_AFTER_FSYNC")) replaceStagedInput(input);
            }
        }
    }
    return result;
}

extern "C" int unlinkat(int directory, const char *path, int flags) noexcept {
    static const auto realUnlink = reinterpret_cast<decltype(&unlinkat)>(dlsym(RTLD_NEXT, "unlinkat"));
    if (const auto *target = std::getenv("CANARY_TEST_STAGE_PAUSE_UNLINK")) {
        const auto *basename = std::strrchr(target, '/');
        if (basename && path == std::string(basename + 1) + ".tmp")
            waitForRemoval(std::string(target) + ".hold");
    }
    if (realUnlink) return realUnlink(directory, path, flags);
    errno = ENOSYS;
    return -1;
}

extern "C" ssize_t read(int fd, void *buffer, size_t count) {
    static const auto realRead = reinterpret_cast<decltype(&read)>(dlsym(RTLD_NEXT, "read"));
    if (const auto *target = std::getenv("CANARY_TEST_STAGE_RESUME_ON_READ")) {
        const auto handle = "/proc/self/fd/" + std::to_string(fd);
        char path[4096];
        const auto length = ::readlink(handle.c_str(), path, sizeof(path) - 1);
        if (length >= 0) {
            path[length] = '\0';
            if (std::strcmp(path, target) == 0) {
                const auto gate = std::string(target) + ".hold";
                if (::unlink(gate.c_str()) != 0 && errno != ENOENT) std::abort();
                waitForRemoval(std::string(target) + ".tmp");
            }
        }
    }
    if (realRead) return realRead(fd, buffer, count);
    errno = ENOSYS;
    return -1;
}

extern "C" int nanosleep(const struct timespec *duration, struct timespec *remaining) {
    static const auto realSleep = reinterpret_cast<decltype(&nanosleep)>(dlsym(RTLD_NEXT, "nanosleep"));
    watchClockLifted = false;
    return realSleep ? realSleep(duration, remaining) : -1;
}

extern "C" int open(const char *path, int flags, ...) {
    static const auto realOpen = reinterpret_cast<decltype(&open)>(dlsym(RTLD_NEXT, "open"));
    if (!realOpen) {
        errno = ENOSYS;
        return -1;
    }
    if ((flags & O_CREAT) != 0 || (flags & O_TMPFILE) == O_TMPFILE) {
        va_list arguments;
        va_start(arguments, flags);
        const auto mode = va_arg(arguments, mode_t);
        va_end(arguments);
        return realOpen(path, flags, mode);
    }
    const auto fd = realOpen(path, flags);
    const auto *afterFlush = std::getenv("CANARY_TEST_CHAIN_READ_AFTER_FSYNC");
    if (fd >= 0 && archiveFlushed && afterFlush && std::strcmp(path, afterFlush) == 0) {
        const auto *input = std::getenv("CANARY_TEST_REPLACE_STAGED_ON_FSYNC");
        if (input) replaceStagedInput(input);
        archiveFlushed = false;
    }
    const auto *lift = std::getenv("CANARY_TEST_LIFT_WATCH_CLOCK_ON_INVOICE");
    if (fd >= 0 && lift && !watchClockLiftUsed && std::strcmp(path, lift) == 0) {
        watchClockLifted = true;
        watchClockLiftUsed = true;
    }
    const auto *readings = std::getenv("CANARY_TEST_REMOVE_COMPARISON_ON_READINGS");
    if (fd >= 0 && readings && std::strcmp(path, readings) == 0) {
        const auto *comparison = std::getenv("CANARY_TEST_COMPARISON_TO_REMOVE");
        if (!comparison) std::abort();
        const auto held = std::string(comparison) + ".held";
        if (std::rename(comparison, held.c_str()) != 0) std::abort();
    }
    const auto *invoice = std::getenv("CANARY_TEST_PUBLISH_ON_INVOICE_INPUT");
    if (fd >= 0 && invoice && std::strcmp(path, invoice) == 0 && !successorPublishedOnInput.exchange(true)) {
        const auto *target = std::getenv("CANARY_TEST_PUBLISH_SUCCESSOR_ON_INVOICE");
        if (!target) std::abort();
        const auto held = std::string(target) + ".held";
        if (::link(held.c_str(), target) != 0 || ::unlink(held.c_str()) != 0) std::abort();
    }
    if (fd < 0 && errno == ENOENT) {
        const auto *target = std::getenv("CANARY_TEST_PUBLISH_COMPARISON");
        if (target && std::strcmp(path, target) == 0) {
            const auto temporary = std::string(target) + ".tmp";
            if (std::rename(temporary.c_str(), target) != 0) std::abort();
            errno = ENOENT;
        }
    }
    return fd;
}

extern "C" int lstat(const char *path, struct stat *info) noexcept {
    static const auto realStat = reinterpret_cast<decltype(&lstat)>(dlsym(RTLD_NEXT, "lstat"));
    if (!realStat) {
        errno = ENOSYS;
        return -1;
    }
    const auto *target = std::getenv("CANARY_TEST_PUBLISH_SUCCESSOR");
    if (target) {
        const auto temporary = std::string(target) + ".tmp";
        if (path == temporary && (::link(temporary.c_str(), target) != 0 || ::unlink(temporary.c_str()) != 0))
            std::abort();
    }
    return realStat(path, info);
}
