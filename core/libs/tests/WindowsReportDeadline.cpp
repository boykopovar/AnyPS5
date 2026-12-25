#include <cstdio>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <windows.h>

namespace {

constexpr char BlockedReport[] = "failure report callback blocked\n";
constexpr char BlockedOutput[] = "diagnostic output pipe is full\n";
constexpr char ReturnedDuringDump[] = "SIGABRT returned during timed dump\n";
constexpr char Flushed[] = "end flush callback ran\n";
constexpr DWORD DeadlineExit = 0xc0000409;

enum class Mode { Abort, AbortReturn, TimedDump, TimedDumpOutput, OverlappingReports, TimedDumpFlush, TimedDumpBlockedFlush };
HANDLE g_dumpCallbackStarted = nullptr;

bool IsTimedDump(Mode mode) {
    return mode != Mode::Abort && mode != Mode::AbortReturn;
}

void BlockReport() noexcept {
    DWORD written = 0;
    WriteFile(GetStdHandle(STD_ERROR_HANDLE), BlockedReport, sizeof(BlockedReport) - 1, &written, nullptr);
    if (g_dumpCallbackStarted != nullptr) SetEvent(g_dumpCallbackStarted);
    Sleep(INFINITE);
}

void Flush() {
    DWORD written = 0;
    WriteFile(GetStdHandle(STD_ERROR_HANDLE), Flushed, sizeof(Flushed) - 1, &written, nullptr);
}

void BlockFlush() {
    Flush();
    Sleep(INFINITE);
}

int Child(const char* libc, Mode mode) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    if (_putenv_s("APS5_HANG_DUMP_SECS", IsTimedDump(mode) ? "2" : "") != 0) return 1;
    if (_putenv_s("ANYPS5_LOG_FILE", "") != 0) return 1;
    const HMODULE module = LoadLibraryExA(libc, nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (module == nullptr) return 1;
    if (mode == Mode::AbortReturn) {
        if (std::raise(SIGABRT) != 0) return 1;
        Sleep(11000);
        return 0;
    }
    if (mode == Mode::TimedDumpOutput) {
        HANDLE unread = nullptr;
        HANDLE full = nullptr;
        if (!CreatePipe(&unread, &full, nullptr, 4096) || !SetStdHandle(STD_ERROR_HANDLE, full)) return 1;
        DWORD capacity = 0;
        if (!GetNamedPipeInfo(full, nullptr, &capacity, nullptr, nullptr) || capacity == 0) return 1;
        const HANDLE filler = CreateThread(nullptr, 0, [](LPVOID pipe) -> DWORD {
            static char bytes[1 << 20]{};
            DWORD written = 0;
            WriteFile(static_cast<HANDLE>(pipe), bytes, sizeof(bytes), &written, nullptr);
            return 0;
        }, full, 0, nullptr);
        if (filler == nullptr) return 1;
        DWORD available = 0;
        const auto start = GetTickCount64();
        do {
            if (!PeekNamedPipe(unread, nullptr, 0, nullptr, &available, nullptr)) return 1;
            if (available >= capacity) break;
            Sleep(1);
        } while (GetTickCount64() - start < 1000);
        if (available < capacity || WaitForSingleObject(filler, 0) != WAIT_TIMEOUT) return 1;
        CloseHandle(filler);
        DWORD written = 0;
        if (!WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), BlockedOutput, sizeof(BlockedOutput) - 1, &written, nullptr)) return 1;
    } else {
        const auto registerReport = reinterpret_cast<void (*)(void (*)() noexcept)>(GetProcAddress(module, "LibcRegisterFailureReport_nid_no_patch"));
        if (registerReport == nullptr) return 1;
        if (mode == Mode::OverlappingReports) {
            g_dumpCallbackStarted = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            if (g_dumpCallbackStarted == nullptr) return 1;
        }
        registerReport(BlockReport);
        if (mode == Mode::OverlappingReports) {
            if (WaitForSingleObject(g_dumpCallbackStarted, 8000) != WAIT_OBJECT_0 || std::raise(SIGABRT) != 0) return 1;
            CloseHandle(g_dumpCallbackStarted);
            DWORD written = 0;
            if (!WriteFile(GetStdHandle(STD_ERROR_HANDLE), ReturnedDuringDump, sizeof(ReturnedDuringDump) - 1, &written, nullptr)) return 1;
        }
    }
    if (mode == Mode::TimedDumpFlush || mode == Mode::TimedDumpBlockedFlush) {
        const auto setEndFlush = reinterpret_cast<void (*)(void (*)())>(GetProcAddress(module, "LibcSetEndFlush_nid_no_patch"));
        if (setEndFlush == nullptr) return 1;
        setEndFlush(mode == Mode::TimedDumpFlush ? Flush : BlockFlush);
    }
    if (mode == Mode::Abort) std::abort();
    Sleep(INFINITE);
    return 1;
}

}

