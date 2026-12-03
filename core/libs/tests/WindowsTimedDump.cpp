#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <windows.h>

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: %s <libc.prx>\n", argv[0]);
        return 2;
    }
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    if (LoadLibraryExA(argv[1], nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS) == nullptr) {
        std::fprintf(stderr, "%s: LoadLibraryEx failed with error %lu\n", argv[1], GetLastError());
        return 1;
    }
    std::signal(SIGABRT, SIG_DFL);
    // abort() in the UCRT fast-fails with 0xC0000409 by default, which CTest counts as a crash; exit with code 3 so the output regex decides.
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    HANDLE worker = CreateThread(nullptr, 0, [](LPVOID) -> DWORD {
        Sleep(INFINITE);
        return 0;
    }, nullptr, 0, nullptr);
    if (worker == nullptr) {
        std::fprintf(stderr, "CreateThread failed with error %lu\n", GetLastError());
        return 1;
    }
    if (FAILED(SetThreadDescription(worker, L"idleworker"))) {
        std::fprintf(stderr, "SetThreadDescription failed\n");
        return 1;
    }
    std::fputs("waiting\n", stderr);
    std::fflush(stderr);
    Sleep(10000);
    std::fputs("the timed dump did not end the process\n", stderr);
    return 1;
}
