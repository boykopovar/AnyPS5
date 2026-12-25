#include "VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/CompileBudget.hpp"
#include "prx/libSceAgcDriver/Execution/include/ComputeCompileHelper.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineCache.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "Recompiler.hpp"
#include <SDL_loadso.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <aclapi.h>
#include <shellapi.h>
#else
#include <poll.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using namespace std::chrono_literals;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

alignas(256) std::array<std::uint32_t, 10> WriterCode{0xf4080200u, 0xfa000000u, 0xbf8cc07fu, 0x7e0002ffu, 0x11223344u, 0x7e020203u, 0x7e040204u, 0xe07c0000u, 0x80020000u, 0xbf810000u};
alignas(256) std::array<std::uint32_t, 4> Output{};
alignas(256) std::array<std::uint32_t, 4> OutputDescriptor{};

std::uint32_t Low(const void* pointer) {
    return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(pointer));
}

std::uint32_t High(const void* pointer) {
    return static_cast<std::uint32_t>(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pointer)) >> 32u);
}

constexpr const char* FailingHelperMessage = "compute compile helper test: the helper failed on purpose";
constexpr const char* FailingHelperOutput = "compute compile helper test: a line the helper printed to its standard output";
constexpr int FailingHelperCode = 0x2a;
constexpr const char* HelperStartupLine = "compute compile helper test: a startup line before the helper's own error";

constexpr std::array<const char*, 4> InheritedSwitches{"APS5_BINDLESS_IMAGES", "APS5_RUNTIME_DESCRIPTOR_FIELDS", "APS5_COMPUTE_COMPILE_HELPER", "APS5_PIPELINE_STATS"};

std::filesystem::path WithSuffix(const std::filesystem::path& path, const char* suffix) {
    auto result = path;
    result += suffix;
    return result;
}

void WriteProcessId(const std::filesystem::path& capturePath) {
#ifdef _WIN32
    const auto id = static_cast<long long>(GetCurrentProcessId());
#else
    const auto id = static_cast<long long>(getpid());
#endif
    std::ofstream(WithSuffix(capturePath, ".pid"), std::ios::binary) << id << '\n';
}

std::optional<long long> HelperProcessId(const std::filesystem::path& capturePath) {
    std::ifstream stream(WithSuffix(capturePath, ".pid"), std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    if (text.empty() || text.back() != '\n') return std::nullopt;
    char* end = nullptr;
    const long long id = std::strtoll(text.c_str(), &end, 10);
    if (end == text.c_str() || *end != '\n' || id <= 0) return std::nullopt;
    return id;
}

bool ProcessGone(long long id) {
#ifdef _WIN32
    HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(id));
    if (process == nullptr) return GetLastError() == ERROR_INVALID_PARAMETER;
    const bool exited = WaitForSingleObject(process, 0) == WAIT_OBJECT_0;
    CloseHandle(process);
    return exited;
#else
    return kill(static_cast<pid_t>(id), 0) != 0 && errno == ESRCH;
#endif
}

int FailAsHelper(const std::filesystem::path& capturePath) {
    std::string mode;
    std::getline(std::ifstream(capturePath, std::ios::binary), mode);
    const auto marker = WithSuffix(capturePath, ".ran");
    const bool ranBefore = std::filesystem::exists(marker);
    std::ofstream(marker, std::ios::binary) << "ran";
    if (mode == "sleep") {
        WriteProcessId(capturePath);
        std::this_thread::sleep_for(30s);
        return 0;
    }
    if (mode == "switches") {
        std::ofstream values(WithSuffix(capturePath, ".switches"), std::ios::binary);
        for (const char* name : InheritedSwitches) {
            const char* value = std::getenv(name);
            values << (value != nullptr ? value : "unset") << '\n';
        }
        return 0;
    }
    if (mode == "hold") {
        const auto release = WithSuffix(capturePath, ".release");
        const auto until = std::chrono::steady_clock::now() + 20s;
        while (!std::filesystem::exists(release)) {
            if (std::chrono::steady_clock::now() >= until) return 3;
            std::this_thread::sleep_for(10ms);
        }
        return 0;
    }
#ifdef _WIN32
    if (mode == "error-mode") {
        std::ofstream(WithSuffix(capturePath, ".mode"), std::ios::binary) << ((GetErrorMode() & SEM_FAILCRITICALERRORS) != 0u ? "1" : "0") << '\n';
        return 0;
    }
#endif
    if (mode == "silent-once") return ranBefore ? 0 : 1;
#ifdef _WIN32
    if (mode == "silent-then-unstartable") return ranBefore ? static_cast<int>(0xc0000135u) : 1;
#else
    if (mode == "silent-then-unstartable") return ranBefore ? 127 : 1;
#endif
    if (mode == "silent") return 1;
    if (mode == "pid") {
        WriteProcessId(capturePath);
        return 0;
    }
    if (mode == "message-once") {
        if (ranBefore) return 0;
        std::fprintf(stderr, "%s\ncompute pipeline replay: failed on purpose\n", HelperStartupLine);
        return 1;
    }
    std::printf("%s\n", FailingHelperOutput);
    std::fflush(stdout);
    std::fprintf(stderr, "%s\n", FailingHelperMessage);
    return FailingHelperCode;
}

