#include "SceShaders.hpp"
#include "VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/VideoOutput.hpp"
#include "prx/libSceAgcDriver/Submit/include/Acb.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstdint>
#include <filesystem>
#include <initializer_list>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <process.h>
#else
#include <spawn.h>
#include <sys/wait.h>

extern char** environ;
#endif

namespace {

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

alignas(256) std::array<std::uint32_t, 12> ReaderCode{0xf4040100u, 0xfa000000u, 0xf4080201u, 0xfa000000u, 0xbf8cc07fu, 0xf4000182u, 0xfa000000u, 0xbf8cc07fu, 0x7e000206u, 0xe0700000u, 0x80020000u, 0xbf810000u};
alignas(256) std::array<std::uint32_t, 14> NewReaderCode{0xf4040100u, 0xfa000000u, 0xf4080201u, 0xfa000000u, 0xbf8cc07fu, 0xf4000182u, 0xfa000000u, 0xbf8cc07fu, 0x7e000206u, 0xe0700000u, 0x80020000u, 0xe0700004u, 0x80020000u, 0xbf810000u};
alignas(256) std::array<std::uint32_t, 16> ReusedCode{0xf4040100u, 0xfa000000u, 0xf4080201u, 0xfa000000u, 0xbf8cc07fu, 0xf4000182u, 0xfa000000u, 0xbf8cc07fu, 0x7e000206u, 0xe0700000u, 0x80020000u, 0xe0700004u, 0x80020000u, 0xbf810000u, 0u, 0u};
constexpr std::array<std::uint32_t, 16> ThreeStoreCode{0xf4040100u, 0xfa000000u, 0xf4080201u, 0xfa000000u, 0xbf8cc07fu, 0xf4000182u, 0xfa000000u, 0xbf8cc07fu, 0x7e000206u, 0xe0700000u, 0x80020000u, 0xe0700004u, 0x80020000u, 0xe0700008u, 0x80020000u, 0xbf810000u};
alignas(256) std::array<std::uint32_t, 18> FourStoreCode{0xf4040100u, 0xfa000000u, 0xf4080201u, 0xfa000000u, 0xbf8cc07fu, 0xf4000182u, 0xfa000000u, 0xbf8cc07fu, 0x7e000206u, 0xe0700000u, 0x80020000u, 0xe0700004u, 0x80020000u, 0xe0700008u, 0x80020000u, 0xe070000cu, 0x80020000u, 0xbf810000u};

struct Slot {
    alignas(256) std::array<std::uint32_t, 4> value{};
    alignas(256) std::array<std::uint32_t, 2> table{};
    alignas(256) std::array<std::uint32_t, 4> output{};
    alignas(256) std::array<std::uint32_t, 4> outputDescriptor{};
    alignas(256) volatile std::uint32_t done = 0;
};

std::array<Slot, 4> Slots;
std::atomic<unsigned> RenderingWaits{0};
std::atomic<unsigned> FlipCalls{0};
std::atomic<bool> FlipProceed{false};
alignas(64) volatile std::uint32_t FlipLabel = 0u;

void ReleaseFlip() {
    FlipProceed.store(true, std::memory_order_release);
    FlipProceed.notify_all();
}

class BlockingFlip final : public AgcDriver::IFlipRequest {
public:
    void GpuReady(const std::shared_ptr<AgcDriver::FrameTiming>&) override {
        FlipCalls.fetch_add(1, std::memory_order_release);
        FlipProceed.wait(false, std::memory_order_acquire);
    }
    void Fail(std::exception_ptr) noexcept override { ReleaseFlip(); }
};

class ReadyWait final : public AgcDriver::IRenderingWait {
public:
    void Wait() override { RenderingWaits.fetch_add(1, std::memory_order_relaxed); }
};

class ReadyOutput final : public AgcDriver::IVideoOutput {
public:
    explicit ReadyOutput(bool eopFlip) : eopFlip(eopFlip) {}
    std::shared_ptr<AgcDriver::IFlipRequest> Reserve(const AgcDriver::FlipInfo&) override {
        if (!eopFlip) throw std::runtime_error("unexpected flip in the rendering-wait prebuild fixture");
        return std::make_shared<BlockingFlip>();
    }
    std::shared_ptr<AgcDriver::IRenderingWait> CaptureRenderingWait(std::uint32_t) override {
        return std::make_shared<ReadyWait>();
    }
    void Fail(std::exception_ptr) noexcept override { ReleaseFlip(); }

private:
    bool eopFlip;
};

std::uint32_t Low(const volatile void* pointer) {
    return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(pointer));
}

