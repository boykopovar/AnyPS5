#include <Cli.hpp>
#include <domain/Types.hpp>
#include <cerrno>
#include <cstdlib>
#include <optional>
#include <chrono>
#include <csignal>
#ifndef _WIN32
#include <sys/resource.h>
#include <sys/stat.h>
#endif
#include <filesystem>
#include <io/NativePath.hpp>
#include <fstream>
#include <iostream>
#include <new>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif

#ifndef _WIN32
namespace {

bool failNextAllocation = false;

}

void* operator new(std::size_t size) {
    if (failNextAllocation) {
        failNextAllocation = false;
        throw std::bad_alloc();
    }
    if (void* memory = std::malloc(size == 0 ? 1 : size)) return memory;
    throw std::bad_alloc();
}

void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, std::size_t) noexcept { std::free(memory); }
#endif

namespace {

void SetNoPause(const char* value) {
#ifdef _WIN32
    if (_putenv_s("ANYPS5_AUTORUN_NO_PAUSE", value ? value : "") != 0) throw std::runtime_error("Cannot set autorun environment");
#else
    if ((value ? setenv("ANYPS5_AUTORUN_NO_PAUSE", value, 1) : unsetenv("ANYPS5_AUTORUN_NO_PAUSE")) != 0)
        throw std::runtime_error("Cannot set autorun environment");
#endif
}

class EnvironmentGuard {
public:
    EnvironmentGuard() {
        if (const auto* value = std::getenv("ANYPS5_AUTORUN_NO_PAUSE")) saved = value;
        SetNoPause(nullptr);
    }
    ~EnvironmentGuard() { SetNoPause(saved ? saved->c_str() : nullptr); }
private:
    std::optional<std::string> saved;
};

std::filesystem::path ExecutablePath(const char* argument) {
#ifdef _WIN32
    static_cast<void>(argument);
    std::vector<wchar_t> filename(32768);
    const auto size = GetModuleFileNameW(nullptr, filename.data(), static_cast<DWORD>(filename.size()));
    if (size == 0 || size >= filename.size()) throw std::runtime_error("Cannot locate the autorun test executable");
    return std::filesystem::path(filename.data());
#else
    return std::filesystem::absolute(argument);
#endif
}

}