int CheckFailingHelperReason(const char* self) {
    const auto helper = std::filesystem::absolute(self);
    const auto directory = std::filesystem::temp_directory_path() / ("aps5-compute-helper-stderr-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
    const auto capture = directory / "capture.aps5cp";
    const auto cacheOut = directory / "capture.vkcache";
    std::ofstream(capture, std::ios::binary) << "capture";
    std::string error;
    const bool ran = AgcDriver::VulkanDevice::RunComputeCompileHelperProcess(helper, capture, cacheOut, error);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    Require(!ran, "a helper that exited with code 0x2a was reported as finished");
    Require(error.find("code 0x2a") != std::string::npos, "the helper failure does not name exit code 0x2a: " + error);
    Require(error.find(FailingHelperMessage) != std::string::npos, "the helper failure does not carry the helper's stderr: " + error);
    Require(error.find(FailingHelperOutput) != std::string::npos, "the helper failure does not carry what the helper printed to its standard output: " + error);
    std::cout << "compute compile helper failure reason: " << error << '\n';
    return 0;
}

int CheckHelperInheritsDeviceSwitches(const char* self) {
    const auto helper = std::filesystem::absolute(self);
    const auto directory = std::filesystem::temp_directory_path() / ("aps5-compute-helper-switches-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
    const auto capture = directory / "capture.aps5cp";
    std::ofstream(capture, std::ios::binary) << "switches\n";
    for (const char* name : InheritedSwitches) {
#ifdef _WIN32
        Require(_putenv_s(name, "1") == 0, std::string("could not set ") + name);
#else
        Require(setenv(name, "1", 1) == 0, std::string("could not set ") + name);
#endif
    }
    std::string error;
    const bool ran = AgcDriver::VulkanDevice::RunComputeCompileHelperProcess(helper, capture, directory / "capture.vkcache", error);
    std::vector<std::string> values;
    {
        std::ifstream stream(WithSuffix(capture, ".switches"), std::ios::binary);
        for (std::string line; std::getline(stream, line);) values.push_back(line);
    }
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    Require(ran && values.size() == InheritedSwitches.size(), "the helper did not report its switches: " + error);
    Require(values[0] == "1" && values[1] == "1", "the helper did not inherit the switches that select its device's descriptor limits, so it could describe another device than its parent");
    Require(values[2] == "unset", "the helper inherited the setting that starts helpers");
    Require(values[3] == "unset", "the helper inherited the setting that captures pipeline statistics");
    std::cout << "compute compile helper inherits the switches that select its device\n";
    return 0;
}

int CheckSilentHelperRunsOnceMore(const char* self) {
    const auto helper = std::filesystem::absolute(self);
    unsigned waits = 0;
    bool room = true;
    std::vector<std::string> lines;
    const auto run = [&](const char* mode, unsigned& runs, std::string& error) {
        auto directory = std::filesystem::temp_directory_path() / std::filesystem::path(u8"aps5-compute-helper-retry-\u4e2d\u6587-");
        directory += std::string(mode) + "-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
        std::filesystem::create_directories(directory);
        const auto capture = directory / "capture.aps5cp";
        std::ofstream(capture, std::ios::binary) << mode << '\n';
        waits = 0;
        lines.clear();
        const bool ran = AgcDriver::VulkanDevice::RunComputeCompileHelperOnceMore(helper, capture, directory / "capture.vkcache", error, runs, {}, [&] {
            ++waits;
            if (waits == 2) {
                const auto until = std::chrono::steady_clock::now() + 20ms;
                while (std::chrono::steady_clock::now() < until) std::this_thread::sleep_until(until);
            }
            return AgcDriver::ComputeHelperMemory::Admission{room, waits == 2 || !room};
        }, "0x1234 (5 SPIR-V words)", [&](const std::string& line) { lines.push_back(line); });
        std::error_code ignored;
        std::filesystem::remove_all(directory, ignored);
        return ran;
    };
    const auto logged = [&](std::string_view text) {
        return std::ranges::any_of(lines, [&](const std::string& line) { return line.find("0x1234 (5 SPIR-V words)") != std::string::npos && line.find(text) != std::string::npos; });
    };
    unsigned runs = 0;
    std::string error;
    bool ran = run("silent-once", runs, error);
    Require(waits == 2, "a helper was not held until host memory had room before each of its runs (" + std::to_string(waits) + " waits for 2 runs)");
    Require(ran && runs == 2, "a helper that exited with code 1 and nothing of its own was not run once more (" + std::to_string(runs) + " runs): " + error);
    Require(std::ranges::any_of(lines, [](const std::string& line) {
        const auto at = line.find("the helper's second run starts after waiting ");
        return line.find("0x1234 (5 SPIR-V words)") != std::string::npos && at != std::string::npos && std::strtoll(line.c_str() + at + std::strlen("the helper's second run starts after waiting "), nullptr, 10) >= 20;
    }), "the log does not say when the helper's second run started and how long it waited for host memory");
    Require(!logged("the helper starts"), "the log reported a wait before a first run that was admitted without waiting");
    ran = run("silent", runs, error);
    Require(!ran && runs == 2 && error.find("failed twice") != std::string::npos, "a helper that failed silently twice was run " + std::to_string(runs) + " times or did not say so: " + error);
    ran = run("silent-then-unstartable", runs, error);
    Require(!ran && runs == 2 && error.starts_with("helper could not start: "), "a helper whose second run could not start after a silent first run was not reported as unable to start (" + std::to_string(runs) + " runs): " + error);
    ran = run("message-once", runs, error);
    Require(waits == 1, "a helper that printed its own error waited for host memory a second time (" + std::to_string(waits) + " waits)");
    Require(!ran && runs == 1, "a helper that printed its own error was run once more (" + std::to_string(runs) + " runs): " + error);
    Require(error.find("helper stderr: compute pipeline replay: failed on purpose") != std::string::npos && error.find(HelperStartupLine) == std::string::npos, "the helper failure does not begin the helper's stderr at its own error: " + error);
    room = false;
    ran = run("silent-once", runs, error);
    Require(ran && runs == 2 && logged("the helper starts after waiting") && logged("still had no room"), "a helper that started without host memory room was not reported as starting anyway");
    std::cout << "compute compile helper runs once more after a silent exit\n";
    return 0;
}

int CheckUnstartableHelper(const char* self) {
    const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const auto directory = std::filesystem::temp_directory_path() / ("aps5-compute-helper-unstartable-" + stamp);
    std::filesystem::create_directories(directory);
    const auto capture = directory / "capture.aps5cp";
    std::string error;
    std::string again;
    unsigned runs = 0;
    std::error_code ignored;
#ifdef _WIN32
    static_cast<void>(self);
    std::wstring selfName(MAX_PATH, L'\0');
    selfName.resize(GetModuleFileNameW(nullptr, selfName.data(), static_cast<DWORD>(selfName.size())));
    const std::filesystem::path selfPath(selfName);
    std::ofstream(capture, std::ios::binary) << "error-mode\n";
    UINT previous = SetErrorMode(0);
    std::atomic<bool> watching{true};
    std::atomic<bool> changed{false};
    std::thread watcher([&] {
        while (watching.load(std::memory_order_relaxed)) {
            if ((GetErrorMode() & SEM_FAILCRITICALERRORS) != 0u) changed.store(true, std::memory_order_relaxed);
        }
    });
    bool ranWithMode = true;
    for (int launch = 0; launch < 8 && ranWithMode; ++launch) ranWithMode = AgcDriver::VulkanDevice::RunComputeCompileHelperProcess(selfPath, capture, directory / ("mode-" + std::to_string(launch) + ".vkcache"), error, 20s);
    watching.store(false, std::memory_order_relaxed);
    watcher.join();
    const UINT after = SetErrorMode(previous);
    std::string mode;
    std::getline(std::ifstream(WithSuffix(capture, ".mode"), std::ios::binary), mode);
    Require(after == 0u, "starting a helper left the process error mode changed to " + std::to_string(after));
    Require(!changed.load(), "the process error mode had SEM_FAILCRITICALERRORS while a helper started, so a process another thread created then would inherit it");
    Require(ranWithMode && mode == "1", "a helper started without SEM_FAILCRITICALERRORS, so Windows can show a dialog when it cannot load a library (mode " + mode + "): " + error);
    const auto isolated = selfPath.parent_path() / ("aps5-compute-helper-isolated-" + stamp);
    std::filesystem::create_directories(isolated);
    const auto helper = isolated / selfPath.filename();
    std::filesystem::copy_file(selfPath, helper);
    std::wstring savedPath(32767, L'\0');
    savedPath.resize(GetEnvironmentVariableW(L"PATH", savedPath.data(), static_cast<DWORD>(savedPath.size())));
    wchar_t system[MAX_PATH];
    const UINT systemLength = GetSystemDirectoryW(system, MAX_PATH);
    SetEnvironmentVariableW(L"PATH", systemLength != 0u && systemLength < MAX_PATH ? system : L"");
    previous = SetErrorMode(0);
    const auto started = std::chrono::steady_clock::now();
    const bool ran = AgcDriver::VulkanDevice::RunComputeCompileHelperProcess(helper, capture, directory / "isolated.vkcache", error, 20s);
    const auto took = std::chrono::steady_clock::now() - started;
    const bool ranAgain = AgcDriver::VulkanDevice::RunComputeCompileHelperOnceMore(helper, capture, directory / "again.vkcache", again, runs, {}, {}, "0x1234 (5 SPIR-V words)", [](const std::string&) {});
    SetErrorMode(previous);
    SetEnvironmentVariableW(L"PATH", savedPath.empty() ? nullptr : savedPath.c_str());
    std::filesystem::remove_all(isolated, ignored);
#else
    const auto helper = directory / "missing-helper";
    const auto started = std::chrono::steady_clock::now();
    const bool ran = AgcDriver::VulkanDevice::RunComputeCompileHelperProcess(helper, capture, directory / "missing.vkcache", error, 20s);
    const auto took = std::chrono::steady_clock::now() - started;
    const bool ranAgain = AgcDriver::VulkanDevice::RunComputeCompileHelperOnceMore(helper, capture, directory / "again.vkcache", again, runs, {}, {}, "0x1234 (5 SPIR-V words)", [](const std::string&) {});
    static_cast<void>(self);
#endif
    const auto marked = directory / "marked.aps5cp";
    std::ofstream(marked, std::ios::binary) << "silent\n";
    std::atomic<bool> markedUnstartable{false};
    std::string skipped;
    unsigned skippedRuns = 0;
#ifdef _WIN32
    const auto& markedHelper = selfPath;
#else
    const auto markedHelper = std::filesystem::absolute(self);
#endif
    const bool ranMarked = AgcDriver::VulkanDevice::RunComputeCompileHelperOnceMore(markedHelper, marked, directory / "marked.vkcache", skipped, skippedRuns, {}, [&] {
        markedUnstartable.store(true);
        return AgcDriver::ComputeHelperMemory::Admission{};
    }, "0x1234 (5 SPIR-V words)", [](const std::string&) {}, {}, &markedUnstartable);
    const bool markedRan = std::filesystem::exists(WithSuffix(marked, ".ran"));
    std::filesystem::remove_all(directory, ignored);
    Require(!ranMarked && skippedRuns == 0u && !markedRan && skipped.starts_with("helper could not start: "), "a build that waited for its slot while another build found the helper unable to start still started it (" + std::to_string(skippedRuns) + " runs, ran " + std::to_string(markedRan) + "): " + skipped);
    Require(!ran && error.starts_with("helper could not start: "), "a helper that could not load its libraries was not reported as unable to start: " + error);
    Require(took < 15s, "a helper that could not start took " + std::to_string(std::chrono::duration_cast<std::chrono::seconds>(took).count()) + " s to report it, as if it waited on a dialog");
    Require(!ranAgain && runs == 1u && again.starts_with("helper could not start: "), "a helper that could not start was run " + std::to_string(runs) + " times: " + again);
    std::cout << "compute compile helper that cannot start: " << error << '\n';
    return 0;
}

int CheckUnstartableHelperConcurrentBuilds() {
    using Need = AgcDriver::ComputeHelperSlots::Need;
    const auto directory = std::filesystem::temp_directory_path() / ("aps5-compute-helper-unstartable-concurrent-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
    const auto helper = directory / "missing-helper";
    AgcDriver::ComputeHelperSlots slots;
    std::atomic<bool> unstartable{false};
    std::atomic<bool> firstHolds{false};
    std::array<unsigned, 2> runs{};
    std::array<std::string, 2> errors;
    std::array<std::vector<std::string>, 2> lines;
    const auto build = [&](std::size_t index) {
        const auto capture = directory / ("capture-" + std::to_string(index) + ".aps5cp");
        std::ofstream(capture, std::ios::binary) << "silent\n";
        std::optional<AgcDriver::ComputeHelperSlots::Slot> slot;
        AgcDriver::VulkanDevice::RunComputeCompileHelperOnceMore(helper, capture, directory / ("capture-" + std::to_string(index) + ".vkcache"), errors[index], runs[index], {}, [&] {
            slot.reset();
            auto taken = slots.Take(Need::AtUse, [] { return 1u; });
            slot.emplace(std::move(taken.slot));
            if (index == 0u) {
                firstHolds.store(true);
                while (slots.Waiting(Need::AtUse) != 1u) std::this_thread::sleep_for(1ms);
            }
            return taken.memory;
        }, "0x1234 (5 SPIR-V words)", [&](const std::string& line) { lines[index].push_back(line); }, {}, &unstartable);
    };
    std::thread first(build, 0u);
    while (!firstHolds.load()) std::this_thread::sleep_for(1ms);
    std::thread second(build, 1u);
    first.join();
    second.join();
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    const auto reported = [&](std::size_t index) { return std::ranges::count_if(lines[index], [](const std::string& line) { return line.find("compute pipelines compile in process from now on") != std::string::npos; }); };
    std::cout << "helper runs for two builds that shared one slot: " << runs[0] << " + " << runs[1] << '\n';
    Require(unstartable.load() && runs[0] == 1u && runs[1] == 0u, "a build that waited for the only helper slot started a helper another build had found unable to start (" + std::to_string(runs[0]) + " + " + std::to_string(runs[1]) + " runs): " + errors[1]);
    Require(errors[0].starts_with("helper could not start: ") && errors[1].starts_with("helper could not start: another build found that it cannot start"), "the two builds did not report the helper as unable to start: " + errors[0] + " / " + errors[1]);
    Require(reported(0) == 1 && reported(1) == 0, "a helper that could not start was not reported exactly once");
    std::cout << "a build queued for the only helper slot did not start a helper another build found unable to start\n";
    return 0;
}

int CheckHelperDiscovery() {
    const auto root = std::filesystem::temp_directory_path() / ("aps5-compute-helper-discovery-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const auto libs = root / "libs";
    const auto unpatched = libs / "unpatched";
    std::filesystem::create_directories(unpatched);
#ifdef _WIN32
    const std::filesystem::path name("agc_compute_pipeline_replay.exe");
#else
    const std::filesystem::path name("agc_compute_pipeline_replay");
#endif
    std::ofstream(libs / name, std::ios::binary) << "patched";
    std::ofstream(unpatched / name, std::ios::binary) << "unpatched";
    const auto preferred = AgcDriver::VulkanDevice::FindComputeCompileHelper({root / "missing", libs});
    const auto libraries = AgcDriver::VulkanDevice::ComputeCompileHelperLibraries(libs);
    const auto noLibraries = AgcDriver::VulkanDevice::ComputeCompileHelperLibraries(unpatched);
    const auto relative = AgcDriver::VulkanDevice::FindComputeCompileHelper({std::filesystem::path("libs")});
    std::filesystem::remove(unpatched / name);
    const auto beside = AgcDriver::VulkanDevice::FindComputeCompileHelper({libs});
    std::error_code ignored;
    std::filesystem::remove_all(root, ignored);
    Require(preferred == unpatched / name, "the helper beside the unpatched libraries was not preferred to the one beside the patched libraries: " + preferred.string());
    Require(libraries == unpatched && noLibraries.empty(), "the helper's library directory was not the unpatched directory beside the driver: " + libraries.string() + ", " + noLibraries.string());
    Require(relative.empty(), "a helper was looked up in a relative directory: " + relative.string());
    Require(beside == libs / name, "a helper beside the driver was not found when no unpatched one exists: " + beside.string());
#ifdef _WIN32
    const auto entries = [](const std::vector<wchar_t>& block) {
        std::vector<std::wstring> out;
        for (const wchar_t* entry = block.data(); !block.empty() && *entry != L'\0'; entry += std::wcslen(entry) + 1) out.emplace_back(entry);
        return out;
    };
    const std::filesystem::path deployed(L"C:\\title\\libs\\unpatched");
    const wchar_t withoutPath[] = L"=C:=C:\\title\0APS5_COMPUTE_COMPILE_HELPER=C:\\helper.exe\0KEEP=1\0";
    const wchar_t withPath[] = L"Path=C:\\Windows\0aps5_pipeline_stats=1\0";
    const auto added = entries(AgcDriver::VulkanDevice::ComputeCompileHelperEnvironment(withoutPath, deployed));
    const auto prepended = entries(AgcDriver::VulkanDevice::ComputeCompileHelperEnvironment(withPath, deployed));
    const auto untouched = entries(AgcDriver::VulkanDevice::ComputeCompileHelperEnvironment(withPath, {}));
    Require(added == std::vector<std::wstring>{L"=C:=C:\\title", L"KEEP=1", L"PATH=C:\\title\\libs\\unpatched"}, "a helper started without PATH did not get the unpatched libraries as its PATH");
    Require(prepended == std::vector<std::wstring>{L"Path=C:\\title\\libs\\unpatched;C:\\Windows"}, "the unpatched libraries were not put first on the helper's PATH");
    Require(untouched == std::vector<std::wstring>{L"Path=C:\\Windows"}, "the helper's PATH changed without an unpatched library directory");
#endif
    std::cout << "compute compile helper discovery prefers the unpatched directory\n";
    return 0;
}

int CheckHelperStops(const char* self) {
    const auto helper = std::filesystem::absolute(self);
    const auto directory = std::filesystem::temp_directory_path() / ("aps5-compute-helper-stop-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
    const auto capture = directory / "capture.aps5cp";
    std::ofstream(capture, std::ios::binary) << "sleep\n";
    std::string error;
    auto started = std::chrono::steady_clock::now();
    const bool timedOut = !AgcDriver::VulkanDevice::RunComputeCompileHelperProcess(helper, capture, directory / "timeout.vkcache", error, 3s);
    const auto timeoutTook = std::chrono::steady_clock::now() - started;
    const auto timeoutError = error;
    const auto timeoutHelper = HelperProcessId(capture);
    const bool timeoutGone = timeoutHelper.has_value() && ProcessGone(*timeoutHelper);
    std::error_code ignored;
    std::filesystem::remove(WithSuffix(capture, ".pid"), ignored);
    started = std::chrono::steady_clock::now();
    unsigned runs = 0;
    error.clear();
    const bool ran = AgcDriver::VulkanDevice::RunComputeCompileHelperOnceMore(helper, capture, directory / "cancel.vkcache", error, runs, {}, {}, "0x1234 (5 SPIR-V words)", [](const std::string&) {}, [&] { return HelperProcessId(capture).has_value() || std::chrono::steady_clock::now() - started >= 20s; });
    const auto cancelTook = std::chrono::steady_clock::now() - started;
    const auto cancelHelper = HelperProcessId(capture);
    const bool cancelGone = cancelHelper.has_value() && ProcessGone(*cancelHelper);
    std::filesystem::remove_all(directory, ignored);
    Require(timedOut && timeoutError.find("did not finish in 3 s and was stopped") != std::string::npos, "a helper that ran past its time limit was not stopped: " + timeoutError);
    Require(timeoutTook < 20s, "stopping a helper that ran past its time limit did not return in bounded time");
    Require(timeoutHelper.has_value(), "the helper did not start within its 3 s time limit, so the test did not check that it was stopped");
    Require(timeoutGone, "a helper that ran past its time limit was still running after its runner returned: " + timeoutError);
    Require(!ran && runs == 1u && error.find("cancelled") != std::string::npos, "a helper whose build was cancelled was not stopped or ran again (" + std::to_string(runs) + " runs): " + error);
    Require(cancelTook < 20s, "stopping a helper whose build was cancelled did not return in bounded time");
    Require(cancelHelper.has_value(), "the helper did not start within 20 s, so the test did not check that a cancelled helper was stopped");
    Require(cancelGone, "a helper whose build was cancelled was still running after its runner returned: " + error);
    std::cout << "compute compile helper stops: " << timeoutError << "; " << error << '\n';
    return 0;
}

bool HelperStarted(const std::filesystem::path& capture) {
    const auto marker = WithSuffix(capture, ".ran");
    const auto deadline = std::chrono::steady_clock::now() + 30s;
    while (!std::filesystem::exists(marker)) {
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(10ms);
    }
    return true;
}

#ifdef _WIN32
bool OnlyCurrentUserReaches(const std::filesystem::path& directory) {
    PACL dacl = nullptr;
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (GetNamedSecurityInfoW(directory.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, &dacl, nullptr, &descriptor) != ERROR_SUCCESS) return false;
    HANDLE token = nullptr;
    DWORD userBytes = 0;
    const bool opened = OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token) != 0;
    if (opened) GetTokenInformation(token, TokenUser, nullptr, 0, &userBytes);
    std::vector<std::max_align_t> user((userBytes + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t));
    const bool haveUser = opened && userBytes >= sizeof(TOKEN_USER) && GetTokenInformation(token, TokenUser, user.data(), userBytes, &userBytes) != 0;
    if (opened) CloseHandle(token);
    SECURITY_DESCRIPTOR_CONTROL control = 0;
    DWORD revision = 0;
    bool only = haveUser && dacl != nullptr && dacl->AceCount != 0 && GetSecurityDescriptorControl(descriptor, &control, &revision) != 0 && (control & SE_DACL_PROTECTED) != 0;
    for (WORD index = 0; only && index < dacl->AceCount; ++index) {
        void* ace = nullptr;
        only = GetAce(dacl, index, &ace) != 0 && static_cast<const ACE_HEADER*>(ace)->AceType == ACCESS_ALLOWED_ACE_TYPE
            && EqualSid(&static_cast<ACCESS_ALLOWED_ACE*>(ace)->SidStart, reinterpret_cast<const TOKEN_USER*>(user.data())->User.Sid) != 0;
    }
    LocalFree(descriptor);
    return only;
}
#endif

int CheckPrivateHelperDirectory() {
    std::error_code error;
    const auto first = AgcDriver::VulkanDevice::CreateComputeCompileHelperDirectory(error);
    Require(!error && !first.empty() && std::filesystem::is_directory(first), "the helper directory was not created: " + error.message());
    const auto second = AgcDriver::VulkanDevice::CreateComputeCompileHelperDirectory(error);
    const bool distinct = !error && !second.empty() && std::filesystem::is_directory(second) && first != second;
#ifndef _WIN32
    const auto permissions = std::filesystem::status(first).permissions();
    const bool ownerOnly = (permissions & (std::filesystem::perms::group_all | std::filesystem::perms::others_all)) == std::filesystem::perms::none && (permissions & std::filesystem::perms::owner_all) == std::filesystem::perms::owner_all;
#else
    const bool ownerOnly = OnlyCurrentUserReaches(first);
#endif
    std::error_code ignored;
    std::filesystem::remove_all(first, ignored);
    if (!second.empty()) std::filesystem::remove_all(second, ignored);
    Require(distinct, "two helper builds shared one helper directory");
    Require(ownerOnly, "the helper directory is reachable by other users");
    const auto held = AgcDriver::VulkanDevice::CreateComputeCompileHelperDirectory(error);
    Require(!error && !held.empty(), "the helper directory was not created: " + error.message());
    {
        std::ofstream open(held / "pipeline.aps5cp", std::ios::binary);
        open << "held";
        AgcDriver::VulkanDevice::RemoveComputeCompileHelperDirectory(held);
#ifdef _WIN32
        Require(std::filesystem::exists(held), "a helper directory with a file held open was removed, so the test cannot check that a later build removes it");
#endif
    }
    const auto later = AgcDriver::VulkanDevice::CreateComputeCompileHelperDirectory(error);
    const bool removedLater = !std::filesystem::exists(held);
    std::filesystem::remove_all(held, ignored);
    if (!later.empty()) std::filesystem::remove_all(later, ignored);
    Require(removedLater, "a helper directory that could not be removed after its build was not removed by a later build");
    Require(noexcept(AgcDriver::VulkanDevice::RemoveComputeCompileHelperDirectory(held)), "removing a helper directory can throw, so a cleanup that runs out of memory would end the process from the build's destructor");
    std::cout << "compute compile helper directory is private: " << first.string() << '\n';
    return 0;
}

#ifdef _WIN32
int CheckHelperInheritsOnlyItsOutput(const char* self) {
    const auto helper = std::filesystem::absolute(self);
    const auto directory = std::filesystem::temp_directory_path() / ("aps5-compute-helper-inherit-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
    const auto capture = directory / "capture.aps5cp";
    std::ofstream(capture, std::ios::binary) << "hold\n";
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE readEnd = nullptr;
    HANDLE writeEnd = nullptr;
    Require(CreatePipe(&readEnd, &writeEnd, &security, 0) != 0, "CreatePipe failed with error " + std::to_string(GetLastError()));
    std::string error;
    bool ran = false;
    std::thread run([&] { ran = AgcDriver::VulkanDevice::RunComputeCompileHelperProcess(helper, capture, directory / "capture.vkcache", error, 30s); });
    const bool started = HelperStarted(capture);
    CloseHandle(writeEnd);
    const auto closed = std::chrono::steady_clock::now();
    bool ended = false;
    while (std::chrono::steady_clock::now() - closed < 2s) {
        DWORD available = 0;
        if (PeekNamedPipe(readEnd, nullptr, 0, nullptr, &available, nullptr) == 0) {
            ended = GetLastError() == ERROR_BROKEN_PIPE;
            break;
        }
        if (available != 0) break;
        std::this_thread::sleep_for(10ms);
    }
    const auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - closed).count();
    std::ofstream(WithSuffix(capture, ".release"), std::ios::binary) << "release";
    run.join();
    CloseHandle(readEnd);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    Require(started, "the helper did not start within 30 s, so the test did not cover a running helper");
    Require(ended, "the parent pipe did not reach end-of-file within 2 s of its write end being closed while the helper ran (" + std::to_string(waited) + " ms), so the helper held an inherited handle");
    Require(ran && error.empty(), "the helper exited before the test released it, so the end-of-file check did not cover a running helper: " + error);
    std::cout << "compute compile helper inherits only its output: the parent pipe reached end-of-file after " << waited << " ms while the helper ran\n";
    return 0;
}
#else
int CheckHelperInheritsOnlyItsOutput(const char* self) {
#if !defined(__GLIBC__) || __GLIBC__ < 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ < 34)
    static_cast<void>(self);
    std::puts("skipped, this C library has no posix_spawn_file_actions_addclosefrom_np, so the helper inherits descriptors without FD_CLOEXEC");
    return 77;
#else
    const auto helper = std::filesystem::absolute(self);
    const auto directory = std::filesystem::temp_directory_path() / ("aps5-compute-helper-inherit-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
    const auto capture = directory / "capture.aps5cp";
    std::ofstream(capture, std::ios::binary) << "hold\n";
    int ends[2] = {-1, -1};
    Require(pipe(ends) == 0, "pipe failed: " + std::string(std::strerror(errno)));
    std::string error;
    bool ran = false;
    std::thread run([&] { ran = AgcDriver::VulkanDevice::RunComputeCompileHelperProcess(helper, capture, directory / "capture.vkcache", error, 30s); });
    const bool started = HelperStarted(capture);
    close(ends[1]);
    const auto closed = std::chrono::steady_clock::now();
    pollfd entry{ends[0], POLLIN, 0};
    int ready = -1;
    do {
        ready = poll(&entry, 1, 2000);
    } while (ready < 0 && errno == EINTR);
    char byte = 0;
    ssize_t read = -1;
    if (ready == 1) {
        do {
            read = ::read(ends[0], &byte, 1);
        } while (read < 0 && errno == EINTR);
    }
    const auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - closed).count();
    std::ofstream(WithSuffix(capture, ".release"), std::ios::binary) << "release";
    run.join();
    close(ends[0]);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    Require(started, "the helper did not start within 30 s, so the test did not cover a running helper");
    Require(ready == 1 && read == 0, "the parent pipe did not reach end-of-file within 2 s of its write end being closed while the helper ran (" + std::to_string(waited) + " ms), so the helper held an inherited descriptor");
    Require(ran && error.empty(), "the helper exited before the test released it, so the end-of-file check did not cover a running helper: " + error);
    std::cout << "compute compile helper inherits only its standard descriptors: the parent pipe reached end-of-file after " << waited << " ms while the helper ran\n";
    return 0;
#endif
}
#endif

int CheckCancelledAfterHelperExit(const char* self) {
#ifdef _WIN32
    static_cast<void>(self);
    std::puts("skipped, the test tells a reaped helper from a running one by its process ID, which it checks only on POSIX");
    return 77;
#else
    const auto helper = std::filesystem::absolute(self);
    const auto directory = std::filesystem::temp_directory_path() / ("aps5-compute-helper-reaped-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
    const auto capture = directory / "capture.aps5cp";
    std::ofstream(capture, std::ios::binary) << "pid\n";
    unsigned polls = 0;
    const auto reaped = [&] {
        ++polls;
        const auto id = HelperProcessId(capture);
        return id.has_value() && ProcessGone(*id);
    };
    unsigned runs = 0;
    std::string error;
    const bool ran = AgcDriver::VulkanDevice::RunComputeCompileHelperOnceMore(helper, capture, directory / "capture.vkcache", error, runs, {}, {}, "0x1234 (5 SPIR-V words)", [](const std::string&) {}, reaped);
    const bool helperRan = HelperProcessId(capture).has_value();
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    Require(helperRan, "the helper did not run, so the test did not cover a build cancelled after its helper exited: " + error);
    Require(!ran && runs == 1u && error.find("cancelled") != std::string::npos, "a helper that exited after its build was cancelled was reported as finished, so the build would use or replace its result (" + std::to_string(runs) + " runs, " + std::to_string(polls) + " cancellation checks): " + error);
    std::cout << "compute compile helper finished after its build was cancelled: " << error << '\n';
    return 0;
#endif
}

ShaderRecompiler::RecompileResult RecompileWriter(AgcDriver::VulkanDevice& device, std::uint32_t salt) {
    WriterCode[4] = salt;
    Output = {};
    OutputDescriptor = {Low(Output.data()), High(Output.data()) & 0xffffu, sizeof(Output), 0x31016facu};
    const std::array<std::uint32_t, 5> userData{Low(OutputDescriptor.data()), High(OutputDescriptor.data()), salt, 0x55667788u, 0x99aabbccu};
    const std::array<ShaderRecompiler::MemoryRegion, 2> memory{{
        {reinterpret_cast<std::uint64_t>(WriterCode.data()), std::as_bytes(std::span(WriterCode))},
        {reinterpret_cast<std::uint64_t>(OutputDescriptor.data()), std::as_bytes(std::span(OutputDescriptor))},
    }};
    ShaderRecompiler::RecompileRequest request{};
    request.shader = {ShaderRecompiler::ShaderStage::Compute, reinterpret_cast<std::uint64_t>(WriterCode.data()), WriterCode, 0, {}};
    request.context.waveSize = 32;
    request.context.userDataBaseRegister = 0;
    request.context.userData = userData;
    request.context.compute = ShaderRecompiler::ShaderComputeStageInfo{{1u, 1u, 1u}, 0u, {false, false, false}, false, 1u};
    request.context.memory = memory;
    request.target = device.ComputeTarget(32);
    request.layout = {0, 0, 0, 128};
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

std::array<AgcDriver::Graphics::GuestMemorySnapshot, 2> WriterSnapshots() {
    return {{
        {reinterpret_cast<std::uint64_t>(WriterCode.data()), std::as_bytes(std::span(WriterCode))},
        {reinterpret_cast<std::uint64_t>(OutputDescriptor.data()), std::as_bytes(std::span(OutputDescriptor))},
    }};
}

int CheckUnstartableHelperFallsBack() {
    const char* minWords = std::getenv("APS5_COMPUTE_COMPILE_HELPER_MIN_WORDS");
    Require(minWords != nullptr && std::string_view(minWords) == "0", "the unstartable helper test needs APS5_COMPUTE_COMPILE_HELPER_MIN_WORDS=0, or its programs are too small to be offered to the helper");
    const auto device = OpenVulkanTestDevice();
    if (!device) return VulkanTestSkipped;
    if (!device->PipelineCreationCacheControl()) {
        std::puts("skipped, the device lacks pipelineCreationCacheControl, so no build is offered to the helper");
        return VulkanTestSkipped;
    }
    const auto stamp = static_cast<std::uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count()) | 0x00010001u;
    const auto log = std::filesystem::temp_directory_path() / ("aps5-compute-helper-unstartable-" + std::to_string(stamp) + ".log");
    std::fflush(stderr);
    Require(std::freopen(log.string().c_str(), "w", stderr) != nullptr, "stderr could not be redirected to " + log.string());
    const auto created = device->ComputePipelinesCreated();
    const auto snapshots = WriterSnapshots();
    for (std::uint32_t index = 0; index < 2u; ++index) {
        const auto salt = stamp ^ (index << 24u);
        const auto compiled = RecompileWriter(*device, salt);
        device->Dispatch(compiled, 1u, 1u, 1u, snapshots, reinterpret_cast<std::uint64_t>(WriterCode.data()));
        device->WaitIdle();
        Require(Output[0] == salt && Output[1] == 0x55667788u && Output[2] == 0x99aabbccu, "a program whose helper could not start did not run after its in-process compile");
    }
    std::fflush(stderr);
    std::ifstream stream(log, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    stream.close();
    std::error_code ignored;
    std::filesystem::remove(log, ignored);
    std::cout << text;
    std::size_t lines = 0;
    for (auto at = text.find("could not start"); at != std::string::npos; at = text.find("could not start", at + 1u)) ++lines;
    Require(device->ComputePipelinesCreated() == created + 2u && device->ComputePipelinesCompiledByHelper() == 0u, "programs whose helper could not start were not compiled in process");
    std::cout << "helper runs for two programs: " << device->ComputeHelperRuns() << '\n';
    Require(device->ComputeHelperRuns() == 1u, "a helper that could not start was started " + std::to_string(device->ComputeHelperRuns()) + " times for two programs");
    Require(lines == 1u && text.find("compute pipelines compile in process from now on") != std::string::npos, "a helper that could not start was not reported exactly once (" + std::to_string(lines) + " lines)");
    std::cout << "programs whose helper could not start were compiled in process, with one log line\n";
    return 0;
}

int CheckCaptureFailureFallsBack() {
    const char* minWords = std::getenv("APS5_COMPUTE_COMPILE_HELPER_MIN_WORDS");
    Require(minWords != nullptr && std::string_view(minWords) == "0", "the capture failure test needs APS5_COMPUTE_COMPILE_HELPER_MIN_WORDS=0, or its program is too small to be offered to the helper");
    const auto device = OpenVulkanTestDevice();
    if (!device) return VulkanTestSkipped;
    if (!device->PipelineCreationCacheControl()) {
        std::puts("skipped, the device lacks pipelineCreationCacheControl, so no build is offered to the helper");
        return VulkanTestSkipped;
    }
    const auto salt = static_cast<std::uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count()) | 0x00010001u;
    auto compiled = RecompileWriter(*device, salt);
    constexpr std::uint32_t UnusedSpecializationBase = 0x40000000u;
    for (std::uint32_t index = 0; index <= 4096u; ++index) compiled.specialization.push_back({UnusedSpecializationBase + index, index});
    const auto created = device->ComputePipelinesCreated();
    const auto helperBuilds = device->ComputePipelinesCompiledByHelper();
    const auto notPrepared = device->ComputeHelperCapturesNotPrepared();
    const auto snapshots = WriterSnapshots();
    device->Dispatch(compiled, 1u, 1u, 1u, snapshots, reinterpret_cast<std::uint64_t>(WriterCode.data()));
    device->WaitIdle();
    Require(Output[0] == salt && Output[1] == 0x55667788u && Output[2] == 0x99aabbccu, "a program whose helper capture could not be prepared did not run after its in-process compile");
    Require(device->ComputeHelperCapturesNotPrepared() == notPrepared + 1u, "the program was not offered to the helper, so the test did not cover a capture that could not be prepared");
    Require(device->ComputePipelinesCreated() == created + 1u && device->ComputePipelinesCompiledByHelper() == helperBuilds, "a program whose helper capture could not be prepared was not compiled in process");
    std::puts("a program whose helper capture could not be prepared was compiled in process");
    return 0;
}

std::uint32_t InstalledVulkanDevices() {
#ifdef _WIN32
    constexpr const char* loader = "vulkan-1.dll";
#elif defined(__APPLE__)
    constexpr const char* loader = "libvulkan.1.dylib";
#else
    constexpr const char* loader = "libvulkan.so.1";
#endif
    void* library = SDL_LoadObject(loader);
    Require(library != nullptr, "the Vulkan loader could not be loaded to count the installed devices");
    std::uint32_t count = 0;
    const auto instanceProc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(SDL_LoadFunction(library, "vkGetInstanceProcAddr"));
    const auto create = instanceProc == nullptr ? nullptr : reinterpret_cast<PFN_vkCreateInstance>(instanceProc(VK_NULL_HANDLE, "vkCreateInstance"));
    VkApplicationInfo application{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    application.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    info.pApplicationInfo = &application;
#ifdef __APPLE__
    const char* portability = VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME;
    info.flags = VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
    info.enabledExtensionCount = 1;
    info.ppEnabledExtensionNames = &portability;
#endif
    VkInstance instance = VK_NULL_HANDLE;
    if (create != nullptr && create(&info, nullptr, &instance) == VK_SUCCESS) {
        const auto enumerate = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(instanceProc(instance, "vkEnumeratePhysicalDevices"));
        const auto destroy = reinterpret_cast<PFN_vkDestroyInstance>(instanceProc(instance, "vkDestroyInstance"));
        if (enumerate == nullptr || enumerate(instance, &count, nullptr) != VK_SUCCESS) count = 0;
        if (destroy != nullptr) destroy(instance, nullptr);
    }
    SDL_UnloadObject(library);
    Require(count != 0, "the test found no installed Vulkan device to replay the capture on");
    return count;
}

int CheckHelperDeclinesOtherDevice() {
    const char* tool = std::getenv("APS5_COMPUTE_COMPILE_HELPER");
    Require(tool != nullptr && *tool != '\0', "the other device test needs APS5_COMPUTE_COMPILE_HELPER set to agc_compute_pipeline_replay");
    const auto device = OpenVulkanTestDevice();
    if (!device) return VulkanTestSkipped;
    const auto salt = static_cast<std::uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count()) | 0x00010001u;
    const auto compiled = RecompileWriter(*device, salt);
    AgcDriver::VulkanDevice compiler(AgcDriver::VulkanDevice::CompileOnly{});
    const auto capture = compiler.DescribeComputePipeline(compiled, true);
    auto other = capture;
    other.deviceName = "AnyPS5 test device that is not installed";
    other.vendorId ^= 0xffffu;
    other.deviceId ^= 0xffffu;
    other.pipelineCacheUuid[0] ^= 0xffu;
    auto stale = capture;
    stale.pipelineCacheUuid[0] ^= 0xffu;
    auto otherVendor = capture;
    otherVendor.vendorId ^= 0xffffu;
    auto otherDeviceId = capture;
    otherDeviceId.deviceId ^= 0xffffu;
    const auto directory = std::filesystem::temp_directory_path() / ("aps5-compute-helper-device-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
    const auto write = [&](const AgcDriver::ComputePipelineCapture& value, const char* name) {
        const auto path = directory / name;
        const auto bytes = value.Encode();
        std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        return path;
    };
    const auto samePath = write(capture, "same.aps5cp");
    const auto otherPath = write(other, "other.aps5cp");
    std::string sameError;
    std::string otherError;
    const bool sameRan = AgcDriver::VulkanDevice::RunComputeCompileHelperProcess(tool, samePath, directory / "same.vkcache", sameError);
    const bool otherRan = AgcDriver::VulkanDevice::RunComputeCompileHelperProcess(tool, otherPath, directory / "other.vkcache", otherError);
    const bool otherCache = std::filesystem::exists(directory / "other.vkcache");
    std::string staleError;
    const bool staleRan = AgcDriver::VulkanDevice::RunComputeCompileHelperProcess(tool, write(stale, "stale.aps5cp"), directory / "stale.vkcache", staleError);
    const bool staleCache = std::filesystem::exists(directory / "stale.vkcache");
    std::string vendorError;
    const bool vendorRan = AgcDriver::VulkanDevice::RunComputeCompileHelperProcess(tool, write(otherVendor, "vendor.aps5cp"), directory / "vendor.vkcache", vendorError);
    const bool vendorCache = std::filesystem::exists(directory / "vendor.vkcache");
    std::string deviceIdError;
    const bool deviceIdRan = AgcDriver::VulkanDevice::RunComputeCompileHelperProcess(tool, write(otherDeviceId, "device-id.aps5cp"), directory / "device-id.vkcache", deviceIdError);
    const bool deviceIdCache = std::filesystem::exists(directory / "device-id.vkcache");
    const auto setGpuIndex = [](const std::string& value) {
#ifdef _WIN32
        return _putenv_s("ANYPS5_GPU_INDEX", value.c_str()) == 0;
#else
        return (value.empty() ? unsetenv("ANYPS5_GPU_INDEX") : setenv("ANYPS5_GPU_INDEX", value.c_str(), 1)) == 0;
#endif
    };
    const bool gpuChosen = std::ranges::any_of(std::array{"ANYPS5_GPU", "ANYPS5_GPU_INDEX"}, [](const char* name) {
        const char* value = std::getenv(name);
        return value != nullptr && *value != '\0';
    });
    const std::uint32_t installed = gpuChosen ? 0u : InstalledVulkanDevices();
    unsigned matchingDevices = 0;
    std::vector<std::string> declined;
    std::vector<std::string> unusable;
    std::string unexpected;
    for (std::uint32_t index = 0; index < installed; ++index) {
        Require(setGpuIndex(std::to_string(index)), "ANYPS5_GPU_INDEX could not be set for the helper");
        std::string indexError;
        const auto cache = directory / ("index-" + std::to_string(index) + ".vkcache");
        if (AgcDriver::VulkanDevice::RunComputeCompileHelperProcess(tool, samePath, cache, indexError)) {
            ++matchingDevices;
            continue;
        }
        if (indexError.find("no usable device at ANYPS5_GPU_INDEX=") != std::string::npos && !std::filesystem::exists(cache)) {
            unusable.push_back(indexError);
            continue;
        }
        if (indexError.find("but the selected device is") == std::string::npos || std::filesystem::exists(cache)) {
            unexpected = "ANYPS5_GPU_INDEX=" + std::to_string(index) + ": " + indexError;
            break;
        }
        declined.push_back(indexError);
    }
    if (!gpuChosen) Require(setGpuIndex(""), "ANYPS5_GPU_INDEX could not be cleared");
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    Require(sameRan, "the helper did not compile a capture made on the device it runs on: " + sameError);
    Require(!otherRan && !otherCache && otherError.find(other.deviceName) != std::string::npos, "the helper compiled a capture made on another device instead of declining it: " + otherError);
    Require(!staleRan && !staleCache && staleError.find("but the selected device is") != std::string::npos, "the helper compiled a capture whose pipeline cache UUID differs from its device's instead of declining it: " + staleError);
    Require(!vendorRan && !vendorCache && vendorError.find("but the selected device is") != std::string::npos, "the helper compiled a capture whose vendor ID differs from its device's instead of declining it: " + vendorError);
    Require(!deviceIdRan && !deviceIdCache && deviceIdError.find("but the selected device is") != std::string::npos, "the helper compiled a capture whose device ID differs from its device's instead of declining it: " + deviceIdError);
    Require(unexpected.empty(), "the helper neither compiled nor declined a capture on an installed device: " + unexpected);
    Require(gpuChosen || matchingDevices != 0u, "the helper compiled the capture on no installed device");
    std::cout << "compute compile helper declines a capture made on another device: " << otherError << "; " << staleError << '\n';
    if (gpuChosen) std::cout << "a device is chosen by ANYPS5_GPU or ANYPS5_GPU_INDEX, so the capture was not replayed on each installed device\n";
    std::cout << "the capture compiled on " << matchingDevices << " of " << installed << " installed device(s), was declined on " << declined.size() << " and found no usable device at " << unusable.size() << " index(es)\n";
    for (const auto& line : declined) std::cout << line << '\n';
    for (const auto& line : unusable) std::cout << line << '\n';
    return 0;
}

PFN_vkGetDeviceProcAddr liveCacheDeviceProc = nullptr;
AgcDriver::Graphics::PipelineCacheSynchronization* liveCacheSynchronization = nullptr;
std::atomic<unsigned> liveCacheCreations{0};
std::atomic<unsigned> liveCacheUnlocked{0};

VKAPI_ATTR VkResult VKAPI_CALL CheckedLiveCacheCreate(VkDevice, VkPipelineCache, std::uint32_t, const VkComputePipelineCreateInfo*, const VkAllocationCallbacks*, VkPipeline*) {
    ++liveCacheCreations;
    bool merged = false;
    std::thread merge([&] { merged = liveCacheSynchronization->TryLockForSnapshot().owns_lock(); });
    merge.join();
    if (merged) ++liveCacheUnlocked;
    return VK_ERROR_INITIALIZATION_FAILED;
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL CheckedLiveCacheProc(VkDevice device, const char* name) {
    if (std::strcmp(name, "vkCreateComputePipelines") == 0) return reinterpret_cast<PFN_vkVoidFunction>(CheckedLiveCacheCreate);
    return liveCacheDeviceProc(device, name);
}

int CheckStoppedHelperReapedWithoutThread(const char* self) {
#ifdef _WIN32
    static_cast<void>(self);
    std::puts("skipped, a stopped helper is reaped only on POSIX; on Windows its handles are closed");
    return 77;
#else
    const pid_t child = fork();
    Require(child >= 0, "fork failed: " + std::string(std::strerror(errno)));
    if (child == 0) {
        pause();
        _exit(0);
    }
    kill(child, SIGKILL);
    rlimit saved{};
    Require(getrlimit(RLIMIT_NPROC, &saved) == 0, "getrlimit failed: " + std::string(std::strerror(errno)));
    rlimit lowered = saved;
    lowered.rlim_cur = 0;
    Require(setrlimit(RLIMIT_NPROC, &lowered) == 0, "setrlimit failed: " + std::string(std::strerror(errno)));
    bool threadsRefused = false;
    try {
        std::thread([] {}).join();
    } catch (const std::system_error&) {
        threadsRefused = true;
    }
    std::optional<AgcDriver::ComputeHelperReaper> reaper;
    std::string thrown;
    if (threadsRefused) {
        try {
            reaper = AgcDriver::VulkanDevice::ReapStoppedComputeCompileHelper(child);
        } catch (const std::exception& error) {
            thrown = error.what();
        }
    }
    Require(setrlimit(RLIMIT_NPROC, &saved) == 0, "setrlimit could not restore the process limit: " + std::string(std::strerror(errno)));
    if (!threadsRefused) {
        int ignored = 0;
        waitpid(child, &ignored, 0);
        std::puts("skipped, this process starts threads past RLIMIT_NPROC, so a reaper thread that cannot start was not covered");
        return 77;
    }
    Require(thrown.empty(), "handing a stopped helper to its reaper threw when no thread could start, so the build lost its timeout or cancellation result: " + thrown);
    Require(reaper == AgcDriver::ComputeHelperReaper::NextRun, "a stopped helper whose reaper thread could not start was not queued for the next helper run");
    Require(kill(child, 0) == 0, "the stopped helper was reaped before the next helper run, so the test did not cover the queue");
    const auto directory = std::filesystem::temp_directory_path() / ("aps5-compute-helper-reaper-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
    const auto capture = directory / "capture.aps5cp";
    std::ofstream(capture, std::ios::binary) << "silent\n";
    std::string error;
    static_cast<void>(AgcDriver::VulkanDevice::RunComputeCompileHelperProcess(std::filesystem::absolute(self), capture, directory / "capture.vkcache", error));
    const bool reaped = kill(child, 0) != 0 && errno == ESRCH;
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    if (!reaped) {
        int status = 0;
        waitpid(child, &status, 0);
    }
    Require(reaped, "the next helper run did not reap a stopped helper whose reaper thread could not start");
    std::cout << "a stopped helper whose reaper thread could not start was reaped by the next helper run\n";
    return 0;
#endif
}

int CheckRecorderPipelinesExcludeMerges() {
    const auto device = OpenVulkanTestDevice();
    if (!device) return VulkanTestSkipped;
    auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
    AgcDriver::Graphics::PipelineCacheSynchronization synchronization;
    liveCacheDeviceProc = context.deviceProc;
    liveCacheSynchronization = &synchronization;
    context.pipelineCacheSynchronization = &synchronization;
    context.deviceProc = CheckedLiveCacheProc;
    {
        AgcDriver::Graphics::Recorder recorder(context);
        Require(!recorder.DispatchArgumentsReady(), "the dispatch argument pipeline was created although its creation failed");
        bool gatherFailed = false;
        try {
            recorder.RecordStorePageGather(VK_NULL_HANDLE, {});
        } catch (const std::exception&) {
            gatherFailed = true;
        }
        Require(gatherFailed, "the store page gather pipeline was recorded although its creation failed");
        Require(!recorder.RecordChangedCopy(VK_NULL_HANDLE, 0, 0, 0, 1u), "the changed copy pipeline was recorded although its creation failed");
        Require(!recorder.RecordBoundChangedCopy(VK_NULL_HANDLE, {}, {}, {}, 1u), "the bound changed copy pipeline was recorded although its creation failed");
    }
    const unsigned expected = context.pushDescriptors ? 4u : 3u;
    Require(liveCacheCreations.load() == expected, "the recorder created " + std::to_string(liveCacheCreations.load()) + " of its " + std::to_string(expected) + " pipelines on the live pipeline cache");
    Require(liveCacheUnlocked.load() == 0u, std::to_string(liveCacheUnlocked.load()) + " of " + std::to_string(expected) + " recorder pipelines were created on the live pipeline cache while a helper cache could be merged into it");
    std::cout << "recorder pipelines on the live pipeline cache exclude helper merges: " << expected << " checked\n";
    return 0;
}

int CheckHelperScheduler() {
    using AgcDriver::ComputeHelperMemory;
    using AgcDriver::ComputeHelperSlotLimitFor;
    using AgcDriver::ComputeHelperSlots;
    constexpr std::uint64_t GiB = std::uint64_t{1} << 30u;
    Require(ComputeHelperSlotLimitFor(64u, 32u, 4u * GiB, 32u * GiB, 262144u) == 32u, "configured helper job limit was not clamped to 32");
    Require(ComputeHelperSlotLimitFor(0u, 32u, 4u * GiB, 20u * GiB, 262144u) == 16u, "auto helper job limit did not scale to hardware thread cap");
    Require(ComputeHelperSlotLimitFor(0u, 32u, 4u * GiB, 10u * GiB, 2000000u) == 1u, "auto helper job limit did not shrink for large shaders");
    Require(ComputeHelperSlotLimitFor(0u, 32u, 4u * GiB, 2u * GiB, 262144u) == 1u, "auto helper job limit allowed zero jobs below reserve");
    Require(ComputeHelperSlotLimitFor(0u, 32u, 0u, 2u * GiB, 262144u) == 2u, "auto helper job limit did not use a configured reserve of zero");
    Require(ComputeHelperSlotLimitFor(0u, 32u, 4u * GiB, std::uint64_t{0}, 262144u) == 1u, "auto helper job limit allowed more than one job when host memory was measured with nothing left");
    Require(ComputeHelperSlotLimitFor(0u, 32u, 4u * GiB, std::nullopt, 262144u) == 2u, "auto helper job limit did not allow two jobs when host memory could not be measured");
    Require(AgcDriver::ComputeHelperDefaultReserve(32u * GiB) == GiB && AgcDriver::ComputeHelperDefaultReserve(64u * GiB) == 2u * GiB, "the default helper reserve is not 1/32 of installed memory");
    Require(AgcDriver::ComputeHelperDefaultReserve(8u * GiB) == GiB / 2u && AgcDriver::ComputeHelperDefaultReserve(0u) == GiB / 2u, "the default helper reserve fell below 512 MiB");
    {
        constexpr std::size_t LargeModuleBytes = std::size_t{800000} * sizeof(std::uint32_t);
        std::uint64_t available = 0;
        ComputeHelperMemory host([&] { return std::optional<std::uint64_t>{available}; }, AgcDriver::ComputeHelperDefaultReserve(32u * GiB), 1ms);
        available = (std::uint64_t{1536} << 20u) + host.Estimate(LargeModuleBytes);
        ComputeHelperMemory::Scope large(host, host.Estimate(LargeModuleBytes));
        ComputeHelperSlots alone;
        const auto taken = alone.Take(ComputeHelperSlots::Need::AtUse, [] { return 8u; }, {}, &large, 50ms);
        Require(taken.memory.room && !taken.memory.waited, "with the default reserve of a 32 GiB host, an 800000-word build waited for host memory that a 1536 MiB reserve would have left free");
    }

    ComputeHelperSlots slots;
    std::vector<ComputeHelperSlots::Need> order;
    std::mutex orderMutex;
    std::atomic<bool> releaseHolder{false};
    std::atomic<bool> holderRunning{false};
    std::thread holder([&] {
        const auto held = slots.Take(ComputeHelperSlots::Need::Replay, [] { return 1u; });
        holderRunning.store(true, std::memory_order_release);
        while (!releaseHolder.load(std::memory_order_acquire)) std::this_thread::sleep_for(1ms);
    });
    while (!holderRunning.load(std::memory_order_acquire)) std::this_thread::sleep_for(1ms);
    const auto enqueue = [&](ComputeHelperSlots::Need need) {
        return std::thread([&, need] {
            const auto held = slots.Take(need, [] { return 1u; });
            std::lock_guard lock(orderMutex);
            order.push_back(need);
        });
    };
    std::thread replay = enqueue(ComputeHelperSlots::Need::Replay);
    while (slots.Waiting(ComputeHelperSlots::Need::Replay) != 1u) std::this_thread::sleep_for(1ms);
    std::thread ahead = enqueue(ComputeHelperSlots::Need::Ahead);
    while (slots.Waiting(ComputeHelperSlots::Need::Ahead) != 1u) std::this_thread::sleep_for(1ms);
    std::thread atUse = enqueue(ComputeHelperSlots::Need::AtUse);
    while (slots.Waiting(ComputeHelperSlots::Need::AtUse) != 1u) std::this_thread::sleep_for(1ms);
    releaseHolder.store(true, std::memory_order_release);
    holder.join();
    atUse.join();
    ahead.join();
    replay.join();
    Require(order.size() == 3u && order[0] == ComputeHelperSlots::Need::AtUse && order[1] == ComputeHelperSlots::Need::Ahead && order[2] == ComputeHelperSlots::Need::Replay, "helper slots did not prioritize AtUse before Ahead before Replay");

    std::atomic<bool> cancelSlot{false};
    std::atomic<bool> slotCancelled{false};
    {
        const auto held = slots.Take(ComputeHelperSlots::Need::AtUse, [] { return 1u; });
        std::thread waiter([&] {
            try {
                const auto never = slots.Take(ComputeHelperSlots::Need::Replay, [] { return 1u; }, [&] { return cancelSlot.load(); });
            } catch (const AgcDriver::ComputeHelperCancelled&) {
                slotCancelled = true;
            }
        });
        while (slots.Waiting(ComputeHelperSlots::Need::Replay) != 1u) std::this_thread::sleep_for(1ms);
        cancelSlot = true;
        waiter.join();
    }
    Require(slotCancelled && slots.Waiting(ComputeHelperSlots::Need::Replay) == 0u && slots.Active() == 0u, "a cancelled build kept waiting for a helper slot");

    constexpr std::uint64_t Reserve = 1u * GiB;
    constexpr std::uint64_t Cost = 2u * GiB;
    using Need = ComputeHelperSlots::Need;
    const auto eight = [] { return 8u; };
    std::atomic<std::uint64_t> headroom{Reserve + Cost * 3u / 2u};
    ComputeHelperMemory memory([&] { return std::optional<std::uint64_t>{headroom.load()}; }, Reserve, 1ms);
    ComputeHelperSlots open;
    {
        ComputeHelperMemory::Scope first(memory, Cost);
        ComputeHelperMemory::Scope second(memory, Cost);
        Require(memory.ChargedBytes() == 0u, "helper builds were charged for host memory before they were admitted");
        const auto admitted = open.Take(Need::Replay, eight, {}, &first, 50ms);
        Require(admitted.memory.room && !admitted.memory.waited, "a helper build did not fit although only a build that was not admitted yet competed for the memory");
        const auto refused = open.Take(Need::Replay, eight, {}, &second, 20ms);
        Require(!refused.memory.room && refused.memory.waited, "a second helper build fit although the first one held the memory");
        Require(memory.ChargedBytes() == 2u * Cost, "a helper build that started without room was not charged");
    }
    Require(memory.ChargedBytes() == 0u && open.Active() == 0u, "helper memory charge or slot leaked after scopes ended");
    headroom = Reserve + 2u * Cost;
    {
        ComputeHelperMemory::Scope first(memory, Cost);
        const auto firstTaken = open.Take(Need::Replay, eight, {}, &first, 50ms);
        Require(firstTaken.memory.room, "first helper build did not fit with headroom above reserve");
        const std::uint64_t used = Cost * 3u / 4u;
        headroom = Reserve + 2u * Cost - used;
        ComputeHelperMemory::Scope second(memory, Cost);
        Require(!open.Take(Need::Replay, eight, {}, &second, 20ms).memory.room, "second helper fit before first helper reported its private bytes");
        first.NoteUsed(used);
        Require(open.Take(Need::Replay, eight, {}, &second, 50ms).memory.room, "second helper did not fit after first helper reported its private bytes");
        Require(memory.ChargedBytes() == Cost + Cost - used, "a helper build admitted twice was charged twice");
    }
    Require(memory.ChargedBytes() == 0u, "helper memory charge leaked after scopes ended");
    {
        std::atomic<unsigned> probes{0};
        std::atomic<unsigned> roomFromProbe{std::numeric_limits<unsigned>::max()};
        ComputeHelperMemory recovering([&] { return std::optional<std::uint64_t>{probes.fetch_add(1) >= roomFromProbe.load() ? Reserve + Cost : Reserve + Cost / 2u}; }, Reserve, 1ms);
        {
            ComputeHelperMemory::Scope waiting(recovering, Cost);
            Require(!open.Take(Need::Replay, eight, {}, &waiting, 20ms).memory.room, "a helper build was admitted when host memory was short");
            waiting.Release();
            roomFromProbe = probes.load() + 1u;
            const auto found = open.Take(Need::Replay, eight, {}, &waiting, 5s);
            Require(found.memory.room && found.memory.waited, "a waiting helper build was not admitted when host memory returned");
        }
        Require(recovering.ChargedBytes() == 0u, "helper memory charge leaked after a waiting build was admitted");
    }
    {
        headroom = Reserve;
        ComputeHelperMemory::Scope waiting(memory, Cost);
        const auto started = std::chrono::steady_clock::now();
        bool memoryCancelled = false;
        try {
            static_cast<void>(open.Take(Need::Replay, eight, [&] { return std::chrono::steady_clock::now() - started >= 20ms; }, &waiting, 60s));
        } catch (const AgcDriver::ComputeHelperCancelled&) {
            memoryCancelled = true;
        }
        Require(memoryCancelled && std::chrono::steady_clock::now() - started < 10s, "a cancelled build kept waiting for host memory");
    }
    Require(memory.ChargedBytes() == 0u && open.Active() == 0u && open.Waiting(Need::Replay) == 0u, "a cancelled helper build left host memory charged or a slot taken");
    {
        headroom = Reserve + GiB;
        ComputeHelperSlots single;
        const auto one = [] { return 1u; };
        ComputeHelperMemory::Scope journal(memory, Cost);
        std::atomic<bool> stopJournal{false};
        bool journalCancelled = false;
        std::thread replay([&] {
            try {
                static_cast<void>(single.Take(Need::Replay, one, [&] { return stopJournal.load(); }, &journal, 60s));
            } catch (const AgcDriver::ComputeHelperCancelled&) {
                journalCancelled = true;
            }
        });
        while (single.Waiting(Need::Replay) != 1u && single.Active() == 0u) std::this_thread::sleep_for(1ms);
        ComputeHelperMemory::Scope atUse(memory, std::uint64_t{768} << 20u);
        const auto started = std::chrono::steady_clock::now();
        bool atUseStarted = false;
        bool atUseFit = false;
        bool journalHeldBack = false;
        try {
            const auto taken = single.Take(Need::AtUse, one, [&] { return std::chrono::steady_clock::now() - started >= 5s; }, &atUse, 60s);
            atUseStarted = true;
            atUseFit = taken.memory.room && !taken.memory.waited;
            journalHeldBack = single.Active() == 1u && single.Waiting(Need::Replay) == 1u;
        } catch (const AgcDriver::ComputeHelperCancelled&) {
        }
        const auto atUseWaited = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
        stopJournal = true;
        replay.join();
        atUse.Release();
        Require(atUseStarted && atUseFit, "an AtUse build whose estimate fit host memory waited " + std::to_string(atUseWaited) + " ms for the only helper slot, held by a journal build that was waiting for host memory");
        Require(journalHeldBack, "a journal build that did not fit host memory took a helper slot while it waited");
        Require(journalCancelled && single.Active() == 0u && memory.ChargedBytes() == 0u, "a journal build cancelled while it waited for host memory left a slot taken or memory charged");
    }
    std::cout << "compute compile helper scheduler tests passed\n";
    return 0;
}

}

int main(int argc, char** argv) {
    for (int index = 1; index < argc; ++index) {
        if (std::strcmp(argv[index], "--cache-out") != 0) continue;
#ifdef _WIN32
        int wideCount = 0;
        wchar_t** wide = CommandLineToArgvW(GetCommandLineW(), &wideCount);
        if (wide == nullptr || wideCount < 2) return 1;
        const std::filesystem::path capture(wide[1]);
        LocalFree(wide);
        return FailAsHelper(capture);
#else
        return FailAsHelper(argv[1]);
#endif
    }
    try {
        if (argc == 2 && std::strcmp(argv[1], "--inherit") == 0) return CheckHelperInheritsOnlyItsOutput(argv[0]);
        if (argc == 2 && std::strcmp(argv[1], "--device-switches") == 0) return CheckHelperInheritsDeviceSwitches(argv[0]);
        if (argc == 2 && std::strcmp(argv[1], "--failing-helper") == 0) return CheckFailingHelperReason(argv[0]);
        if (argc == 2 && std::strcmp(argv[1], "--silent-helper") == 0) return CheckSilentHelperRunsOnceMore(argv[0]);
        if (argc == 2 && std::strcmp(argv[1], "--scheduler") == 0) return CheckHelperScheduler();
        if (argc == 2 && std::strcmp(argv[1], "--stops") == 0) return CheckHelperStops(argv[0]);
        if (argc == 2 && std::strcmp(argv[1], "--private-directory") == 0) return CheckPrivateHelperDirectory();
        if (argc == 2 && std::strcmp(argv[1], "--cancelled-after-exit") == 0) return CheckCancelledAfterHelperExit(argv[0]);
        if (argc == 2 && std::strcmp(argv[1], "--capture-failure") == 0) return CheckCaptureFailureFallsBack();
        if (argc == 2 && std::strcmp(argv[1], "--cache-users") == 0) return CheckRecorderPipelinesExcludeMerges();
        if (argc == 2 && std::strcmp(argv[1], "--other-device") == 0) return CheckHelperDeclinesOtherDevice();
        if (argc == 2 && std::strcmp(argv[1], "--reaper") == 0) return CheckStoppedHelperReapedWithoutThread(argv[0]);
        if (argc == 2 && std::strcmp(argv[1], "--unstartable") == 0) return CheckUnstartableHelper(argv[0]);
        if (argc == 2 && std::strcmp(argv[1], "--unstartable-device") == 0) return CheckUnstartableHelperFallsBack();
        if (argc == 2 && std::strcmp(argv[1], "--unstartable-concurrent") == 0) return CheckUnstartableHelperConcurrentBuilds();
        if (argc == 2 && std::strcmp(argv[1], "--discovery") == 0) return CheckHelperDiscovery();
        const char* statisticsEnv = std::getenv("APS5_PIPELINE_STATS");
        const bool statistics = statisticsEnv != nullptr && std::string_view(statisticsEnv) == "1";
        std::unique_ptr<AgcDriver::VulkanDevice> device;
        try {
            device = OpenVulkanTestDevice();
        } catch (const std::exception& error) {
            if (!statistics || std::string_view(error.what()).find("APS5_PIPELINE_STATS requires") == std::string_view::npos) throw;
            std::printf("skipped, the device lacks pipeline executable statistics: %s\n", error.what());
            return VulkanTestSkipped;
        }
        if (!device) return VulkanTestSkipped;
        const auto salt = static_cast<std::uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count()) | 0x00010001u;
        const auto compiled = RecompileWriter(*device, salt);
        const auto snapshots = WriterSnapshots();
        device->Dispatch(compiled, 1u, 1u, 1u, snapshots, reinterpret_cast<std::uint64_t>(WriterCode.data()));
        device->WaitIdle();
        Require(Output[0] == salt && Output[1] == 0x55667788u && Output[2] == 0x99aabbccu, "compute dispatch output did not match expected values");
        const auto background = RecompileWriter(*device, salt ^ 0x01000000u);
        device->PrebuildComputePipeline(background, reinterpret_cast<std::uint64_t>(WriterCode.data()));
        Require(device->HasReadyComputePipeline(background), "the background build was not built");
        Require(AgcDriver::BackgroundCompileBudget(device->DriverId()).PeakBuilds() >= 1u, "a background build of a helper-eligible program did not take the background compile budget");
        const char* helperEnv = std::getenv("APS5_COMPUTE_COMPILE_HELPER");
        const std::string_view helperValue = helperEnv != nullptr ? std::string_view(helperEnv) : std::string_view{};
        const bool helperDisabled = helperValue == "0" || helperValue == "off" || helperValue == "none";
        const auto helperCount = device->ComputePipelinesCompiledByHelper();
        const bool cacheControl = device->PipelineCreationCacheControl();
        AgcDriver::VulkanDevice compiler(AgcDriver::VulkanDevice::CompileOnly{});
        Require(compiler.Target().descriptorLimits == device->Target().descriptorLimits && compiler.Target().bindlessImages == device->Target().bindlessImages, "the helper's kind of device describes other descriptor limits than the device that starts it");
        const auto capture = compiler.DescribeComputePipeline(compiled, true);
        const auto first = compiler.ReplayComputePipeline(capture, {}, false, true, true);
        const bool cacheHeader = first.cache.size() >= 32u;
        if (cacheHeader) {
            const auto second = compiler.ReplayComputePipeline(capture, first.cache, false, false, true);
            Require(second.initialCacheBytes == first.cache.size(), "replay did not import the exported pipeline cache");
        }
        {
            using CompileOnly = AgcDriver::VulkanDevice::CompileOnly;
            AgcDriver::VulkanDevice warm(CompileOnly{CompileOnly::Warm::Build});
            static_cast<void>(warm.ReplayComputePipeline(compiled, true));
            Require(warm.ComputeHelperRuns() == 0u && warm.ComputePipelinesCompiledByHelper() == 0u, "a compile-only device started a compute compile helper");
        }
        if (helperDisabled) {
            Require(helperCount == 0u, "APS5_COMPUTE_COMPILE_HELPER was disabled but a pipeline was compiled by the helper");
        } else if (statistics) {
            Require(helperCount == 0u, "a pipeline that captures statistics was compiled by the helper, which cannot capture them");
        } else if (cacheControl && cacheHeader) {
            Require(helperCount >= 1u, "compute compile helper was configured or auto-discovered but no pipeline was compiled by the helper");
        }
        std::cout << "compute compile helper test passed (helper builds: " << helperCount << ", cache bytes: " << first.cache.size() << ")\n";
        if (!helperDisabled && !statistics && !cacheControl) {
            std::puts("skipped, the device lacks pipelineCreationCacheControl, so no build was offered to the helper and the helper builds were not checked");
            return VulkanTestSkipped;
        }
        if (!cacheHeader) {
            std::puts("skipped, the device does not export a pipeline cache with a valid Vulkan header, so the helper builds and the cache import were not checked");
            return VulkanTestSkipped;
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "compute compile helper test: " << error.what() << '\n';
        return 1;
    }
}
