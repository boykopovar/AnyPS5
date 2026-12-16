#include "VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Diagnostics.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Submit/include/Acb.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace {

using Clock = std::chrono::steady_clock;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

alignas(256) std::array<std::uint32_t, 7> WarmStoreCode{0xf4080200u, 0xfa000000u, 0xbf8cc07fu, 0x7e000202u, 0xe0700000u, 0x80020000u, 0xbf810000u};
alignas(256) std::array<std::uint32_t, 8> FreshStoreCodeB{0xf4080200u, 0xfa000000u, 0xbf8cc07fu, 0x7e000202u, 0xe0700000u, 0x80020000u, 0xbf800000u, 0xbf810000u};
alignas(256) std::array<std::uint32_t, 9> FreshStoreCodeC{0xf4080200u, 0xfa000000u, 0xbf8cc07fu, 0x7e000202u, 0xe0700000u, 0x80020000u, 0xbf800000u, 0xbf800000u, 0xbf810000u};

alignas(256) std::array<std::uint32_t, 4> TargetA{};
alignas(256) std::array<std::uint32_t, 4> TargetB{};
alignas(256) std::array<std::uint32_t, 4> TargetC{};
alignas(256) std::array<std::uint32_t, 4> DescriptorA{};
alignas(256) std::array<std::uint32_t, 4> DescriptorB{};
alignas(256) std::array<std::uint32_t, 4> DescriptorC{};
alignas(256) volatile std::uint32_t Done = 0;
alignas(256) volatile std::uint32_t Label = 0;

constexpr std::uint32_t ComputeQueue = 0x20u;
constexpr auto Watchdog = std::chrono::seconds(10);
constexpr auto GiveUp = std::chrono::seconds(40);
constexpr int Resubmits = 50;
constexpr const char* DropLine = "[dispatch] dropping the dispatches of compute shader ";

struct Shader {
    const char* name;
    const std::uint32_t* code;
    std::array<std::uint32_t, 4>* target;
    std::array<std::uint32_t, 4>* descriptor;
    std::uint32_t value;
};

const Shader A{"A", WarmStoreCode.data(), &TargetA, &DescriptorA, 0x11111111u};
const Shader B{"B", FreshStoreCodeB.data(), &TargetB, &DescriptorB, 0x22222222u};
const Shader C{"C", FreshStoreCodeC.data(), &TargetC, &DescriptorC, 0x33333333u};

enum class Mode { Sync, InOrderDrop, AheadGivesUp, AheadWaits, AheadAndInOrderDrop, Several, Queue0 };

std::uint32_t Low(const volatile void* pointer) {
    return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(pointer));
}

std::uint32_t High(const volatile void* pointer) {
    return static_cast<std::uint32_t>(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pointer)) >> 32u);
}

std::array<std::uint32_t, 4> Descriptor(const void* pointer, std::uint32_t bytes) {
    return {Low(pointer), High(pointer) & 0xffffu, bytes, 0x31016facu};
}

void SetShaderRegister(std::vector<std::uint32_t>& words, std::uint32_t offset, std::uint32_t value) {
    words.insert(words.end(), {0xc0017600u, offset, value});
}

void Dispatch(std::vector<std::uint32_t>& words, const Shader& shader) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(shader.code));
    SetShaderRegister(words, 0x20c, static_cast<std::uint32_t>(address >> 8u));
    SetShaderRegister(words, 0x20d, static_cast<std::uint32_t>(address >> 40u) & 0xffu);
    for (const std::uint32_t offset : {0x207u, 0x208u, 0x209u}) SetShaderRegister(words, offset, 1);
    SetShaderRegister(words, 0x212, 0);
    SetShaderRegister(words, 0x213, 3u << 1u);
    SetShaderRegister(words, 0x240, Low(shader.descriptor->data()));
    SetShaderRegister(words, 0x241, High(shader.descriptor->data()));
    SetShaderRegister(words, 0x242, shader.value);
    words.insert(words.end(), {0xc0031500u, 1, 1, 1, 0x8041u});
}

void WriteData(std::vector<std::uint32_t>& words, const volatile std::uint32_t* target, std::uint32_t value) {
    words.insert(words.end(), {0xc0033700u, 0x00100200u, Low(target), High(target), value});
}

void Submit(std::uint32_t queue, std::vector<std::uint32_t>& words) {
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    const int result = queue == 0 ? sceAgcDriverSubmitDcb(&packet) : sceAgcDriverSubmitAcb(queue, &packet);
    Require(result == 0, "the submission failed");
}

void WaitIdle() {
    AgcDriverWaitIdle_nid_postfix();
    for (const auto* buffer : {&TargetA, &TargetB, &TargetC}) AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(buffer->data()), sizeof(*buffer));
}