int main(int argc, char** argv) {
    if (argc != 3 && argc != 4) return 2;
    Mode mode = Mode::Abort;
    if (std::strcmp(argv[2], "abort_return") == 0) mode = Mode::AbortReturn;
    else if (std::strcmp(argv[2], "timed_dump") == 0) mode = Mode::TimedDump;
    else if (std::strcmp(argv[2], "timed_dump_output") == 0) mode = Mode::TimedDumpOutput;
    else if (std::strcmp(argv[2], "overlapping_reports") == 0) mode = Mode::OverlappingReports;
    else if (std::strcmp(argv[2], "timed_dump_flush") == 0) mode = Mode::TimedDumpFlush;
    else if (std::strcmp(argv[2], "timed_dump_blocked_flush") == 0) mode = Mode::TimedDumpBlockedFlush;
    else if (std::strcmp(argv[2], "abort") != 0) return 2;
    if (argc == 4) return Child(argv[1], mode);

    char self[MAX_PATH]{};
    const DWORD pathSize = GetModuleFileNameA(nullptr, self, MAX_PATH);
    if (pathSize == 0 || pathSize == MAX_PATH) return 1;
    SECURITY_ATTRIBUTES inherited{sizeof(inherited), nullptr, TRUE};
    HANDLE read = nullptr;
    HANDLE write = nullptr;
    if (!CreatePipe(&read, &write, &inherited, 0)) return 1;
    if (!SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0)) {
        CloseHandle(read);
        CloseHandle(write);
        return 1;
    }
    STARTUPINFOA startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = write;
    startup.hStdError = write;
    PROCESS_INFORMATION child{};
    std::string command = std::string("\"") + self + "\" \"" + argv[1] + "\" " + argv[2] + " child";
    const auto start = GetTickCount64();
    const BOOL created = CreateProcessA(self, command.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &child);
    CloseHandle(write);
    if (!created) {
        CloseHandle(read);
        return 1;
    }
    std::string output;
    std::thread reader([read, &output] {
        char buffer[4096];
        DWORD count = 0;
        while (ReadFile(read, buffer, sizeof(buffer), &count, nullptr) && count != 0) output.append(buffer, count);
    });
    const DWORD wait = WaitForSingleObject(child.hProcess, 20000);
    const auto elapsed = GetTickCount64() - start;
    if (wait != WAIT_OBJECT_0) TerminateProcess(child.hProcess, 1);
    DWORD code = 0;
    GetExitCodeProcess(child.hProcess, &code);
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
    reader.join();
    CloseHandle(read);
    const bool timedDump = IsTimedDump(mode);
    const char* report = timedDump ? "FATAL: timed dump" : "FATAL: abort() (SIGABRT)";
    const auto header = output.find(report);
    if (wait == WAIT_OBJECT_0) {
        if (mode == Mode::AbortReturn && code == 0 && header != std::string::npos) return 0;
        if (code == DeadlineExit && elapsed >= (timedDump ? 11000 : 9000) && elapsed <= 18000) {
            if (mode == Mode::TimedDumpOutput && output.find(BlockedOutput) != std::string::npos) return 0;
            const auto blocked = output.find(BlockedReport, header);
            const auto flushed = output.find(Flushed);
            if (mode == Mode::OverlappingReports) {
                const auto abortHeader = output.find("FATAL: abort() (SIGABRT)", blocked);
                if (abortHeader != std::string::npos && output.find(ReturnedDuringDump, abortHeader) != std::string::npos) return 0;
            } else if (mode == Mode::TimedDumpBlockedFlush) {
                if (flushed != std::string::npos && header == std::string::npos && output.find(BlockedReport) == std::string::npos) return 0;
            } else if (blocked != std::string::npos) {
                if (mode != Mode::TimedDumpFlush || flushed < header) return 0;
            }
        }
    }
    std::fprintf(stderr, "%s report: wait %lu, exit 0x%08lx\n%s", argv[2], wait, code, output.c_str());
    return 1;
}
