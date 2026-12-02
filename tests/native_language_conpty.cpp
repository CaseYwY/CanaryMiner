// Test-only Windows terminal driver. The product and its helpers run unmodified in an owned ConPTY.
#define _WIN32_WINNT 0x0A00
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <iostream>
#include <iterator>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {
struct Handle {
    HANDLE value = nullptr;
    ~Handle() { close(); }
    void close() {
        if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value);
        value = nullptr;
    }
    bool valid() const { return value && value != INVALID_HANDLE_VALUE; }
};

struct Attributes {
    std::vector<unsigned char> storage;
    LPPROC_THREAD_ATTRIBUTE_LIST value = nullptr;
    ~Attributes() { if (value) DeleteProcThreadAttributeList(value); }
    bool init(DWORD_PTR key, void *data, SIZE_T bytes) {
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        storage.resize(size);
        auto *attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
        if (!InitializeProcThreadAttributeList(attributes, 1, 0, &size)) return false;
        value = attributes;
        return UpdateProcThreadAttribute(value, 0, key, data, bytes, nullptr, nullptr) != FALSE;
    }
};

bool launch(const std::wstring &exe, const std::wstring &args, STARTUPINFOEXW &startup,
            BOOL inherit, DWORD flags, Handle &process, Handle &thread) {
    std::wstring command = L"\"" + exe + L"\" " + args;
    PROCESS_INFORMATION info{};
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, inherit,
                        flags | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr, &startup.StartupInfo, &info)) return false;
    process.value = info.hProcess;
    thread.value = info.hThread;
    return true;
}

constexpr SHORT maxColumns = 120;
constexpr SHORT maxRows = 60;
struct Screen {
    volatile LONG request, response;
    int length;
    wchar_t text[(maxColumns + 1) * maxRows];
};

struct ScreenMapping {
    Handle handle;
    Screen *view = nullptr;
    ~ScreenMapping() { if (view) UnmapViewOfFile(view); }
    bool open(const wchar_t *name, bool create) {
        handle.value = create ? CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Screen), name)
                              : OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, name);
        if (!handle.valid()) return false;
        view = static_cast<Screen *>(MapViewOfFile(handle.value, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Screen)));
        return view != nullptr;
    }
};

void capture(HANDLE output, Screen &screen) {
    screen.length = 0;
    CONSOLE_SCREEN_BUFFER_INFO info{};
    if (!GetConsoleScreenBufferInfo(output, &info)) return;
    auto region = info.srWindow;
    const int columns = region.Right - region.Left + 1, rows = region.Bottom - region.Top + 1;
    if (columns > maxColumns || rows > maxRows) return;
    CHAR_INFO cells[maxColumns * maxRows]{};
    if (!ReadConsoleOutputW(output, cells, {static_cast<SHORT>(columns), static_cast<SHORT>(rows)}, {0, 0}, &region)) return;
    for (int row = 0; row < rows; ++row) {
        for (int col = 0; col < columns; ++col) {
            const auto &cell = cells[row * columns + col];
            if (!(cell.Attributes & COMMON_LVB_TRAILING_BYTE)) screen.text[screen.length++] = cell.Char.UnicodeChar;
        }
        screen.text[screen.length++] = L'\n';
    }
}

std::string utf8(const Screen &screen) {
    const auto size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, screen.text, screen.length,
                                          nullptr, 0, nullptr, nullptr);
    if (!size) return {};
    std::string text(size, '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, screen.text, screen.length,
                        text.data(), size, nullptr, nullptr);
    return text;
}

std::string hex(const std::string &bytes) {
    const char digits[] = "0123456789abcdef";
    std::string encoded;
    encoded.reserve(bytes.size() * 2);
    for (unsigned char byte : bytes) { encoded += digits[byte >> 4]; encoded += digits[byte & 15]; }
    return encoded;
}

BOOL WINAPI ignoreHostControl(DWORD) { return TRUE; }

int consoleHost(const wchar_t *name, const std::wstring &binary, const std::wstring &arguments) {
    // The product child has its own handler list and still receives this console's control events.
    if (!SetConsoleCtrlHandler(ignoreHostControl, TRUE)) return 15;
    ScreenMapping mapping;
    if (!mapping.open(name, false)) return 10;
    SECURITY_ATTRIBUTES inheritable{sizeof(inheritable), nullptr, TRUE};
    Handle input, output;
    input.value = CreateFileW(L"CONIN$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              &inheritable, OPEN_EXISTING, 0, nullptr);
    output.value = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               &inheritable, OPEN_EXISTING, 0, nullptr);
    if (!input.valid() || !output.valid()) return 11;
    HANDLE handles[] = {input.value, output.value};
    Attributes attributes;
    if (!attributes.init(PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles, sizeof(handles))) return 12;
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = input.value;
    startup.StartupInfo.hStdOutput = startup.StartupInfo.hStdError = output.value;
    startup.lpAttributeList = attributes.value;
    Handle process, thread;
    if (!launch(binary, arguments, startup, TRUE, 0, process, thread)) return 13;
    DWORD wait = WAIT_TIMEOUT;
    while ((wait = WaitForSingleObject(process.value, 5)) == WAIT_TIMEOUT) {
        auto &screen = *mapping.view;
        const LONG request = InterlockedCompareExchange(&screen.request, 0, 0);
        if (request != InterlockedCompareExchange(&screen.response, 0, 0)) {
            capture(output.value, screen);
            InterlockedExchange(&screen.response, request);
        }
    }
    DWORD code = 14;
    if (wait == WAIT_OBJECT_0) GetExitCodeProcess(process.value, &code);
    return static_cast<int>(code);
}