bool Stored(const Shader& shader) {
    return (*shader.target)[0] == shader.value;
}

unsigned PrebuildThreads() {
    const char* text = std::getenv("APS5_PREBUILD_THREADS");
    return text != nullptr ? std::max(1u, static_cast<unsigned>(std::strtoul(text, nullptr, 10))) : std::max(2u, std::thread::hardware_concurrency() / 2u);
}

std::string Hex(const void* pointer) {
    char text[32];
    std::snprintf(text, sizeof(text), "0x%llx", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(pointer)));
    return text;
}

std::size_t Count(const std::string& text, const std::string& needle) {
    std::size_t count = 0;
    for (auto at = text.find(needle); at != std::string::npos; at = text.find(needle, at + needle.size())) ++count;
    return count;
}

class StderrCapture {
public:
    StderrCapture() : path(std::filesystem::temp_directory_path() / ("aps5_lookahead_dispatch_drops_" + std::to_string(Clock::now().time_since_epoch().count()) + ".txt")) {
        std::fflush(stderr);
#ifdef _WIN32
        saved = _dup(_fileno(stderr));
        Require(saved >= 0, "cannot save stderr");
        Require(_wfreopen(path.wstring().c_str(), L"w+b", stderr) != nullptr, "cannot redirect stderr");
#else
        saved = dup(fileno(stderr));
        Require(saved >= 0, "cannot save stderr");
        Require(std::freopen(path.c_str(), "w+b", stderr) != nullptr, "cannot redirect stderr");
#endif
    }

    ~StderrCapture() {
        Stop();
        std::error_code error;
        std::filesystem::remove(path, error);
    }

    StderrCapture(const StderrCapture&) = delete;
    StderrCapture& operator=(const StderrCapture&) = delete;