int main(int, char* argv[]) {
    const auto executable = ExecutablePath(argv[0]);
    const auto name = executable.stem().string();
#ifdef _WIN32
    if (name.starts_with("anyps5-autorun-child-long-cwd-")) {
        std::ifstream marker("anyps5-autorun-cwd-marker.txt");
        std::string value;
        return (marker >> value) && value == "expected-working-directory" ? 42 : 1;
    }
#endif
    if (name.starts_with("anyps5-autorun-child-")) {
        if (name.find("signal") != std::string::npos) {
#ifndef _WIN32
            const rlimit noCore{1, 1};
            setrlimit(RLIMIT_CORE, &noCore);
#endif
            std::raise(SIGILL);
        }
        if (name.find("environment") != std::string::npos) return std::getenv("DYLD_FALLBACK_LIBRARY_PATH") ? 42 : 43;
#ifndef _WIN32
        if (name.find("dispositions") != std::string::npos) {
            const auto interrupt = name.find("ignore-int") != std::string::npos ? SIG_IGN : SIG_DFL;
            const auto quit = name.find("ignore-quit") != std::string::npos ? SIG_IGN : SIG_DFL;
            return std::signal(SIGINT, SIG_DFL) == interrupt && std::signal(SIGQUIT, SIG_DFL) == quit ? 42 : 43;
        }
#endif
        return 42;
    }
    auto child = std::filesystem::temp_directory_path() / ("anyps5-autorun-child-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + " with spaces" + executable.extension().string());
#ifndef _WIN32
    const auto signaled = child.parent_path() / ("anyps5-autorun-child-signal-" + child.filename().string());
    const auto script = child.parent_path() / ("anyps5-autorun-script-" + child.filename().string());
    const auto environmentChild = child.parent_path() / ("anyps5-autorun-child-environment-" + child.filename().string());
    const auto changeTime = [](const std::filesystem::path& path) {
        struct stat info {};
        if (stat(path.c_str(), &info) != 0) throw std::runtime_error("Cannot stat " + path.string());
#ifdef __APPLE__
        return info.st_ctimespec.tv_sec * 1000000000LL + info.st_ctimespec.tv_nsec;
#else
        return info.st_ctim.tv_sec * 1000000000LL + info.st_ctim.tv_nsec;
#endif
    };
#endif
    const EnvironmentGuard environment;
    std::istringstream input("\n\n\n");
    auto* savedInput = std::cin.rdbuf(input.rdbuf());
    int result = 0;
    std::vector<std::filesystem::path> aliases;
    try {
        std::filesystem::copy_file(executable, child);
#ifndef _WIN32
        const auto changed = changeTime(executable);
        constexpr auto executeBits = std::filesystem::perms::owner_exec | std::filesystem::perms::group_exec | std::filesystem::perms::others_exec;
        std::filesystem::permissions(child, executeBits, std::filesystem::perm_options::add);
        const auto fixtureChanged = changeTime(child);
#endif
        for (const char* value : {"1", "0", "yes", "", "10", "1 "}) {
            SetNoPause(value);
            std::istringstream pending("\nremaining");
            auto* originalInput = std::cin.rdbuf(pending.rdbuf());
            std::ostringstream output;
            auto* originalOutput = std::cout.rdbuf(output.rdbuf());
            int code;
            try {
                code = Cli::Autorun(child.string(), true);
            } catch (...) {
                std::cin.rdbuf(originalInput);
                std::cout.rdbuf(originalOutput);
                throw;
            }
            std::cin.rdbuf(originalInput);
            std::cout.rdbuf(originalOutput);
            const bool skipped = std::string(value) == "1";
            if (code != 42 || (pending.tellg() == 0) != skipped ||
                (output.str().find("Press Enter") == std::string::npos) != skipped)
                throw std::runtime_error("Autorun pause option changed the exit code, input position or prompt");
        }
        SetNoPause(nullptr);
        std::vector<std::string> suffixes{""};
#ifndef _WIN32
        suffixes.insert(suffixes.end(), {" $HOME", " $(printf substituted)", " `printf substituted`",
            " 'single'", " \"double\"", " \\backslash", " line\nbreak"});
#endif
        for (const auto& suffix : suffixes) {
            const auto alias = std::filesystem::path(child.string() + suffix);
            if (alias != child) {
                std::filesystem::create_symlink(child, alias);
                aliases.push_back(alias);
            }
            for (const bool windows : {false, true}) {
                const int code = Cli::Autorun(alias.string(), windows);
                if (code != 42) throw std::runtime_error("Autorun changed exit code 42 to " +
                    std::to_string(code) + " for " + alias.string());
            }
        }
#ifdef _WIN32
        const auto expectLaunchFailure = [&](unsigned long expectedError) {
            try {
                Cli::Autorun(child.string(), true);
            } catch (const Domain::RelinkerException& error) {
                const std::string expected = "Cannot run the output executable: " + child.string() +
                    " (error " + std::to_string(expectedError) + ")";
                if (error.what() != expected)
                    throw std::runtime_error("Autorun lost the Windows launch error: " + std::string(error.what()));
                return;
            }
            throw std::runtime_error("Autorun accepted an unusable executable");
        };
        const auto longChild = child.parent_path() / ("anyps5-autorun-child-long-cwd-" + child.filename().string());
        const auto longRoot = child.parent_path() / ("anyps5-autorun-cwd-" +
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        const auto originalDirectory = std::filesystem::current_path();
        std::vector<std::filesystem::path> directories;
        auto extended = [](const std::filesystem::path& path) {
            const auto native = path.native();
            if (native.starts_with(L"\\\\?\\")) return native;
            return native.starts_with(L"\\\\") ? L"\\\\?\\UNC\\" + native.substr(2) : L"\\\\?\\" + native;
        };
        bool childCopied = false;
        bool markerWritten = false;
        auto cleanup = [&] {
            bool success = SetCurrentDirectoryW(originalDirectory.c_str()) != FALSE;
            if (childCopied && !DeleteFileW(longChild.c_str())) success = false;
            if (markerWritten && !DeleteFileW((extended(directories.back()) + L"\\anyps5-autorun-cwd-marker.txt").c_str()))
                success = false;
            for (auto directory = directories.rbegin(); directory != directories.rend(); ++directory)
                if (!RemoveDirectoryW(extended(*directory).c_str())) success = false;
            return success;
        };
        try {
            std::filesystem::copy_file(executable, longChild);
            childCopied = true;
            auto deep = longRoot;
            while (true) {
                if (!CreateDirectoryW(extended(deep).c_str(), nullptr))
                    throw std::runtime_error("Cannot create the long autorun working directory");
                directories.push_back(deep);
                if (deep.native().size() > MAX_PATH + 4) break;
                deep /= L"autorun-long-directory-component-with-ordinary-name";
            }
            std::wstring shortDirectory(32768, L'\0');
            const auto shortLength = GetShortPathNameW(extended(deep).c_str(), shortDirectory.data(),
                static_cast<DWORD>(shortDirectory.size()));
            if (shortLength == 0 || shortLength >= shortDirectory.size())
                throw std::runtime_error("Cannot resolve the autorun working-directory short alias: " +
                    std::to_string(GetLastError()));
            shortDirectory.resize(shortLength);
            if (shortDirectory.starts_with(L"\\\\?\\UNC\\")) shortDirectory = L"\\\\" + shortDirectory.substr(8);
            else if (shortDirectory.starts_with(L"\\\\?\\")) shortDirectory.erase(0, 4);
            if (shortDirectory.size() > MAX_PATH - 2) {
                std::cout << "SKIP: no usable short alias for the long autorun working directory\n";
            } else {
                std::ofstream marker(std::filesystem::path(extended(deep)) / "anyps5-autorun-cwd-marker.txt");
                markerWritten = static_cast<bool>(marker);
                marker << "expected-working-directory";
                marker.close();
                if (!marker) throw std::runtime_error("Cannot write the autorun working-directory marker");
                if (!SetCurrentDirectoryW(deep.c_str())) {
                    if (GetLastError() == ERROR_FILENAME_EXCED_RANGE) {
                        std::cout << "SKIP: Windows long paths are disabled\n";
                    } else {
                        throw std::runtime_error("Cannot enter the long autorun working directory");
                    }
                } else {
                    std::wstring current(32768, L'\0');
                    const auto length = GetCurrentDirectoryW(static_cast<DWORD>(current.size()), current.data());
                    if (length <= MAX_PATH - 2 || length >= current.size())
                        throw std::runtime_error("Autorun test did not enter a long working directory");
                    SetNoPause("1");
                    if (Cli::Autorun(Io::Utf8Path(longChild), true) != 42)
                        throw std::runtime_error("Autorun did not launch in the long working directory");
                    std::cout << "Long working-directory Autorun passed\n";
                }
            }
        } catch (...) {
            cleanup();
            throw;
        }
        if (!cleanup()) throw std::runtime_error("Cannot clean up the long autorun working directory");
        SetNoPause(nullptr);

        std::filesystem::remove(child);
        expectLaunchFailure(ERROR_FILE_NOT_FOUND);
        {
            std::ofstream invalid(child, std::ios::binary);
            invalid.exceptions(std::ios::failbit | std::ios::badbit);
            invalid.close();
        }
        expectLaunchFailure(ERROR_BAD_EXE_FORMAT);
#else
        const auto oldInterrupt = std::signal(SIGINT, SIG_DFL);
        const auto oldQuit = std::signal(SIGQUIT, SIG_DFL);
        if (oldInterrupt == SIG_ERR || oldQuit == SIG_ERR)
            throw std::runtime_error("Cannot save the autorun signal dispositions");
        try {
            const auto handler = +[](int) {};
            for (const auto interrupt : {SIG_DFL, SIG_IGN, handler}) {
                for (const auto quit : {SIG_DFL, SIG_IGN, handler}) {
                    const auto dispositions = child.parent_path() / ("anyps5-autorun-child-dispositions-" +
                        std::string(interrupt == SIG_IGN ? "ignore-int-" : "default-int-") +
                        (quit == SIG_IGN ? "ignore-quit-" : "default-quit-") + std::to_string(aliases.size()));
                    std::filesystem::create_symlink(child, dispositions);
                    aliases.push_back(dispositions);
                    if (std::signal(SIGINT, interrupt) == SIG_ERR || std::signal(SIGQUIT, quit) == SIG_ERR)
                        throw std::runtime_error("Cannot set the autorun signal dispositions");
                    const int code = Cli::Autorun(dispositions.string(), false);
                    const auto restoredInterrupt = std::signal(SIGINT, SIG_DFL);
                    const auto restoredQuit = std::signal(SIGQUIT, SIG_DFL);
                    if (code != 42 || restoredInterrupt != interrupt || restoredQuit != quit)
                        throw std::runtime_error("Autorun changed inherited or parent signal dispositions");
                    const auto argument = dispositions.string();
                    if (std::signal(SIGINT, interrupt) == SIG_ERR || std::signal(SIGQUIT, quit) == SIG_ERR)
                        throw std::runtime_error("Cannot set the autorun allocation failure signal dispositions");
                    bool allocationFailed = false;
                    failNextAllocation = true;
                    try {
                        Cli::Autorun(argument, true);
                    } catch (const std::bad_alloc&) {
                        allocationFailed = true;
                    }
                    failNextAllocation = false;
                    const auto failureInterrupt = std::signal(SIGINT, SIG_DFL);
                    const auto failureQuit = std::signal(SIGQUIT, SIG_DFL);
                    if (!allocationFailed || failureInterrupt != interrupt || failureQuit != quit)
                        throw std::runtime_error("Autorun changed signal dispositions after an allocation failure");
                }
            }
        } catch (...) {
            std::signal(SIGINT, oldInterrupt);
            std::signal(SIGQUIT, oldQuit);
            throw;
        }
        if (std::signal(SIGINT, oldInterrupt) == SIG_ERR || std::signal(SIGQUIT, oldQuit) == SIG_ERR)
            throw std::runtime_error("Cannot restore the autorun signal dispositions");
        const auto savedHandler = std::signal(SIGCHLD, SIG_IGN);
        if (savedHandler == SIG_ERR) throw std::runtime_error("Cannot ignore SIGCHLD for the autorun failure test");
        try {
            for (const bool windows : {false, true}) {
                bool rejected = false;
                try {
                    Cli::Autorun(child.string(), windows);
                } catch (const Domain::RelinkerException& error) {
                    const std::string message = error.what();
                    if (message.find(child.string()) == std::string::npos ||
                        message.find("(error " + std::to_string(ECHILD) + ")") == std::string::npos)
                        throw std::runtime_error("Autorun lost the failed wait's path or ECHILD error: " + message);
                    rejected = true;
                }
                if (!rejected) throw std::runtime_error("Autorun reported success after losing the child exit status");
            }
        } catch (...) {
            std::signal(SIGCHLD, savedHandler);
            throw;
        }
        if (std::signal(SIGCHLD, savedHandler) == SIG_ERR)
            throw std::runtime_error("Cannot restore SIGCHLD after the autorun failure test");
        std::filesystem::create_symlink(child, signaled);
        const int code = Cli::Autorun(signaled.string(), false);
        if (code != 128 + SIGILL) throw std::runtime_error("Autorun lost the child signal");
        std::filesystem::create_symlink(child, environmentChild);
        if (setenv("DYLD_FALLBACK_LIBRARY_PATH", "/usr/lib", 1) != 0) throw std::runtime_error("Cannot set the dyld environment");
        const int environmentCode = Cli::Autorun(environmentChild.string(), false);
        unsetenv("DYLD_FALLBACK_LIBRARY_PATH");
        if (environmentCode != 42) throw std::runtime_error("Autorun dropped DYLD_FALLBACK_LIBRARY_PATH");
        if (changeTime(executable) != changed) throw std::runtime_error("Autorun changed the mode of an output that was already executable");
        std::ofstream(script) << "#!/bin/sh\nexit 42\n";
        std::filesystem::permissions(script, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write);
        if (Cli::Autorun(script.string(), false) != 42) throw std::runtime_error("Autorun did not make a non-executable output executable");
        if (changeTime(child) != fixtureChanged) throw std::runtime_error("Autorun changed the ctime of the prepared child executable");
#endif
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        result = 1;
    }
    std::cin.rdbuf(savedInput);
    for (const auto& alias : aliases) std::filesystem::remove(alias);
    std::filesystem::remove(child);
#ifndef _WIN32
    std::filesystem::remove(signaled);
    std::filesystem::remove(environmentChild);
    std::filesystem::remove(script);
#endif
    return result;
}