int driver(SHORT columns, SHORT rows, const std::wstring &arguments) {
    const auto name = L"Local\\CanaryLanguageScreen-" + std::to_wstring(GetCurrentProcessId());
    ScreenMapping mapping;
    if (!mapping.open(name.c_str(), true)) return 20;
    wchar_t self[32768]{};
    const DWORD size = GetModuleFileNameW(nullptr, self, static_cast<DWORD>(std::size(self)));
    if (!size || size >= std::size(self)) return 21;
    Handle inputRead, inputWrite, outputRead, outputWrite;
    if (!CreatePipe(&inputRead.value, &inputWrite.value, nullptr, 8192) ||
        !CreatePipe(&outputRead.value, &outputWrite.value, nullptr, 8192)) return 22;
    HPCON console = nullptr;
    if (FAILED(CreatePseudoConsole({columns, rows}, inputRead.value, outputWrite.value, 0, &console))) return 23;
    inputRead.close();
    outputWrite.close();

    std::string raw;
    std::mutex outputLock;
    bool overflow = false;
    // Keep draining during ClosePseudoConsole, which may otherwise wait for its final output flush.
    std::thread drain([&] {
        char chunk[4096];
        DWORD read = 0;
        while (ReadFile(outputRead.value, chunk, sizeof(chunk), &read, nullptr) && read) {
            std::lock_guard<std::mutex> lock(outputLock);
            if (raw.size() + read <= 2 * 1024 * 1024) raw.append(chunk, read);
            else overflow = true;
        }
    });
    std::size_t sent = 0;
    const auto readOutput = [&] {
        std::lock_guard<std::mutex> lock(outputLock);
        const auto bytes = raw.substr(sent);
        sent = raw.size();
        return hex(bytes);
    };

    Attributes attributes;
    Handle job, host, thread;
    job.value = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    bool ready = job.valid() && SetInformationJobObject(job.value, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
    ready = ready && attributes.init(PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, console, sizeof(console));
    startup.lpAttributeList = attributes.value;
    const bool created = ready && launch(self, L"--host " + name + L" " + arguments,
                                         startup, FALSE, CREATE_SUSPENDED, host, thread);
    bool finished = false;
    DWORD code = 99;
    if (created && AssignProcessToJobObject(job.value, host.value) && ResumeThread(thread.value) != static_cast<DWORD>(-1)) {
        std::cout << "READY" << std::endl;
        std::string command;
        while (std::getline(std::cin, command)) {
            if (command == "finish") {
                JOBOBJECT_BASIC_ACCOUNTING_INFORMATION accounting{};
                finished = WaitForSingleObject(host.value, 6000) == WAIT_OBJECT_0 && GetExitCodeProcess(host.value, &code) &&
                           QueryInformationJobObject(job.value, JobObjectBasicAccountingInformation, &accounting, sizeof(accounting), nullptr) &&
                           accounting.ActiveProcesses == 0;
                break;
            }
            if (command == "screen") {
                auto &screen = *mapping.view;
                const LONG request = InterlockedIncrement(&screen.request);
                const auto deadline = GetTickCount64() + 1500;
                while (InterlockedCompareExchange(&screen.response, 0, 0) != request &&
                       GetTickCount64() < deadline && WaitForSingleObject(host.value, 0) == WAIT_TIMEOUT) Sleep(5);
                const auto view = InterlockedCompareExchange(&screen.response, 0, 0) == request ? utf8(screen) : std::string{};
                std::cout << "SCREEN " << hex(view) << ' ' << readOutput() << std::endl;
            } else if (command.compare(0, 4, "key ") == 0 && command.size() > 4 && command.size() <= 516 && command.size() % 2 == 0) {
                std::string keys;
                for (std::size_t i = 4; i < command.size(); i += 2) keys += static_cast<char>(std::stoul(command.substr(i, 2), nullptr, 16));
                DWORD wrote = 0;
                if (!WriteFile(inputWrite.value, keys.data(), static_cast<DWORD>(keys.size()), &wrote, nullptr) || wrote != keys.size()) break;
                std::cout << "SENT" << std::endl;
            } else break;
        }
    }
    if (!finished && created) {
        TerminateJobObject(job.value, 95);
        if (WaitForSingleObject(host.value, 0) == WAIT_TIMEOUT) TerminateProcess(host.value, 95);
        WaitForSingleObject(host.value, 2000);
    }
    ClosePseudoConsole(console);
    drain.join();
    std::cout << (finished && !overflow ? "DONE " : "FAILED ") << code << ' ' << readOutput() << std::endl;
    return finished && !overflow && code == 0 ? 0 : 1;
}
}

int wmain(int argc, wchar_t **argv) {
    if (argc < 5) return 2;
    // The test passes only absolute file paths and fixed flags. Quotes/trailing backslashes cannot occur in those arguments.
    std::wstring arguments;
    for (int i = 4; i < argc; ++i) arguments += L"\"" + std::wstring(argv[i]) + L"\" ";
    if (std::wstring(argv[1]) == L"--host") return consoleHost(argv[2], argv[3], arguments);
    const auto columns = std::stoi(argv[1]), rows = std::stoi(argv[2]);
    if (columns < 20 || columns > maxColumns || rows < 12 || rows > maxRows) return 2;
    return driver(static_cast<SHORT>(columns), static_cast<SHORT>(rows), L"\"" + std::wstring(argv[3]) + L"\" " + arguments);
}