    std::string Finish() {
        Stop();
        Require(failure == nullptr, std::string("cannot capture stderr: ") + (failure != nullptr ? failure : ""));
        return text;
    }

private:
    void Stop() noexcept {
        if (saved < 0) return;
        const auto fail = [this](const char* what) noexcept {
            if (failure == nullptr) failure = what;
        };
        if (std::fflush(stderr) != 0) fail("flushing the capture failed");
        if (std::ferror(stderr) != 0) fail("a write to the capture failed");
#ifdef _WIN32
        const int captured = _dup(_fileno(stderr));
        if (_dup2(saved, _fileno(stderr)) != 0) fail("restoring stderr failed");
        _close(saved);
#else
        const int captured = dup(fileno(stderr));
        if (dup2(saved, fileno(stderr)) < 0) fail("restoring stderr failed");
        close(saved);
#endif
        saved = -1;
        std::clearerr(stderr);
        if (captured < 0) {
            fail("keeping the capture file open failed");
            return;
        }
        try {
            char buffer[4096];
#ifdef _WIN32
            bool readable = _lseeki64(captured, 0, SEEK_SET) == 0;
            for (int got = 0; readable && (got = _read(captured, buffer, sizeof(buffer))) != 0;) {
#else
            bool readable = lseek(captured, 0, SEEK_SET) == 0;
            for (ssize_t got = 0; readable && (got = read(captured, buffer, sizeof(buffer))) != 0;) {
#endif
                if (got < 0) readable = false;
                else text.append(buffer, static_cast<std::size_t>(got));
            }
            if (!readable) fail("reading the capture file failed");
        } catch (...) {
            fail("keeping the captured text failed");
        }
#ifdef _WIN32
        _close(captured);
#else
        close(captured);
#endif
        std::fputs(text.c_str(), stderr);
        std::fflush(stderr);
    }

    std::filesystem::path path;
    int saved = -1;
    std::string text;
    const char* failure = nullptr;
};

struct Gate {
    std::mutex mutex;
    std::condition_variable changed;
    unsigned blocked = 0;
    bool open = false;
};

Gate HeldWorkers;
std::atomic<bool> ReleaseOnAdoption{false};
std::atomic<bool> ReleasedOnAdoption{false};
std::atomic<unsigned> Adoptions{0};

void OpenGate() {
    {
        std::lock_guard lock(HeldWorkers.mutex);
        HeldWorkers.open = true;
    }
    HeldWorkers.changed.notify_all();
}

void BeforeAdoption() {
    Adoptions.fetch_add(1);
    if (!ReleaseOnAdoption.exchange(false)) return;
    OpenGate();
    AgcDriver::DriverDetail::AwaitLibraryPrebuilds();
    ReleasedOnAdoption = true;
}

void HoldWorkers() {
    const unsigned threads = PrebuildThreads();
    for (unsigned index = 0; index < threads; ++index) {
        AgcDriver::DriverDetail::SubmitLibraryPrebuild([] {
            std::unique_lock lock(HeldWorkers.mutex);
            ++HeldWorkers.blocked;
            HeldWorkers.changed.notify_all();
            HeldWorkers.changed.wait(lock, [] { return HeldWorkers.open; });
        });
    }
    std::unique_lock lock(HeldWorkers.mutex);
    Require(HeldWorkers.changed.wait_for(lock, std::chrono::seconds(10), [&] { return HeldWorkers.blocked == threads; }), "the shader preparation workers were not all held");
}

Mode ParseMode(int argc, char** argv) {
    if (argc < 2) return Mode::Sync;
    const std::map<std::string, Mode> modes{{"--in-order-drop", Mode::InOrderDrop}, {"--ahead-gives-up", Mode::AheadGivesUp}, {"--ahead-waits", Mode::AheadWaits}, {"--ahead-and-in-order-drop", Mode::AheadAndInOrderDrop}, {"--several", Mode::Several}, {"--queue0", Mode::Queue0}};
    const auto found = modes.find(argv[1]);
    Require(found != modes.end(), std::string("unknown mode ") + argv[1]);
    return found->second;
}

const char* ModeName(Mode mode) {
    switch (mode) {
        case Mode::Sync: return "sync";
        case Mode::InOrderDrop: return "in-order drop";
        case Mode::AheadGivesUp: return "look-ahead gives up";
        case Mode::AheadWaits: return "look-ahead waits";
        case Mode::AheadAndInOrderDrop: return "look-ahead gives up and in-order drop";
        case Mode::Several: return "several pending";
        case Mode::Queue0: return "queue 0";
    }
    return "unknown";
}

long long DispatchWaitMs() {
    const char* text = std::getenv("APS5_ASYNC_DISPATCH_WAIT_MS");
    return text != nullptr ? std::strtoll(text, nullptr, 10) : -1;
}

void RequireSettings(Mode mode, bool async) {
    const auto wait = DispatchWaitMs();
    switch (mode) {
        case Mode::Sync: Require(!async, "this mode runs without APS5_ASYNC_DRAW_COMPILE"); return;
        case Mode::InOrderDrop:
        case Mode::Several:
        case Mode::Queue0: Require(async && wait == 0, "this mode runs with APS5_ASYNC_DRAW_COMPILE=1 and APS5_ASYNC_DISPATCH_WAIT_MS=0"); return;
        case Mode::AheadGivesUp:
        case Mode::AheadAndInOrderDrop: Require(async && wait > 0 && wait < 5000, "this mode runs with APS5_ASYNC_DRAW_COMPILE=1 and APS5_ASYNC_DISPATCH_WAIT_MS set under 5000"); return;
        case Mode::AheadWaits: Require(async && wait >= 60000, "this mode runs with APS5_ASYNC_DRAW_COMPILE=1 and APS5_ASYNC_DISPATCH_WAIT_MS set to 60000 or more"); return;
    }
}

void Run(Mode mode) {
    namespace Detail = AgcDriver::DriverDetail;
    const bool async = Detail::AsyncDrawCompile();
    RequireSettings(mode, async);
    const auto queue = mode == Mode::Queue0 ? 0u : ComputeQueue;
    const bool lookAhead = queue != 0 || std::getenv("APS5_GROUP_CAPTURE_ALL_QUEUES") != nullptr;
    const bool hold = mode != Mode::Sync && mode != Mode::AheadWaits;
    const bool storesFirst = mode == Mode::Sync || mode == Mode::AheadWaits;
    const std::vector<const Shader*> fresh = mode == Mode::Several ? std::vector<const Shader*>{&B, &C, &B} : std::vector<const Shader*>{&B};
    for (const auto* shader : {&A, &B, &C}) *shader->descriptor = Descriptor(shader->target->data(), sizeof(*shader->target));

    for (int attempt = 0; attempt < Resubmits && !Stored(A); ++attempt) {
        std::vector<std::uint32_t> warmUp;
        Dispatch(warmUp, A);
        Submit(queue, warmUp);
        WaitIdle();
        Detail::AwaitLibraryPrebuilds();
    }
    Require(Stored(A), "the warm-up dispatch of A did not store");
    TargetA = {};
    StderrCapture capture;
    const auto adoptedBefore = AgcDriverDispatchesAdoptedAhead_nid_postfix();

    if (hold) HoldWorkers();
    ReleaseOnAdoption = mode == Mode::AheadGivesUp;
    AgcDriverSetAheadAdoptHook_nid_postfix(&BeforeAdoption);
    std::vector<std::uint32_t> words;
    Dispatch(words, A);
    WriteData(words, &Label, 1);
    for (const auto* shader : fresh) Dispatch(words, *shader);
    WriteData(words, &Done, 1);
    const auto start = Clock::now();
    Submit(queue, words);
    bool watchdogFired = false;
    while (Done == 0) {
        const auto elapsed = Clock::now() - start;
        if (!watchdogFired && elapsed >= Watchdog) {
            watchdogFired = true;
            OpenGate();
        }
        Require(elapsed < GiveUp, "the submission never finished, even after the held workers were released");
        std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
    WaitIdle();
    AgcDriverSetAheadAdoptHook_nid_postfix(nullptr);
    OpenGate();
    Detail::AwaitLibraryPrebuilds();
    const auto adopted = AgcDriverDispatchesAdoptedAhead_nid_postfix() - adoptedBefore;
    const unsigned adoptions = Adoptions.load();
    const bool storedA = Stored(A);
    std::map<const Shader*, unsigned> dropped;
    std::map<const Shader*, bool> storedFirst;
    for (const auto* shader : fresh) {
        storedFirst[shader] = Stored(*shader);
        if (!storedFirst[shader]) ++dropped[shader];
    }
    std::printf("mode %s, queue 0x%x, look-ahead %s, adopted ahead %llu, adoption hook calls %u, watchdog %s, A %s", ModeName(mode), queue, lookAhead ? "on" : "off", static_cast<unsigned long long>(adopted), adoptions, watchdogFired ? "fired" : "quiet", storedA ? "stored" : "missing");
    for (const auto& [shader, stored] : storedFirst) std::printf(", %s %s", shader->name, stored ? "stored" : "dropped");
    std::printf("\n");

    for (const auto& [shader, stored] : storedFirst) {
        if (stored) continue;
        for (int attempt = 0; attempt < Resubmits && !Stored(*shader); ++attempt) {
            std::vector<std::uint32_t> again;
            Dispatch(again, *shader);
            Submit(queue, again);
            WaitIdle();
            if (!Stored(*shader)) {
                ++dropped[shader];
                Detail::AwaitLibraryPrebuilds();
            }
        }
        std::printf("%s stored after %u dropped dispatches\n", shader->name, dropped[shader]);
        Require(Stored(*shader), std::string(shader->name) + " never stored after its shader's preparation was released");
    }
    std::fflush(stdout);
    const auto text = capture.Finish();

    Require(!watchdogFired, "the submission did not finish within 10 s: it waited for the held shader preparation workers");
    Require(storedA, "A did not store");
    if (lookAhead) Require(adopted > 0 && adoptions > 0, "no dispatch was adopted from the look-ahead, so the test did not reach the look-ahead");
    else Require(adopted == 0 && adoptions == 0, "a dispatch was adopted from a look-ahead on queue 0 without APS5_GROUP_CAPTURE_ALL_QUEUES");
    if (mode == Mode::AheadGivesUp) {
        Require(ReleasedOnAdoption.load(), "the held shader preparation was not released when A was adopted");
        Require(adoptions == 1, "B was adopted from the look-ahead although its shader's preparation was held while the look-ahead ran");
    }
    if (mode == Mode::AheadWaits) Require(adoptions == 2, "B was not adopted from the look-ahead although the look-ahead could wait for its shader");
    if (mode == Mode::AheadAndInOrderDrop) Require(adoptions == 1, "B was adopted from the look-ahead although its shader's preparation was held");
    std::size_t droppedShaders = 0;
    for (const auto& [shader, stored] : storedFirst) {
        if (mode != Mode::AheadGivesUp) Require(stored == storesFirst, std::string(shader->name) + (storesFirst ? " did not store in order" : " stored although its shader's preparation was held and the in-order dispatch could not wait"));
        const auto address = Hex(shader->code);
        const auto prepared = "compute shader " + address + ": its shader is prepared after ";
        const auto count = dropped[shader];
        if (count == 0) {
            Require(Count(text, DropLine + address + " ") == 0, std::string(shader->name) + " was reported dropped although every dispatch of it in order stored");
            Require(Count(text, prepared) == 0, std::string(shader->name) + " was reported prepared after dropped dispatches although none was dropped");
            continue;
        }
        ++droppedShaders;
        Require(Count(text, DropLine + address + " ") == 1, std::string(shader->name) + "'s drop was not reported exactly once");
        Require(Count(text, prepared) == 1 && Count(text, prepared + std::to_string(count) + " dropped dispatches") == 1, "the report of " + std::string(shader->name) + "'s dropped dispatches does not count the " + std::to_string(count) + " in-order dispatches that were dropped");
    }
    Require(Count(text, DropLine) == droppedShaders, "a dispatch of another shader was reported dropped");
}

}

int main(int argc, char** argv) {
    try {
        const auto mode = ParseMode(argc, argv);
        auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        device.reset();
        Run(mode);
        AgcDriverShutdown_nid_postfix();
        std::puts("lookahead dispatch drops passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        AgcDriverShutdown_nid_postfix();
        return 1;
    }
}
