#include "VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/CompileBudget.hpp"
#include "prx/libSceAgcDriver/Execution/include/ComputeCompileHelper.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineCache.hpp"
#include "Recompiler.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <aclapi.h>
#include <shellapi.h>
#endif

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

int FailAsHelper(const std::filesystem::path& capturePath) {
    std::string mode;
    std::getline(std::ifstream(capturePath, std::ios::binary), mode);
    auto marker = capturePath;
    marker += ".ran";
    const bool ranBefore = std::filesystem::exists(marker);
    std::ofstream(marker, std::ios::binary) << "ran";
    if (mode == "sleep") {
        std::this_thread::sleep_for(30s);
        return 0;
    }
    if (mode == "silent-once") return ranBefore ? 0 : 1;
    if (mode == "silent") return 1;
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
            if (waits == 2) std::this_thread::sleep_for(20ms);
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

int CheckHelperStops(const char* self) {
    const auto helper = std::filesystem::absolute(self);
    const auto directory = std::filesystem::temp_directory_path() / ("aps5-compute-helper-stop-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
    const auto capture = directory / "capture.aps5cp";
    std::ofstream(capture, std::ios::binary) << "sleep\n";
    std::string error;
    auto started = std::chrono::steady_clock::now();
    const bool timedOut = !AgcDriver::VulkanDevice::RunComputeCompileHelperProcess(helper, capture, directory / "timeout.vkcache", error, 300ms);
    const auto timeoutTook = std::chrono::steady_clock::now() - started;
    const auto timeoutError = error;
    started = std::chrono::steady_clock::now();
    unsigned runs = 0;
    error.clear();
    const bool ran = AgcDriver::VulkanDevice::RunComputeCompileHelperOnceMore(helper, capture, directory / "cancel.vkcache", error, runs, {}, {}, "0x1234 (5 SPIR-V words)", [](const std::string&) {}, [&] { return std::chrono::steady_clock::now() - started >= 200ms; });
    const auto cancelTook = std::chrono::steady_clock::now() - started;
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    Require(timedOut && timeoutError.find("did not finish in 300 ms and was stopped") != std::string::npos, "a helper that ran past its time limit was not stopped: " + timeoutError);
    Require(timeoutTook < 20s, "stopping a helper that ran past its time limit did not return in bounded time");
    Require(!ran && runs == 1u && error.find("cancelled") != std::string::npos, "a helper whose build was cancelled was not stopped or ran again (" + std::to_string(runs) + " runs): " + error);
    Require(cancelTook < 20s, "stopping a helper whose build was cancelled did not return in bounded time");
    std::cout << "compute compile helper stops: " << timeoutError << "; " << error << '\n';
    return 0;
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
    std::cout << "compute compile helper directory is private: " << first.string() << '\n';
    return 0;
}

#ifdef _WIN32
int CheckHelperInheritsOnlyItsOutput(const char* self) {
    const auto helper = std::filesystem::absolute(self);
    const auto directory = std::filesystem::temp_directory_path() / ("aps5-compute-helper-inherit-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
    const auto capture = directory / "capture.aps5cp";
    std::ofstream(capture, std::ios::binary) << "sleep\n";
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE readEnd = nullptr;
    HANDLE writeEnd = nullptr;
    Require(CreatePipe(&readEnd, &writeEnd, &security, 0) != 0, "CreatePipe failed with error " + std::to_string(GetLastError()));
    std::string error;
    std::thread run([&] { static_cast<void>(AgcDriver::VulkanDevice::RunComputeCompileHelperProcess(helper, capture, directory / "capture.vkcache", error, 5s)); });
    std::this_thread::sleep_for(1s);
    CloseHandle(writeEnd);
    const auto closed = std::chrono::steady_clock::now();
    char byte = 0;
    DWORD read = 0;
    const BOOL readByte = ReadFile(readEnd, &byte, 1, &read, nullptr);
    const auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - closed).count();
    run.join();
    CloseHandle(readEnd);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    Require(!readByte && read == 0, "the parent pipe returned data instead of end-of-file");
    Require(error.find("did not finish in 5 s") != std::string::npos, "the helper did not run until its time limit, so the test did not cover a running helper: " + error);
    Require(waited < 2000, "the parent pipe reached end-of-file only " + std::to_string(waited) + " ms after its write end was closed, so the helper held an inherited handle");
    std::cout << "compute compile helper inherits only its output: the parent pipe reached end-of-file after " << waited << " ms\n";
    return 0;
}
#endif

int CheckHelperScheduler() {
    using AgcDriver::ComputeHelperMemory;
    using AgcDriver::ComputeHelperSlotLimitFor;
    using AgcDriver::ComputeHelperSlots;
    constexpr std::uint64_t GiB = std::uint64_t{1} << 30u;
    Require(ComputeHelperSlotLimitFor(64u, 32u, 64u * GiB, 32u * GiB, 262144u) == 32u, "configured helper job limit was not clamped to 32");
    Require(ComputeHelperSlotLimitFor(0u, 32u, 32u * GiB, 20u * GiB, 262144u) == 16u, "auto helper job limit did not scale to hardware thread cap");
    Require(ComputeHelperSlotLimitFor(0u, 32u, 32u * GiB, 10u * GiB, 2000000u) == 1u, "auto helper job limit did not shrink for large shaders");
    Require(ComputeHelperSlotLimitFor(0u, 32u, 32u * GiB, 2u * GiB, 262144u) == 1u, "auto helper job limit allowed zero jobs below reserve");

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
    std::atomic<std::uint64_t> headroom{Reserve + Cost * 3u / 2u};
    ComputeHelperMemory memory([&] { return std::optional<std::uint64_t>{headroom.load()}; }, Reserve, 1ms);
    {
        ComputeHelperMemory::Scope first(memory, Cost);
        ComputeHelperMemory::Scope second(memory, Cost);
        Require(memory.ChargedBytes() == 0u, "helper builds were charged for host memory before they were admitted");
        const auto admitted = first.Admit(50ms);
        Require(admitted.room && !admitted.waited, "a helper build did not fit although only a build that was not admitted yet competed for the memory");
        const auto refused = second.Admit(20ms);
        Require(!refused.room && refused.waited, "a second helper build fit although the first one held the memory");
        Require(memory.ChargedBytes() == 2u * Cost, "a helper build that started without room was not charged");
    }
    Require(memory.ChargedBytes() == 0u, "helper memory charge leaked after scopes ended");
    headroom = Reserve + 2u * Cost;
    {
        ComputeHelperMemory::Scope first(memory, Cost);
        Require(first.Admit(50ms).room, "first helper build did not fit with headroom above reserve");
        const std::uint64_t used = Cost * 3u / 4u;
        headroom = Reserve + 2u * Cost - used;
        ComputeHelperMemory::Scope second(memory, Cost);
        Require(!second.Admit(20ms).room, "second helper fit before first helper reported its private bytes");
        first.NoteUsed(used);
        Require(second.Admit(50ms).room, "second helper did not fit after first helper reported its private bytes");
        Require(memory.ChargedBytes() == Cost + Cost - used, "a helper build admitted twice was charged twice");
    }
    Require(memory.ChargedBytes() == 0u, "helper memory charge leaked after scopes ended");
    {
        headroom = Reserve + Cost / 2u;
        ComputeHelperMemory::Scope waiting(memory, Cost);
        Require(!waiting.Admit(20ms).room, "a helper build was admitted when host memory was short");
        std::thread grow([&] {
            std::this_thread::sleep_for(20ms);
            headroom = Reserve + Cost;
        });
        const auto found = waiting.Admit(5s);
        grow.join();
        Require(found.room && found.waited, "a waiting helper build was not admitted when host memory returned");
    }
    {
        headroom = Reserve;
        ComputeHelperMemory::Scope waiting(memory, Cost);
        const auto started = std::chrono::steady_clock::now();
        bool memoryCancelled = false;
        try {
            static_cast<void>(waiting.Admit(60s, [&] { return std::chrono::steady_clock::now() - started >= 20ms; }));
        } catch (const AgcDriver::ComputeHelperCancelled&) {
            memoryCancelled = true;
        }
        Require(memoryCancelled && std::chrono::steady_clock::now() - started < 10s, "a cancelled build kept waiting for host memory");
    }
    Require(memory.ChargedBytes() == 0u, "a cancelled helper build left host memory charged");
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
#ifdef _WIN32
        if (argc == 2 && std::strcmp(argv[1], "--inherit") == 0) return CheckHelperInheritsOnlyItsOutput(argv[0]);
#endif
        if (argc == 2 && std::strcmp(argv[1], "--failing-helper") == 0) return CheckFailingHelperReason(argv[0]);
        if (argc == 2 && std::strcmp(argv[1], "--silent-helper") == 0) return CheckSilentHelperRunsOnceMore(argv[0]);
        if (argc == 2 && std::strcmp(argv[1], "--scheduler") == 0) return CheckHelperScheduler();
        if (argc == 2 && std::strcmp(argv[1], "--stops") == 0) return CheckHelperStops(argv[0]);
        if (argc == 2 && std::strcmp(argv[1], "--private-directory") == 0) return CheckPrivateHelperDirectory();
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
        request.target = device->ComputeTarget(32);
        request.layout = {0, 0, 0, 128};
        request.useCache = false;
        const auto compiled = ShaderRecompiler::Recompile(request);
        const std::array<AgcDriver::Graphics::GuestMemorySnapshot, 2> snapshots{{
            {memory[0].guestAddress, memory[0].bytes},
            {memory[1].guestAddress, memory[1].bytes},
        }};
        device->Dispatch(compiled, 1u, 1u, 1u, snapshots, request.shader.codeAddress);
        device->WaitIdle();
        Require(Output[0] == salt && Output[1] == 0x55667788u && Output[2] == 0x99aabbccu, "compute dispatch output did not match expected values");
        WriterCode[4] = salt ^ 0x01000000u;
        const auto background = ShaderRecompiler::Recompile(request);
        device->PrebuildComputePipeline(background, request.shader.codeAddress);
        Require(device->HasReadyComputePipeline(background), "the background build was not built");
        Require(AgcDriver::BackgroundCompileBudget(device->DriverId()).PeakBuilds() >= 1u, "a background build of a helper-eligible program did not take the background compile budget");
        const char* helperEnv = std::getenv("APS5_COMPUTE_COMPILE_HELPER");
        const std::string_view helperValue = helperEnv != nullptr ? std::string_view(helperEnv) : std::string_view{};
        const bool helperDisabled = helperValue == "0" || helperValue == "off" || helperValue == "none";
        const auto helperCount = device->ComputePipelinesCompiledByHelper();
        const bool cacheControl = device->PipelineCreationCacheControl();
        AgcDriver::VulkanDevice compiler(AgcDriver::VulkanDevice::CompileOnly{});
        const auto capture = compiler.DescribeComputePipeline(compiled, true);
        const auto first = compiler.ReplayComputePipeline(capture, {}, false, true, true);
        const bool cacheHeader = first.cache.size() >= 32u;
        if (cacheHeader) {
            const auto second = compiler.ReplayComputePipeline(capture, first.cache, false, false, true);
            Require(second.initialCacheBytes == first.cache.size(), "replay did not import the exported pipeline cache");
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