std::uint32_t High(const volatile void* pointer) {
    return static_cast<std::uint32_t>(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pointer)) >> 32u);
}

void SetShaderRegister(std::vector<std::uint32_t>& words, std::uint32_t offset, std::uint32_t value) {
    words.insert(words.end(), {0xc0017600u, offset, value});
}

alignas(256) std::array<std::uint32_t, 4> ProgramRegisters{};

void Dispatch(std::vector<std::uint32_t>& words, const void* code, std::initializer_list<std::uint32_t> userData, bool programFromList) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(code));
    const std::array<std::uint32_t, 4> program{0x20cu, static_cast<std::uint32_t>(address >> 8u), 0x20du, static_cast<std::uint32_t>(address >> 40u) & 0xffu};
    if (programFromList) {
        ProgramRegisters = program;
        words.insert(words.end(), {0xc0036300u, Low(ProgramRegisters.data()), High(ProgramRegisters.data()), 0x80000000u, 2u});
    } else {
        SetShaderRegister(words, program[0], program[1]);
        SetShaderRegister(words, program[2], program[3]);
    }
    for (const std::uint32_t offset : {0x207u, 0x208u, 0x209u}) SetShaderRegister(words, offset, 1);
    SetShaderRegister(words, 0x212, 0);
    SetShaderRegister(words, 0x213, static_cast<std::uint32_t>(userData.size()) << 1u);
    std::uint32_t offset = 0x240;
    for (const auto value : userData) SetShaderRegister(words, offset++, value);
    words.insert(words.end(), {0xc0031500u, 1, 1, 1, 0x8041u});
}

void WriteData(std::vector<std::uint32_t>& words, volatile std::uint32_t* target, std::uint32_t value) {
    words.insert(words.end(), {0xc0033700u, 0x00100200u, Low(target), High(target), value});
}

alignas(256) volatile std::uint32_t Gate = 0;

void Prepare(Slot& slot, std::uint32_t value) {
    slot.value[0] = value;
    slot.table = {Low(slot.value.data()), High(slot.value.data())};
    slot.outputDescriptor = {Low(slot.output.data()), High(slot.output.data()) & 0xffffu, static_cast<std::uint32_t>(sizeof(slot.output)), 0x31016facu};
}

void DispatchSlot(std::vector<std::uint32_t>& words, Slot& slot, const void* code, bool programFromList = false) {
    Dispatch(words, code, {Low(slot.table.data()), High(slot.table.data()), Low(slot.outputDescriptor.data()), High(slot.outputDescriptor.data())}, programFromList);
    WriteData(words, &slot.done, 1);
}

