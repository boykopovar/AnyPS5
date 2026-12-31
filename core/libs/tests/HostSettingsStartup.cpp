#include "prx/libSceAgcDriver/Execution/include/AspectFit.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceVideoOut/include/Output.hpp"
#include "prx/libc/include/HostExecutable.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "SceTypes.hpp"
#include "tests/VideoOutTestEnvironment.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

#ifdef _WIN32
#define SDL_MAIN_HANDLED
#include <SDL.h>
#else
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
extern char** environ;
#endif

namespace {

constexpr int Skipped = 77;
constexpr const char* Settings[] = {
    "ANYPS5_FULLSCREEN", "ANYPS5_WINDOW_MODE", "ANYPS5_WINDOW_SIZE", "ANYPS5_DISPLAY_INDEX",
    "ANYPS5_ASPECT", "ANYPS5_UPSCALE", "ANYPS5_FSR_SHARPNESS", "APS5_OUTPUT_RESOLUTION",
};

void Require(bool value, const std::string& reason) {
    if (!value) throw std::runtime_error(reason);
}

struct ChildResult {
    int code = -1;
    std::string error;
};

#ifdef _WIN32
void SetVariable(const wchar_t* name, const wchar_t* value) {
    if (!SetEnvironmentVariableW(name, value) && !(value == nullptr && GetLastError() == ERROR_ENVVAR_NOT_FOUND)) {
        throw std::system_error(GetLastError(), std::system_category(), "SetEnvironmentVariableW");
    }
}

void SetVariable(const char* name, const char* value) {
    const auto wideName = HostExecutable::Wide(name, "settings test");
    if (value == nullptr) return SetVariable(wideName.c_str(), nullptr);
    SetVariable(wideName.c_str(), HostExecutable::Wide(value, "settings test").c_str());
}

void PrependPath(const std::filesystem::path& directory) {
    std::wstring current(32768, L'\0');
    current.resize(GetEnvironmentVariableW(L"PATH", current.data(), static_cast<DWORD>(current.size())));
    SetVariable(L"PATH", (directory.wstring() + L";" + current).c_str());
}

int Spawn(const std::filesystem::path& program, const std::string& argument, const std::filesystem::path& errorFile) {
    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    const HANDLE output = CreateFileW(errorFile.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &inherit, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    Require(output != INVALID_HANDLE_VALUE, "cannot create the child's error file");
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdOutput = output;
    startup.hStdError = output;
    PROCESS_INFORMATION process{};
    std::wstring command = L"\"" + program.wstring() + L"\" --child " + HostExecutable::Wide(argument, "settings test");
    const bool started = CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &process) != FALSE;
    CloseHandle(output);
    Require(started, "CreateProcessW failed");
    const bool finished = WaitForSingleObject(process.hProcess, 20000) == WAIT_OBJECT_0;
    if (!finished) {
        TerminateProcess(process.hProcess, 99);
        WaitForSingleObject(process.hProcess, INFINITE);
    }
    DWORD code = 0;
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    Require(finished, "the child did not finish");
    return static_cast<int>(code);
}
#else
void SetVariable(const char* name, const char* value) {
    Require((value == nullptr ? unsetenv(name) : setenv(name, value, 1)) == 0, "cannot change the environment");
}

void PrependPath(const std::filesystem::path&) {}

int Spawn(const std::filesystem::path& program, const std::string& argument, const std::filesystem::path& errorFile) {
    posix_spawn_file_actions_t actions;
    Require(posix_spawn_file_actions_init(&actions) == 0, "posix_spawn_file_actions_init failed");
    Require(posix_spawn_file_actions_addopen(&actions, 2, errorFile.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600) == 0, "cannot redirect the child's errors");
    std::string executable = program.string();
    std::string child = "--child";
    std::string value = argument;
    char* arguments[] = {executable.data(), child.data(), value.data(), nullptr};
    pid_t process = -1;
    const int spawned = posix_spawn(&process, executable.c_str(), &actions, nullptr, arguments, environ);
    posix_spawn_file_actions_destroy(&actions);
    Require(spawned == 0, "posix_spawn failed");
    int status = 0;
    Require(waitpid(process, &status, 0) == process, "waitpid failed");
    Require(WIFEXITED(status), "the child was killed by a signal");
    return WEXITSTATUS(status);
}
#endif

std::string ReadText(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

class GameFolder {
    std::filesystem::path root;
    std::filesystem::path program;

public:
    GameFolder() {
        const auto own = HostExecutable::Own("settings test");
        root = own.parent_path() / std::filesystem::path(u8"settings-\u00fc-\u65e5\u672c-");
        root += std::to_string(std::random_device{}());
        Require(std::filesystem::create_directory(root), "the game folder already exists");
        program = root / own.filename();
        std::filesystem::copy_file(own, program);
        PrependPath(own.parent_path());
        for (const char* name : Settings) SetVariable(name, nullptr);
        SetVariable("ANYPS5_LOG_FILE", nullptr);
    }

    ~GameFolder() {
        std::error_code error;
        std::filesystem::remove_all(root, error);
    }

    GameFolder(const GameFolder&) = delete;
    GameFolder& operator=(const GameFolder&) = delete;

    void Write(std::string_view text) const {
        std::ofstream file(root / "anyps5-settings.ini", std::ios::binary | std::ios::trunc);
        file << text;
        Require(static_cast<bool>(file.flush()), "cannot write the settings file");
    }

    std::filesystem::path UseLogFile() const {
        const auto log = root / "run.log";
        const auto name = log.u8string();
        SetVariable("ANYPS5_LOG_FILE", std::string(name.begin(), name.end()).c_str());
        return log;
    }

    ChildResult Run(const std::string& argument) const {
        const auto errorFile = root / "error.txt";
        ChildResult result;
        result.code = Spawn(program, argument, errorFile);
        result.error = ReadText(errorFile);
        return result;
    }
};

void Expect(const ChildResult& result, int code, std::string_view text) {
    Require(result.code == code, "the child returned " + std::to_string(result.code) + ", expected " + std::to_string(code) + ": " + result.error);
    Require(result.error.find(text) != std::string::npos, "the child did not print \"" + std::string(text) + "\": " + result.error);
}

bool DisplayUnavailable(const std::exception& error) {
    const std::string_view what = error.what();
    return dynamic_cast<const AgcDriver::VulkanUnavailable*>(&error) != nullptr ||
           what.starts_with("Vulkan: no Vulkan 1.1") || what.starts_with("Vulkan loader: ") ||
           what.starts_with("SDL_InitSubSystem(VIDEO) failed: ") || what.find("Vulkan support") != std::string_view::npos ||
           (what.starts_with("DisplayWindow: ") && what.find("Vulkan") != std::string_view::npos);
}

int Skip(const char* reason) {
    std::fprintf(stderr, "skipped, no display or Vulkan device: %s\n", reason);
    return Skipped;
}

int Child(std::string_view expected) {
    if (expected == "stretch" || expected == "keep") return AgcDriver::PresentationStretches_nid_postfix() == (expected == "stretch") ? 0 : 10;
    VideoOutTestEnvironment environment;
    const bool requireDisplay = std::getenv("ANYPS5_REQUIRE_DISPLAY") != nullptr;
#ifdef _WIN32
    if (!requireDisplay) {
        if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0) return Skip(SDL_GetError());
        SDL_Window* probe = SDL_CreateWindow("", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, 64, 64, SDL_WINDOW_VULKAN);
        if (probe == nullptr) return Skip(SDL_GetError());
        SDL_DestroyWindow(probe);
    }
#endif
    int handle = 0;
    try {
        handle = sceVideoOutOpen(255, 0, 0, nullptr);
    } catch (const std::runtime_error& error) {
        if (requireDisplay || !DisplayUnavailable(error)) throw;
        return Skip(error.what());
    }
    VideoOutOutputStatus status{};
    const bool read = handle > 0 && sceVideoOutGetOutputStatus(handle, &status) == 0;
    const int code = read && std::to_string(status.resolution) == expected ? 0 : 10;
    sceVideoOutClose(handle);
    LibcRunShutdown_nid_postfix();
    return code;
}

int Parent(std::string_view name) {
    const GameFolder folder;
    if (name == "aspect") {
        folder.Write("ANYPS5_ASPECT=stretch\n");
        Expect(folder.Run("stretch"), 0, "[settings] anyps5-settings.ini: ANYPS5_ASPECT=stretch applied");
    } else if (name == "environment") {
        folder.Write("ANYPS5_ASPECT=stretch\n");
        SetVariable("ANYPS5_ASPECT", "keep");
        Expect(folder.Run("keep"), 0, "[settings] anyps5-settings.ini: ANYPS5_ASPECT already set");
    } else if (name == "absent") {
        const auto result = folder.Run("keep");
        Expect(result, 0, "");
        Require(result.error.find("[settings]") == std::string::npos, "a missing file printed: " + result.error);
    } else if (name == "invalid") {
        folder.Write("ANYPS5_ASPECT=stretch\nnonsense\n");
        constexpr std::string_view Message = "[settings] anyps5-settings.ini:2: ";
        Expect(folder.Run("stretch"), 1, Message);
        const auto log = folder.UseLogFile();
        Expect(folder.Run("stretch"), 1, Message);
        const std::string logged = ReadText(log);
        Require(logged.find(Message) != std::string::npos, "the log file misses the error: " + logged);
    } else if (name == "output") {
        folder.Write("APS5_OUTPUT_RESOLUTION=3840x2160\n");
        const auto large = folder.Run("2");
        if (large.code == Skipped) {
            std::fputs(large.error.c_str(), stderr);
            return Skipped;
        }
        Expect(large, 0, "APS5_OUTPUT_RESOLUTION=3840x2160 applied");
        folder.Write("APS5_OUTPUT_RESOLUTION=1920x1080\n");
        Expect(folder.Run("1"), 0, "APS5_OUTPUT_RESOLUTION=1920x1080 applied");
    } else {
        throw std::invalid_argument("unknown case " + std::string(name));
    }
    return 0;
}

}

int main(int count, char** arguments) {
    try {
        if (count == 3 && std::string_view(arguments[1]) == "--child") return Child(arguments[2]);
        Require(count == 2, "expected a case name");
        return Parent(arguments[1]);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
