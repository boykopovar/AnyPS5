#include <Cli.hpp>
#include <domain/Types.hpp>
#include <cerrno>
#include <cstdlib>
#include <optional>
#include <chrono>
#include <csignal>
#ifndef _WIN32
#include <sys/stat.h>
#endif
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#include <windows.h>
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
    if (name.starts_with("anyps5-autorun-child-")) {
        if (name.find("signal") != std::string::npos) std::raise(SIGILL);
        if (name.find("environment") != std::string::npos) return std::getenv("DYLD_FALLBACK_LIBRARY_PATH") ? 42 : 43;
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
        std::filesystem::remove(child);
        expectLaunchFailure(ERROR_FILE_NOT_FOUND);
        {
            std::ofstream invalid(child, std::ios::binary);
            invalid.exceptions(std::ios::failbit | std::ios::badbit);
            invalid.close();
        }
        expectLaunchFailure(ERROR_BAD_EXE_FORMAT);
#else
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