void RegisterNewReader() {
    struct Header {
        Shader shader{};
        std::array<ShaderRegister, 7> registers{};
        ShaderSpecialRegs specials{};
    };
    alignas(8) static Header header{};
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(NewReaderCode.data()));
    header.shader.file_header = 0x34333231u;
    header.shader.version = 0x18;
    header.shader.header_size = sizeof(Header);
    header.shader.shader_size = sizeof(NewReaderCode);
    header.shader.code = NewReaderCode.data();
    header.shader.sh_registers = header.registers.data();
    header.shader.num_sh_registers = header.registers.size();
    header.shader.specials = &header.specials;
    header.specials.dispatch_modifier = 0x8000u;
    header.registers = {{{0x20c, static_cast<std::uint32_t>(address >> 8u)}, {0x20d, static_cast<std::uint32_t>(address >> 40u)}, {0x207, 1}, {0x208, 1}, {0x209, 1}, {0x212, 0}, {0x213, 4u << 1u}}};
    AgcDriverRegisterShader_nid_postfix(&header.shader);
    const auto start = std::chrono::steady_clock::now();
    while (AgcDriver::DriverDetail::RegistrationPreparationsPending() != std::optional<std::size_t>{0}) {
        Require(std::chrono::steady_clock::now() - start < std::chrono::seconds(60), "the registered program's preparation did not settle");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void WaitDone(const Slot& slot, const char* what) {
    const auto start = std::chrono::steady_clock::now();
    while (slot.done == 0) {
        Require(std::chrono::steady_clock::now() - start < std::chrono::seconds(60), what);
        std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
}

void SetEnvironment(const char* name, const std::string& value) {
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    setenv(name, value.c_str(), 1);
#endif
}

struct OwnCacheRoot {
    std::filesystem::path root;
    OwnCacheRoot() : root(std::filesystem::temp_directory_path() / ("aps5-prebuild-cache-" + std::to_string(std::random_device{}()))) {
        Require(std::filesystem::create_directory(root), "the prebuild fixture cache directory already exists");
#ifdef _WIN32
        _wputenv_s(L"ANYPS5_SHADER_CACHE_DIR", root.wstring().c_str());
#else
        SetEnvironment("ANYPS5_SHADER_CACHE_DIR", root.string());
#endif
    }
    ~OwnCacheRoot() {
        std::error_code error;
        std::filesystem::remove_all(root, error);
    }
};

bool RunPrebuildFixture(const std::filesystem::path& self) {
#ifdef _WIN32
    const auto executable = self.wstring();
    const auto argument = L"\"" + executable + L"\"";
    const wchar_t* arguments[]{argument.c_str(), nullptr};
    return _wspawnv(_P_WAIT, executable.c_str(), arguments) == 0;
#else
    auto executable = self.string();
    char* arguments[]{executable.data(), nullptr};
    pid_t child = 0;
    Require(posix_spawnp(&child, executable.c_str(), nullptr, nullptr, arguments, environ) == 0, "could not start the prebuild fixture");
    int status = 0;
    pid_t waited = 0;
    do {
        waited = waitpid(child, &status, 0);
    } while (waited == -1 && errno == EINTR);
    Require(waited == child, "could not wait for the prebuild fixture");
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
#endif
}

int WarmedRootTests(const char* self) {
    SetEnvironment("ANYPS5_NO_SHADER_CACHE", "1");
    {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
    }
    const OwnCacheRoot shared;
    SetEnvironment("ANYPS5_NO_SHADER_CACHE", "0");
    SetEnvironment("APS5_NO_PIPELINE_JOURNAL", "0");
    SetEnvironment("APS5_PIPELINE_JOURNAL_WAIT", "1");
    for (int run = 0; run < 2; ++run) {
        Require(RunPrebuildFixture(self), "the prebuild fixture failed on a cache root an earlier run of it used");
        Require(std::filesystem::is_empty(shared.root), "the prebuild fixture wrote into its inherited cache root");
    }
    std::cout << "graphics queue pipeline prebuild test passed (twice on one shared cache root)\n";
    return 0;
}

}

int main(int argc, char** argv) {
    using AgcDriver::VulkanDevice;
    if (argc == 2 && std::string_view(argv[1]) == "warmed-root") {
        try {
            return WarmedRootTests(argv[0]);
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            return 1;
        }
    }
    try {
        const OwnCacheRoot cacheRoot;
        auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        device.reset();
        const bool renderingWait = argc == 2 && std::string_view(argv[1]) == "rendering-wait";
        const bool eopFlip = argc == 2 && std::string_view(argv[1]) == "eop-flip";
        const bool refused = argc == 2 && std::string_view(argv[1]) == "refused";
        const bool registerList = argc == 2 && std::string_view(argv[1]) == "register-list";
        const bool reused = argc == 2 && std::string_view(argv[1]) == "reused-address";
        const bool registered = argc == 2 && std::string_view(argv[1]) == "registered";
        Require(argc == 1 || renderingWait || eopFlip || refused || registerList || reused || registered, "unknown prebuild fixture mode");
        constexpr std::uint32_t Handle = 7;
        std::shared_ptr<ReadyOutput> output;
        if (renderingWait || eopFlip) {
            output = std::make_shared<ReadyOutput>(eopFlip);
            AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);
        }
        const bool prebuild = std::getenv("APS5_NO_GRAPHICS_QUEUE_PIPELINE_PREBUILD") == nullptr;
        Prepare(Slots[2], 0x9abcu);
        std::vector<std::uint32_t> warm;
        DispatchSlot(warm, Slots[2], ReaderCode.data());
        Packet warmPacket{warm.data(), static_cast<std::uint32_t>(warm.size()), 0, {}};
        Require(sceAgcDriverSubmitAcb(0x28, &warmPacket) == 0, "the warm-up submit failed");
        WaitDone(Slots[2], "the warm-up dispatch did not finish");
        Require(Slots[2].output[0] == 0x9abcu, "the warm-up dispatch stored " + std::to_string(Slots[2].output[0]));
        if (registered) RegisterNewReader();
        Prepare(Slots[0], 0x1234u);
        Prepare(Slots[1], 0x5678u);
        std::vector<std::uint32_t> words;
        if (renderingWait || eopFlip) {
            Prepare(Slots[3], 0xabcd);
            DispatchSlot(words, Slots[3], ReaderCode.data());
            if (renderingWait) {
                words.insert(words.end(), {AgcDriver::RenderingWaitPacketHeader, Handle, 0u, 0u});
            } else {
                const auto token = AgcDriverReserveEopFlip_nid_postfix({Handle, -1, 1u, 0});
                Require(token >= AgcDriver::EopFlipTokenBase && token <= AgcDriver::EopFlipTokenLimit, "the EOP flip was not reserved");
                words.insert(words.end(), {0xc0064900u, 0x514u, (1u << 29u) | (2u << 24u), Low(&FlipLabel), High(&FlipLabel), 1u, 0u, token});
            }
        }
        DispatchSlot(words, Slots[0], ReaderCode.data());
        words.insert(words.end(), {0xc0053c00u, 0x13u, Low(&Gate), High(&Gate), 1u, 0xffffffffu, 0x19u});
        DispatchSlot(words, Slots[1], reused ? ReusedCode.data() : NewReaderCode.data(), registerList);
        if (refused) Slots[1].outputDescriptor[3] = 0xffffffffu;
        const auto before = VulkanDevice::ComputePipelineCounts();
        const auto adopted = AgcDriverDispatchesAdoptedAhead_nid_postfix();
        Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
        Require(sceAgcDriverSubmitDcb(&packet) == 0, "the graphics queue submit failed");
        if (eopFlip) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
            while (FlipCalls.load(std::memory_order_acquire) == 0 && std::chrono::steady_clock::now() < deadline) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            Require(FlipCalls.load(std::memory_order_acquire) == 1, "the reserved EOP flip did not reach its callback");
            const auto observation = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            while (VulkanDevice::ComputePipelineCounts().created == before.created && std::chrono::steady_clock::now() < observation) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            Require(VulkanDevice::ComputePipelineCounts().created == before.created, "queue 0 built the post-flip pipeline before the EOP callback was released");
            Require(Slots[0].done == 0 && Slots[1].done == 0, "a dispatch ran while the EOP flip was held");
            ReleaseFlip();
        }
        WaitDone(Slots[0], "the dispatch before the wait did not finish");
        Require(Slots[0].output[0] == 0x1234u, "the dispatch before the wait stored " + std::to_string(Slots[0].output[0]));
        if (renderingWait || eopFlip) {
            Require(Slots[3].done == 1 && Slots[3].output[0] == 0xabcdu, "the dispatch before the submission boundary did not run");
        }
        if (renderingWait) Require(RenderingWaits.load(std::memory_order_relaxed) == 1, "the rendering wait was not executed");
        if (refused) {
            Require(Slots[1].done == 0, "the dispatch behind the wait ran before the wait passed");
            Prepare(Slots[1], 0x5678u);
            Gate = 1;
            WaitDone(Slots[1], "the dispatch behind the wait did not finish");
            Require(Slots[1].output[0] == 0x5678u && Slots[1].output[1] == 0x5678u, "a dispatch whose descriptor was not written when queue 0 walked ahead was refused at its packet: it stored " + std::to_string(Slots[1].output[0]) + " and " + std::to_string(Slots[1].output[1]));
            std::cout << "graphics queue pipeline prebuild test passed (a dispatch not resolvable ahead)\n";
            AgcDriverWaitIdle_nid_postfix();
            AgcDriverShutdown_nid_postfix();
            return 0;
        }
        const auto start = std::chrono::steady_clock::now();
        const auto limit = prebuild ? std::chrono::seconds(60) : std::chrono::seconds(2);
        const auto builtAhead = [&](const VulkanDevice::ComputePipelineCreation& counts, const VulkanDevice::ComputePipelineCreation& from) { return counts.created >= from.created + 1 && (!prebuild || counts.ahead > from.ahead); };
        auto waiting = VulkanDevice::ComputePipelineCounts();
        while (!builtAhead(waiting, before) && std::chrono::steady_clock::now() - start < limit) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            waiting = VulkanDevice::ComputePipelineCounts();
        }
        Require(Slots[1].done == 0, "the dispatch behind the wait ran before the wait passed");
        if (prebuild) {
            Require(waiting.created == before.created + 1, "queue 0 did not build the pipeline of the dispatch behind a wait while the worker waited: " + std::to_string(waiting.created - before.created) + " pipelines created");
            Require(waiting.ahead > before.ahead, "the pipeline of the dispatch behind the wait was not built ahead");
        } else {
            Require(waiting.created == before.created, "queue 0 built " + std::to_string(waiting.created - before.created) + " pipelines before the wait passed with the prebuild turned off");
        }
        Gate = 1;
        WaitDone(Slots[1], "the dispatch behind the wait did not finish");
        Require(Slots[1].output[0] == 0x5678u && Slots[1].output[1] == 0x5678u, "the dispatch behind the wait stored " + std::to_string(Slots[1].output[0]) + " and " + std::to_string(Slots[1].output[1]));
        const auto after = VulkanDevice::ComputePipelineCounts();
        Require(after.created == before.created + 1, "the dispatch of the new program created " + std::to_string(after.created - before.created) + " pipelines");
        Require(AgcDriverDispatchesAdoptedAhead_nid_postfix() == adopted, "queue 0 adopted a dispatch resolved ahead");
        if (reused) {
            AgcDriverWaitIdle_nid_postfix();
            Gate = 0;
            std::copy(ThreeStoreCode.begin(), ThreeStoreCode.end(), ReusedCode.begin());
            for (auto* slot : {&Slots[0], &Slots[1]}) {
                slot->done = 0;
                slot->output = {};
            }
            Prepare(Slots[3], 0x4321u);
            std::vector<std::uint32_t> opening;
            DispatchSlot(opening, Slots[3], FourStoreCode.data());
            Packet openingPacket{opening.data(), static_cast<std::uint32_t>(opening.size()), 0, {}};
            Require(sceAgcDriverSubmitAcb(0x28, &openingPacket) == 0, "the submit of a new program on a compute queue failed");
            WaitDone(Slots[3], "the new program on a compute queue did not finish");
            Require(Slots[3].output[3] == 0x4321u, "the four-store program stored " + std::to_string(Slots[3].output[3]) + " in its fourth dword");
            Prepare(Slots[0], 0x1111u);
            Prepare(Slots[1], 0x2222u);
            std::vector<std::uint32_t> again;
            DispatchSlot(again, Slots[0], ReaderCode.data());
            again.insert(again.end(), {0xc0053c00u, 0x13u, Low(&Gate), High(&Gate), 1u, 0xffffffffu, 0x19u});
            DispatchSlot(again, Slots[1], ReusedCode.data());
            const auto second = VulkanDevice::ComputePipelineCounts();
            Packet againPacket{again.data(), static_cast<std::uint32_t>(again.size()), 0, {}};
            Require(sceAgcDriverSubmitDcb(&againPacket) == 0, "the second graphics queue submit failed");
            WaitDone(Slots[0], "the dispatch before the second wait did not finish");
            const auto secondStart = std::chrono::steady_clock::now();
            auto held = VulkanDevice::ComputePipelineCounts();
            while (!builtAhead(held, second) && std::chrono::steady_clock::now() - secondStart < limit) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                held = VulkanDevice::ComputePipelineCounts();
            }
            Require(Slots[1].done == 0, "the dispatch behind the second wait ran before the wait passed");
            if (prebuild) {
                Require(held.created == second.created + 1 && held.ahead > second.ahead, "queue 0 did not build ahead the pipeline of another program at an address it had walked before: " + std::to_string(held.created - second.created) + " pipelines created");
            } else {
                Require(held.created == second.created, "queue 0 built " + std::to_string(held.created - second.created) + " pipelines before the second wait passed with the prebuild turned off");
            }
            Gate = 1;
            WaitDone(Slots[1], "the dispatch behind the second wait did not finish");
            Require(Slots[1].output[0] == 0x2222u && Slots[1].output[1] == 0x2222u && Slots[1].output[2] == 0x2222u, "the program written over the walked address stored " + std::to_string(Slots[1].output[0]) + ", " + std::to_string(Slots[1].output[1]) + " and " + std::to_string(Slots[1].output[2]));
            AgcDriverWaitIdle_nid_postfix();
        }
        std::cout << "graphics queue pipeline prebuild test passed (prebuild " << (prebuild ? "on" : "off") << ")\n";
        AgcDriverWaitIdle_nid_postfix();
        if (eopFlip) Require(FlipLabel == 1u && FlipCalls.load(std::memory_order_acquire) == 1, "the EOP release or flip did not complete");
        if (output) AgcDriverUnregisterVideoOutput_nid_postfix(Handle, output);
        AgcDriverShutdown_nid_postfix();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        ReleaseFlip();
        Gate = 1;
        try {
            AgcDriverShutdown_nid_postfix();
        } catch (const std::exception& shutdownError) {
            std::cerr << shutdownError.what() << '\n';
        }
        return 1;
    }
}
