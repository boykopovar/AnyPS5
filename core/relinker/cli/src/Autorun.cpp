#include <Cli.hpp>
#include <io/NativePath.hpp>
#include <domain/Types.hpp>
#include <filesystem>
#include <iostream>
#include <limits>
#include <string>
#include <string_view>
#include <cstdlib>
#include <cerrno>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <prx/libc/include/HostExecutable.hpp>
#include <windows.h>
#else
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>

extern char** environ;
#endif

namespace Cli {

int Autorun(const std::string& absPath, bool toWindows) {
    if (!toWindows) {
        const auto path = Io::NativePath(absPath);
        constexpr auto executable = std::filesystem::perms::owner_exec | std::filesystem::perms::group_exec | std::filesystem::perms::others_exec;
        if ((std::filesystem::status(path).permissions() & executable) != executable)
            std::filesystem::permissions(path, executable, std::filesystem::perm_options::add);
    }

    int rawCode = 0;
    int exitCode = 0;

#ifdef _WIN32
    const auto path = Io::NativePath(absPath);
    std::wstring command = L"\"" + path.native() + L"\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    const auto directory = HostExecutable::LaunchDirectory("Autorun");
    if (!CreateProcessW(path.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, directory.c_str(), &startup, &process)) {
        const unsigned long runError = GetLastError();
        throw Domain::RelinkerException("Cannot run the output executable: " + absPath + " (error " + std::to_string(runError) + ")");
    }
    if (WaitForSingleObject(process.hProcess, INFINITE) != WAIT_OBJECT_0) {
        const unsigned long waitError = GetLastError();
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        throw Domain::RelinkerException("Cannot wait for the output executable: " + absPath + " (error " + std::to_string(waitError) + ")");
    }
    unsigned long rawExitCode = 0;
    if (!GetExitCodeProcess(process.hProcess, &rawExitCode)) {
        const unsigned long exitError = GetLastError();
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        throw Domain::RelinkerException("Cannot read the output executable exit code: " + absPath + " (error " + std::to_string(exitError) + ")");
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    rawCode = static_cast<int>(rawExitCode);
    exitCode = rawCode;
    std::cout << "\nExit code: " << rawCode << '\n';
#else
    std::string file = absPath;
    struct sigaction ignore{};
    ignore.sa_handler = SIG_IGN;
    sigemptyset(&ignore.sa_mask);
    struct sigaction oldInterrupt{};
    struct sigaction oldQuit{};
    sigaction(SIGINT, &ignore, &oldInterrupt);
    sigaction(SIGQUIT, &ignore, &oldQuit);
    sigset_t defaults;
    sigemptyset(&defaults);
    if (oldInterrupt.sa_handler != SIG_IGN) sigaddset(&defaults, SIGINT);
    if (oldQuit.sa_handler != SIG_IGN) sigaddset(&defaults, SIGQUIT);
    posix_spawnattr_t attributes;
    int runError = posix_spawnattr_init(&attributes);
    const bool attributesInitialized = runError == 0;
    if (runError == 0) runError = posix_spawnattr_setsigdefault(&attributes, &defaults);
    if (runError == 0) runError = posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSIGDEF);
    char* arguments[] = {file.data(), nullptr};
    pid_t child = 0;
    if (runError == 0) runError = posix_spawn(&child, file.c_str(), nullptr, &attributes, arguments, environ);
    if (attributesInitialized) posix_spawnattr_destroy(&attributes);
    while (runError == 0 && waitpid(child, &rawCode, 0) < 0) {
        if (errno != EINTR) runError = errno;
    }
    sigaction(SIGINT, &oldInterrupt, nullptr);
    sigaction(SIGQUIT, &oldQuit, nullptr);

    if (runError != 0) {
        throw Domain::RelinkerException("Cannot run or wait for the output executable: " + absPath + " (error " + std::to_string(runError) + ")");
    }
    const int signal = rawCode & 0x7F;
    exitCode = signal ? 128 + signal : (rawCode >> 8) & 0xFF;
    std::cout << "\nRaw exit code: " << rawCode << "; Unpacked: " << exitCode << '\n';
#endif

    const char* noPause = std::getenv("ANYPS5_AUTORUN_NO_PAUSE");
    if (!noPause || std::string_view(noPause) != "1") {
        std::cout << "\nPress Enter to exit...\n";
        std::cin.ignore((std::numeric_limits<std::streamsize>::max)(), '\n');
    }

    return exitCode;
}

}
