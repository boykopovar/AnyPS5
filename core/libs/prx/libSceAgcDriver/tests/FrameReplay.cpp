#include "prx/libSceAgc/Acb/include/Memory.hpp"
#include "prx/libSceAgc/Acb/include/Sync.hpp"
#include "prx/libSceAgc/DcbFlow/include/Control.hpp"
#include "execution/VulkanTestDevice.hpp"
#include "prx/libSceAgc/DcbFlow/include/Memory.hpp"
#include "prx/libSceAgc/DcbFlow/include/Sync.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/FrameCapture.hpp"
#include "prx/libSceAgcDriver/Execution/include/FrameRecorder.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/PageDigest.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Execution/include/Presentation.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureSwizzleEquations.hpp"
#include "prx/libSceAgcDriver/Execution/include/VideoOutput.hpp"
#include "prx/libSceAgcDriver/Submit/include/Acb.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libSceAgcDriver/tools/FrameCaptureFilter.hpp"
#include "prx/libSceAgcDriver/tools/PassStream.hpp"
#include "prx/libc/include/FailureReport.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "SceTypes.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <future>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#include <sys/wait.h>
#endif

namespace AgcDriver::DriverDetail {
struct DriverTestAccess {
    static void OpenDevice() {
        auto& driver = Driver::Get();
        std::lock_guard gpuLock(GuestMemory::GpuMutex());
        if (driver.device == nullptr) driver.device = std::make_shared<VulkanDevice>();
    }
};
}

namespace {

using AgcDriver::FrameCallKind;
using AgcDriver::FrameCaptureReader;
using AgcDriver::FrameMemoryKind;

constexpr std::uint32_t Handle = 7;
constexpr std::uint8_t GraphicsMemory = 0x0a;
constexpr std::uint8_t ComputeMemory = 5;
constexpr std::uint8_t DmaMemory = 0;
constexpr std::size_t BlockBytes = 1u << 20;
constexpr std::size_t CommandBytes = 64u * 1024u;
constexpr std::size_t DataBytes = 4096;
constexpr std::uint32_t Done = 1;
constexpr const char* CaptureFailure = "intentional capture failure";

struct Inconclusive : std::runtime_error {
    using std::runtime_error::runtime_error;
};

void check(bool condition, const std::string& reason) {
    if (!condition) throw std::runtime_error(reason);
}

std::uint64_t at(const volatile void* pointer) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pointer));
}

void setVariable(const char* name, const std::string& value) {
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    if (value.empty()) unsetenv(name);
    else setenv(name, value.c_str(), 1);
#endif
}

int runTool(std::string command) {
#ifdef _WIN32
    command = "\"" + command + "\"";
#elif defined(__APPLE__)
    if (const char* path = std::getenv("DYLD_LIBRARY_PATH"); path != nullptr) {
        std::string quoted = "'";
        for (const char character : std::string(path)) quoted += character == '\'' ? std::string("'\\''") : std::string(1, character);
        command = "DYLD_LIBRARY_PATH=" + quoted + "' " + command;
    }
#endif
    return std::system(command.c_str());
}

class Request final : public AgcDriver::IFlipRequest {
public:
    explicit Request(std::atomic<int>& ready) : ready(ready) {}
    void GpuReady(const std::shared_ptr<AgcDriver::FrameTiming>&) override { ++ready; }
    void Fail(std::exception_ptr error) noexcept override {
        if (!error) std::terminate();
    }

private:
    std::atomic<int>& ready;
};

class Output final : public AgcDriver::IVideoOutput {
public:
    std::shared_ptr<AgcDriver::IFlipRequest> Reserve(const AgcDriver::FlipInfo&) override { return std::make_shared<Request>(ready); }
    void Fail(std::exception_ptr error) noexcept override {
        if (!error) std::terminate();
    }
    std::atomic<int> ready = 0;
};

class HeldOutput final : public AgcDriver::IVideoOutput {
public:
    std::shared_ptr<AgcDriver::IFlipRequest> Reserve(const AgcDriver::FlipInfo&) override { return std::make_shared<Request>(ready); }
    void WaitForFlipRoom() override {
        std::unique_lock lock(mutex);
        ++waiting;
        changed.notify_all();
        changed.wait(lock, [&] { return room; });
    }
    void Fail(std::exception_ptr error) noexcept override {
        if (!error) std::terminate();
    }
    bool WaitUntilHeld() {
        std::unique_lock lock(mutex);
        return changed.wait_for(lock, std::chrono::seconds(10), [&] { return waiting != 0; });
    }
    void Open() {
        {
            std::lock_guard lock(mutex);
            room = true;
        }
        changed.notify_all();
    }
    std::atomic<int> ready = 0;

private:
    std::mutex mutex;
    std::condition_variable changed;
    int waiting = 0;
    bool room = false;
};

struct Layout {
    std::byte* base = nullptr;
    std::uint32_t* firstCommands = nullptr;
    std::uint32_t* secondCommands = nullptr;
    std::byte* source = nullptr;
    std::byte* firstTarget = nullptr;
    std::byte* secondTarget = nullptr;
    std::uint32_t* label = nullptr;
};

Layout allocate(std::size_t bytes = BlockBytes, std::size_t registrationBytes = 0, bool cpu = true) {
    auto* const block = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, 65536));
    check(block != nullptr, "cannot allocate guest memory");
    GuestArena::GuestArenaCommit_nid_postfix(block, bytes, 0x04, bytes);
#if defined(__linux__) || defined(__APPLE__)
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, bytes);
#endif
    {
        GuestAllocations::Mutation mutation;
        const auto piece = registrationBytes == 0 ? bytes : registrationBytes;
        check(piece != 0 && bytes % piece == 0, "invalid guest registration size");
        for (std::size_t offset = 0; offset < bytes; offset += piece) mutation.Add(block + offset, piece, cpu, cpu, true);
    }
    Layout layout;
    layout.base = block;
    layout.firstCommands = reinterpret_cast<std::uint32_t*>(block);
    layout.secondCommands = reinterpret_cast<std::uint32_t*>(block + CommandBytes);
    layout.source = block + 2 * CommandBytes;
    layout.firstTarget = layout.source + DataBytes;
    layout.secondTarget = layout.firstTarget + DataBytes;
    layout.label = reinterpret_cast<std::uint32_t*>(layout.secondTarget + DataBytes);
    return layout;
}

std::vector<std::byte> pattern(std::uint8_t seed) {
    std::vector<std::byte> bytes(DataBytes);
    for (std::size_t index = 0; index < bytes.size(); ++index) bytes[index] = static_cast<std::byte>((index * 31 + seed) & 0xff);
    return bytes;
}

std::uint32_t encodeCopy(std::uint32_t* words, std::size_t commandBytes, const std::byte* source, std::byte* target, std::uint32_t* label) {
    CommandBuffer buffer{words, words + commandBytes / sizeof(std::uint32_t), words, words + commandBytes / sizeof(std::uint32_t), nullptr, nullptr, 0};
    sceAgcDcbDmaData(&buffer, 0, DmaMemory, 0, at(target), DmaMemory, 0, at(source), DataBytes, 0, 1, 0);
    sceAgcDcbWriteData(&buffer, GraphicsMemory, 0, at(label), &Done, 1, 0, 1);
    return static_cast<std::uint32_t>(buffer.cursor_up - words);
}

void copy(std::uint32_t* words, std::size_t commandBytes, const std::byte* source, std::byte* target, std::uint32_t* label) {
    Packet packet{words, encodeCopy(words, commandBytes, source, target, label), 0, {}};
    check(sceAgcDriverSubmitDcb(&packet) == 0, "submission failed");
}

void copyFrame(std::uint32_t* words, const Layout& layout, std::byte* target) {
    copy(words, CommandBytes, layout.source, target, layout.label);
}

void flip() {
    AgcDriverSubmitFlip_nid_postfix(AgcDriver::FlipInfo{Handle, -1, 1, 0});
}

std::vector<std::byte> readFile(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    check(file.is_open(), "cannot open " + path.string());
    std::vector<char> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    std::vector<std::byte> result(bytes.size());
    std::memcpy(result.data(), bytes.data(), bytes.size());
    return result;
}

std::string pipelineCacheLines(const std::filesystem::path& log) {
    const auto bytes = readFile(log);
    const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    std::string lines;
    for (std::size_t start = 0; start < text.size();) {
        const auto end = std::min(text.find('\n', start), text.size());
        const auto line = text.substr(start, end - start);
        if (line.find("[pipeline-cache]") != std::string_view::npos) lines += "\n  " + std::string(line);
        start = end + 1;
    }
    return lines.empty() ? std::string("\n  no [pipeline-cache] line") : lines;
}

std::string pipelineCacheFiles() {
    std::string files;
    if (const char* directory = std::getenv("ANYPS5_SHADER_CACHE_DIR"); directory != nullptr && *directory != '\0') {
        std::error_code error;
        for (std::filesystem::recursive_directory_iterator entry(directory, error), end; !error && entry != end; entry.increment(error)) {
            if (!entry->path().filename().string().starts_with("vk-pipelines-")) continue;
            std::error_code sizeError;
            const auto bytes = entry->file_size(sizeError);
            files += "\n  " + entry->path().string() + (sizeError ? std::string(", size unknown") : ", " + std::to_string(bytes) + " bytes");
        }
    }
    return files.empty() ? std::string("\n  no vk-pipelines file") : files;
}

bool equal(const std::byte* bytes, const std::vector<std::byte>& expected) {
    return std::memcmp(bytes, expected.data(), expected.size()) == 0;
}

void testCaptureAndReplay(const std::filesystem::path& tool, bool pipelines) {
    const char* directory = std::getenv("APS5_FRAME_CAPTURE");
    check(directory != nullptr && *directory != '\0', "APS5_FRAME_CAPTURE is not set");
    const std::filesystem::path capture(directory);
    const auto layout = allocate();
    const auto first = pattern(3);
    const auto second = pattern(101);
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);
    AgcDriverUnregisterVideoOutput_nid_postfix(Handle, output);
    output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);

    flip();
    std::memcpy(layout.source, first.data(), first.size());
    copyFrame(layout.firstCommands, layout, layout.firstTarget);
    flip();
    AgcDriverWaitIdle_nid_postfix();
    AgcDriverUnregisterVideoOutput_nid_postfix(Handle, output);
    output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);
    const auto late = allocate();
    std::memcpy(late.source, second.data(), second.size());
    copyFrame(late.firstCommands, late, late.firstTarget);
    flip();
    AgcDriverWaitIdle_nid_postfix();
    check(equal(layout.firstTarget, first) && equal(late.firstTarget, second), "the driver did not run the copies while capturing");

    const FrameCaptureReader reader(capture);
    check(!reader.Truncated(), "the capture is truncated");
    check(reader.Header().find("\"frames\":2") != std::string::npos, "the capture header does not record two frames: " + reader.Header());
    std::size_t submits = 0, flips = 0, memory = 0, starts = 0, registrations = 0, unregistrations = 0;
    for (const auto& call : reader.Calls()) {
        submits += call.kind == FrameCallKind::Submit;
        flips += call.kind == FrameCallKind::Flip;
        memory += call.kind == FrameCallKind::Memory;
        starts += call.kind == FrameCallKind::FrameStart;
        registrations += call.kind == FrameCallKind::RegisterVideoOutput;
        unregistrations += call.kind == FrameCallKind::UnregisterVideoOutput;
    }
    check(starts == 1 && submits == 2 && flips == 2, "the capture holds " + std::to_string(submits) + " submits and " + std::to_string(flips) + " flips after " + std::to_string(starts) + " frame starts");
    check(memory >= 2, "the CPU writes before each copy were not recorded as memory deltas");
    check(registrations == 3 && unregistrations == 2, "video output close and reopen was not recorded before and during capture");
    const auto recorded = [&](const std::byte* base) {
        return std::any_of(reader.Chunks().begin(), reader.Chunks().end(), [&](const auto& chunk) {
            return chunk.kind == FrameMemoryKind::Range && chunk.address <= at(base) && at(base) + BlockBytes <= chunk.address + chunk.bytes;
        });
    };
    check(recorded(layout.base), "the guest block is not in the snapshot ranges");
    check(recorded(late.base), "the block committed during the capture is not in its ranges");
    check(reader.Header().find("\"late_ranges\":1") != std::string::npos, "the capture header does not count one range committed during the capture: " + reader.Header());

    const auto firstDump = capture / "first dump.bin";
    const auto secondDump = capture / "second dump.bin";
    const auto replay = [&](const std::string& options, const std::filesystem::path& output) {
        std::filesystem::remove(firstDump);
        std::filesystem::remove(secondDump);
        auto command = "\"" + tool.string() + "\" \"" + capture.string() + "\" --strict " + options + " --dump " + std::to_string(at(layout.firstTarget)) + ":" + std::to_string(DataBytes) + ":\"" +
                       firstDump.string() + "\" --dump " + std::to_string(at(late.firstTarget)) + ":" + std::to_string(DataBytes) + ":\"" + secondDump.string() + "\" > \"" + output.string() + "\" 2> \"" + output.string() + ".log\"";
        const auto code = runTool(command);
        check(code == 0, "agc_frame_replay " + options + " exited with " + std::to_string(code));
        check(readFile(firstDump) == first, "the replay " + options + " did not reproduce the first copy");
        check(readFile(secondDump) == second, "the replay " + options + " did not reproduce the second copy");
        const auto json = readFile(output);
        return std::string(reinterpret_cast<const char*>(json.data()), json.size());
    };
    const auto single = replay("", capture / "replay output.json");
    check(single.find(",\"draws\":0,\"dispatches\":0,\"gpu_busy_ms\":null,\"timed_batches\":0}") != std::string::npos, "the replay without --gpu-time did not report the pass's work without a GPU time: " + single);
    if (pipelines) {
        check(std::getenv("APS5_HEADLESS_PIPELINE_CACHE") != nullptr, "the pipeline cache switch was not inherited");
        const auto seedLog = readFile(capture / "replay output.json.log");
        const std::string seeded(reinterpret_cast<const char*>(seedLog.data()), seedLog.size());
        if (const auto refused = seeded.find("[pipeline-cache] not saving to "); refused != std::string::npos) throw Inconclusive("the device does not return a pipeline cache that a later run can load: " + seeded.substr(refused, seeded.find_first_of("\r\n", refused) - refused));
        const auto warm = capture / "warm output.json";
        replay("", warm);
        const auto warmLog = readFile(warm.string() + ".log");
        const std::string warmed(reinterpret_cast<const char*>(warmLog.data()), warmLog.size());
        if (warmed.find("no Vulkan header") != std::string::npos) throw Inconclusive("the device saved a pipeline cache without a Vulkan header: " + pipelineCacheLines(warm.string() + ".log"));
        check(warmed.find("[pipeline-cache] loaded ") != std::string::npos, "the warm replay did not load the seeded pipeline cache; the first replay logged:" + pipelineCacheLines(capture / "replay output.json.log") + "\nthe warm replay logged:" + pipelineCacheLines(warm.string() + ".log") + "\npipeline cache files:" + pipelineCacheFiles());
        const auto cold = capture / "cold output.json";
        replay("--cold-pipelines", cold);
        const auto coldLog = readFile(cold.string() + ".log");
        check(std::string(reinterpret_cast<const char*>(coldLog.data()), coldLog.size()).find("[pipeline-cache] loaded ") == std::string::npos, "--cold-pipelines loaded a cache with APS5_HEADLESS_PIPELINE_CACHE inherited; the cold replay logged:" + pipelineCacheLines(cold.string() + ".log"));
        return;
    }
    const auto repeated = replay("--repeat 3 --verify-reset --gpu-time", capture / "repeat output.json");
    std::size_t passes = 0;
    for (auto found = repeated.find("\"frames\":2,\"p50\""); found != std::string::npos; found = repeated.find("\"frames\":2,\"p50\"", found + 1)) ++passes;
    check(passes == 3, "the repeated replay did not replay both frames in each of three passes: " + repeated);
    std::size_t timed = 0;
    for (auto found = repeated.find(",\"draws\":0,\"dispatches\":0,\"gpu_busy_ms\":"); found != std::string::npos; found = repeated.find(",\"draws\":0,\"dispatches\":0,\"gpu_busy_ms\":", found + 1)) ++timed;
    check(timed == 3 && repeated.find("\"gpu_busy_ms\":null") == std::string::npos, "the replay with --gpu-time did not report a GPU time for each of its three passes: " + repeated);
}

void testSubpageRanges(const std::filesystem::path& tool) {
    const char* directory = std::getenv("APS5_FRAME_CAPTURE");
    check(directory != nullptr && *directory != '\0', "APS5_FRAME_CAPTURE is not set");
    const std::filesystem::path capture(directory);
    const auto layout = allocate();
    constexpr std::size_t LooseBytes = 65536;
    constexpr std::size_t First = 0x20;
    constexpr std::size_t Shared = 0x40;
    constexpr std::size_t Second = 0x1010;
    auto* const loose = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(LooseBytes, 65536));
    check(loose != nullptr, "cannot allocate the guest block of the sub-page ranges");
    GuestArena::GuestArenaCommit_nid_postfix(loose, LooseBytes, 0x04, LooseBytes);
#ifdef __linux__
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(loose, LooseBytes);
#endif
    loose[First] = std::byte{0x5a};
    std::memset(loose + Shared, 0x6e, 0x10);
    std::memset(loose + Second, 0x3c, 0x30);
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(loose + First, 1, true, true, false);
        mutation.Add(loose + Shared, 0x10, true, true, false);
        mutation.Add(loose + Second, 0x30, true, true, false);
    }
    const auto bytes = pattern(29);
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);
    flip();
    std::memcpy(layout.source, bytes.data(), bytes.size());
    copyFrame(layout.firstCommands, layout, layout.firstTarget);
    flip();
    copyFrame(layout.secondCommands, layout, layout.secondTarget);
    flip();
    AgcDriverWaitIdle_nid_postfix();
    check(equal(layout.firstTarget, bytes) && equal(layout.secondTarget, bytes), "the driver did not run the copies while capturing");

    const FrameCaptureReader reader(capture);
    check(!reader.Truncated(), "the capture is truncated");
    const auto recorded = [&](const std::byte* pointer, std::uint64_t size) {
        return std::any_of(reader.Chunks().begin(), reader.Chunks().end(), [&](const auto& chunk) {
            return chunk.kind == FrameMemoryKind::Range && chunk.address == at(pointer) && chunk.bytes == size;
        });
    };
    check(recorded(loose + First, 1) && recorded(loose + Shared, 0x10) && recorded(loose + Second, 0x30), "the sub-page registrations are not ranges of the capture");
    const auto targetDump = capture / "subpage target.bin";
    const auto firstDump = capture / "subpage first.bin";
    const auto secondDump = capture / "subpage second.bin";
    const auto sharedDump = capture / "subpage shared.bin";
    const auto result = capture / "subpage output.json";
    auto command = "\"" + tool.string() + "\" \"" + capture.string() + "\" --strict --dump " + std::to_string(at(layout.secondTarget)) + ":" + std::to_string(DataBytes) + ":\"" + targetDump.string() +
                   "\" --dump " + std::to_string(at(loose + First)) + ":1:\"" + firstDump.string() + "\" --dump " + std::to_string(at(loose + Shared)) + ":16:\"" + sharedDump.string() + "\" --dump " + std::to_string(at(loose + Second)) + ":48:\"" + secondDump.string() + "\" > \"" + result.string() +
                   "\" 2> \"" + result.string() + ".log\"";
    const auto code = runTool(command);
    check(code == 0, "agc_frame_replay of a capture with sub-page ranges exited with " + std::to_string(code));
    check(readFile(targetDump) == bytes, "the replay did not reproduce the copy");
    check(readFile(firstDump) == std::vector<std::byte>{std::byte{0x5a}}, "the replay did not restore the one-byte range");
    check(readFile(sharedDump) == std::vector<std::byte>(0x10, std::byte{0x6e}), "the replay did not restore the 16-byte range in the page of the one-byte range");
    check(readFile(secondDump) == std::vector<std::byte>(0x30, std::byte{0x3c}), "the replay did not restore the 48-byte range");
}


void testConcurrentCopies(const std::filesystem::path& tool) {
    constexpr std::size_t Copies = 64;
    constexpr std::size_t Frames = 8;
    constexpr std::size_t CopyCommandBytes = 1024;
    const char* directory = std::getenv("APS5_FRAME_CAPTURE");
    check(directory != nullptr && *directory != '\0', "APS5_FRAME_CAPTURE is not set");
    const std::filesystem::path capture(directory);
    const auto layout = allocate();
    const auto other = allocate();
    auto* const otherSource = other.base + 128 * 1024;
    auto* const targets = otherSource + DataBytes;
    auto* const otherLabel = reinterpret_cast<std::uint32_t*>(other.base + 512 * 1024);
    const auto copied = pattern(57);
    std::memcpy(otherSource, copied.data(), copied.size());
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);

    flip();
    std::thread copier([&] {
        for (std::size_t index = 0; index < Copies; ++index) {
            copy(reinterpret_cast<std::uint32_t*>(other.base + index * CopyCommandBytes), CopyCommandBytes, otherSource, targets + index * DataBytes, otherLabel);
        }
    });
    for (std::size_t frame = 0; frame + 1 < Frames; ++frame) {
        const auto bytes = pattern(static_cast<std::uint8_t>(frame));
        std::memcpy(layout.source, bytes.data(), bytes.size());
        copyFrame(layout.firstCommands, layout, layout.firstTarget);
        flip();
    }
    copier.join();
    flip();
    AgcDriverWaitIdle_nid_postfix();

    const FrameCaptureReader reader(capture);
    check(!reader.Truncated(), "the capture is truncated");
    std::uint64_t base = 0;
    std::size_t submits = 0, memory = 0;
    for (const auto& call : reader.Calls()) {
        if (call.kind == FrameCallKind::FrameStart) base = call.completed;
        if (call.kind == FrameCallKind::Memory) {
            ++memory;
            check(call.completed >= base + submits, "a memory delta was read with " + std::to_string(base + submits - call.completed) + " of the " + std::to_string(submits) + " submissions recorded before it unfinished");
        }
        submits += call.kind == FrameCallKind::Submit;
    }
    check(submits == Copies + Frames - 1, "the capture holds " + std::to_string(submits) + " submits, not " + std::to_string(Copies + Frames - 1));
    check(memory != 0, "the capture holds no memory deltas");

    const auto dump = capture / "targets.bin";
    auto command = "\"" + tool.string() + "\" \"" + capture.string() + "\" --strict --dump " + std::to_string(at(targets)) + ":" + std::to_string(Copies * DataBytes) + ":\"" + dump.string() + "\"";
    const auto code = runTool(command);
    check(code == 0, "agc_frame_replay exited with " + std::to_string(code));
    const auto replayed = readFile(dump);
    check(replayed.size() == Copies * DataBytes, "the replay dumped " + std::to_string(replayed.size()) + " bytes of the copy targets");
    for (std::size_t index = 0; index < Copies; ++index) {
        check(std::memcmp(replayed.data() + index * DataBytes, copied.data(), DataBytes) == 0, "the replay did not reproduce copy " + std::to_string(index) + " of the second thread");
    }
}

void testParkedRewindReplays(const std::filesystem::path& tool) {
    const char* directory = std::getenv("APS5_FRAME_CAPTURE");
    check(directory != nullptr && *directory != '\0', "APS5_FRAME_CAPTURE is not set");
    const std::filesystem::path capture(directory);
    const auto layout = allocate();
    const auto copied = pattern(77);
    std::memcpy(layout.source, copied.data(), copied.size());
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);

    flip();
    auto* const words = layout.firstCommands;
    const std::array<std::uint32_t, 6> commands{0xc0005900u, 0u, 0xc0023f00u, 0u, 0u, 1u << 20u};
    std::memcpy(words, commands.data(), sizeof(commands));
    Packet packet{words, static_cast<std::uint32_t>(commands.size()), 0, {}};
    check(sceAgcDriverSubmitDcb(&packet) == 0, "the REWIND submission failed");
    const auto parked = [&] {
        std::array<AgcDriver::AwaitedWait, 64> awaited{};
        const auto count = AgcDriverAwaitedWaits_nid_postfix(awaited.data(), awaited.size());
        return std::any_of(awaited.begin(), awaited.begin() + static_cast<std::ptrdiff_t>(count), [&](const auto& wait) { return wait.address == at(words + 1); });
    };
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!parked() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    check(parked(), "the queue did not park at the unreleased REWIND");
    const auto segment = encodeCopy(layout.secondCommands, CommandBytes, layout.source, layout.firstTarget, layout.label);
    words[3] = static_cast<std::uint32_t>(at(layout.secondCommands));
    words[4] = static_cast<std::uint32_t>(at(layout.secondCommands) >> 32u);
    words[5] = (1u << 20u) | segment;
    std::atomic_ref<std::uint32_t>(words[1]).store(AgcDriver::Pm4::RewindValid, std::memory_order_release);
    AgcDriverWaitIdle_nid_postfix();
    check(equal(layout.firstTarget, copied), "the driver did not run the copy chained from the released REWIND tail");
    flip();
    AgcDriverWaitIdle_nid_postfix();

    const FrameCaptureReader reader(capture);
    check(!reader.Truncated(), "the capture is truncated");
    const auto submits = std::count_if(reader.Calls().begin(), reader.Calls().end(), [&](const auto& call) { return call.kind == FrameCallKind::Submit && call.address == at(words); });
    check(submits == 1, "the capture does not hold the REWIND submission once");

    const auto dump = capture / "rewind.bin";
    auto command = "\"" + tool.string() + "\" \"" + capture.string() + "\" --strict --dump " + std::to_string(at(layout.firstTarget)) + ":" + std::to_string(DataBytes) + ":\"" + dump.string() + "\"";
    const auto code = runTool(command);
    check(code == 0, "agc_frame_replay exited with " + std::to_string(code));
    check(readFile(dump) == copied, "the replay did not run the copy chained from the released REWIND tail");
}

std::uint32_t encodeWrite(std::uint32_t* words, std::byte* target, std::uint32_t value) {
    CommandBuffer buffer{words, words + CommandBytes / sizeof(std::uint32_t), words, words + CommandBytes / sizeof(std::uint32_t), nullptr, nullptr, 0};
    sceAgcDcbWriteData(&buffer, GraphicsMemory, 0, at(target), &value, 1, 0, 1);
    return static_cast<std::uint32_t>(buffer.cursor_up - words);
}

void testRewindTargetReuse(const std::filesystem::path& tool) {
    constexpr std::uint32_t First = 0x1234abcdu;
    constexpr std::uint32_t Second = 0x5678ef01u;
    const char* directory = std::getenv("APS5_FRAME_CAPTURE");
    check(directory != nullptr && *directory != '\0', "APS5_FRAME_CAPTURE is not set");
    const std::filesystem::path capture(directory);
    const auto layout = allocate();
    const auto copied = pattern(91);
    std::memcpy(layout.source, copied.data(), copied.size());
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);

    flip();
    auto* const words = layout.firstCommands;
    const std::array<std::uint32_t, 6> commands{0xc0005900u, 0u, 0xc0023f00u, 0u, 0u, 1u << 20u};
    std::memcpy(words, commands.data(), sizeof(commands));
    Packet packet{words, static_cast<std::uint32_t>(commands.size()), 0, {}};
    check(sceAgcDriverSubmitDcb(&packet) == 0, "the REWIND submission failed");
    const auto parked = [&] {
        std::array<AgcDriver::AwaitedWait, 64> awaited{};
        const auto count = AgcDriverAwaitedWaits_nid_postfix(awaited.data(), awaited.size());
        return std::any_of(awaited.begin(), awaited.begin() + static_cast<std::ptrdiff_t>(count), [&](const auto& wait) { return wait.address == at(words + 1); });
    };
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!parked() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    check(parked(), "the queue did not park at the unreleased REWIND");
    auto* const target = layout.secondCommands;
    const auto segment = encodeWrite(target, layout.firstTarget, First);
    words[3] = static_cast<std::uint32_t>(at(target));
    words[4] = static_cast<std::uint32_t>(at(target) >> 32u);
    words[5] = (1u << 20u) | segment;
    std::atomic_ref<std::uint32_t>(words[1]).store(AgcDriver::Pm4::RewindValid, std::memory_order_release);
    AgcDriverWaitIdle_nid_postfix();
    flip();
    check(encodeWrite(target, layout.secondTarget, Second) == segment, "the reused target does not have the length of the tail it replaces");
    copyFrame(layout.secondCommands + CommandBytes / sizeof(std::uint32_t) / 2, layout, layout.base + BlockBytes / 2);
    flip();
    AgcDriverWaitIdle_nid_postfix();
    std::uint32_t first = 0, second = 0;
    std::memcpy(&first, layout.firstTarget, sizeof(first));
    std::memcpy(&second, layout.secondTarget, sizeof(second));
    check(first == First && second == 0, "the driver did not run the tail before its target was reused");

    const FrameCaptureReader reader(capture);
    check(!reader.Truncated(), "the capture is truncated");
    const auto firstDump = capture / "first.bin";
    const auto secondDump = capture / "second.bin";
    const auto command = "\"" + tool.string() + "\" \"" + capture.string() + "\" --strict --no-pace --repeat 5 --dump " + std::to_string(at(layout.firstTarget)) + ":4:\"" + firstDump.string() + "\" --dump " +
                   std::to_string(at(layout.secondTarget)) + ":4:\"" + secondDump.string() + "\"";
    const auto code = runTool(command);
    check(code == 0, "agc_frame_replay exited with " + std::to_string(code));
    const auto replayedFirst = readFile(firstDump);
    const auto replayedSecond = readFile(secondDump);
    check(replayedFirst.size() == 4 && replayedSecond.size() == 4, "the replay did not dump both targets");
    std::memcpy(&first, replayedFirst.data(), sizeof(first));
    std::memcpy(&second, replayedSecond.data(), sizeof(second));
    check(first == First, "the replay did not run the REWIND tail as captured");
    check(second == 0, "the replay ran the REWIND tail from the bytes of a later delta");
}

constexpr std::uint32_t RewindHeader = 0xc0005900u;
constexpr std::size_t PageWords = 1024;

class RewindCapture {
public:
    explicit RewindCapture(const std::filesystem::path& directory) : directory(directory), writer(directory), words(BlockBytes / sizeof(std::uint32_t)) {}

    std::uint64_t address(std::size_t index) const {
        return at(layout.base) + index * sizeof(std::uint32_t);
    }

    void place(std::size_t index, std::span<const std::uint32_t> values) {
        std::copy(values.begin(), values.end(), words.begin() + static_cast<std::ptrdiff_t>(index));
    }

    std::vector<std::uint32_t> writeData(std::size_t label, std::uint32_t value) const {
        std::array<std::uint32_t, 16> encoded{};
        CommandBuffer buffer{encoded.data(), encoded.data() + encoded.size(), encoded.data(), encoded.data() + encoded.size(), nullptr, nullptr, 0};
        sceAgcDcbWriteData(&buffer, GraphicsMemory, 0, address(label), &value, 1, 0, 1);
        return {encoded.data(), buffer.cursor_up};
    }

    std::vector<std::uint32_t> chain(std::size_t target, std::size_t count) const {
        return {0xc0023f00u, static_cast<std::uint32_t>(address(target)), static_cast<std::uint32_t>(address(target) >> 32u), (1u << 20u) | static_cast<std::uint32_t>(count)};
    }

    void start() {
        writer.WriteRange(at(layout.base), BlockBytes, AgcDriver::FrameRangeKind::Watched, 0x04, AgcDriver::FrameRangeAccess::Readable | AgcDriver::FrameRangeAccess::Writable | AgcDriver::FrameRangeAccess::Gpu);
        writer.WriteSnapshot(at(layout.base), std::as_bytes(std::span(words)));
        AgcDriver::FrameCall call;
        call.kind = FrameCallKind::FrameStart;
        call.ordinal = ++ordinal;
        writer.WriteCall(call);
    }

    void submit(std::size_t index, std::size_t count) {
        AgcDriver::FrameCall call;
        call.kind = FrameCallKind::Submit;
        call.ordinal = ++ordinal;
        call.thread = 1;
        call.address = address(index);
        call.size = count;
        call.accepted = submitted;
        call.completed = submitted;
        ++submitted;
        writer.WriteCall(call);
    }

    void delta(std::uint64_t inFlight, std::initializer_list<std::pair<std::size_t, std::size_t>> pages, std::initializer_list<std::size_t> parked) {
        ++group;
        for (const auto& [first, last] : pages) writer.WriteDelta(group, submitted - inFlight, address(first * PageWords), std::as_bytes(std::span(words).subspan(first * PageWords, (last - first) * PageWords)));
        AgcDriver::FrameCall call;
        call.kind = FrameCallKind::Memory;
        call.ordinal = ++ordinal;
        call.thread = 1;
        call.accepted = submitted;
        call.completed = submitted - inFlight;
        std::vector<std::uint64_t> addresses;
        for (const auto index : parked) addresses.push_back(address(index));
        std::sort(addresses.begin(), addresses.end());
        call.values = {group, parked.size()};
        for (const auto parkedAt : addresses) call.values.insert(call.values.end(), {parkedAt, 0, 0, 0});
        writer.WriteCall(call);
    }

    std::uint32_t replay(const std::filesystem::path& tool, std::size_t label) {
        std::uintptr_t base = 0;
        std::size_t size = 0;
        GuestArena::GuestArenaRange_nid_postfix(&base, &size);
        writer.Finish("{\"arena_base\":" + std::to_string(base) + "}");
        const auto dump = directory / "label.bin";
        const auto log = directory / "replay.log";
        std::filesystem::remove(dump);
        auto command = "\"" + tool.string() + "\" \"" + directory.string() + "\" --strict --dump " + std::to_string(address(label)) + ":4:\"" + dump.string() + "\" > \"" + (directory / "replay.json").string() + "\" 2> \"" + log.string() + "\"";
        const auto code = runTool(command);
        const auto errors = readFile(log);
        check(code == 0, "agc_frame_replay of " + directory.filename().string() + " exited with " + std::to_string(code) + ": " + std::string(reinterpret_cast<const char*>(errors.data()), errors.size()));
        const auto bytes = readFile(dump);
        check(bytes.size() == sizeof(std::uint32_t), "the replay dumped " + std::to_string(bytes.size()) + " bytes of the label");
        std::uint32_t value = 0;
        std::memcpy(&value, bytes.data(), sizeof(value));
        return value;
    }

private:
    std::filesystem::path directory;
    Layout layout = allocate();
    AgcDriver::FrameCaptureWriter writer;
    std::vector<std::uint32_t> words;
    std::uint64_t ordinal = 0;
    std::uint64_t group = 0;
    std::uint64_t submitted = 0;
};

std::filesystem::path rewindCaptureDirectory() {
    const char* directory = std::getenv("APS5_FRAME_CAPTURE");
    check(directory != nullptr && *directory != '\0', "APS5_FRAME_CAPTURE is not set");
    return directory;
}

void testChainedRewindGates(const std::filesystem::path& tool) {
    RewindCapture capture(rewindCaptureDirectory());
    constexpr std::size_t Label = 3 * PageWords;
    constexpr std::size_t Segment = 2 * PageWords;
    capture.place(0, std::array{RewindHeader, 0u, 0u, 0u, 0u, 0u, 0u, 0u});
    capture.start();
    capture.submit(0, 8);
    const auto write = capture.writeData(Label, Done);
    capture.place(1, std::array{AgcDriver::Pm4::RewindValid, RewindHeader, AgcDriver::Pm4::RewindValid});
    capture.place(4, capture.chain(Segment, write.size()));
    capture.place(Segment, write);
    capture.delta(0, {{0, 1}, {2, 3}}, {});
    check(capture.replay(tool, Label) == Done, "the replay did not run the segment behind the second of two REWINDs released by one memory group");
}

void testRewindControlAtPageStart(const std::filesystem::path& tool) {
    RewindCapture capture(rewindCaptureDirectory());
    constexpr std::size_t Writes = 1000;
    constexpr std::size_t Control = 5 * PageWords;
    constexpr std::size_t Scratch = 7 * PageWords;
    constexpr std::size_t Label = 8 * PageWords;
    const auto busy = capture.writeData(Scratch, Done);
    const auto start = Control - 1 - Writes * busy.size();
    for (std::size_t index = 0; index < Writes; ++index) capture.place(start + index * busy.size(), busy);
    capture.place(Control - 1, std::array{RewindHeader});
    capture.start();
    const auto write = capture.writeData(Label, Done);
    capture.submit(start, Control + 1 + write.size() - start);
    capture.place(Control, std::array{AgcDriver::Pm4::RewindValid});
    capture.place(Control + 1, write);
    capture.delta(1, {{5, 6}}, {Control});
    check(capture.replay(tool, Label) == Done, "the replay did not run the tail of a REWIND whose control word starts a memory chunk");
}

void testZeroRewindControlRewritten(const std::filesystem::path& tool) {
    RewindCapture capture(rewindCaptureDirectory());
    constexpr std::size_t Label = 3 * PageWords;
    const auto write = capture.writeData(Label, Done);
    capture.place(0, std::array{RewindHeader, 0u});
    capture.start();
    capture.submit(0, 2 + write.size());
    capture.place(2, write);
    capture.delta(1, {{0, 1}}, {1});
    capture.place(1, std::array{AgcDriver::Pm4::RewindValid});
    capture.delta(0, {{0, 1}}, {});
    check(capture.replay(tool, Label) == Done, "the replay did not run the tail of a REWIND whose block was rewritten while its control stayed zero");
}

void testZeroRewindControlRestoredAtPark(const std::filesystem::path& tool) {
    RewindCapture capture(rewindCaptureDirectory());
    constexpr std::size_t First = 1;
    constexpr std::size_t Second = 3;
    constexpr std::size_t Label = 3 * PageWords;
    const auto write = capture.writeData(Label, Done);
    capture.place(0, std::array{RewindHeader, 0u, RewindHeader, 0u});
    capture.place(Second + 1, write);
    capture.start();
    capture.submit(0, Second + 1 + write.size());
    capture.place(First, std::array{AgcDriver::Pm4::RewindValid});
    capture.delta(1, {{0, 1}}, {Second});
    capture.place(Second, std::array{AgcDriver::Pm4::RewindValid});
    capture.delta(0, {{0, 1}}, {});
    check(capture.replay(tool, Label) == Done, "the replay did not run the tail of a REWIND whose zero control was restored again once the queue parked on it");
    const auto json = readFile(rewindCaptureDirectory() / "replay.json");
    const std::string line(reinterpret_cast<const char*>(json.data()), json.size());
    constexpr std::string_view Field = "\"park_restores\":";
    const auto field = line.find(Field);
    check(field != std::string::npos, "the replay JSON has no park_restores");
    check(std::strtoull(line.c_str() + field + Field.size(), nullptr, 10) != 0, "the replay did not restore the memory group again once the queue parked on the zero REWIND control");
}

void testRewindControlsKeptAnywhere(const std::filesystem::path& tool) {
    RewindCapture capture(rewindCaptureDirectory());
    constexpr std::size_t Last = 4 * PageWords - 1;
    capture.start();
    std::vector<std::uint32_t> image(4 * PageWords);
    for (const auto header : {std::size_t{0}, std::size_t{14}, std::size_t{15}, std::size_t{100}, std::size_t{101}, PageWords - 2, PageWords - 1, 3 * PageWords - 1, Last - 1}) image[header] = RewindHeader;
    image[40] = 0xc0ff5902u;
    std::size_t decoy = 200;
    for (const auto word : {0x00590000u, 0x80005900u, 0xc0005a00u, 0x0000c059u, 0x59c00000u}) image[decoy += 2] = word;
    for (std::size_t index = 1; index < image.size(); ++index) {
        if (image[index] == 0 && image[index - 1] != 0) image[index] = AgcDriver::Pm4::RewindValid | static_cast<std::uint32_t>(index);
    }
    capture.place(0, image);
    std::size_t expected = 0;
    for (const auto& [first, last] : {std::pair{std::size_t{0}, PageWords}, std::pair{2 * PageWords, 4 * PageWords}}) {
        ++expected;
        for (auto index = first + 1; index < last; ++index) expected += (image[index - 1] >> 30u) == 3u && ((image[index - 1] >> 8u) & 0xffu) == 0x59u;
    }
    capture.delta(0, {{0, 1}, {2, 4}}, {});
    const auto control = capture.replay(tool, Last);
    check(control == image[Last], "the replay left " + std::to_string(control) + " in the REWIND control that ends a memory chunk");
    const auto json = readFile(rewindCaptureDirectory() / "replay.json");
    const std::string line(reinterpret_cast<const char*>(json.data()), json.size());
    constexpr std::string_view Field = "\"kept_words\":";
    const auto field = line.find(Field);
    check(field != std::string::npos, "the replay JSON has no kept_words");
    const auto kept = std::strtoull(line.c_str() + field + Field.size(), nullptr, 10);
    check(kept == expected, "the replay stored " + std::to_string(kept) + " control words after their memory group, expected " + std::to_string(expected));
}

void testEarlyReleaseRestoredInOrder(const std::filesystem::path& tool) {
    RewindCapture capture(rewindCaptureDirectory());
    constexpr std::size_t Label = 3 * PageWords;
    constexpr std::uint32_t Reset = 2;
    const auto write = capture.writeData(Label, Done);
    capture.place(0, std::array{RewindHeader, 0u});
    capture.start();
    capture.submit(0, 2 + write.size());
    capture.place(1, std::array{AgcDriver::Pm4::RewindValid});
    capture.place(2, write);
    capture.place(Label, std::array{Reset});
    capture.delta(0, {{0, 1}, {3, 4}}, {});
    const auto label = capture.replay(tool, Label);
    check(label == Reset, "the replay left " + std::to_string(label) + " in a label that the group released early holds as " + std::to_string(Reset) + " after the tail wrote " + std::to_string(Done));
}

void testReservationError(const std::filesystem::path& tool) {
    const char* directory = std::getenv("APS5_FRAME_CAPTURE");
    check(directory != nullptr && *directory != '\0', "APS5_FRAME_CAPTURE is not set");
    const std::filesystem::path capture(directory);
    std::uintptr_t base = 0;
    std::size_t size = 0;
    GuestArena::GuestArenaRange_nid_postfix(&base, &size);
    AgcDriver::FrameCaptureWriter writer(capture);
    AgcDriver::FrameCall output;
    output.kind = FrameCallKind::RegisterVideoOutput;
    output.values = {Handle};
    writer.WriteCall(output);
    AgcDriver::FrameCall reservation;
    reservation.kind = FrameCallKind::ReserveEopFlip;
    reservation.values = {Handle, static_cast<std::uint64_t>(-1), 1, 0, AgcDriver::EopFlipTokenBase};
    writer.WriteCall(reservation);
    AgcDriver::FrameCall start;
    start.kind = FrameCallKind::FrameStart;
    writer.WriteCall(start);
    output.kind = FrameCallKind::UnregisterVideoOutput;
    writer.WriteCall(output);
    output.kind = FrameCallKind::RegisterVideoOutput;
    writer.WriteCall(output);
    reservation.values[3] = 1;
    writer.WriteCall(reservation);
    writer.Finish("{\"arena_base\":" + std::to_string(base) + "}");
    const auto result = capture / "reservation error.json";
    const auto log = capture / "reservation error.log";
    auto command = "\"" + tool.string() + "\" \"" + capture.string() + "\" --repeat 2 --strict > \"" + result.string() + "\" 2> \"" + log.string() + "\"";
    check(runTool(command) != 0, "the replay accepted an incompatible reservation on the second pass");
    const auto errors = readFile(log);
    check(std::string(reinterpret_cast<const char*>(errors.data()), errors.size()).find("EOP flip token is reserved for a different flip") != std::string::npos, "the repeated replay did not report the incompatible reservation");
    const auto report = readFile(result);
    check(std::string(reinterpret_cast<const char*>(report.data()), report.size()).find("\"p50\"") == std::string::npos, "a failed repeated reservation produced a successful replay report");
}

void testResumedWithoutStart(const std::filesystem::path& tool) {
    const char* directory = std::getenv("APS5_FRAME_CAPTURE");
    check(directory != nullptr && *directory != '\0', "APS5_FRAME_CAPTURE is not set");
    const std::filesystem::path capture(directory);
    std::uintptr_t base = 0;
    std::size_t size = 0;
    GuestArena::GuestArenaRange_nid_postfix(&base, &size);
    AgcDriver::FrameCaptureWriter writer(capture);
    AgcDriver::FrameCall resumed;
    resumed.kind = FrameCallKind::Submit;
    resumed.address = base;
    resumed.size = 2;
    writer.WriteCall(resumed);
    AgcDriver::FrameCall end;
    end.kind = FrameCallKind::End;
    writer.WriteCall(end);
    writer.Finish("{\"arena_base\":" + std::to_string(base) + ",\"gpu_write_access\":1}");
    const auto result = capture / "resumed without start.json";
    const auto log = capture / "resumed without start.log";
    auto command = "\"" + tool.string() + "\" \"" + capture.string() + "\" --strict > \"" + result.string() + "\" 2> \"" + log.string() + "\"";
    check(runTool(command) != 0, "the replay accepted a capture with a submission but no FrameStart");
    const auto errors = readFile(log);
    check(std::string(reinterpret_cast<const char*>(errors.data()), errors.size()).find("the capture has submissions but no FrameStart") != std::string::npos, "the replay did not name the missing FrameStart of a capture with a submission");
}

constexpr std::uint32_t DepthWidth = 128;
constexpr std::uint32_t DepthHeight = 64;
constexpr std::uint32_t DepthSamplesLog2 = 2;
constexpr std::size_t HtileOffset = 64u * 1024u;
constexpr std::size_t PageBytes = 4096;
constexpr std::size_t PlaneBytes = static_cast<std::size_t>(DepthWidth) * DepthHeight * (1u << DepthSamplesLog2) * sizeof(float);
constexpr std::size_t CopyTexels = DepthWidth * DepthHeight;
constexpr std::size_t CopyCount = 5;
constexpr std::size_t CopyBytes = CopyCount * CopyTexels * sizeof(float);
constexpr std::uint32_t StandardLocations4x = 0x622ae6aeu;
constexpr float DrawnDepth = 0.25f;
constexpr float ClearedDepth = 0.0f;
constexpr float Untouched = -1.0f;
constexpr std::array<std::uint32_t, 16> DepthVertexCode{
    0x7e000d05u, 0x080200f4u, 0x10020300u, 0x100202f4u, 0x060202f3u, 0x060400f3u, 0x10040500u, 0x060404f3u,
    0x7e060280u, 0x7e0802f2u, 0xf80008cfu, 0x04030201u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u,
};
constexpr std::array<std::uint32_t, 4> DepthPixelCode{0x7e0e02f2u, 0xf800180fu, 0x07070707u, 0xbf810000u};

struct ShaderHeader {
    Shader shader{};
    ShaderUserData userData{};
    std::array<ShaderRegister, 4> registers{};
};

const std::uint32_t* registerShader(std::byte* memory, std::span<const std::uint32_t> code, std::uint8_t type) {
    auto* const words = reinterpret_cast<std::uint32_t*>(memory);
    std::copy(code.begin(), code.end(), words);
    auto* const header = new (memory + 256) ShaderHeader{};
    header->shader.file_header = 0x34333231u;
    header->shader.version = 0x18u;
    header->shader.header_size = sizeof(ShaderHeader);
    header->shader.shader_size = static_cast<std::uint32_t>(code.size_bytes());
    header->shader.code = words;
    header->shader.type = type;
    header->shader.user_data = &header->userData;
    if (type == 1) {
        header->registers = {{{0x008, static_cast<std::uint32_t>(at(words) >> 8u)}, {0x009, static_cast<std::uint32_t>(at(words) >> 40u)}, {0x00b, 0}, {0x00a, 0}}};
        header->shader.sh_registers = header->registers.data();
        header->shader.num_sh_registers = static_cast<std::uint8_t>(header->registers.size());
    }
    AgcDriverRegisterShader_nid_postfix(&header->shader);
    return words;
}

void appendRegister(std::vector<std::uint32_t>& commands, std::uint32_t opcode, std::uint32_t offset, std::uint32_t value) {
    commands.insert(commands.end(), {0xc0010000u | (opcode << 8u), offset, value});
}

void appendDepthDraw(std::vector<std::uint32_t>& commands, const std::uint32_t* vertex, const std::uint32_t* pixel, const float* color, std::uint64_t depth, std::uint64_t htile, bool depthCopy, std::uint32_t copySample = 0, std::uint32_t samplesLog2 = DepthSamplesLog2, std::span<const std::pair<std::uint32_t, std::uint32_t>> changed = {}) {
    const auto colorAddress = at(color);
    const bool multisampled = samplesLog2 != 0u;
    const auto locations = depthCopy || !multisampled ? 0u : StandardLocations4x;
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> context{
        {0x2d5, 0x2000},
        {0x1b3, 0x2}, {0x1b4, 0x2}, {0x1b6, 0}, {0x207, 0}, {0x200, depthCopy ? 0u : 0x76u}, {0x203, 0},
        {0x2dc, 0xaa00}, {0x2f8, depthCopy || !multisampled ? 0u : 0x0020c002u}, {0x293, 0},
        {0x80, 0}, {0x8d, 0}, {0x83, 0xffff}, {0x8c, 0xa},
        {0x2f9, 0x2d}, {0x313, 0x6000}, {0x30e, 0xffffffff}, {0x30f, 0xffffffff},
        {0x206, 0x43f}, {0x204, 0x80000}, {0x205, 0x240},
        {0x8e, depthCopy ? 1u : 0u}, {0x8f, 0xf}, {0x202, 0xcc0010},
        {0x1c4, 0}, {0x1c5, 1}, {0x1c3, 4}, {0x31c, 0x8710},
        {0x31b, 0}, {0x31d, 0}, {0x3b0, ((DepthWidth - 1u) << 14u) | (DepthHeight - 1u)},
        {0x3b8, 0x9000000}, {0x1e0, 0},
        {0xc, 0}, {0xd, (DepthHeight << 16u) | DepthWidth},
        {0x81, 0x80000000}, {0x82, (DepthHeight << 16u) | DepthWidth},
        {0x90, 0x80000000}, {0x91, (DepthHeight << 16u) | DepthWidth},
        {0x94, 0x80000000}, {0x95, (DepthHeight << 16u) | DepthWidth},
        {0x10f, std::bit_cast<std::uint32_t>(DepthWidth / 2.0f)}, {0x110, std::bit_cast<std::uint32_t>(DepthWidth / 2.0f)},
        {0x111, std::bit_cast<std::uint32_t>(-(DepthHeight / 2.0f))}, {0x112, std::bit_cast<std::uint32_t>(DepthHeight / 2.0f)},
        {0x113, std::bit_cast<std::uint32_t>(1.0f)}, {0x114, std::bit_cast<std::uint32_t>(DrawnDepth)},
        {0xb4, 0}, {0xb5, std::bit_cast<std::uint32_t>(1.0f)},
        {0x2fe, locations}, {0x302, locations}, {0x306, locations}, {0x30a, locations},
        {0x318, static_cast<std::uint32_t>(colorAddress >> 8u)}, {0x390, static_cast<std::uint32_t>(colorAddress >> 40u)}, {0x292, depthCopy ? 2u : 3u},
        {0x000, depthCopy ? (copySample == 0 ? 0x84u : 4u | (copySample << 8u)) : 0u}, {0x002, 0}, {0x007, ((DepthHeight - 1u) << 16u) | (DepthWidth - 1u)},
        {0x008, 0}, {0x009, std::bit_cast<std::uint32_t>(1.0f)}, {0x00a, 0}, {0x00b, 0},
        {0x010, 3u | (samplesLog2 << 2u) | (24u << 4u) | (1u << 20u) | (1u << 29u)}, {0x011, 1u << 29u}, {0x2af, 1u << 18u},
        {0x012, static_cast<std::uint32_t>(depth >> 8u)}, {0x014, static_cast<std::uint32_t>(depth >> 8u)},
        {0x01a, static_cast<std::uint32_t>(depth >> 40u)}, {0x01c, static_cast<std::uint32_t>(depth >> 40u)},
        {0x005, static_cast<std::uint32_t>(htile >> 8u)}, {0x01e, static_cast<std::uint32_t>(htile >> 40u)},
    };
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> shader{
        {0xc8, static_cast<std::uint32_t>(at(vertex) >> 8u)}, {0xc9, static_cast<std::uint32_t>(at(vertex) >> 40u)}, {0x8b, 1u << 1u}, {0x8c, 0},
        {0x008, static_cast<std::uint32_t>(at(pixel) >> 8u)}, {0x009, static_cast<std::uint32_t>(at(pixel) >> 40u)}, {0x00a, 0}, {0x00b, 0},
    };
    appendRegister(commands, 0x79, 0x242, 4);
    for (const auto& [offset, value] : context) appendRegister(commands, 0x69, offset, value);
    for (const auto& [offset, value] : changed) appendRegister(commands, 0x69, offset, value);
    for (const auto& [offset, value] : shader) appendRegister(commands, 0x76, offset, value);
    commands.insert(commands.end(), {0xc0012d00u, 3u, 2u});
}

std::vector<std::byte> snapshotOf(const FrameCaptureReader& reader, std::uint64_t address, std::size_t bytes) {
    std::vector<std::byte> result(bytes);
    for (const auto& chunk : reader.Chunks()) {
        if (chunk.kind != FrameMemoryKind::Snapshot || chunk.address + chunk.bytes <= address || address + bytes <= chunk.address) continue;
        const auto piece = reader.Read(chunk);
        const auto begin = std::max(chunk.address, address);
        const auto end = std::min(chunk.address + chunk.bytes, address + bytes);
        std::memcpy(result.data() + (begin - address), piece.data() + (begin - chunk.address), static_cast<std::size_t>(end - begin));
    }
    return result;
}

std::vector<std::uint64_t> passValues(const std::string& report, const std::string& name) {
    std::vector<std::uint64_t> values;
    const auto key = "\"" + name + "\":";
    for (auto found = report.find(key); found != std::string::npos; found = report.find(key, found + 1)) values.push_back(std::strtoull(report.c_str() + found + key.size(), nullptr, 10));
    return values;
}

void testSingleSampleDepthPasses(const std::filesystem::path& tool) {
    const char* directory = std::getenv("APS5_FRAME_CAPTURE");
    check(directory != nullptr && *directory != '\0', "APS5_FRAME_CAPTURE is not set");
    const std::filesystem::path capture(directory);
    const auto layout = allocate();
    const auto planes = allocate();
    auto* const target = reinterpret_cast<float*>(layout.source);
    auto* const later = target + CopyTexels;
    constexpr std::size_t Copies = 2;
    constexpr std::size_t Bytes = Copies * CopyTexels * sizeof(float);
    std::fill(target, target + Copies * CopyTexels, Untouched);
    auto* const shaders = reinterpret_cast<std::byte*>(layout.secondCommands);
    const auto* const vertex = registerShader(shaders, DepthVertexCode, 2);
    const auto* const pixel = registerShader(shaders + 1024, DepthPixelCode, 1);
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);

    flip();
    std::vector<std::uint32_t> commands;
    appendDepthDraw(commands, vertex, pixel, target, at(planes.base), at(planes.base + HtileOffset), true, 0, 0);
    appendDepthDraw(commands, vertex, pixel, target, at(planes.base), at(planes.base + HtileOffset), false, 0, 0);
    appendDepthDraw(commands, vertex, pixel, later, at(planes.base), at(planes.base + HtileOffset), true, 0, 0);
    std::copy(commands.begin(), commands.end(), layout.firstCommands);
    Packet packet{layout.firstCommands, static_cast<std::uint32_t>(commands.size()), 0, {}};
    check(sceAgcDriverSubmitDcb(&packet) == 0, "the single-sample depth draw and its DB depth copies were not submitted");
    flip();
    AgcDriverWaitIdle_nid_postfix();
    AgcDriver::GuestMemory::FlushGpuWrites(at(target), Bytes);
    std::vector<std::byte> drawn(Bytes);
    std::memcpy(drawn.data(), target, Bytes);
    std::size_t cleared = 0;
    std::size_t covered = 0;
    for (std::size_t index = 0; index < CopyTexels; ++index) {
        check(target[index] == ClearedDepth || target[index] == Untouched, "the single-sample DB depth copy before the draw holds " + std::to_string(target[index]) + " at texel " + std::to_string(index));
        check(later[index] == DrawnDepth || later[index] == ClearedDepth || later[index] == Untouched, "the single-sample DB depth copy after the draw holds " + std::to_string(later[index]) + " at texel " + std::to_string(index));
        cleared += target[index] == ClearedDepth;
        covered += later[index] == DrawnDepth;
    }
    check(cleared != 0, "the single-sample DB depth copy before the draw did not read the cleared depth");
    check(covered != 0 && covered != CopyTexels, "the single-sample depth triangle covered " + std::to_string(covered) + " texels, expected an edge through the target");
    {
        std::exception_ptr failure;
        AgcDriverFlushGuestMemory_nid_no_patch(at(planes.base), BlockBytes, &failure);
        if (failure) std::rethrow_exception(failure);
        std::size_t owners = 1;
        AgcDriverResidentOwnersOver_nid_no_patch(at(planes.base), BlockBytes, true, &owners, &failure);
        if (failure) std::rethrow_exception(failure);
        check(owners == 0, "the reset flush left " + std::to_string(owners) + " GPU owners over the single-sample depth plane");
        const auto* const plane = reinterpret_cast<const float*>(planes.base);
        check(std::count(plane, plane + CopyTexels, DrawnDepth) != 0, "the reset flush did not store the drawn single-sample depth into guest memory");
    }
    AgcDriverShutdown_nid_postfix();

    const auto dump = capture / "single sample depth copy.bin";
    std::filesystem::remove(dump);
    const auto result = capture / "single sample depth.json";
    const auto log = capture / "single sample depth.log";
    auto command = "\"" + tool.string() + "\" \"" + capture.string() + "\" --strict --verify-reset --repeat 2 --dump " + std::to_string(at(target)) + ":" + std::to_string(Bytes) + ":\"" + dump.string() + "\" > \"" + result.string() + "\" 2> \"" + log.string() + "\"";
    setVariable("APS5_AB", "1:APS5_NO_SAMPLED_LOOKUP_MEMO");
    setVariable("APS5_AB_SETTLE", "0");
    const auto code = runTool(command);
    setVariable("APS5_AB_SETTLE", {});
    setVariable("APS5_AB", {});
    const auto errors = readFile(log);
    const std::string printed(reinterpret_cast<const char*>(errors.data()), errors.size());
    check(code == 0, "agc_frame_replay --repeat 2 of the single-sample depth frame exited with " + std::to_string(code) + ": " + printed);
    std::size_t place = 0;
    for (const std::string line : {" at present 1 ", "[frame-replay] pass 1 ran from ", " at present 2 ", "[frame-replay] pass 2 ran from "}) {
        place = printed.find(line, place);
        check(place != std::string::npos, "a repeated replay did not print \"" + line + "\" in its place between the A/B phases and the passes: " + printed);
    }
    const auto copies = readFile(dump);
    check(copies.size() == drawn.size(), "the replay dumped " + std::to_string(copies.size()) + " bytes of the single-sample DB depth copies");
    for (std::size_t index = 0; index < Copies * CopyTexels; ++index) {
        float expected = 0.0f;
        float found = 0.0f;
        std::memcpy(&expected, drawn.data() + index * sizeof(float), sizeof(float));
        std::memcpy(&found, copies.data() + index * sizeof(float), sizeof(float));
        check(std::memcmp(&expected, &found, sizeof(float)) == 0, "pass 2 left " + std::to_string(found) + " in single-sample DB depth copy " + std::to_string(index / CopyTexels) + " at texel " + std::to_string(index % CopyTexels) + ", captured " + std::to_string(expected));
    }
}

void testMultisampleDepth(const std::filesystem::path& tool, bool faultsOnly) {
    const char* directory = std::getenv("APS5_FRAME_CAPTURE");
    check(directory != nullptr && *directory != '\0', "APS5_FRAME_CAPTURE is not set");
    const std::filesystem::path capture(directory);
    const auto layout = allocate();
    check(GuestArena::GuestArenaAllocate_nid_postfix(BlockBytes, 65536) != nullptr, "cannot reserve the guest memory between the copy target and the depth planes");
    const auto planeLow = allocate();
    const auto planeHigh = allocate();
    check(planeHigh.base == planeLow.base + BlockBytes, "the two blocks holding the depth planes are not adjacent");
    auto* const planeBase = planeLow.base + BlockBytes - PlaneBytes / 2u;
    auto* const htileBase = planeHigh.base + HtileOffset;
    auto* const target = reinterpret_cast<float*>(layout.source);
    auto* const later = target + CopyTexels;
    std::fill(target, target + CopyCount * CopyTexels, Untouched);
    auto* const shaders = reinterpret_cast<std::byte*>(layout.secondCommands);
    const auto* const vertex = registerShader(shaders, DepthVertexCode, 2);
    const auto* const pixel = registerShader(shaders + 1024, DepthPixelCode, 1);
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);

    flip();
    std::vector<std::uint32_t> commands;
    appendDepthDraw(commands, vertex, pixel, target, at(planeBase), at(htileBase), true);
    appendDepthDraw(commands, vertex, pixel, target, at(planeBase), at(htileBase), false);
    appendDepthDraw(commands, vertex, pixel, later, at(planeBase), at(htileBase), true);
    for (std::uint32_t sample = 1; sample < 4; ++sample) appendDepthDraw(commands, vertex, pixel, later + sample * CopyTexels, at(planeBase), at(htileBase), true, sample);
    check(commands.size() * sizeof(std::uint32_t) <= CommandBytes, "the multisample depth commands do not fit their buffer");
    std::copy(commands.begin(), commands.end(), layout.firstCommands);
    Packet packet{layout.firstCommands, static_cast<std::uint32_t>(commands.size()), 0, {}};
    check(sceAgcDriverSubmitDcb(&packet) == 0, "the multisample depth draw and its DB depth copies were not submitted");
    flip();
    AgcDriverWaitIdle_nid_postfix();
    AgcDriver::GuestMemory::FlushGpuWrites(at(target), CopyBytes);
    AgcDriver::GuestMemory::FlushGpuWrites(at(planeLow.base), 2u * BlockBytes);
    std::vector<std::byte> drawn(CopyBytes);
    std::memcpy(drawn.data(), target, CopyBytes);
    std::size_t cleared = 0;
    std::size_t covered = 0;
    for (std::size_t index = 0; index < CopyTexels; ++index) {
        check(target[index] == ClearedDepth || target[index] == Untouched, "the DB depth copy before the draw holds " + std::to_string(target[index]) + " at texel " + std::to_string(index));
        check(later[index] == DrawnDepth || later[index] == ClearedDepth || later[index] == Untouched, "the DB depth copy after the draw holds " + std::to_string(later[index]) + " at texel " + std::to_string(index));
        cleared += target[index] == ClearedDepth;
        covered += later[index] == DrawnDepth;
    }
    check(cleared != 0, "the DB depth copy before the draw did not read the cleared depth");
    check(covered != 0 && covered != CopyTexels, "the multisample depth triangle covered " + std::to_string(covered) + " texels, expected an edge through the target");
    bool samplesDiffer = false;
    for (std::size_t copy = 2; copy < CopyCount; ++copy) {
        std::size_t drawnTexels = 0;
        for (std::size_t index = 0; index < CopyTexels; ++index) {
            const auto value = target[copy * CopyTexels + index];
            check(value == DrawnDepth || value == ClearedDepth || value == Untouched, "the DB depth copy of sample " + std::to_string(copy - 1) + " holds " + std::to_string(value) + " at texel " + std::to_string(index));
            drawnTexels += value == DrawnDepth;
            samplesDiffer |= value != later[index];
        }
        check(drawnTexels != 0, "the DB depth copy of sample " + std::to_string(copy - 1) + " holds no drawn depth");
    }
    check(samplesDiffer, "the DB depth copies of samples 1 to 3 equal the copy of sample 0 at every texel");
    const std::array<std::pair<const Layout*, std::vector<std::byte>>, 3> finals{{
        {&layout, std::vector<std::byte>(layout.base, layout.base + BlockBytes)},
        {&planeLow, std::vector<std::byte>(planeLow.base, planeLow.base + BlockBytes)},
        {&planeHigh, std::vector<std::byte>(planeHigh.base, planeHigh.base + BlockBytes)},
    }};
    std::vector<std::pair<std::uint64_t, std::uint64_t>> hostOnly;
    std::exception_ptr failure;
    AgcDriverGpuOwnedRanges_nid_no_patch(at(planeLow.base), 2u * BlockBytes, hostOnly, &failure);
    if (failure) std::rethrow_exception(failure);
    check(!hostOnly.empty(), "the multisample depth draw left no samples only on the host");
    check(sceAgcDriverSubmitDcb(&packet) == 0, "the multisample depth commands were not submitted again");
    struct Probe {
        bool contended = true;
        std::uint64_t accepted = 0;
        std::uint64_t completed = 1;
    } probe;
    AgcDriverGuestMemoryTransaction_nid_no_patch([](void* context) {
        auto& inside = *static_cast<Probe*>(context);
        AgcDriverSerialProgress_nid_postfix(&inside.accepted, &inside.completed);
        inside.contended = std::async(std::launch::async, [] {
            std::unique_lock lock(AgcDriver::GuestMemory::GpuMutex(), std::try_to_lock);
            return lock.owns_lock();
        }).get();
    }, &probe, &failure);
    if (failure) std::rethrow_exception(failure);
    check(probe.accepted == probe.completed, "the GPU had work in flight inside a guest memory transaction");
    check(!probe.contended, "another thread took the GPU lock inside a guest memory transaction");
    static Packet* late = nullptr;
    static int lateResult = -1;
    late = &packet;
    AgcDriverSetGuestMemoryTransactionHookForTest_nid_no_patch([] { lateResult = sceAgcDriverSubmitDcb(late); });
    AgcDriverGuestMemoryTransaction_nid_no_patch([](void*) {}, nullptr, &failure);
    AgcDriverSetGuestMemoryTransactionHookForTest_nid_no_patch(nullptr);
    check(lateResult == 0, "the submission made inside a guest memory transaction was not accepted");
    std::string rejection;
    try {
        if (failure) std::rethrow_exception(failure);
    } catch (const std::runtime_error& error) {
        rejection = error.what();
    }
    check(rejection.find("accepted during a guest memory transaction") != std::string::npos, "a guest memory transaction ended without failing although a submission was accepted inside it: " + rejection);
    AgcDriverWaitIdle_nid_postfix();
    failure = nullptr;
    {
        std::lock_guard held(AgcDriver::GuestMemory::GpuMutex());
        AgcDriverGuestMemoryTransaction_nid_no_patch([](void*) {}, nullptr, &failure);
    }
    rejection.clear();
    try {
        if (failure) std::rethrow_exception(failure);
    } catch (const std::runtime_error& error) {
        rejection = error.what();
    }
    check(rejection.find("with the GPU lock held") != std::string::npos, "a guest memory transaction entered with the GPU lock held did not fail: " + rejection);
    failure = nullptr;
    check(std::async(std::launch::async, [] {
        std::unique_lock lock(AgcDriver::GuestMemory::GpuMutex(), std::try_to_lock);
        return lock.owns_lock();
    }).get(), "a guest memory transaction kept the GPU lock after it ended");
    AgcDriverShutdown_nid_postfix();

    const FrameCaptureReader reader(capture);
    std::size_t expectedPages = 0;
    std::size_t heldPages = 0;
    std::size_t heldMatching = 0;
    for (const auto& [block, bytes] : finals) {
        const auto snapshot = snapshotOf(reader, at(block->base), BlockBytes);
        for (std::size_t offset = 0; offset < BlockBytes; offset += PageBytes) {
            const auto page = at(block->base) + offset;
            const bool held = std::any_of(hostOnly.begin(), hostOnly.end(), [&](const auto& range) { return range.first < page + PageBytes && page < range.first + range.second; });
            const bool differs = std::memcmp(bytes.data() + offset, snapshot.data() + offset, PageBytes) != 0;
            expectedPages += differs;
            heldPages += held;
            heldMatching += held && !differs;
        }
    }
    check(heldMatching != 0, "every page of the multisample depth owners differs from the snapshot, so an owner retired without a rewrite is not exercised");

    const auto dump = capture / "multisample depth copy.bin";
    const auto replay = [&](std::size_t passes) {
        std::filesystem::remove(dump);
        const auto result = capture / ("multisample depth " + std::to_string(passes) + ".json");
        const auto log = capture / ("multisample depth " + std::to_string(passes) + ".log");
        auto command = "\"" + tool.string() + "\" \"" + capture.string() + "\" --strict --verify-reset --repeat " + std::to_string(passes) + " --dump " + std::to_string(at(target)) + ":" + std::to_string(CopyBytes) + ":\"" + dump.string() + "\" > \"" + result.string() + "\" 2> \"" + log.string() + "\"";
        const auto code = runTool(command);
        const auto errors = readFile(log);
        check(code == 0, "agc_frame_replay --repeat " + std::to_string(passes) + " exited with " + std::to_string(code) + ": " + std::string(reinterpret_cast<const char*>(errors.data()), errors.size()));
        const auto copies = readFile(dump);
        check(copies.size() == drawn.size(), "the replay with " + std::to_string(passes) + " passes dumped " + std::to_string(copies.size()) + " bytes of the DB depth copies");
        for (std::size_t index = 0; index < CopyCount * CopyTexels; ++index) {
            float expected = 0.0f;
            float found = 0.0f;
            std::memcpy(&expected, drawn.data() + index * sizeof(float), sizeof(float));
            std::memcpy(&found, copies.data() + index * sizeof(float), sizeof(float));
            check(std::memcmp(&expected, &found, sizeof(float)) == 0, "the replay with " + std::to_string(passes) + " passes left " + std::to_string(found) + " in DB depth copy " + std::to_string(index / CopyTexels) + " at texel " + std::to_string(index % CopyTexels) + ", captured " + std::to_string(expected));
        }
        const auto json = readFile(result);
        const std::string report(reinterpret_cast<const char*>(json.data()), json.size());
        std::size_t replayed = 0;
        for (auto found = report.find("\"frames\":1,\"p50\""); found != std::string::npos; found = report.find("\"frames\":1,\"p50\"", found + 1)) ++replayed;
        check(replayed == passes, "the replay did not replay the frame in each of " + std::to_string(passes) + " passes: " + report);
        if (passes < 2) return;
        const auto rewritten = passValues(report, "rewritten_bytes");
        const auto captured = passValues(report, "range_bytes");
        check(rewritten.size() == passes && captured.size() == passes && rewritten[0] == 0, "the replay report lists " + std::to_string(rewritten.size()) + " passes with rewritten bytes: " + report);
        const auto workers = passValues(report, "reset_workers");
        const auto retiredDepth = passValues(report, "retired_depth_owners");
        check(workers.size() == passes && retiredDepth.size() == passes, "the replay report lists " + std::to_string(workers.size()) + " passes with reset workers: " + report);
        for (std::size_t pass = 1; pass < passes; ++pass) {
            check(std::thread::hardware_concurrency() < 2 || workers[pass] >= 2, "pass " + std::to_string(pass + 1) + " compared the captured ranges on " + std::to_string(workers[pass]) + " threads");
            check(rewritten[pass] == expectedPages * PageBytes, "pass " + std::to_string(pass + 1) + " rewrote " + std::to_string(rewritten[pass]) + " of " + std::to_string(captured[pass]) + " captured bytes, expected exactly the " + std::to_string(expectedPages) + " pages that differ from the snapshot (" + std::to_string(heldPages) + " pages hold GPU owners, " + std::to_string(heldMatching) + " of them unchanged)");
            check(retiredDepth[pass] != 0, "pass " + std::to_string(pass + 1) + " retired no native depth owner although the earlier pass left samples only on the GPU");
        }
    };
    if (faultsOnly) {
        for (const auto& [fault, expected] : {std::pair<std::string, std::string>{"owners", "survived the reset"}, {"omit", "survived the reset"}, {"bytes", "differs from the captured contents"}, {"remap", "mapped or unmapped during the reset"}}) {
            const auto faultLog = capture / ("multisample depth fault " + fault + ".log");
            setVariable("APS5_REPLAY_RESET_FAULT_FOR_TEST", fault);
            auto command = "\"" + tool.string() + "\" \"" + capture.string() + "\" --strict --verify-reset --repeat 2 > \"" + (capture / "multisample depth fault.json").string() + "\" 2> \"" + faultLog.string() + "\"";
            const auto code = runTool(command);
            setVariable("APS5_REPLAY_RESET_FAULT_FOR_TEST", {});
            const auto errors = readFile(faultLog);
            const std::string text(reinterpret_cast<const char*>(errors.data()), errors.size());
            check(code != 0 && text.find(expected) != std::string::npos, "--verify-reset accepted a reset made faulty by " + fault + " (exit " + std::to_string(code) + "): " + text);
        }
        return;
    }
    replay(1);
    replay(2);
    replay(3);
#ifdef __linux__
    const auto refusedLog = capture / "multisample depth unwatched.log";
    const auto refused = runTool("APS5_NO_WRITE_WATCH=1 \"" + tool.string() + "\" \"" + capture.string() + "\" --strict > /dev/null 2> \"" + refusedLog.string() + "\"");
    const auto refusal = readFile(refusedLog);
    check(refused != 0 && std::string(reinterpret_cast<const char*>(refusal.data()), refusal.size()).find("write watch does not cover") != std::string::npos, "the replay accepted a watched range without the guest write watch");
#endif
}

void testMultisampleDepthPasses(const std::filesystem::path& tool) {
    testMultisampleDepth(tool, false);
}

void testMultisampleDepthFaults(const std::filesystem::path& tool) {
    testMultisampleDepth(tool, true);
}

CommandBuffer commands(std::uint32_t* words) {
    return CommandBuffer{words, words + CommandBytes / sizeof(std::uint32_t), words, words + CommandBytes / sizeof(std::uint32_t), nullptr, nullptr, 0};
}

std::uint32_t* submitRewound(std::uint32_t* words, const std::function<void(CommandBuffer&)>& before, const std::function<void(CommandBuffer&)>& tail) {
    auto buffer = commands(words);
    before(buffer);
    auto* const control = sceAgcDcbRewind(&buffer, 0) + 1;
    tail(buffer);
    Packet packet{words, static_cast<std::uint32_t>(buffer.cursor_up - words), 0, {}};
    check(sceAgcDriverSubmitDcb(&packet) == 0, "submission failed");
    return control;
}

void release(std::uint32_t* word) {
    std::atomic_ref<std::uint32_t>(*word).store(AgcDriver::Pm4::RewindValid, std::memory_order_release);
}

void writeDone(CommandBuffer& buffer, const std::uint32_t* label) {
    sceAgcDcbWriteData(&buffer, GraphicsMemory, 0, at(label), &Done, 1, 0, 1);
}

void releaseMem(CommandBuffer& buffer, const std::uint32_t* label) {
    const std::array<std::uint32_t, 8> words{0xc0064900u, 0x06200504u, 0x20000000u, static_cast<std::uint32_t>(at(label)), static_cast<std::uint32_t>(at(label) >> 32u), Done, 0u, 0u};
    std::memcpy(buffer.cursor_up, words.data(), sizeof(words));
    buffer.cursor_up += words.size();
}

void waitUntil(const std::function<bool()>& done, const char* message, std::chrono::seconds timeout = std::chrono::seconds(30)) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!done()) {
        check(std::chrono::steady_clock::now() < deadline, message);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

bool parkedOn(const volatile void* address) {
    std::array<AgcDriver::AwaitedWait, 8> waits{};
    const auto count = AgcDriverAwaitedWaits_nid_postfix(waits.data(), waits.size());
    return std::any_of(waits.begin(), waits.begin() + static_cast<std::ptrdiff_t>(count), [&](const auto& wait) { return wait.address == at(address); });
}

std::filesystem::path checkCapture(std::uint64_t inFlight) {
    const char* directory = std::getenv("APS5_FRAME_CAPTURE");
    check(directory != nullptr && *directory != '\0', "APS5_FRAME_CAPTURE is not set");
    const std::filesystem::path capture(directory);
    const FrameCaptureReader reader(capture);
    check(!reader.Truncated(), "the capture is truncated");
    check(reader.Header().find("stopped") == std::string::npos, "the capture stopped: " + reader.Header());
    check(reader.Header().find("\"frames\":2") != std::string::npos, "the capture header does not record two frames: " + reader.Header());
    const bool parked = std::any_of(reader.Calls().begin(), reader.Calls().end(), [&](const auto& call) { return call.kind == FrameCallKind::Memory && call.accepted - call.completed == inFlight; });
    check(parked, "no memory delta was read while " + std::to_string(inFlight) + " submissions waited for the CPU");
    return capture;
}

std::vector<std::byte> replayed(const std::filesystem::path& tool, const std::filesystem::path& capture, const void* address, std::size_t bytes, const std::string& options = "") {
    const auto dump = capture / "dump.bin";
    auto command = "\"" + tool.string() + "\" \"" + capture.string() + "\" --strict" + options + " --dump " + std::to_string(at(address)) + ":" + std::to_string(bytes) + ":\"" + dump.string() + "\"";
    const auto code = runTool(command);
    check(code == 0, "agc_frame_replay exited with " + std::to_string(code));
    return readFile(dump);
}

struct DirectAliases {
    static constexpr std::size_t Bytes = 65536;
    std::int64_t physical = -1;
    void* writer = nullptr;
    void* reader = nullptr;

    void Map() {
        check(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, Bytes, Bytes, 0, &physical) == 0, "cannot allocate shared direct memory");
        check(sceKernelMapDirectMemory(&writer, Bytes, 0x33, 0, physical, Bytes) == 0, "cannot map the first direct-memory view");
        check(sceKernelMapDirectMemory(&reader, Bytes, 0x33, 0, physical, Bytes) == 0, "cannot map the second direct-memory view");
        check(writer != reader, "the direct-memory views have the same guest address");
    }

    ~DirectAliases() {
        if (reader != nullptr) sceKernelMunmap(at(reader), Bytes);
        if (writer != nullptr) sceKernelMunmap(at(writer), Bytes);
        if (physical >= 0) sceKernelReleaseDirectMemory(physical, Bytes);
    }
};

void testDirectMemoryAliases(const std::filesystem::path& tool) {
    constexpr auto AliasBytes = DirectAliases::Bytes;
    DirectAliases aliases;
    const char* directory = std::getenv("APS5_FRAME_CAPTURE");
    check(directory != nullptr && *directory != '\0', "APS5_FRAME_CAPTURE is not set");
    const std::filesystem::path capture(directory);
    const auto layout = allocate();
    aliases.Map();

    const auto initial = pattern(41);
    const auto written = pattern(157);
    std::memcpy(aliases.writer, initial.data(), initial.size());
    std::memcpy(layout.source, written.data(), written.size());
    const auto* const reader = static_cast<const std::byte*>(aliases.reader);
    check(equal(reader, initial), "the second direct-memory view did not share the starting contents");
#ifdef _WIN32
    std::array<void*, 1> pages{};
    auto pageCount = pages.size();
    check(GuestArena::GuestArenaCollectWrites_nid_postfix(at(aliases.writer), PageBytes, pages.data(), &pageCount, true),
        "could not arm write tracking on the first shared page");
    MEMORY_BASIC_INFORMATION armed{}, writable{};
    check(VirtualQuery(reader, &armed, sizeof(armed)) != 0 && VirtualQuery(reader + PageBytes, &writable, sizeof(writable)) != 0 &&
        armed.Protect == PAGE_READONLY && writable.Protect == PAGE_READWRITE,
        "the shared view did not split at the write-tracking boundary");
#endif
    std::uint32_t writerWatch = 0, readerWatch = 0;
#if defined(__linux__) || defined(__APPLE__)
    if (GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(at(aliases.writer), AliasBytes)) writerWatch = AgcDriver::FrameRangeAccess::AliasWatched;
    if (GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(at(reader), AliasBytes)) readerWatch = AgcDriver::FrameRangeAccess::AliasWatched;
#endif
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);
    flip();
    AgcDriverWaitIdle_nid_postfix();

    auto* const words = layout.firstCommands;
    const auto copied = encodeCopy(words, CommandBytes, reader, layout.secondTarget, layout.label);
    const auto stored = encodeCopy(words + copied, CommandBytes - copied * sizeof(std::uint32_t), layout.source,
                                   static_cast<std::byte*>(aliases.writer), layout.label);
    Packet packet{words, copied + stored, 0, {}};
    check(sceAgcDriverSubmitDcb(&packet) == 0, "the shared direct-memory copy submission failed");
    flip();
    AgcDriverWaitIdle_nid_postfix();
    AgcDriver::GuestMemory::FlushGpuWrites(at(aliases.writer), DataBytes);
    check(equal(layout.secondTarget, initial), "the original run did not read the starting contents through the second direct-memory view");
    check(equal(reader, written), "the original run did not read the data written through the other direct-memory view");

    const FrameCaptureReader captureReader(capture);
    check(!captureReader.Truncated(), "the capture is truncated");
    check(captureReader.Header().find("\"frames\":1") != std::string::npos, "the capture did not record one frame");
    const auto recorded = [&](const void* address, std::uint32_t watch) {
        return std::any_of(captureReader.Chunks().begin(), captureReader.Chunks().end(), [&](const auto& chunk) {
            return chunk.kind == FrameMemoryKind::Range && chunk.rangeKind == AgcDriver::FrameRangeKind::DirectAlias &&
                chunk.address == at(address) && chunk.bytes == AliasBytes && chunk.group == static_cast<std::uint64_t>(aliases.physical) &&
                (chunk.access & AgcDriver::FrameRangeAccess::AliasWatched) == watch;
        });
    };
    check(recorded(aliases.writer, writerWatch) && recorded(aliases.reader, readerWatch),
        "the capture did not record both complete direct-memory views with their write tracking");
    const auto replayCapture = capture.parent_path() / (capture.filename().string() + "-without-read-view-deltas");
    AgcDriverTools::FrameCaptureFilterPlan withoutCopyResults;
    for (std::size_t index = 0; index < captureReader.Chunks().size(); ++index) {
        const auto& chunk = captureReader.Chunks()[index];
        const auto inside = [&](std::uint64_t address, std::size_t bytes) {
            return chunk.address >= address && chunk.address + chunk.bytes <= address + bytes;
        };
        if ((chunk.kind == FrameMemoryKind::Delta && (inside(at(reader), AliasBytes) || inside(at(layout.secondTarget), DataBytes))) ||
            (chunk.kind == FrameMemoryKind::Snapshot && inside(at(reader), AliasBytes))) {
            withoutCopyResults.chunks.insert(index);
        }
    }
    std::filesystem::remove_all(replayCapture);
    AgcDriverTools::FilterFrameCapture(capture, replayCapture, withoutCopyResults);
    const auto initialDump = replayCapture / "initial-copy.bin";
    const auto dump = " --repeat 2 --verify-reset --dump " + std::to_string(at(layout.secondTarget)) + ":" + std::to_string(DataBytes) + ":\"" + initialDump.string() + "\"";
    for (const auto* pacing : {"", " --no-pace"}) {
        const auto replay = replayed(tool, replayCapture, reader, DataBytes, dump + pacing);
        check(readFile(initialDump) == initial, "the replay did not copy the initial contents through the second direct-memory view");
        check(replay == written, "frame replay did not preserve the two views of the same direct-memory backing");
    }
}

std::vector<std::byte> contentsAtFirstSubmit(const FrameCaptureReader& reader, std::uint64_t address, std::size_t bytes) {
    auto result = snapshotOf(reader, address, bytes);
    bool started = false;
    for (const auto& call : reader.Calls()) {
        started = started || call.kind == FrameCallKind::FrameStart;
        if (started && call.kind == FrameCallKind::Submit) break;
        if (call.kind != FrameCallKind::Memory) continue;
        for (const auto& chunk : reader.Chunks()) {
            if (chunk.kind != FrameMemoryKind::Delta || chunk.group != call.values.at(0) || chunk.address + chunk.bytes <= address || address + bytes <= chunk.address) continue;
            const auto piece = reader.Read(chunk);
            const auto first = std::max(chunk.address, address);
            const auto last = std::min(chunk.address + chunk.bytes, address + bytes);
            std::memcpy(result.data() + (first - address), piece.data() + (first - chunk.address), static_cast<std::size_t>(last - first));
        }
    }
    return result;
}

enum class DepthCapture { Plain, UnobservedStencil, Plain16, Stored16, Unobserved16, Rebound16, Redrawn16, Late16, LateUnobserved16, Cleared16, ClearedFirst16, Seeded16, Unwatched16, Taken16, Slice, Slice16, UnswizzledStencil, DiskLow, Refused };

void testDepthDrawnBeforeCapture(const std::filesystem::path& tool, DepthCapture variant) {
    constexpr std::size_t StencilOffset = 2 * HtileOffset;
    constexpr std::size_t TakingStencilOffset = 3 * HtileOffset;
    constexpr std::size_t Bytes = CopyTexels * sizeof(float);
    constexpr std::uint8_t DrawnStencil = 0x5a;
    constexpr std::uint16_t TitleDepth = 0x1234;
    const bool sixteenBits = variant == DepthCapture::Plain16 || variant == DepthCapture::Seeded16 || variant == DepthCapture::Stored16 || variant == DepthCapture::Unobserved16 || variant == DepthCapture::Rebound16 || variant == DepthCapture::Redrawn16 || variant == DepthCapture::Late16 || variant == DepthCapture::LateUnobserved16 || variant == DepthCapture::Cleared16 || variant == DepthCapture::ClearedFirst16 || variant == DepthCapture::Unwatched16 || variant == DepthCapture::Taken16 || variant == DepthCapture::Slice16;
    const bool sliced = variant == DepthCapture::Slice || variant == DepthCapture::Slice16;
    const bool titleStore = variant == DepthCapture::Stored16 || variant == DepthCapture::Unobserved16 || variant == DepthCapture::Rebound16 || variant == DepthCapture::Redrawn16 || variant == DepthCapture::Late16 || variant == DepthCapture::LateUnobserved16 || variant == DepthCapture::Cleared16 || variant == DepthCapture::ClearedFirst16 || variant == DepthCapture::Unwatched16 || variant == DepthCapture::Taken16;
    const bool drawnOverStore = variant == DepthCapture::Redrawn16 || variant == DepthCapture::Late16 || variant == DepthCapture::LateUnobserved16 || variant == DepthCapture::Taken16;
    const char* directory = std::getenv("APS5_FRAME_CAPTURE");
    check(directory != nullptr && *directory != '\0', "APS5_FRAME_CAPTURE is not set");
    const std::filesystem::path capture(directory);
    std::filesystem::remove_all(capture);
    const auto layout = allocate();
    const auto planes = allocate();
    auto* const target = reinterpret_cast<float*>(layout.source);
    std::fill(target, target + CopyTexels, Untouched);
    auto* const shaders = reinterpret_cast<std::byte*>(layout.secondCommands);
    const auto* const vertex = registerShader(shaders, DepthVertexCode, 2);
    const auto* const pixel = registerShader(shaders + 1024, DepthPixelCode, 1);
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);

    constexpr std::uint64_t SlicePitch = 65536;
    const auto arrayBase = sliced ? SlicePitch : 0u;
    const auto submit = [&](std::uint32_t* words, bool depthCopy, bool depthWrites, std::size_t stencilOffset) {
        const auto stencil = at(planes.base + stencilOffset) - arrayBase;
        std::vector<std::pair<std::uint32_t, std::uint32_t>> changed;
        if (sixteenBits) {
            changed = {{0x010, 1u | (24u << 4u) | (1u << 20u) | (1u << 29u)}, {0x000, 0u}};
            if (variant == DepthCapture::Taken16) changed.insert(changed.end(), {{0x011, 0x20000181u}, {0x013, static_cast<std::uint32_t>(stencil >> 8u)}, {0x015, static_cast<std::uint32_t>(stencil >> 8u)}, {0x01b, static_cast<std::uint32_t>(stencil >> 40u)}, {0x01d, static_cast<std::uint32_t>(stencil >> 40u)}});
            if (!depthCopy && !depthWrites) changed.emplace_back(0x200, 0x72u);
        } else {
            changed = {{0x011, 0x20000181u}, {0x013, static_cast<std::uint32_t>(stencil >> 8u)}, {0x015, static_cast<std::uint32_t>(stencil >> 8u)}, {0x01b, static_cast<std::uint32_t>(stencil >> 40u)}, {0x01d, static_cast<std::uint32_t>(stencil >> 40u)}, {0x10b, 3u << 4u}, {0x10c, 0x01ffff00u | DrawnStencil}};
            if (variant == DepthCapture::UnswizzledStencil) changed.emplace_back(0x010, 3u | (26u << 4u) | (1u << 20u) | (1u << 29u));
            if (!depthCopy) changed.emplace_back(0x200, 0x777u);
        }
        if (sliced) changed.emplace_back(0x002, 1u | (1u << 13u));
        std::vector<std::uint32_t> commands;
        appendDepthDraw(commands, vertex, pixel, target, at(planes.base) - arrayBase, at(planes.base + HtileOffset), depthCopy, 0, 0, changed);
        std::copy(commands.begin(), commands.end(), words);
        Packet packet{words, static_cast<std::uint32_t>(commands.size()), 0, {}};
        check(sceAgcDriverSubmitDcb(&packet) == 0, depthCopy ? "the recorded draw was not submitted" : "the depth draw was not submitted");
    };
    constexpr std::uint16_t SeededDepth = 0x4000;
    std::vector<std::byte> titleMemory(StencilOffset + HtileOffset);
    if (variant == DepthCapture::Seeded16) {
        for (std::size_t at = 0; at < HtileOffset; at += sizeof(SeededDepth)) std::memcpy(titleMemory.data() + at, &SeededDepth, sizeof(SeededDepth));
        std::memcpy(planes.base, titleMemory.data(), HtileOffset);
    }
    if (titleStore) std::memcpy(titleMemory.data(), &TitleDepth, sizeof(TitleDepth));
    constexpr auto TitleStencil = std::byte{0x77};
    if (variant == DepthCapture::UnobservedStencil) titleMemory[StencilOffset] = TitleStencil;
    const auto storeTitleDepth = [&] { std::memcpy(planes.base, &TitleDepth, sizeof(TitleDepth)); };
    struct Restore {
        ~Restore() {
            AgcDriver::FrameRecorder::SetBeforeSnapshotForTest({});
            AgcDriver::FrameRecorder::SetBeforeSnapshotValidationForTest({});
            AgcDriver::GuestMemory::SetObservationFailureForTest(false);
        }
    } restore;
    if (variant == DepthCapture::Stored16) AgcDriver::FrameRecorder::SetBeforeSnapshotForTest(storeTitleDepth);
    if (variant == DepthCapture::Unobserved16) {
        AgcDriver::FrameRecorder::SetBeforeSnapshotForTest([&] {
            storeTitleDepth();
            AgcDriver::GuestMemory::SetObservationFailureForTest(true);
        });
    }
    if (variant == DepthCapture::UnobservedStencil) {
        AgcDriver::FrameRecorder::SetBeforeSnapshotForTest([&] {
            *(planes.base + StencilOffset) = TitleStencil;
            AgcDriver::GuestMemory::SetObservationFailureForTest(true);
        });
    }
    if (variant == DepthCapture::ClearedFirst16) {
        storeTitleDepth();
        AgcDriver::Graphics::NoteHtileDepthClear(at(planes.base + HtileOffset), HtileOffset);
    }
    if (variant == DepthCapture::LateUnobserved16) AgcDriver::GuestMemory::SetObservationFailureForTest(true);
    submit(layout.firstCommands, false, variant != DepthCapture::Late16 && variant != DepthCapture::LateUnobserved16, StencilOffset);
    AgcDriverWaitIdle_nid_postfix();
    AgcDriver::GuestMemory::SetObservationFailureForTest(false);
    if (variant == DepthCapture::Unwatched16) AgcDriver::GuestMemory::Unwatch(at(planes.base), HtileOffset);
    if (variant == DepthCapture::Rebound16 || variant == DepthCapture::Redrawn16 || variant == DepthCapture::Late16 || variant == DepthCapture::LateUnobserved16 || variant == DepthCapture::Cleared16 || variant == DepthCapture::Unwatched16) storeTitleDepth();
    if (variant == DepthCapture::Cleared16) AgcDriver::Graphics::NoteHtileDepthClear(at(planes.base + HtileOffset), HtileOffset);
    if (variant == DepthCapture::Rebound16 || variant == DepthCapture::Redrawn16 || variant == DepthCapture::Late16 || variant == DepthCapture::LateUnobserved16 || variant == DepthCapture::Cleared16) {
        submit(layout.firstCommands + CommandBytes / 4 / sizeof(std::uint32_t), false, variant != DepthCapture::Rebound16, StencilOffset);
        AgcDriverWaitIdle_nid_postfix();
    }
    if (variant == DepthCapture::Taken16) {
        storeTitleDepth();
        submit(layout.firstCommands + CommandBytes / 4 / sizeof(std::uint32_t), false, true, TakingStencilOffset);
        AgcDriverWaitIdle_nid_postfix();
        submit(layout.firstCommands + CommandBytes * 3 / 4 / sizeof(std::uint32_t), false, false, StencilOffset);
        AgcDriverWaitIdle_nid_postfix();
    }
    if (variant == DepthCapture::Refused) {
        auto* const passed = reinterpret_cast<std::uint32_t*>(layout.base + BlockBytes - HtileOffset);
        AgcDriverSuspendPoint_nid_postfix();
        AgcDriverWaitIdle_nid_postfix();
        auto* const control = passed + 16;
        auto* const parkedWords = layout.firstCommands + CommandBytes / 4 / sizeof(std::uint32_t);
        auto parkedBuffer = commands(parkedWords);
        sceAgcAcbWaitRegMem(&parkedBuffer, 0, 3, 0, control, Done, 0xffffffffu, 0);
        sceAgcAcbWriteData(&parkedBuffer, ComputeMemory, 0, at(passed), &Done, 1, 0, 1);
        Packet parkedPacket{parkedWords, static_cast<std::uint32_t>(parkedBuffer.cursor_up - parkedWords), 0, {}};
        check(sceAgcDriverSubmitAcb(0x20, &parkedPacket) == 0, "compute submission failed");
        waitUntil([&] { return parkedOn(control); }, "the queue did not park on the wait before the refused start");
        bool validated = false;
        AgcDriver::FrameRecorder::SetBeforeSnapshotValidationForTest([&] {
            validated = true;
            std::atomic_ref<std::uint32_t>(*control).store(Done, std::memory_order_release);
        });
        flip();
        AgcDriver::FrameRecorder::SetBeforeSnapshotValidationForTest({});
        AgcDriverWaitIdle_nid_postfix();
        check(validated, "the first start did not reach the check of its snapshot");
        check(!std::filesystem::exists(capture / AgcDriver::FrameCaptureWriter::HeaderName) && !std::filesystem::exists(capture / AgcDriver::FrameCaptureWriter::MemoryName), "the capture started although the title released the parked REWIND while the snapshot was read");
        check(*passed == Done, "the REWIND tail released during the refused start did not run");
    }
    flip();
    submit(layout.firstCommands + CommandBytes / 2 / sizeof(std::uint32_t), true, false, StencilOffset);
    flip();
    AgcDriverWaitIdle_nid_postfix();
    AgcDriver::GuestMemory::SetObservationFailureForTest(false);
    std::vector<std::byte> memory(titleMemory.size());
    AgcDriver::GuestMemory::ReadCommittedUnsynced(at(planes.base), std::span(memory).first(HtileOffset));
    AgcDriver::GuestMemory::ReadCommittedUnsynced(at(planes.base + StencilOffset), std::span(memory).subspan(StencilOffset, HtileOffset));
    check(memory == titleMemory, "the recorder changed the title's memory under a depth or stencil plane");
    AgcDriver::GuestMemory::FlushGpuWrites(at(target), Bytes);
    const auto drawn = sixteenBits ? 1.0f : DrawnDepth;
    std::vector<bool> covered(CopyTexels);
    for (std::size_t texel = 0; texel < CopyTexels; ++texel) covered[texel] = target[texel] == drawn;
    const auto count = std::count(covered.begin(), covered.end(), true);
    check(count != 0 && count != static_cast<std::ptrdiff_t>(CopyTexels), "the depth triangle covered " + std::to_string(count) + " texels, expected an edge through the target");
    const std::vector<std::byte> targetBytes(layout.source, layout.source + Bytes);
    AgcDriverShutdown_nid_postfix();

    const FrameCaptureReader reader(capture);
    const auto& header = reader.Header();
    if (variant == DepthCapture::DiskLow) {
        check(header.find("less than 4 GiB free") != std::string::npos && header.find("\"depth_planes\":0,") != std::string::npos, "a capture stopped for disk space before its snapshot wrote depth planes: " + header);
        return;
    }
    const auto recorded = std::string("\"depth_planes\":") + (variant == DepthCapture::Plain || variant == DepthCapture::Refused || variant == DepthCapture::Slice ? "2" : variant == DepthCapture::UnobservedStencil || variant == DepthCapture::Plain16 || variant == DepthCapture::Slice16 || variant == DepthCapture::Seeded16 || variant == DepthCapture::Cleared16 || variant == DepthCapture::ClearedFirst16 || drawnOverStore ? "1" : "0") + ",";
    const auto left = std::string("\"depth_planes_left\":") + (variant == DepthCapture::UnobservedStencil ? "1" : variant == DepthCapture::UnswizzledStencil ? "2" : "0");
    check(header.find(recorded) != std::string::npos && header.find(left) != std::string::npos, "the capture header does not count the depth planes: " + header);
    if (variant == DepthCapture::Refused) {
        std::uint64_t planeBytes = 0;
        for (const auto& chunk : reader.Chunks()) {
            if (chunk.kind == FrameMemoryKind::Delta && chunk.group == 1) planeBytes += chunk.bytes;
        }
        check(planeBytes != 0 && header.find("\"depth_plane_bytes\":" + std::to_string(planeBytes) + ",\"depth_plane_group\":1,") != std::string::npos, "the capture after a refused start does not record " + std::to_string(planeBytes) + " bytes of depth planes as its first memory delta: " + header);
        check(header.find("\"start_boundary\":2,") != std::string::npos && header.find("\"in_flight_at_start\":0,") != std::string::npos, "the capture did not start idle at the boundary after the refused one: " + header);
    }
    const auto plane = [&](const std::vector<std::byte>& bytes, std::size_t offset, std::uint32_t texelBytes, std::uint32_t value, const std::string& where) {
        const auto sliceXor = sliced ? AgcDriver::Graphics::SwizzleSliceXor(*AgcDriver::Graphics::FindTextureSwizzleEquation(24u, texelBytes), 1u) : 0u;
        check(!sliced || sliceXor != 0u, where + " has no slice swizzle to test");
        const AgcDriver::Graphics::ColorTargetLayout tiles(DepthWidth, DepthHeight, AgcDriver::Graphics::ColorTileMode::Z64KBX, texelBytes, sliceXor);
        check(tiles.Bytes() == HtileOffset && bytes.size() >= offset + HtileOffset, where + " has no whole plane");
        std::vector<std::byte> expected(titleMemory.begin() + static_cast<std::ptrdiff_t>(offset), titleMemory.begin() + static_cast<std::ptrdiff_t>(offset + HtileOffset));
        if ((!titleStore || drawnOverStore || variant == DepthCapture::Cleared16 || variant == DepthCapture::ClearedFirst16) && variant != DepthCapture::UnswizzledStencil && (variant != DepthCapture::UnobservedStencil || offset != StencilOffset)) {
            std::vector<std::byte> linear(tiles.LinearBytes());
            if (drawnOverStore) tiles.Detile(expected, linear);
            for (std::size_t texel = 0; texel < CopyTexels; ++texel) {
                if (covered[texel]) std::memcpy(linear.data() + texel * texelBytes, &value, texelBytes);
            }
            tiles.Tile(linear, expected);
        }
        std::size_t wrong = 0;
        for (std::size_t at = 0; at < HtileOffset; at += texelBytes) wrong += std::memcmp(bytes.data() + offset + at, expected.data() + at, texelBytes) != 0 ? 1u : 0u;
        check(wrong == 0, where + " differs from the title's memory and the " + std::to_string(count) + " texels drawn before the capture at " + std::to_string(wrong) + " texels");
    };
    const auto depthValue = sixteenBits ? static_cast<std::uint32_t>(std::lrint(DrawnDepth * 65535.0f)) : std::bit_cast<std::uint32_t>(DrawnDepth);
    const auto verify = [&](const std::vector<std::byte>& bytes, const std::string& where) {
        plane(bytes, 0, sixteenBits ? 2u : 4u, depthValue, where + "'s depth plane");
        if (!sixteenBits) plane(bytes, StencilOffset, 1u, DrawnStencil, where + "'s stencil plane");
    };
    auto first = contentsAtFirstSubmit(reader, at(planes.base), HtileOffset);
    const auto stencilFirst = contentsAtFirstSubmit(reader, at(planes.base + StencilOffset), HtileOffset);
    first.resize(StencilOffset);
    first.insert(first.end(), stencilFirst.begin(), stencilFirst.end());
    verify(first, "the capture");
    if (variant == DepthCapture::UnswizzledStencil) return;
    verify(replayed(tool, capture, planes.base, StencilOffset + HtileOffset, " --verify-reset --repeat 2"), "the replay's memory");
    check(replayed(tool, capture, layout.source, Bytes, " --verify-reset") == targetBytes, "the replay's copy target differs from the one the title's run wrote");
}

void testCaptureStoppedByFailure(const std::filesystem::path& tool, bool terminated, const std::string& failure = CaptureFailure, const std::string& warning = CaptureFailure) {
    const auto layout = allocate();
    const auto copied = pattern(9);
    std::memcpy(layout.source, copied.data(), copied.size());
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);

    flip();
    copyFrame(layout.firstCommands, layout, layout.firstTarget);
    AgcDriverWaitIdle_nid_postfix();
    if (terminated) LibcRunFailureReports_nid_no_patch();
    else AgcDriverReportFailure_nid_postfix(std::make_exception_ptr(std::runtime_error(failure)));

    const char* directory = std::getenv("APS5_FRAME_CAPTURE");
    check(directory != nullptr && *directory != '\0', "APS5_FRAME_CAPTURE is not set");
    const std::filesystem::path capture(directory);
    check(std::filesystem::exists(capture / "capture.json"), "the capture stopped by a failure has no metadata");
    const FrameCaptureReader reader(capture);
    const std::string reason = terminated ? "stopped: the process terminated" : "stopped: driver failure: " + warning;
    check(!reader.Truncated(), "the capture stopped by a failure is truncated");
    check(reader.Header().find("\"warnings\":[\"" + reason + "\"") != std::string::npos, "the capture header does not give the stop reason: " + reader.Header().substr(0, 8192));
    check(std::ranges::any_of(reader.Calls(), [](const auto& call) { return call.kind == FrameCallKind::Submit; }), "the submission before the failure was not flushed to the capture");
    check(replayed(tool, capture, layout.firstTarget, DataBytes) == copied, "the replay of the stopped capture did not run the recorded copy");
}

std::string multilineFailure() {
    return std::string(CaptureFailure) + "\nRecompileRequest:\n" + std::string(8192, 'Q');
}

std::string longFailure() {
    std::string failure = std::string(CaptureFailure) + " ";
    for (std::size_t index = 0; index < 4096; ++index) failure += "\xc3\xa9";
    return failure;
}

std::string injectedFailure(std::string_view mode) {
    if (mode == "capture_driver_failure") return CaptureFailure;
    if (mode == "capture_multiline_failure") return multilineFailure();
    if (mode == "capture_long_failure") return longFailure();
    return {};
}

void testCaptureStoppedByMultilineFailure(const std::filesystem::path& tool) {
    testCaptureStoppedByFailure(tool, false, multilineFailure());
}

void testCaptureStoppedByLongFailure(const std::filesystem::path& tool) {
    constexpr std::size_t WarningBytes = 4096;
    const std::string prefix = "stopped: driver failure: ";
    std::string warning = std::string(CaptureFailure) + " ";
    while (prefix.size() + warning.size() + 2 <= WarningBytes) warning += "\xc3\xa9";
    testCaptureStoppedByFailure(tool, false, longFailure(), warning);
}

void testStoreAfterGatedCopy(const std::filesystem::path& tool) {
    const auto layout = allocate();
    const auto copied = pattern(7);
    const auto stored = pattern(211);
    std::memcpy(layout.source, copied.data(), copied.size());
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);

    flip();
    auto* const gate = layout.label + 1;
    auto* const landed = layout.label + 2;
    auto* const control = submitRewound(layout.firstCommands, [&](CommandBuffer& buffer) {
        sceAgcDcbWaitRegMem(&buffer, 0, 3, 0, 0, gate, Done, 0xffffffffu, 0);
        sceAgcDcbDmaData(&buffer, 0, DmaMemory, 0, at(layout.firstTarget), DmaMemory, 0, at(layout.source), DataBytes, 0, 1, 0);
        writeDone(buffer, landed);
    }, [&](CommandBuffer& buffer) { writeDone(buffer, layout.label); });
    std::atomic_ref<std::uint32_t>(*gate).store(Done, std::memory_order_release);
    waitUntil([&] { return std::atomic_ref<std::uint32_t>(*landed).load(std::memory_order_acquire) == Done; }, "the copy before the REWIND did not land");
    check(equal(layout.firstTarget, copied), "the label after the copy before the REWIND landed ahead of the copy");
    std::memcpy(layout.firstTarget, stored.data(), stored.size());
    flip();
    release(control);
    flip();
    AgcDriverWaitIdle_nid_postfix();
    check(*layout.label == Done && equal(layout.firstTarget, stored), "the driver did not run the tail after the CPU store");
    check(replayed(tool, checkCapture(1), layout.firstTarget, DataBytes) == stored, "the replay applied the CPU store before the copy that preceded it");
}

void checkStoreAfterCopyBehindIdleWait(const std::filesystem::path& tool, bool rewound) {
    const auto layout = allocate();
    const auto copied = pattern(7);
    const auto stored = pattern(211);
    std::memcpy(layout.source, copied.data(), copied.size());
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);

    flip();
    const auto gatedCopy = [&](CommandBuffer& buffer) {
        sceAgcDcbDmaData(&buffer, 0, DmaMemory, 0, at(layout.firstTarget), DmaMemory, 0, at(layout.source), DataBytes, 0, 1, 0);
        writeDone(buffer, layout.label);
    };
    if (rewound) {
        release(submitRewound(layout.firstCommands, [](CommandBuffer&) {}, gatedCopy));
    } else {
        auto* const gate = layout.label + 1;
        auto buffer = commands(layout.firstCommands);
        sceAgcDcbWaitRegMem(&buffer, 0, 3, 0, 0, gate, Done, 0xffffffffu, 0);
        gatedCopy(buffer);
        Packet packet{layout.firstCommands, static_cast<std::uint32_t>(buffer.cursor_up - layout.firstCommands), 0, {}};
        check(sceAgcDriverSubmitDcb(&packet) == 0, "submission failed");
        std::atomic_ref<std::uint32_t>(*gate).store(Done, std::memory_order_release);
    }
    waitUntil([&] { return std::atomic_ref<std::uint32_t>(*layout.label).load() == Done; }, "the gated copy did not run");
    std::memcpy(layout.firstTarget, stored.data(), stored.size());
    flip();
    flip();
    AgcDriverWaitIdle_nid_postfix();
    check(equal(layout.firstTarget, stored), "the driver did not finish the gated copy before the CPU store");
    check(replayed(tool, checkCapture(0), layout.firstTarget, DataBytes, " --no-release") == stored, rewound ? "the replay applied the CPU store before the copy in the tail of the REWIND that preceded it" : "the replay applied the CPU store before the gated copy that preceded it");
}

void testStoreAfterGatedCopyIdle(const std::filesystem::path& tool) {
    checkStoreAfterCopyBehindIdleWait(tool, false);
}

void testStoreAfterRewoundCopyIdle(const std::filesystem::path& tool) {
    checkStoreAfterCopyBehindIdleWait(tool, true);
}

void testStoreBeforeSecondWaitOnGate(const std::filesystem::path& tool) {
    const auto layout = allocate();
    const auto copied = pattern(7);
    const auto stored = pattern(211);
    std::memcpy(layout.source, copied.data(), copied.size());
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);

    flip();
    auto* const gate = layout.label + 1;
    auto buffer = commands(layout.firstCommands);
    sceAgcDcbWaitRegMem(&buffer, 0, 3, 0, 0, gate, Done, 0xffffffffu, 0);
    sceAgcDcbDmaData(&buffer, 0, DmaMemory, 0, at(layout.firstTarget), DmaMemory, 0, at(layout.source), DataBytes, 0, 1, 0);
    writeDone(buffer, layout.label);
    sceAgcDcbWaitRegMem(&buffer, 0, 3, 0, 0, gate, Done + 1, 0xffffffffu, 0);
    Packet packet{layout.firstCommands, static_cast<std::uint32_t>(buffer.cursor_up - layout.firstCommands), 0, {}};
    check(sceAgcDriverSubmitDcb(&packet) == 0, "submission failed");
    std::atomic_ref<std::uint32_t>(*gate).store(Done, std::memory_order_release);
    waitUntil([&] { return std::atomic_ref<std::uint32_t>(*layout.label).load() == Done; }, "the gated copy did not run");
    std::memcpy(layout.firstTarget, stored.data(), stored.size());
    flip();
    std::atomic_ref<std::uint32_t>(*gate).store(Done + 1, std::memory_order_release);
    flip();
    AgcDriverWaitIdle_nid_postfix();
    check(equal(layout.firstTarget, stored), "the driver did not finish the gated copy before the CPU store");
    check(replayed(tool, checkCapture(1), layout.firstTarget, DataBytes, " --no-release") == stored, "the replay ran the copy behind the gate's first wait after restoring the CPU store the capture read while the queue waited on the gate's second value");
}

void testUnwatchedStoreBeforeReservation(const std::filesystem::path& tool) {
    const auto layout = allocate();
    const auto copied = pattern(7);
    const auto stored = pattern(211);
    std::memcpy(layout.source, copied.data(), copied.size());
    AgcDriver::GuestMemory::Unwatch(at(layout.firstTarget), DataBytes);
    check(!AgcDriver::GuestMemory::Watched(at(layout.firstTarget), DataBytes), "the copy target did not lose write-watch coverage");
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);

    flip();
    auto* const gate = layout.label + 1;
    auto gated = commands(layout.firstCommands);
    sceAgcDcbWaitRegMem(&gated, 0, 3, 0, 0, gate, Done, 0xffffffffu, 0);
    sceAgcDcbDmaData(&gated, 0, DmaMemory, 0, at(layout.firstTarget), DmaMemory, 0, at(layout.source), DataBytes, 0, 1, 0);
    writeDone(gated, layout.label);
    Packet packet{layout.firstCommands, static_cast<std::uint32_t>(gated.cursor_up - layout.firstCommands), 0, {}};
    check(sceAgcDriverSubmitDcb(&packet) == 0, "submission failed");
    std::atomic_ref<std::uint32_t>(*gate).store(Done, std::memory_order_release);
    waitUntil([&] { return std::atomic_ref<std::uint32_t>(*layout.label).load() == Done; }, "the gated copy did not run");
    std::memcpy(layout.firstTarget, stored.data(), stored.size());
    const auto token = AgcDriverReserveEopFlip_nid_postfix(AgcDriver::FlipInfo{Handle, -1, 1, 0});
    check(token != 0, "the EOP flip was not reserved");
    auto reading = commands(layout.secondCommands);
    sceAgcDcbDmaData(&reading, 0, DmaMemory, 0, at(layout.secondTarget), DmaMemory, 0, at(layout.firstTarget), DataBytes, 0, 1, 0);
    const auto flipped = at(layout.label + 2);
    const std::array<std::uint32_t, 8> eop{0xc0064900u, 0x06200504u, 0x42010000u, static_cast<std::uint32_t>(flipped), static_cast<std::uint32_t>(flipped >> 32u), Done, 0u, token};
    std::memcpy(reading.cursor_up, eop.data(), sizeof(eop));
    reading.cursor_up += eop.size();
    Packet flipping{layout.secondCommands, static_cast<std::uint32_t>(reading.cursor_up - layout.secondCommands), 0, {}};
    check(sceAgcDriverSubmitDcb(&flipping) == 0, "the flipping submission failed");
    flip();
    AgcDriverWaitIdle_nid_postfix();
    check(equal(layout.secondTarget, stored), "the driver did not copy the CPU store");
    check(replayed(tool, checkCapture(0), layout.secondTarget, DataBytes, " --no-release") == stored, "the replay copied the gated copy's bytes, not the CPU store recorded before the EOP flip reservation");
}

void copyInFlightAtDelta(const std::filesystem::path& tool, bool held) {
    constexpr std::size_t CopyBytes = 128u << 20;
    constexpr std::size_t ChunkBytes = CopyBytes / 8;
    constexpr std::size_t Stored = 64;
    const auto layout = allocate();
    const auto big = allocate(2 * CopyBytes);
    auto* const source = big.base;
    auto* const target = big.base + CopyBytes;
    for (std::size_t index = 0; index < CopyBytes; ++index) source[index] = static_cast<std::byte>((index * 13 + 5) & 0xff);
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);

    flip();
    auto* const control = submitRewound(layout.firstCommands, [&](CommandBuffer& buffer) {
        for (std::size_t offset = 0; offset < CopyBytes - Stored; offset += ChunkBytes) {
            const auto bytes = std::min(ChunkBytes, CopyBytes - Stored - offset);
            sceAgcDcbDmaData(&buffer, 0, DmaMemory, 0, at(target + Stored + offset), DmaMemory, 0, at(source + offset), bytes, 0, 1, 0);
        }
    }, [&](CommandBuffer& buffer) { writeDone(buffer, layout.label); });
    if (held) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        const auto copying = [&] {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            const auto* recorder = AgcDriver::Graphics::Recorder::Active();
            return recorder != nullptr && recorder->PendingWriteOverlaps(at(target + Stored), 4096 - Stored);
        };
        while (!copying()) {
            if (std::chrono::steady_clock::now() >= deadline) throw Inconclusive("the GPU copy into the stored page never became pending");
            std::this_thread::yield();
        }
    }
    std::memset(target, 0x5a, Stored);
    const auto gpuWaits = AgcDriver::Graphics::Recorder::ThreadHookWaits();
    flip();
    const bool inFlight = AgcDriver::Graphics::Recorder::ThreadHookWaits() > gpuWaits;
    release(control);
    flip();
    AgcDriverWaitIdle_nid_postfix();
    std::vector<std::byte> expected(DataBytes, std::byte{0x5a});
    std::memcpy(expected.data() + Stored, source, DataBytes - Stored);
    check(equal(target, expected), "the driver did not run the copy beside the CPU store");
    check(replayed(tool, checkCapture(1), target, DataBytes) == expected, "the memory delta was read before the copy that preceded the REWIND landed");
    if (!inFlight) throw Inconclusive("the GPU copy finished before the memory delta was read");
}

void testCopyInFlightAtDelta(const std::filesystem::path& tool) {
    copyInFlightAtDelta(tool, false);
}

void testStoreBesideHeldCopy(const std::filesystem::path& tool) {
    copyInFlightAtDelta(tool, true);
}

void testComputeWaitBehindRewind(const std::filesystem::path& tool) {
    constexpr std::uint32_t ComputeQueue = 0x20;
    const auto layout = allocate();
    const auto stored = pattern(99);
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);

    flip();
    auto* const released = layout.label + 1;
    auto* const control = submitRewound(layout.firstCommands, [](CommandBuffer&) {}, [&](CommandBuffer& buffer) { writeDone(buffer, released); });
    auto compute = commands(layout.secondCommands);
    sceAgcAcbWaitRegMem(&compute, 0, 3, 0, released, Done, 0xffffffffu, 0);
    sceAgcAcbWriteData(&compute, ComputeMemory, 0, at(layout.label), &Done, 1, 0, 1);
    Packet packet{layout.secondCommands, static_cast<std::uint32_t>(compute.cursor_up - layout.secondCommands), 0, {}};
    check(sceAgcDriverSubmitAcb(ComputeQueue, &packet) == 0, "compute submission failed");
    std::memcpy(layout.source, stored.data(), stored.size());
    flip();
    release(control);
    flip();
    AgcDriverWaitIdle_nid_postfix();
    check(*layout.label == Done, "the compute queue did not pass its wait");
    const auto capture = checkCapture(2);
    check(replayed(tool, capture, layout.label, 4) == std::vector<std::byte>{std::byte{Done}, std::byte{0}, std::byte{0}, std::byte{0}}, "the replay did not run the compute queue past its wait");
}

void testLabelFromLaterSubmission(const std::filesystem::path& tool) {
    constexpr std::uint32_t ComputeQueue = 0x20;
    const auto layout = allocate();
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);

    flip();
    auto* const awaited = layout.label + 1;
    auto compute = commands(layout.secondCommands);
    sceAgcAcbWaitRegMem(&compute, 0, 3, 0, awaited, Done, 0xffffffffu, 0);
    sceAgcAcbWriteData(&compute, ComputeMemory, 0, at(layout.label), &Done, 1, 0, 1);
    Packet consumer{layout.secondCommands, static_cast<std::uint32_t>(compute.cursor_up - layout.secondCommands), 0, {}};
    check(sceAgcDriverSubmitAcb(ComputeQueue, &consumer) == 0, "compute submission failed");
    waitUntil([&] { return parkedOn(awaited); }, "the compute wait never reached the awaited-wait registry");
    *layout.source = std::byte{0x77};
    auto graphics = commands(layout.firstCommands);
    writeDone(graphics, awaited);
    Packet producer{layout.firstCommands, static_cast<std::uint32_t>(graphics.cursor_up - layout.firstCommands), 0, {}};
    const auto began = std::chrono::steady_clock::now();
    check(sceAgcDriverSubmitDcb(&producer) == 0, "graphics submission failed");
    const auto submitted = std::chrono::steady_clock::now() - began;
    check(submitted < std::chrono::seconds(2), "the producer submission waited " + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(submitted).count()) + " ms for the capture");
    waitUntil([&] { return std::atomic_ref<std::uint32_t>(*layout.label).load() == Done; }, "the compute queue did not pass its wait");
    flip();
    flip();
    AgcDriverWaitIdle_nid_postfix();
    check(replayed(tool, checkCapture(1), layout.label, 4) == std::vector<std::byte>{std::byte{Done}, std::byte{0}, std::byte{0}, std::byte{0}}, "the replay did not run the compute queue past the label the later submission wrote");
}

void testBusyStart(const std::filesystem::path& tool) {
    if (APS5_ENABLE_TIMING_LOG) throw Inconclusive("a build with APS5_ENABLE_TIMING_LOG queues every CPU flip behind the parked graphics queue, where a capture does not start");
    constexpr std::uint32_t ComputeQueue = 0x20;
    constexpr std::uint32_t Kept = 0x55;
    constexpr std::size_t Flips = 4;
    constexpr std::size_t StepWords = 128;
    constexpr std::size_t DumpWords = 64;
    const char* directory = std::getenv("APS5_FRAME_CAPTURE");
    check(directory != nullptr && *directory != '\0', "APS5_FRAME_CAPTURE is not set");
    const std::filesystem::path capture(directory);
    std::filesystem::remove_all(capture);
    const auto layout = allocate();
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);
    auto* const gates = layout.label;
    auto* const results = gates + 16;
    auto* const trailing = results + 16;
    auto* const early = trailing + 16;
    const auto passed = [](std::uint32_t* word) { return std::atomic_ref<std::uint32_t>(*word).load() == Done; };
    std::array<std::atomic<std::uint32_t*>, Flips> controls{};
    std::atomic<std::size_t> flips{0};
    std::atomic<std::size_t> submitted{0};
    std::atomic<bool> abandoned{false};
    auto busy = std::async(std::launch::async, [&] {
        for (std::size_t step = 0; step < Flips; ++step) {
            while (flips.load() < step && !abandoned.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            if (abandoned.load()) return;
            if (step + 1 < Flips) controls[step].store(submitRewound(layout.firstCommands + step * StepWords, [](CommandBuffer&) {}, [&](CommandBuffer& buffer) {
                auto* const header = buffer.cursor_up;
                writeDone(buffer, gates + step);
                if (step == 1) *header |= 1u;
                if (step == 2) {
                    const auto flag = at(early + 8);
                    const std::array<std::uint32_t, 4> predication{0xc0022000u, (3u << 16u) | 0x1100u,
                        static_cast<std::uint32_t>(flag), static_cast<std::uint32_t>(flag >> 32u)};
                    std::ranges::copy(predication, buffer.cursor_up);
                    buffer.cursor_up += predication.size();
                }
            }));
            auto* const words = layout.secondCommands + step * StepWords;
            auto gated = commands(words);
            sceAgcAcbWriteData(&gated, ComputeMemory, 0, at(early + step), &Done, 1, 0, 1);
            sceAgcAcbWaitRegMem(&gated, 0, 3, 0, gates + step, Done, 0xffffffffu, 0);
            sceAgcAcbWriteData(&gated, ComputeMemory, 0, at(results + step), &Done, 1, 0, 1);
            check(static_cast<std::size_t>(gated.cursor_up - words) <= StepWords / 2, "the gated compute submission does not fit its half step");
            Packet first{words, static_cast<std::uint32_t>(gated.cursor_up - words), 0, {}};
            check(sceAgcDriverSubmitAcb(ComputeQueue, &first) == 0, "compute submission failed");
            auto* const behind = words + StepWords / 2;
            auto queued = commands(behind);
            sceAgcAcbWriteData(&queued, ComputeMemory, 0, at(trailing + step), &Done, 1, 0, 1);
            Packet second{behind, static_cast<std::uint32_t>(queued.cursor_up - behind), 0, {}};
            check(sceAgcDriverSubmitAcb(ComputeQueue, &second) == 0, "compute submission failed");
            submitted.store(step + 1);
        }
    });
    const struct Abandon {
        std::atomic<bool>& flag;
        ~Abandon() { flag.store(true); }
    } abandon{abandoned};
    std::chrono::steady_clock::duration slowest{};
    for (std::size_t step = 0; step < Flips; ++step) {
        waitUntil([&] { return submitted.load() > step; }, "the second thread did not submit behind the flip");
        if (step != 0) {
            release(controls[step - 1].load());
            waitUntil([&] { return passed(trailing + step - 1); }, "the compute queue did not pass the gate the released REWIND tail wrote");
        }
        waitUntil([&] { return (step + 1 == Flips || parkedOn(controls[step].load())) && parkedOn(gates + step) && passed(early + step); }, "the queues did not park on the REWIND and the gate of the next frame");
        if (step == 1) {
            std::vector<AgcDriver::DriverDetail::ParkedSubmission> parked;
            std::vector<std::uint64_t> finished;
            std::string refusal;
            check(!AgcDriver::DriverDetail::Driver::Get().ParkedSubmissions(parked, finished, refusal) && parked.empty(),
                  "parked submissions were inspected without holding the workers for capture");
            std::atomic_ref<std::uint32_t>(early[step]).store(Kept, std::memory_order_release);
        }
        const auto began = std::chrono::steady_clock::now();
        flip();
        slowest = std::max(slowest, std::chrono::steady_clock::now() - began);
        flips.store(step + 1);
    }
    busy.get();
    std::atomic_ref<std::uint32_t>(gates[Flips - 1]).store(Done, std::memory_order_release);
    AgcDriverWaitIdle_nid_postfix();
    check(passed(trailing + Flips - 1), "the compute queue did not pass its last gate");
    check(std::atomic_ref<std::uint32_t>(early[1]).load() == Kept, "the driver ran the WRITE_DATA before a wait twice");
    check(slowest < std::chrono::seconds(10), "a flip waited " + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(slowest).count()) + " ms for the capture to start");

    check(std::filesystem::exists(capture), "the capture never started: queues were parked on the next frame's REWIND and gate at every frame boundary");
    const FrameCaptureReader reader(capture);
    check(!reader.Truncated(), "the capture is truncated");
    const auto& header = reader.Header();
    check(header.find("stopped") == std::string::npos, "the capture stopped: " + header);
    check(reader.Version() == AgcDriver::FrameCaptureWriter::CallsVersion, "a capture that resumes submissions before its frame start was written as calls format " + std::to_string(reader.Version()));
    check(header.find("\"start_boundary\":2,") != std::string::npos && header.find("\"in_flight_at_start\":3,") != std::string::npos && header.find("\"frames\":2,") != std::string::npos,
          "the capture did not start at the second frame boundary with three submissions in flight and record two frames: " + header);
    const auto& calls = reader.Calls();
    const auto frameStart = std::find_if(calls.begin(), calls.end(), [](const auto& call) { return call.kind == FrameCallKind::FrameStart; });
    check(frameStart != calls.end() && frameStart->accepted - frameStart->completed == 3, "the capture does not start with three submissions in flight");
    std::vector<std::pair<std::uint32_t, std::uint64_t>> resumed;
    std::string listed;
    for (auto call = calls.begin(); call != frameStart; ++call) {
        if (call->kind != FrameCallKind::Submit) continue;
        resumed.emplace_back(call->queue, call->address);
        listed += " queue " + std::to_string(call->queue) + " at " + std::to_string(call->address) + " (" + std::to_string(call->size) + " words)";
    }
    const auto* const parked = layout.secondCommands + StepWords;
    const auto atWait = [&](std::uint64_t address) {
        if (address <= at(parked) || address >= at(parked + StepWords / 2)) return false;
        const auto opcode = (*reinterpret_cast<const std::uint32_t*>(static_cast<std::uintptr_t>(address)) >> 8u) & 0xffu;
        return opcode == 0x3cu || opcode == 0x93u;
    };
    check(resumed.size() == 3 && resumed[0] == std::pair{0u, at(controls[1].load() - 1)} && resumed[1].first == ComputeQueue && atWait(resumed[1].second) && resumed[2] == std::pair{ComputeQueue, at(parked + StepWords / 2)},
          "the capture does not resume the parked submission at its REWIND header, the parked compute submission at its WAIT_REG_MEM behind the WRITE_DATA it already ran, and the one queued behind it whole, in the order they were accepted:" + listed);

    const auto expectDone = [&](const std::vector<std::byte>& bytes, const char* run) {
        check(bytes.size() == DumpWords * sizeof(std::uint32_t), std::string(run) + " dumped " + std::to_string(bytes.size()) + " bytes");
        const auto word = [&](std::size_t index) {
            std::uint32_t value = 0;
            std::memcpy(&value, bytes.data() + index * sizeof(value), sizeof(value));
            return value;
        };
        for (const std::size_t index : {std::size_t{1}, std::size_t{2}, std::size_t{17}, std::size_t{18}, std::size_t{33}, std::size_t{34}, std::size_t{50}}) {
            check(word(index) == Done, std::string(run) + " did not run the work resumed and recorded past its waits: word " + std::to_string(index) + " is unset");
        }
        check(word(49) == Kept, std::string(run) + " ran the WRITE_DATA before the wait of the resumed submission again: the word the title stored over it reads " + std::to_string(word(49)));
    };
    expectDone(replayed(tool, capture, gates, DumpWords * sizeof(std::uint32_t)), "the replay");
    const auto report = capture / "repeat.json";
    const auto dump = capture / "repeat.bin";
    auto command = "\"" + tool.string() + "\" \"" + capture.string() + "\" --strict --verify-reset --repeat 2 --dump " + std::to_string(at(gates)) + ":" + std::to_string(DumpWords * sizeof(std::uint32_t)) + ":\"" + dump.string() + "\" > \"" + report.string() + "\"";
    const auto code = runTool(command);
    check(code == 0, "agc_frame_replay --repeat 2 --verify-reset exited with " + std::to_string(code));
    const auto reported = readFile(report);
    const std::string repeated(reinterpret_cast<const char*>(reported.data()), reported.size());
    std::size_t passes = 0;
    for (auto found = repeated.find("\"frames\":2,\"p50\""); found != std::string::npos; found = repeated.find("\"frames\":2,\"p50\"", found + 1)) ++passes;
    check(passes == 2, "the repeated replay did not replay both frames in each of two passes: " + repeated);
    expectDone(readFile(dump), "the repeated replay");
}

void testReleaseDuringDelta(const std::filesystem::path& tool) {
    constexpr std::size_t BulkBytes = 256u << 20;
    const auto layout = allocate();
    const auto bulk = allocate(BulkBytes);
    auto* const target = bulk.base + BulkBytes - DataBytes;
    const auto copied = pattern(173);
    const auto stored = pattern(31);
    std::memcpy(layout.source, copied.data(), copied.size());
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);

    flip();
    auto* const gate = layout.label + 1;
    auto* const control = submitRewound(layout.firstCommands, [&](CommandBuffer& buffer) {
        sceAgcDcbWaitRegMem(&buffer, 0, 3, 0, 0, gate, Done, 0xffffffffu, 0);
        sceAgcDcbDmaData(&buffer, 0, DmaMemory, 0, at(target), DmaMemory, 0, at(layout.source), DataBytes, 0, 1, 0);
    }, [&](CommandBuffer& buffer) { writeDone(buffer, layout.label); });
    for (std::size_t offset = 0; offset + DataBytes < BulkBytes; offset += 2 * DataBytes) std::memset(bulk.base + offset, 0x6b, DataBytes);
    std::memcpy(target, stored.data(), stored.size());
    bool held = false;
    std::thread opener([&] {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (!(held = parkedOn(gate) && AgcDriverSettledHeld_nid_postfix()) && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
        std::atomic_ref<std::uint32_t>(*gate).store(Done, std::memory_order_release);
    });
    flip();
    opener.join();
    check(held, "the recorder never held the queue parked on its gate while it read the memory delta");
    release(control);
    flip();
    AgcDriverWaitIdle_nid_postfix();
    check(*layout.label == Done && equal(target, copied), "the driver did not run the copy after the gate opened");
    const auto capture = checkCapture(1);
    const FrameCaptureReader reader(capture);
    const auto parked = std::find_if(reader.Calls().begin(), reader.Calls().end(), [](const auto& call) { return call.kind == FrameCallKind::Memory && call.completed < call.accepted; });
    const auto chunk = std::find_if(reader.Chunks().begin(), reader.Chunks().end(), [&](const auto& chunk) { return chunk.kind == FrameMemoryKind::Delta && chunk.group == parked->values[0] && chunk.address <= at(target) && at(target) < chunk.address + chunk.bytes; });
    check(chunk != reader.Chunks().end(), "the parked memory delta does not hold the CPU store");
    const auto bytes = reader.Read(*chunk);
    check(std::equal(stored.begin(), stored.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at(target) - chunk->address)), "the memory delta read while the queue waited on its gate holds the copy the queue made after the gate opened");
    check(replayed(tool, capture, target, DataBytes) == copied, "the replay did not run the copy after the gate");
}

void testFilledRewindTail(const std::filesystem::path& tool) {
    const auto layout = allocate();
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);
    auto called = commands(layout.secondCommands);
    writeDone(called, layout.label);
    auto* const gate = layout.label + 1;
    const auto build = [&](const std::uint32_t* target, std::uint32_t words) {
        auto buffer = commands(layout.firstCommands);
        sceAgcDcbWaitRegMem(&buffer, 0, 3, 0, 0, gate, Done, 0xffffffffu, 0);
        auto* const control = sceAgcDcbRewind(&buffer, 0) + 1;
        sceAgcDcbJump(&buffer, 0, 0, target, words);
        return std::pair{control, Packet{layout.firstCommands, static_cast<std::uint32_t>(buffer.cursor_up - layout.firstCommands), 0, {}}};
    };
    auto [control, packet] = build(nullptr, 0);

    flip();
    check(sceAgcDriverSubmitDcb(&packet) == 0, "submission failed");
    waitUntil([&] { return parkedOn(gate); }, "the queue did not wait at the gate before the REWIND");
    build(layout.secondCommands, static_cast<std::uint32_t>(called.cursor_up - layout.secondCommands));
    release(control);
    std::atomic_ref<std::uint32_t>(*gate).store(Done, std::memory_order_release);
    waitUntil([&] { return std::atomic_ref<std::uint32_t>(*layout.label).load() == Done; }, "the filled REWIND tail did not run");
    AgcDriverWaitIdle_nid_postfix();
    flip();
    flip();
    AgcDriverWaitIdle_nid_postfix();
    check(replayed(tool, checkCapture(0), layout.label, 4) == std::vector<std::byte>{std::byte{Done}, std::byte{0}, std::byte{0}, std::byte{0}}, "the replay did not run the REWIND tail the title filled in the delta that released it");
}

void testRewindFilledAcrossChunks(const std::filesystem::path& tool) {
    constexpr std::size_t BulkBytes = 64u << 20;
    const auto layout = allocate();
    const auto bulk = allocate(BulkBytes);
    const auto jumped = allocate();
    check(at(layout.base) < at(bulk.base) && at(bulk.base) < at(jumped.base), "the guest allocations do not ascend");
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);
    auto called = commands(layout.secondCommands);
    writeDone(called, layout.label);
    const auto words = static_cast<std::uint32_t>(called.cursor_up - layout.secondCommands);
    auto buffer = commands(layout.firstCommands);
    auto* const control = sceAgcDcbRewind(&buffer, 0) + 1;
    sceAgcDcbJump(&buffer, 0, 0, jumped.firstCommands, words);
    Packet packet{layout.firstCommands, static_cast<std::uint32_t>(buffer.cursor_up - layout.firstCommands), 0, {}};

    flip();
    check(sceAgcDriverSubmitDcb(&packet) == 0, "submission failed");
    waitUntil([&] { return parkedOn(control); }, "the queue did not park at the unreleased REWIND");
    std::memcpy(jumped.firstCommands, layout.secondCommands, words * sizeof(std::uint32_t));
    for (std::size_t offset = 0; offset < BulkBytes; offset += 4096) bulk.base[offset] = std::byte{1};
    release(control);
    waitUntil([&] { return std::atomic_ref<std::uint32_t>(*layout.label).load() == Done; }, "the REWIND tail did not run");
    flip();
    flip();
    AgcDriverWaitIdle_nid_postfix();
    check(replayed(tool, checkCapture(1), layout.label, 4) == std::vector<std::byte>{std::byte{Done}, std::byte{0}, std::byte{0}, std::byte{0}}, "the replay resumed the REWIND before the delta restored the buffer its tail jumps to");
}

bool deltaStoredBytes(const FrameCaptureReader& reader, const std::uint32_t* address) {
    return std::any_of(reader.Chunks().begin(), reader.Chunks().end(), [&](const auto& chunk) {
        if (chunk.kind != FrameMemoryKind::Delta || chunk.address >= at(address) + 4 || at(address) >= chunk.address + chunk.bytes) return false;
        const auto bytes = reader.Read(chunk);
        const auto first = std::max(chunk.address, at(address));
        const auto last = std::min(chunk.address + chunk.bytes, at(address) + 4);
        return std::any_of(bytes.begin() + static_cast<std::ptrdiff_t>(first - chunk.address), bytes.begin() + static_cast<std::ptrdiff_t>(last - chunk.address), [](std::byte value) { return value != std::byte{0}; });
    });
}

void checkGpuStoreBehindRewind(const std::filesystem::path& tool, bool halfStored) {
    constexpr std::uint32_t ComputeQueue = 0x20;
    constexpr std::uint32_t Half = 0x5a5au;
    const std::uint32_t releasedValue = halfStored ? Done | (Half << 16u) : Done;
    constexpr std::uint32_t Filled = 0x5a5a5a5au;
    constexpr std::size_t FillBytes = 0x3fff000u;
    constexpr std::size_t Fills = 4;
    const auto layout = allocate();
    const auto bulk = allocate(Fills * FillBytes);
    const auto read = pattern(41);
    std::memcpy(layout.source, read.data(), read.size());
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);

    flip();
    auto* const released = layout.label + 1;
    auto* const title = layout.label + 2;
    auto* const copied = layout.label + 3;
    auto* const filled = reinterpret_cast<const std::uint32_t*>(bulk.base + Fills * FillBytes) - 1;
    auto graphics = commands(layout.firstCommands);
    auto* const first = sceAgcDcbRewind(&graphics, 0) + 1;
    for (std::size_t fill = 0; fill < Fills; ++fill) sceAgcDcbDmaData(&graphics, 0, DmaMemory, 0, at(bulk.base + fill * FillBytes), 2, 0, Filled, FillBytes, 0, 1, 0);
    sceAgcDcbWaitRegMem(&graphics, 0, 3, 0, 0, filled, Filled, 0xffffffffu, 0);
    sceAgcDcbDmaData(&graphics, 0, DmaMemory, 0, at(layout.firstTarget), DmaMemory, 0, at(layout.source), DataBytes, 0, 1, 0);
    releaseMem(graphics, released);
    if (halfStored) sceAgcDcbDmaData(&graphics, 0, DmaMemory, 0, at(released) + 2, 2, 0, Half, 2, 0, 1, 0);
    auto* const second = sceAgcDcbRewind(&graphics, 0) + 1;
    writeDone(graphics, layout.label);
    Packet producer{layout.firstCommands, static_cast<std::uint32_t>(graphics.cursor_up - layout.firstCommands), 0, {}};
    check(sceAgcDriverSubmitDcb(&producer) == 0, "graphics submission failed");
    auto compute = commands(layout.secondCommands);
    sceAgcAcbWaitRegMem(&compute, 0, 3, 0, released, Done, 0xffffu, 0);
    sceAgcAcbDmaData(&compute, DmaMemory, 0, at(layout.secondTarget), DmaMemory, 0, at(layout.firstTarget), DataBytes, 0, 1);
    sceAgcAcbWriteData(&compute, ComputeMemory, 0, at(copied), &Done, 1, 0, 1);
    Packet consumer{layout.secondCommands, static_cast<std::uint32_t>(compute.cursor_up - layout.secondCommands), 0, {}};
    check(sceAgcDriverSubmitAcb(ComputeQueue, &consumer) == 0, "compute submission failed");
    std::atomic_ref<std::uint32_t>(*title).store(Done, std::memory_order_release);
    release(first);
    waitUntil([&] { return std::atomic_ref<std::uint32_t>(*copied).load(std::memory_order_acquire) == Done; }, "the compute queue did not copy after the label the graphics queue released");
    check(equal(layout.secondTarget, read), "the compute queue's copy after the label the graphics queue released did not land");
    flip();
    release(second);
    flip();
    AgcDriverWaitIdle_nid_postfix();
    const auto capture = checkCapture(1);
    const FrameCaptureReader reader(capture);
    const auto delta = [&](const std::uint32_t* address) {
        return std::any_of(reader.Chunks().begin(), reader.Chunks().end(), [&](const auto& chunk) {
            if (chunk.kind != FrameMemoryKind::Delta || at(address) < chunk.address || chunk.address + chunk.bytes < at(address) + 4) return false;
            const auto bytes = reader.Read(chunk);
            std::uint32_t value = 0;
            std::memcpy(&value, bytes.data() + (at(address) - chunk.address), sizeof(value));
            return value == Done;
        });
    };
    check(std::atomic_ref<std::uint32_t>(*released).load(std::memory_order_acquire) == releasedValue, "the graphics queue did not store the label the test expects");
    check(delta(title), "the memory delta lost the word the title wrote beside the label");
    check(!deltaStoredBytes(reader, released), "the memory delta holds bytes of the label the graphics queue's RELEASE_MEM and DMA_DATA wrote, so the replay restores them before the work that produces them");
    check(replayed(tool, capture, layout.secondTarget, DataBytes) == read, "the replay released the compute queue before the copy ahead of the label it waits on");
}

void testGpuStoreBehindRewind(const std::filesystem::path& tool) {
    checkGpuStoreBehindRewind(tool, false);
}

void testGpuStoreOverHalfLabel(const std::filesystem::path& tool) {
    checkGpuStoreBehindRewind(tool, true);
}

void checkUnwatchedTitleStores(const std::filesystem::path& tool, bool initiallyUnwatched, const std::function<void(std::byte*)>& prepare = {}) {
    constexpr std::uint32_t Stored = 0x77u;
    const auto bulk = allocate();
    check(AgcDriver::GuestMemory::Watched(at(bulk.base), 4096), "the fixture needs initially watched memory");
    if (prepare) prepare(bulk.base);
    auto* const word = reinterpret_cast<std::uint32_t*>(bulk.base);
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);
    std::atomic_ref<std::uint32_t>(*word).store(0, std::memory_order_release);
    if (initiallyUnwatched) AgcDriver::GuestMemory::Unwatch(at(bulk.base), 4096);
    flip();
    if (!initiallyUnwatched) AgcDriver::GuestMemory::Unwatch(at(bulk.base), 4096);
    check(!AgcDriver::GuestMemory::Watched(at(bulk.base), 4096), "the test buffer did not lose write-watch coverage");
    std::atomic_ref<std::uint32_t>(*word).store(Stored, std::memory_order_release);
    flip();
    std::atomic_ref<std::uint32_t>(*word).store(0, std::memory_order_release);
    flip();
    AgcDriverWaitIdle_nid_postfix();
    const auto capture = checkCapture(0);
    const FrameCaptureReader reader(capture);
    if (prepare) {
        check(std::any_of(reader.Chunks().begin(), reader.Chunks().end(), [&](const auto& chunk) {
            return chunk.kind == FrameMemoryKind::Range && chunk.rangeKind == AgcDriver::FrameRangeKind::Section && chunk.address <= at(word) && at(word) + 4 <= chunk.address + chunk.bytes;
        }), "the capture fixture did not record the word in shared section memory");
    }
    std::uint64_t storedGroup = 0;
    std::uint64_t restoredGroup = 0;
    for (const auto& chunk : reader.Chunks()) {
        if (chunk.kind != FrameMemoryKind::Delta || chunk.address > at(word) || at(word) + 4 > chunk.address + chunk.bytes) continue;
        const auto bytes = reader.Read(chunk);
        std::uint32_t value = 0;
        std::memcpy(&value, bytes.data() + (at(word) - chunk.address), sizeof(value));
        if (value == Stored && storedGroup == 0) storedGroup = chunk.group;
        if (value == 0 && storedGroup != 0 && chunk.group > storedGroup) restoredGroup = chunk.group;
    }
    check(storedGroup != 0, "the capture lost the intermediate CPU store into unwatched memory");
    check(restoredGroup > storedGroup, "the capture lost the CPU restore to its initial value in unwatched memory");
    const auto dumped = replayed(tool, capture, word, 4);
    std::uint32_t value = 0;
    std::memcpy(&value, dumped.data(), sizeof(value));
    check(value == 0, "the replay did not restore the unwatched word's initial value");
}

void testInitiallyUnwatchedTitleStores(const std::filesystem::path& tool) {
    checkUnwatchedTitleStores(tool, true);
}

void testLaterUnwatchedTitleStores(const std::filesystem::path& tool) {
    checkUnwatchedTitleStores(tool, false);
}

void onSharedSection(const std::function<void(const std::function<void(std::byte*)>&)>& run) {
    constexpr std::size_t Bytes = 65536;
#ifdef _WIN32
    struct Backing {
        HANDLE section = nullptr;
        std::byte* mapped = nullptr;
        ~Backing() {
            if (mapped != nullptr) GuestArena::GuestArenaReset_nid_postfix(mapped, 2 * Bytes);
            if (section == nullptr) return;
            GuestArena::GuestArenaForgetSection_nid_postfix(section);
            CloseHandle(section);
        }
    } backing;
    backing.section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, Bytes, nullptr);
    check(backing.section != nullptr, "cannot create the capture fixture's shared backing");
    run([&](std::byte* base) {
        backing.mapped = base;
        AgcDriver::GuestMemory::Unwatch(at(base), 2 * Bytes);
        GuestArena::GuestArenaReset_nid_postfix(base, BlockBytes);
        GuestArena::GuestArenaMapDirect_nid_postfix(base, Bytes, backing.section, 0, PAGE_READWRITE);
        GuestArena::GuestArenaMapDirect_nid_postfix(base + Bytes, Bytes, backing.section, 0, PAGE_READWRITE);
        GuestArena::GuestArenaCompareWhenShared_nid_no_patch(reinterpret_cast<std::uintptr_t>(base), 2 * Bytes);
        AgcDriver::GuestMemory::Unwatch(at(base), 2 * Bytes);
    });
#else
    const auto closeFile = [](std::FILE* file) { std::fclose(file); };
    std::unique_ptr<std::FILE, decltype(closeFile)> backing(std::tmpfile(), closeFile);
    check(backing != nullptr && ftruncate(fileno(backing.get()), Bytes) == 0, "cannot create the capture fixture's shared backing");
    run([&](std::byte* base) {
        AgcDriver::GuestMemory::Unwatch(at(base), 2 * Bytes);
        check(mmap(base, Bytes, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fileno(backing.get()), 0) == base, "cannot map the capture fixture's shared backing");
        check(mmap(base + Bytes, Bytes, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fileno(backing.get()), 0) == base + Bytes, "cannot map the capture fixture's shared alias");
    });
#endif
}

void testSharedTitleStores(const std::filesystem::path& tool) {
    onSharedSection([&](const std::function<void(std::byte*)>& prepare) { checkUnwatchedTitleStores(tool, true, prepare); });
}

void testUnchangedSectionStoredOnce(const std::filesystem::path& tool) {
    constexpr std::uint32_t Stored = 0x5eu;
    onSharedSection([&](const std::function<void(std::byte*)>& prepare) {
        const auto layout = allocate();
        const auto bulk = allocate();
        prepare(bulk.base);
        check(!AgcDriver::GuestMemory::Watched(at(bulk.base), 4096), "the fixture needs a multi-mapped section block without write-watch coverage, as a title's shared section has");
        auto* const word = reinterpret_cast<std::uint32_t*>(bulk.base);
        auto output = std::make_shared<Output>();
        AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);
        std::atomic_ref<std::uint32_t>(*word).store(0, std::memory_order_release);
        flip();
        check(!AgcDriver::GuestMemory::Watched(at(bulk.base), 4096), "the multi-mapped section block was watched again once the capture started");
        copyFrame(layout.firstCommands, layout, layout.firstTarget);
        std::atomic_ref<std::uint32_t>(*word).store(Stored, std::memory_order_release);
        flip();
        copyFrame(layout.secondCommands, layout, layout.secondTarget);
        flip();
        AgcDriverWaitIdle_nid_postfix();
        const auto capture = checkCapture(0);
        const FrameCaptureReader reader(capture);
        std::vector<AgcDriver::FrameMemoryChunk> samples;
        for (const auto& chunk : reader.Chunks()) {
            if (chunk.kind != FrameMemoryKind::Delta || chunk.address > at(word) || at(word) + 4 > chunk.address + chunk.bytes) continue;
            const auto bytes = reader.Read(chunk);
            std::uint32_t value = 0;
            std::memcpy(&value, bytes.data() + (at(word) - chunk.address), sizeof(value));
            if (value == Stored) samples.push_back(chunk);
            else check(samples.empty(), "a sample of the section block after the title's store lost it");
        }
        check(samples.size() == 1, "the section block was recorded again after GPU work, though no store changed it");
        std::set<std::uint64_t> payloads;
        std::uint64_t shared = 0;
        for (const auto& chunk : reader.Chunks()) {
            if (chunk.kind == FrameMemoryKind::Delta && !payloads.insert(chunk.offset).second) shared += chunk.bytes;
        }
        const auto counted = reader.Header().find("\"shared_delta_bytes\":" + std::to_string(shared) + ",");
        check(counted != std::string::npos, "the capture header does not count the " + std::to_string(shared) + " shared delta bytes: " + reader.Header());
        const auto dumped = replayed(tool, capture, word, 4);
        std::uint32_t value = 0;
        std::memcpy(&value, dumped.data(), sizeof(value));
        check(value == Stored, "the replay lost the store in the shared section block");
    });
}

void testPartlyWatchedBlockOnce(const std::filesystem::path& tool) {
    constexpr std::uint32_t Watched = 0x31u;
    constexpr std::uint32_t Unwatched = 0x32u;
    const auto bulk = allocate();
    auto* const unwatched = reinterpret_cast<std::uint32_t*>(bulk.base);
    auto* const watched = reinterpret_cast<std::uint32_t*>(bulk.base + 8192);
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);
    AgcDriver::GuestMemory::Unwatch(at(bulk.base), 4096);
    check(!AgcDriver::GuestMemory::Watched(at(bulk.base), BlockBytes) && AgcDriver::GuestMemory::Watched(at(watched), 4), "the fixture needs a block that is only partly watched");
    flip();
    std::atomic_ref<std::uint32_t>(*unwatched).store(Unwatched, std::memory_order_release);
    std::atomic_ref<std::uint32_t>(*watched).store(Watched, std::memory_order_release);
    flip();
    flip();
    AgcDriverWaitIdle_nid_postfix();
    const auto capture = checkCapture(0);
    const FrameCaptureReader reader(capture);
    std::vector<AgcDriver::FrameMemoryChunk> deltas;
    for (const auto& chunk : reader.Chunks()) {
        if (chunk.kind == FrameMemoryKind::Delta) deltas.push_back(chunk);
    }
    std::ranges::sort(deltas, [](const auto& left, const auto& right) { return std::pair{left.group, left.address} < std::pair{right.group, right.address}; });
    for (std::size_t index = 1; index < deltas.size(); ++index) {
        const auto& previous = deltas[index - 1];
        check(previous.group != deltas[index].group || previous.address + previous.bytes <= deltas[index].address, "one memory delta group holds the same bytes twice at " + std::to_string(deltas[index].address));
    }
    const auto dumped = replayed(tool, capture, bulk.base, 8196);
    std::uint32_t first = 0;
    std::uint32_t second = 0;
    std::memcpy(&first, dumped.data(), sizeof(first));
    std::memcpy(&second, dumped.data() + 8192, sizeof(second));
    check(first == Unwatched && second == Watched, "the replay lost a store in the partly watched block");
}

void testGpuFillRestoredToCachedValue(const std::filesystem::path& tool) {
    constexpr std::uint32_t Filled = 0x5a5a5a5au;
    constexpr std::size_t FillBytes = 65536;
    const auto layout = allocate();
    const auto bulk = allocate();
    auto* const word = reinterpret_cast<std::uint32_t*>(bulk.base);
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);
    flip();
    AgcDriver::GuestMemory::Unwatch(at(bulk.base), FillBytes);
    flip();
    auto graphics = commands(layout.firstCommands);
    sceAgcDcbDmaData(&graphics, 0, DmaMemory, 0, at(bulk.base), 2, 0, Filled, FillBytes, 0, 1, 0);
    writeDone(graphics, layout.label);
    Packet packet{layout.firstCommands, static_cast<std::uint32_t>(graphics.cursor_up - layout.firstCommands), 0, {}};
    check(sceAgcDriverSubmitDcb(&packet) == 0, "graphics submission failed");
    AgcDriverWaitIdle_nid_postfix();
    check(*word == Filled, "the driver did not fill the previously sampled buffer");
    std::memset(bulk.base, 0, FillBytes);
    flip();
    AgcDriverWaitIdle_nid_postfix();
    const auto dumped = replayed(tool, checkCapture(0), word, 4);
    std::uint32_t value = 0;
    std::memcpy(&value, dumped.data(), sizeof(value));
    check(value == 0, "the replay lost a CPU restore matching the cached bytes after an intervening GPU fill");
}

void testFillRewrittenByTitle(const std::filesystem::path& tool) {
    constexpr std::uint32_t Filled = 0x5a5a5a5au;
    constexpr std::uint32_t Stored = 0x77u;
    constexpr std::size_t FillBytes = 512u * 1024u;
    const auto layout = allocate();
    const auto bulk = allocate();
    auto* const word = reinterpret_cast<std::uint32_t*>(bulk.base + FillBytes / 2);
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);

    flip();
    auto graphics = commands(layout.firstCommands);
    sceAgcDcbDmaData(&graphics, 0, DmaMemory, 0, at(bulk.base), 2, 0, Filled, FillBytes, 0, 1, 0);
    writeDone(graphics, layout.label);
    Packet packet{layout.firstCommands, static_cast<std::uint32_t>(graphics.cursor_up - layout.firstCommands), 0, {}};
    check(sceAgcDriverSubmitDcb(&packet) == 0, "graphics submission failed");
    AgcDriverWaitIdle_nid_postfix();
    check(*word == Filled, "the driver did not fill the buffer");
    std::atomic_ref<std::uint32_t>(*word).store(Stored, std::memory_order_release);
    flip();
    std::atomic_ref<std::uint32_t>(*word).store(Filled, std::memory_order_release);
    flip();
    AgcDriverWaitIdle_nid_postfix();
    const auto replayedWord = replayed(tool, checkCapture(0), word, 4);
    std::uint32_t value = 0;
    std::memcpy(&value, replayedWord.data(), sizeof(value));
    check(value == Filled, "the replay kept the title's earlier store over its later one, which wrote the value the fill had left");
}

void testFillWordHalfStored(const std::filesystem::path& tool) {
    constexpr std::uint32_t Filled = 0x5a5a5a5au;
    constexpr std::uint32_t Half = 0x1234u;
    constexpr std::uint32_t Stored = 0x77u;
    constexpr std::size_t FillBytes = 512u * 1024u;
    const auto layout = allocate();
    const auto bulk = allocate();
    auto* const word = reinterpret_cast<std::uint32_t*>(bulk.base + FillBytes / 2);
    auto* const title = word + 1;
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);

    flip();
    auto graphics = commands(layout.firstCommands);
    sceAgcDcbDmaData(&graphics, 0, DmaMemory, 0, at(bulk.base), 2, 0, Filled, FillBytes, 0, 1, 0);
    sceAgcDcbDmaData(&graphics, 0, DmaMemory, 0, at(word) + 2, 2, 0, Half, 2, 0, 1, 0);
    writeDone(graphics, layout.label);
    Packet packet{layout.firstCommands, static_cast<std::uint32_t>(graphics.cursor_up - layout.firstCommands), 0, {}};
    check(sceAgcDriverSubmitDcb(&packet) == 0, "graphics submission failed");
    AgcDriverWaitIdle_nid_postfix();
    const std::uint32_t expected = (Filled & 0xffffu) | (Half << 16u);
    check(std::atomic_ref<std::uint32_t>(*word).load(std::memory_order_acquire) == expected, "the driver did not fill the buffer and store half of the word");
    std::atomic_ref<std::uint32_t>(*title).store(Stored, std::memory_order_release);
    flip();
    flip();
    AgcDriverWaitIdle_nid_postfix();
    const auto capture = checkCapture(0);
    const FrameCaptureReader reader(capture);
    check(std::any_of(reader.Chunks().begin(), reader.Chunks().end(), [&](const auto& chunk) {
        return chunk.kind == FrameMemoryKind::Delta && chunk.address <= at(title) && at(title) + 4 <= chunk.address + chunk.bytes;
    }), "the memory delta lost the word the title wrote beside the filled word");
    check(!deltaStoredBytes(reader, word), "the memory delta holds bytes of a word the fill and a later 2-byte store wrote, so the replay restores them before that work");
    const auto replayedWords = replayed(tool, capture, word, 8);
    std::array<std::uint32_t, 2> values{};
    std::memcpy(values.data(), replayedWords.data(), sizeof(values));
    check(values[0] == expected, "the replay did not reproduce the filled word with its stored half");
    check(values[1] == Stored, "the replay did not reproduce the word the title wrote beside the filled word");
}

void testFenceReused(const std::filesystem::path& tool) {
    const auto layout = allocate();
    const auto copied = pattern(53);
    std::memcpy(layout.source, copied.data(), copied.size());
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);
    auto* const fence = layout.label + 1;
    const auto gatedCopy = [&](std::uint32_t* words, std::byte* target, std::uint32_t* label) {
        auto buffer = commands(words);
        sceAgcDcbWaitRegMem(&buffer, 0, 3, 0, 0, fence, Done, 0xffffffffu, 0);
        sceAgcDcbDmaData(&buffer, 0, DmaMemory, 0, at(target), DmaMemory, 0, at(layout.source), DataBytes, 0, 1, 0);
        writeDone(buffer, label);
        Packet packet{words, static_cast<std::uint32_t>(buffer.cursor_up - words), 0, {}};
        check(sceAgcDriverSubmitDcb(&packet) == 0, "graphics submission failed");
        std::atomic_ref<std::uint32_t>(*fence).store(Done, std::memory_order_release);
        waitUntil([&] { return std::atomic_ref<std::uint32_t>(*label).load(std::memory_order_acquire) == Done; }, "the driver did not run the copy behind the fence");
        std::atomic_ref<std::uint32_t>(*fence).store(0, std::memory_order_release);
    };

    flip();
    gatedCopy(layout.firstCommands, layout.firstTarget, layout.label);
    flip();
    gatedCopy(layout.secondCommands, layout.secondTarget, layout.label + 2);
    flip();
    AgcDriverWaitIdle_nid_postfix();
    check(replayed(tool, checkCapture(0), layout.firstTarget, 2 * DataBytes) == [&] {
        auto both = copied;
        both.insert(both.end(), copied.begin(), copied.end());
        return both;
    }(), "the replay did not run both copies behind the fence the title released and re-armed between recorded calls");
}

void testRegisteredRangeBoundaries(const std::filesystem::path& tool) {
    const auto layout = allocate(2 * BlockBytes, BlockBytes);
    auto* const otherTarget = layout.base + BlockBytes + DataBytes;
    const auto expected = pattern(43);
    std::memcpy(layout.source, expected.data(), expected.size());
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);

    flip();
    copyFrame(layout.firstCommands, layout, otherTarget);
    flip();
    AgcDriverWaitIdle_nid_postfix();
    auto back = layout;
    back.source = otherTarget;
    copyFrame(layout.secondCommands, back, layout.firstTarget);
    flip();
    AgcDriverWaitIdle_nid_postfix();
    check(equal(layout.firstTarget, expected) && equal(otherTarget, expected), "the driver did not copy across the registered boundary in both directions");

    const auto capture = checkCapture(0);
    const FrameCaptureReader reader(capture);
    const auto boundary = at(layout.base + BlockBytes);
    const auto recorded = [&](std::uint64_t address) {
        return std::any_of(reader.Chunks().begin(), reader.Chunks().end(), [&](const auto& chunk) {
            return chunk.kind == FrameMemoryKind::Range && chunk.address == address && chunk.bytes == BlockBytes;
        });
    };
    check(recorded(at(layout.base)) && recorded(boundary), "the capture merged adjacent registered ranges with identical access and protection");
    const auto dumped = replayed(tool, capture, layout.base, 2 * BlockBytes);
    check(dumped.size() == 2 * BlockBytes, "the replay dump has the wrong size");
    check(std::equal(expected.begin(), expected.end(), dumped.begin() + (layout.firstTarget - layout.base)) &&
              std::equal(expected.begin(), expected.end(), dumped.begin() + (otherTarget - layout.base)),
          "the replay did not preserve copies across the registered boundary in both directions");
}

void testGpuOnlyRange(const std::filesystem::path& tool) {
    const auto layout = allocate();
    const auto gpuOnly = allocate(BlockBytes, 0, false);
    const auto expected = pattern(61);
    std::memcpy(gpuOnly.source, expected.data(), expected.size());
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);

    flip();
    copy(layout.firstCommands, CommandBytes, gpuOnly.source, layout.firstTarget, layout.label);
    flip();
    AgcDriverWaitIdle_nid_postfix();
    flip();
    AgcDriverWaitIdle_nid_postfix();
    check(equal(layout.firstTarget, expected), "the driver did not copy out of the GPU-only range");

    const auto capture = checkCapture(0);
    const FrameCaptureReader reader(capture);
    const bool recorded = std::any_of(reader.Chunks().begin(), reader.Chunks().end(), [&](const auto& chunk) {
        return chunk.kind == FrameMemoryKind::Range && chunk.address <= at(gpuOnly.base) && at(gpuOnly.base) + BlockBytes <= chunk.address + chunk.bytes &&
               (chunk.access & AgcDriver::FrameRangeAccess::Gpu) != 0 && (chunk.access & AgcDriver::FrameRangeAccess::Readable) == 0;
    });
    check(recorded, "the capture left out the GPU-only range or recorded it as readable by the CPU");
    std::memset(layout.firstTarget, 0, DataBytes);
    const auto dumped = replayed(tool, capture, layout.firstTarget, DataBytes);
    check(dumped == expected, "the replay did not copy the GPU-only range's bytes");
}

void testQueueBusyPastPacing(const std::filesystem::path& tool) {
    constexpr std::uint32_t ComputeQueue = 0x20;
    constexpr std::size_t CopyBytes = 64u << 20;
    const auto layout = allocate();
    const auto big = allocate(2 * CopyBytes);
    const auto copied = pattern(29);
    std::memcpy(layout.source, copied.data(), copied.size());
    for (std::size_t index = 0; index < CopyBytes; ++index) big.base[index] = static_cast<std::byte>((index * 13 + 5) & 0xff);
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);

    flip();
    auto* const fence = layout.label + 1;
    auto graphics = commands(layout.firstCommands);
    sceAgcDcbWaitRegMem(&graphics, 0, 3, 0, 0, fence, Done, 0xffffffffu, 0);
    for (std::size_t offset = 0; offset < CopyBytes; offset += CopyBytes / 8) sceAgcDcbDmaData(&graphics, 0, DmaMemory, 0, at(big.base + CopyBytes + offset), DmaMemory, 0, at(big.base + offset), CopyBytes / 8, 0, 1, 0);
    sceAgcDcbDmaData(&graphics, 0, DmaMemory, 0, at(layout.secondTarget), DmaMemory, 0, at(layout.source), DataBytes, 0, 1, 0);
    releaseMem(graphics, layout.label);
    Packet producer{layout.firstCommands, static_cast<std::uint32_t>(graphics.cursor_up - layout.firstCommands), 0, {}};
    check(sceAgcDriverSubmitDcb(&producer) == 0, "graphics submission failed");
    auto compute = commands(layout.secondCommands);
    sceAgcAcbWaitRegMem(&compute, 0, 3, 0, layout.label, Done, 0xffffffffu, 0);
    sceAgcAcbDmaData(&compute, DmaMemory, 0, at(layout.firstTarget), DmaMemory, 0, at(layout.secondTarget), DataBytes, 0, 1);
    Packet consumer{layout.secondCommands, static_cast<std::uint32_t>(compute.cursor_up - layout.secondCommands), 0, {}};
    check(sceAgcDriverSubmitAcb(ComputeQueue, &consumer) == 0, "compute submission failed");
    std::atomic_ref<std::uint32_t>(*fence).store(Done, std::memory_order_release);
    AgcDriverWaitIdle_nid_postfix();
    check(equal(layout.firstTarget, copied), "the driver did not copy behind the label");
    flip();
    flip();
    AgcDriverWaitIdle_nid_postfix();
    const auto capture = checkCapture(0);
    check(replayed(tool, capture, layout.firstTarget, DataBytes, " --pace-timeout-ms 1") == copied, "the replay gave up pacing or released the compute queue while the graphics queue was still copying");
    const auto log = capture / "busy.log";
    const auto code = runTool("\"" + tool.string() + "\" \"" + capture.string() + "\" --strict --pace-timeout-ms 0 --busy-timeout-ms 0 2> \"" + log.string() + "\"");
    const auto text = readFile(log);
    check(code != 0 && std::string_view(reinterpret_cast<const char*>(text.data()), text.size()).find("agc_frame_replay: frame replay: ") != std::string_view::npos, "the replay waited for a busy queue past --busy-timeout-ms");
}

std::filesystem::path withDeltaByte(const std::filesystem::path& capture, const std::uint32_t* beside, std::uint32_t besideValue, const std::uint32_t* address, std::byte value) {
    const FrameCaptureReader reader(capture);
    const auto& chunks = reader.Chunks();
    const auto owner = std::find_if(chunks.begin(), chunks.end(), [&](const auto& chunk) {
        if (chunk.kind != FrameMemoryKind::Delta || at(beside) < chunk.address || chunk.address + chunk.bytes < at(beside) + 4) return false;
        std::uint32_t stored = 0;
        std::memcpy(&stored, reader.Read(chunk).data() + (at(beside) - chunk.address), sizeof(stored));
        return stored == besideValue;
    });
    check(owner != chunks.end(), "no memory delta holds the value the title stored");
    const auto edited = capture.parent_path() / (capture.filename().string() + "-edited");
    std::filesystem::remove_all(edited);
    std::filesystem::create_directories(edited);
    AgcDriver::FrameCaptureWriter writer(edited, 1, AgcDriver::FrameCaptureWriter::CachedDeltaBytes, reader.Version());
    for (const auto& call : reader.Calls()) writer.WriteCall(call);
    for (const auto& chunk : chunks) {
        if (chunk.kind == FrameMemoryKind::Range) {
            writer.WriteRange(chunk.address, chunk.bytes, chunk.rangeKind, chunk.protection, chunk.access, -1, chunk.group);
            continue;
        }
        const auto bytes = reader.Read(chunk);
        if (chunk.kind == FrameMemoryKind::Snapshot) writer.WriteSnapshot(chunk.address, bytes);
        else if (chunk.kind == FrameMemoryKind::Reference) writer.WriteReference(chunk.group, chunk.address, bytes);
        else writer.WriteDelta(chunk.group, chunk.completed, chunk.address, bytes);
        if (&chunk == &*owner) writer.WriteDelta(chunk.group, chunk.completed, at(address), std::array{value});
    }
    writer.Finish(reader.Header());
    return edited;
}

void checkHeldLabelByte(const std::filesystem::path& tool, bool aliased) {
    constexpr std::uint32_t ComputeQueue = 0x20;
    constexpr std::uint32_t Graphics = 1;
    constexpr std::uint32_t Compute = 2;
    const auto layout = allocate();
    DirectAliases aliases;
    if (aliased) aliases.Map();
    auto* const label = aliased ? static_cast<std::uint32_t*>(aliases.writer) : layout.label;
    auto* const deltaLabel = aliased ? static_cast<std::uint32_t*>(aliases.reader) : label;
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);

    flip();
    auto* const fence = layout.label + 1;
    auto* const order = layout.label + 2;
    auto graphics = commands(layout.firstCommands);
    sceAgcDcbWaitRegMem(&graphics, 0, 3, 0, 0, fence, Done, 0xffffffffu, 0);
    sceAgcDcbWriteData(&graphics, GraphicsMemory, 0, at(order), &Graphics, 1, 0, 1);
    releaseMem(graphics, label);
    Packet producer{layout.firstCommands, static_cast<std::uint32_t>(graphics.cursor_up - layout.firstCommands), 0, {}};
    check(sceAgcDriverSubmitDcb(&producer) == 0, "graphics submission failed");
    auto compute = commands(layout.secondCommands);
    sceAgcAcbWaitRegMem(&compute, 0, 3, 0, label, Done, 0xffffffffu, 0);
    sceAgcAcbWriteData(&compute, ComputeMemory, 0, at(order), &Compute, 1, 0, 1);
    Packet consumer{layout.secondCommands, static_cast<std::uint32_t>(compute.cursor_up - layout.secondCommands), 0, {}};
    check(sceAgcDriverSubmitAcb(ComputeQueue, &consumer) == 0, "compute submission failed");
    std::atomic_ref<std::uint32_t>(*fence).store(Done, std::memory_order_release);
    AgcDriverWaitIdle_nid_postfix();
    check(*order == Compute, "the compute queue did not write after the graphics queue released its label");
    if (aliased) {
        label[1] = Graphics;
        deltaLabel[2] = Compute;
    }
    flip();
    flip();
    AgcDriverWaitIdle_nid_postfix();
    const auto capture = checkCapture(0);
    {
        const FrameCaptureReader reader(capture);
        if (aliased) check(deltaStoredBytes(reader, label + 1) && deltaStoredBytes(reader, deltaLabel + 2), "the capture missed CPU writes through one of the shared views");
        check(!deltaStoredBytes(reader, label) && !deltaStoredBytes(reader, deltaLabel) && !deltaStoredBytes(reader, order),
            "the capture restores words the queues stored, so the replay order is not observable");
    }
    const auto edited = withDeltaByte(capture, fence, Done, deltaLabel, std::byte{Done});
    const auto replayedOrder = replayed(tool, edited, order, 4);
    check(replayedOrder == std::vector<std::byte>{std::byte{Compute}, std::byte{0}, std::byte{0}, std::byte{0}}, "the replay released the compute queue through a delta byte of its label before the graphics queue's fence, so graphics wrote last");
}

void testHeldLabelByte(const std::filesystem::path& tool) {
    checkHeldLabelByte(tool, false);
}

void testAliasLabelByte(const std::filesystem::path& tool) {
    checkHeldLabelByte(tool, true);
}

void testHeldUnrestoredBytes(const std::filesystem::path& tool) {
    constexpr std::uint32_t ComputeQueue = 0x20;
    constexpr std::uint32_t Released = 0x5a5a5a00u | Done;
    const auto layout = allocate();
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);

    flip();
    auto* const fence = layout.label + 1;
    auto graphics = commands(layout.firstCommands);
    sceAgcDcbWaitRegMem(&graphics, 0, 3, 0, 0, fence, Done, 0xffffffffu, 0);
    sceAgcDcbWriteData(&graphics, GraphicsMemory, 0, at(layout.label), &Released, 1, 0, 1);
    Packet producer{layout.firstCommands, static_cast<std::uint32_t>(graphics.cursor_up - layout.firstCommands), 0, {}};
    check(sceAgcDriverSubmitDcb(&producer) == 0, "graphics submission failed");
    auto compute = commands(layout.secondCommands);
    sceAgcAcbWaitRegMem(&compute, 0, 3, 0, layout.label, Done, 0xffu, 0);
    Packet consumer{layout.secondCommands, static_cast<std::uint32_t>(compute.cursor_up - layout.secondCommands), 0, {}};
    check(sceAgcDriverSubmitAcb(ComputeQueue, &consumer) == 0, "compute submission failed");
    std::atomic_ref<std::uint32_t>(*fence).store(Done, std::memory_order_release);
    AgcDriverWaitIdle_nid_postfix();
    check(*layout.label == Released, "the graphics queue did not store the label behind its fence");
    flip();
    flip();
    AgcDriverWaitIdle_nid_postfix();
    const auto capture = checkCapture(0);
    {
        const FrameCaptureReader reader(capture);
        check(!deltaStoredBytes(reader, layout.label), "the capture restores the label the graphics queue stored, so the release of its other bytes is not observable");
    }
    const auto edited = withDeltaByte(capture, fence, Done, layout.label, std::byte{Done});
    const auto replayedLabel = replayed(tool, edited, layout.label, 4);
    check(replayedLabel == std::vector<std::byte>{std::byte{Done}, std::byte{0x5a}, std::byte{0x5a}, std::byte{0x5a}}, "the release of the compute queue's label wrote bytes the delta does not hold over the graphics queue's store");
}

void testHeldSharedByte(const std::filesystem::path& tool) {
    constexpr std::uint32_t ComputeQueue = 0x20;
    constexpr std::uint32_t Stored = 3;
    const auto layout = allocate();
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);

    flip();
    auto* const fence = layout.label + 1;
    auto graphics = commands(layout.firstCommands);
    sceAgcDcbWaitRegMem(&graphics, 0, 3, 0, 0, layout.label, Done, 0xffffffffu, 0);
    sceAgcDcbWriteData(&graphics, GraphicsMemory, 0, at(layout.label), &Stored, 1, 0, 1);
    Packet first{layout.firstCommands, static_cast<std::uint32_t>(graphics.cursor_up - layout.firstCommands), 0, {}};
    check(sceAgcDriverSubmitDcb(&first) == 0, "graphics submission failed");
    auto compute = commands(layout.secondCommands);
    sceAgcAcbWaitRegMem(&compute, 0, 3, 0, layout.label, Done, Done, 0);
    Packet second{layout.secondCommands, static_cast<std::uint32_t>(compute.cursor_up - layout.secondCommands), 0, {}};
    check(sceAgcDriverSubmitAcb(ComputeQueue, &second) == 0, "compute submission failed");
    waitUntil([&] {
        std::array<AgcDriver::AwaitedWait, 8> waits{};
        const auto count = AgcDriverAwaitedWaits_nid_postfix(waits.data(), waits.size());
        return std::count_if(waits.begin(), waits.begin() + static_cast<std::ptrdiff_t>(count), [&](const auto& wait) { return wait.address == at(layout.label); }) == 2;
    }, "both queues did not park on the label");
    std::atomic_ref<std::uint32_t>(*fence).store(Done, std::memory_order_release);
    const auto extra = allocate();
    auto later = commands(extra.firstCommands);
    writeDone(later, layout.label + 2);
    Packet third{extra.firstCommands, static_cast<std::uint32_t>(later.cursor_up - extra.firstCommands), 0, {}};
    check(sceAgcDriverSubmitDcb(&third) == 0, "later graphics submission failed");
    std::atomic_ref<std::uint32_t>(*layout.label).store(Done, std::memory_order_release);
    AgcDriverWaitIdle_nid_postfix();
    check(*layout.label == Stored, "the graphics queue did not store behind its wait");
    flip();
    flip();
    AgcDriverWaitIdle_nid_postfix();
    const auto capture = checkCapture(2);
    {
        const FrameCaptureReader reader(capture);
        check(!deltaStoredBytes(reader, layout.label), "the capture restores the label the graphics queue stored, so a second restore of its byte is not observable");
    }
    const auto edited = withDeltaByte(capture, fence, Done, layout.label, std::byte{Done});
    const auto replayedLabel = replayed(tool, edited, layout.label, 4);
    check(replayedLabel == std::vector<std::byte>{std::byte{Stored}, std::byte{0}, std::byte{0}, std::byte{0}}, "the replay restored the label's delta byte once for each held wait, so the second release undid the graphics queue's store");
}

void testRewindPageRestored(const std::filesystem::path& tool) {
    constexpr std::uint32_t ComputeQueue = 0x20;
    constexpr std::size_t Deltas = 8;
    const auto layout = allocate();
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);

    flip();
    auto* const control = submitRewound(layout.firstCommands, [](CommandBuffer&) {}, [&](CommandBuffer& buffer) { writeDone(buffer, layout.label); });
    waitUntil([&] {
        std::array<AgcDriver::AwaitedWait, 8> waits{};
        const auto count = AgcDriverAwaitedWaits_nid_postfix(waits.data(), waits.size());
        return std::any_of(waits.begin(), waits.begin() + static_cast<std::ptrdiff_t>(count), [&](const auto& wait) { return wait.address == at(control); });
    }, "the queue did not park at the unreleased REWIND");
    auto* const neighbours = layout.firstCommands + 16;
    auto* const scratch = layout.label + 2;
    for (std::size_t delta = 0; delta < Deltas; ++delta) {
        neighbours[delta] = static_cast<std::uint32_t>(delta + 1);
        auto* const words = layout.secondCommands + delta * 16;
        auto compute = commands(words);
        sceAgcAcbWriteData(&compute, ComputeMemory, 0, at(scratch), &Done, 1, 0, 1);
        Packet packet{words, static_cast<std::uint32_t>(compute.cursor_up - words), 0, {}};
        check(sceAgcDriverSubmitAcb(ComputeQueue, &packet) == 0, "compute submission failed");
    }
    release(control);
    flip();
    flip();
    AgcDriverWaitIdle_nid_postfix();
    check(*layout.label == Done, "the driver did not run the REWIND tail");
    check(replayed(tool, checkCapture(1), layout.label, 4) == std::vector<std::byte>{std::byte{Done}, std::byte{0}, std::byte{0}, std::byte{0}}, "the replay did not run the REWIND tail after the deltas that restored the page of its control");
}

void testRewindReleasedAfterLastCall(const std::filesystem::path& tool) {
    const auto layout = allocate();
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);
    auto buffer = commands(layout.firstCommands);
    auto* const control = sceAgcDcbRewind(&buffer, 0) + 1;
    sceAgcDcbJump(&buffer, 0, 0, nullptr, 0);
    Packet packet{layout.firstCommands, static_cast<std::uint32_t>(buffer.cursor_up - layout.firstCommands), 0, {}};

    flip();
    check(sceAgcDriverSubmitDcb(&packet) == 0, "submission failed");
    waitUntil([&] { return parkedOn(control); }, "the queue did not park at the unreleased REWIND");
    auto chunk = commands(layout.secondCommands);
    writeDone(chunk, layout.label);
    auto jump = commands(control + 1);
    sceAgcDcbJump(&jump, 0, 0, layout.secondCommands, static_cast<std::uint32_t>(chunk.cursor_up - layout.secondCommands));
    release(control);
    AgcDriverWaitIdle_nid_postfix();
    check(std::atomic_ref<std::uint32_t>(*layout.label).load() == Done, "the driver did not run the chunk behind the released REWIND");
    flip();
    flip();
    AgcDriverWaitIdle_nid_postfix();
    const auto capture = checkCapture(1);
    const FrameCaptureReader reader(capture);
    const auto releaseDelta = std::find_if(reader.Calls().begin(), reader.Calls().end(), [&](const auto& call) {
        return call.kind == FrameCallKind::Memory && call.completed < call.accepted && call.values.size() >= 3 &&
               std::find(call.values.begin() + 2, call.values.end(), at(control)) != call.values.end();
    });
    check(releaseDelta != reader.Calls().end(), "the capture did not write the memory delta before resuming the REWIND");
    const auto group = releaseDelta->values[0];
    const auto inReleaseDelta = [&](std::uint64_t address, std::span<const std::byte> expected) {
        return std::ranges::any_of(reader.Chunks(), [&](const auto& memory) {
            if (memory.kind != FrameMemoryKind::Delta || memory.group != group || address < memory.address ||
                address - memory.address >= memory.bytes || expected.size() > memory.bytes - (address - memory.address)) return false;
            const auto bytes = reader.Read(memory);
            return std::ranges::equal(expected, std::span(bytes).subspan(address - memory.address, expected.size()));
        });
    };
    const auto released = std::atomic_ref<std::uint32_t>(*control).load();
    check(inReleaseDelta(at(control), std::as_bytes(std::span(&released, 1))) &&
          inReleaseDelta(at(layout.secondCommands), std::as_bytes(std::span(layout.secondCommands, chunk.cursor_up))),
          "the release delta did not contain both the release control and the separate command chunk it published");
    check(replayed(tool, capture, layout.label, 4) == std::vector<std::byte>{std::byte{Done}, std::byte{0}, std::byte{0}, std::byte{0}}, "the replay did not run the chunk the title wrote and released behind a REWIND after its last recorded call");
}

void testReleaseDeltaKeepsControl(const std::filesystem::path&) {
    constexpr std::uint32_t ComputeQueue = 0x20;
    constexpr std::uint32_t Stored = 0x5a17c0deu;
    const std::uint32_t valid = AgcDriver::Pm4::RewindValid;
    const auto layout = allocate();
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);
    auto buffer = commands(layout.firstCommands);
    auto* const control = sceAgcDcbRewind(&buffer, 0) + 1;
    sceAgcDcbJump(&buffer, 0, 0, nullptr, 0);
    Packet packet{layout.firstCommands, static_cast<std::uint32_t>(buffer.cursor_up - layout.firstCommands), 0, {}};
    auto* const stored = layout.firstCommands + 32;
    auto* const gate = layout.label + 1;

    flip();
    check(sceAgcDriverSubmitDcb(&packet) == 0, "submission failed");
    waitUntil([&] { return parkedOn(control); }, "the queue did not park at the unreleased REWIND");
    auto chunk = commands(layout.secondCommands);
    writeDone(chunk, layout.label);
    auto jump = commands(control + 1);
    sceAgcDcbJump(&jump, 0, 0, layout.secondCommands, static_cast<std::uint32_t>(chunk.cursor_up - layout.secondCommands));
    auto* const computeWords = layout.secondCommands + CommandBytes / sizeof(std::uint32_t) / 2;
    auto compute = commands(computeWords);
    sceAgcAcbWaitRegMem(&compute, 0, 3, 0, gate, Done, 0xffffffffu, 0);
    sceAgcAcbWriteData(&compute, ComputeMemory, 0, at(stored), &Stored, 1, 0, 1);
    sceAgcAcbWriteData(&compute, ComputeMemory, 0, at(control), &valid, 1, 0, 1);
    Packet computePacket{computeWords, static_cast<std::uint32_t>(compute.cursor_up - computeWords), 0, {}};
    check(sceAgcDriverSubmitAcb(ComputeQueue, &computePacket) == 0, "compute submission failed");
    waitUntil([&] { return parkedOn(gate); }, "the compute queue did not park at its gate");
    std::atomic_ref<std::uint32_t>(*gate).store(Done, std::memory_order_release);
    waitUntil([&] { return std::atomic_ref<std::uint32_t>(*layout.label).load() == Done; }, "the driver did not run the chunk behind the REWIND the compute queue released");
    AgcDriverWaitIdle_nid_postfix();
    check(*stored == Stored, "the compute queue did not store beside the REWIND control");
    flip();
    flip();
    AgcDriverWaitIdle_nid_postfix();
    const auto capture = checkCapture(1);
    const FrameCaptureReader reader(capture);
    const auto computeSubmit = std::find_if(reader.Calls().begin(), reader.Calls().end(), [&](const auto& call) { return call.kind == FrameCallKind::Submit && call.queue == ComputeQueue; });
    check(computeSubmit != reader.Calls().end(), "the capture did not record the compute submission");
    const auto releaseDelta = std::find_if(computeSubmit, reader.Calls().end(), [&](const auto& call) {
        if (call.kind != FrameCallKind::Memory || call.completed >= call.accepted || call.values.size() < 2) return false;
        for (std::size_t index = 2; index + 4 <= call.values.size(); index += 4) {
            if (call.values[index] == at(control) && call.values[index + 3] == 0) return true;
        }
        return false;
    });
    check(releaseDelta != reader.Calls().end(), "the capture did not write the memory delta before resuming the REWIND");
    const auto group = releaseDelta->values[0];
    const auto covering = [&](std::uint64_t address, std::size_t bytes) {
        std::vector<const AgcDriver::FrameMemoryChunk*> found;
        for (const auto& memory : reader.Chunks()) {
            if (memory.kind == FrameMemoryKind::Delta && memory.group == group && address + bytes > memory.address && address < memory.address + memory.bytes) found.push_back(&memory);
        }
        return found;
    };
    const auto controls = covering(at(control), sizeof(valid));
    check(std::ranges::any_of(controls, [&](const auto* memory) {
        if (memory->address > at(control) || at(control) + sizeof(valid) > memory->address + memory->bytes) return false;
        const auto bytes = reader.Read(*memory);
        std::uint32_t recorded = 0;
        std::memcpy(&recorded, bytes.data() + (at(control) - memory->address), sizeof(recorded));
        return recorded == valid;
    }), "the release delta left out the REWIND control word a queue worker stored");
    check(covering(at(stored), sizeof(Stored)).empty(), "the release delta holds the word a queue worker stored beside the REWIND control");
}

constexpr std::uint32_t FillGroups = 16;
constexpr std::uint32_t FillWords = FillGroups * 64;
constexpr std::uint32_t FillOffset = 0x1234;
constexpr std::array<std::uint32_t, 8> FillCode{0x8f048604u, 0x4a000004u, 0x16020087u, 0x4a0202ffu, FillOffset, 0xe0702000u, 0x80000100u, 0xbf810000u};

void appendFill(std::vector<std::uint32_t>& commands, const std::uint32_t* program, const std::uint32_t* target) {
    const auto address = at(target);
    commands.insert(commands.end(), {
        0xc0037600u, 0x207u, 64u, 1u, 1u,
        0xc0027600u, 0x20cu, static_cast<std::uint32_t>(at(program) >> 8u), static_cast<std::uint32_t>(at(program) >> 40u),
        0xc0017600u, 0x213u, (4u << 1u) | (1u << 7u),
        0xc0047600u, 0x240u, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u) | (4u << 16u), FillWords, 0x10014204u,
        0xc0031500u, FillGroups, 1u, 1u, 0x41u,
    });
}

struct PassEntry {
    std::string line;
    std::map<std::uint64_t, std::uint64_t> before;
    std::map<std::uint64_t, std::uint64_t> after;
};

struct PassRecord {
    std::vector<std::string> lines;
    std::vector<PassEntry> entries;
};

PassRecord recordPasses(const std::filesystem::path& tool, const std::filesystem::path& capture, const std::string& name, const std::string& options = "") {
    const auto directory = capture / name;
    std::filesystem::remove_all(directory);
    const auto log = capture / (name + ".log");
    const auto code = runTool("\"" + tool.string() + "\" \"" + capture.string() + "\" --strict --gpu-passes \"" + directory.string() + "\"" + options + " > \"" + (capture / (name + ".json")).string() + "\" 2> \"" + log.string() + "\"");
    const auto errors = readFile(log);
    check(code == 0, "agc_frame_replay --gpu-passes exited with " + std::to_string(code) + ": " + std::string(reinterpret_cast<const char*>(errors.data()), errors.size()));
    const auto bytes = readFile(directory / "pages.bin");
    std::vector<std::array<std::uint64_t, 3>> pages(bytes.size() / (3 * sizeof(std::uint64_t)));
    std::memcpy(pages.data(), bytes.data(), pages.size() * sizeof(pages[0]));
    PassRecord record;
    std::size_t next = 0;
    std::ifstream file(directory / "passes.jsonl");
    for (std::string line; std::getline(file, line);) {
        record.lines.push_back(line);
        if (!line.starts_with("{\"pass\":")) continue;
        auto& entry = record.entries.emplace_back();
        entry.line = line;
        const auto last = next + passValues(line, "pages").at(0);
        check(last <= pages.size(), "pages.bin ends before the pages of an entry: " + line);
        for (; next < last; ++next) {
            entry.before.emplace(pages[next][0], pages[next][1]);
            entry.after.emplace(pages[next][0], pages[next][2]);
        }
    }
    check(record.lines.size() == record.entries.size() + 2 && record.lines.front().starts_with("{\"kind\":\"start\"") && record.lines.back().starts_with("{\"kind\":\"end\"") && next == pages.size(), "the record " + name + " has no start or end line, or pages of no entry");
    return record;
}

void testConcurrentRecords(const std::filesystem::path& tool) {
    const std::filesystem::path capture(std::getenv("APS5_FRAME_CAPTURE"));
    const auto first = recordPasses(tool, capture, "first record");
    const auto second = recordPasses(tool, capture, "second record");
    for (std::size_t index = 0; index < std::min(first.lines.size(), second.lines.size()); ++index) check(second.lines[index] == first.lines[index], "two records of two threads' submissions differ: " + second.lines[index] + " instead of " + first.lines[index]);
    check(second.lines.size() == first.lines.size(), "two records of two threads' submissions hold different numbers of entries");
}

void testPassRecord(const std::filesystem::path& tool) {
    constexpr std::uint32_t ComputeQueue = 0x20;
    constexpr std::size_t FillAt = 256 * 1024;
    constexpr std::size_t DepthCopyAt = 512 * 1024;
    const auto layout = allocate();
    const auto work = allocate();
    const auto planes = allocate();
    const auto* const fill = registerShader(work.base, FillCode, 0);
    const auto* const vertex = registerShader(work.base + 1024, DepthVertexCode, 2);
    const auto* const pixel = registerShader(work.base + 2048, DepthPixelCode, 1);
    auto* const filled = reinterpret_cast<std::uint32_t*>(work.base + FillAt);
    auto* const depthCopy = work.base + DepthCopyAt;
    auto* const later = reinterpret_cast<std::uint32_t*>(work.base + 64 * 1024);
    auto* const clock = layout.label + 2;
    auto* const behind = layout.secondTarget;
    const auto first = pattern(3);
    const auto second = pattern(101);
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);

    flip();
    std::memcpy(layout.source, first.data(), first.size());
    auto buffer = commands(layout.firstCommands);
    sceAgcDcbDmaData(&buffer, 0, DmaMemory, 0, at(layout.firstTarget), DmaMemory, 0, at(layout.source), DataBytes, 0, 1, 0);
    writeDone(buffer, layout.label);
    const auto storeClock = [&](std::vector<std::uint32_t>& packets, const std::uint32_t* target) { packets.insert(packets.end(), {0xc0064900u, 0x06200504u, 0x60000000u, static_cast<std::uint32_t>(at(target)), static_cast<std::uint32_t>(at(target) >> 32u), 0u, 0u, 0u}); };
    std::vector<std::uint32_t> words;
    storeClock(words, clock);
    appendFill(words, fill, filled);
    storeClock(words, filled);
    appendDepthDraw(words, vertex, pixel, reinterpret_cast<const float*>(depthCopy), at(planes.base), at(planes.base + HtileOffset), false, 0, 0);
    words.insert(words.end(), {0xc0012d00u, 3u, 2u});
    appendDepthDraw(words, vertex, pixel, reinterpret_cast<const float*>(depthCopy), at(planes.base), at(planes.base + HtileOffset), true, 0, 0);
    buffer.cursor_up = std::copy(words.begin(), words.end(), buffer.cursor_up);
    Packet frame{layout.firstCommands, static_cast<std::uint32_t>(buffer.cursor_up - layout.firstCommands), 0, {}};
    check(sceAgcDriverSubmitDcb(&frame) == 0, "the first frame was not submitted");
    AgcDriverWaitIdle_nid_postfix();
    flip();
    AgcDriverWaitIdle_nid_postfix();

    std::memcpy(layout.source, second.data(), second.size());
    layout.label[8] = Done;
    auto graphics = commands(later);
    sceAgcDcbDmaData(&graphics, 0, DmaMemory, 0, at(layout.firstTarget), DmaMemory, 0, at(layout.source), DataBytes, 0, 1, 0);
    constexpr std::array<std::uint32_t, 2> Cleared{};
    sceAgcDcbWriteData(&graphics, GraphicsMemory, 0, at(filled), Cleared.data(), 2, 0, 1);
    writeDone(graphics, layout.label + 4);
    sceAgcDcbWaitRegMem(&graphics, 0, 3, 0, 0, layout.label + 5, Done, 0xffffffffu, 0);
    sceAgcDcbDmaData(&graphics, 0, DmaMemory, 0, at(behind), DmaMemory, 0, at(filled), DataBytes, 0, 1, 0);
    Packet leading{later, static_cast<std::uint32_t>(graphics.cursor_up - later), 0, {}};
    auto compute = commands(layout.secondCommands);
    sceAgcAcbWaitRegMem(&compute, 0, 3, 0, layout.label + 4, Done, 0xffffffffu, 0);
    sceAgcAcbDmaData(&compute, DmaMemory, 0, at(filled), DmaMemory, 0, at(layout.firstTarget), DataBytes, 0, 1);
    releaseMem(compute, layout.label + 5);
    Packet following{layout.secondCommands, static_cast<std::uint32_t>(compute.cursor_up - layout.secondCommands), 0, {}};
    check(sceAgcDriverSubmitDcb(&leading) == 0 && sceAgcDriverSubmitAcb(ComputeQueue, &following) == 0, "the second frame was not submitted");
    AgcDriverWaitIdle_nid_postfix();
    flip();
    AgcDriverWaitIdle_nid_postfix();
    check(equal(behind, second), "the driver did not run the copies across the two queues");
    AgcDriver::GuestMemory::FlushGpuWrites(at(depthCopy), CopyTexels * sizeof(float));
    const std::vector<std::byte> drawn(depthCopy, depthCopy + CopyTexels * sizeof(float));
    const auto capture = checkCapture(0);

    const auto digest = [](std::span<const std::byte> page) { return AgcDriver::GuestMemory::PageDigest(page.data(), page.size()); };
    using Pages = std::map<std::uint64_t, std::uint64_t>;
    const std::vector<std::byte> untouched(PageBytes);
    auto labels = untouched;
    std::memcpy(labels.data(), &Done, sizeof(Done));
    constexpr std::uint32_t ClockWords = 2;
    std::array<std::uint32_t, FillWords> values{};
    for (std::uint32_t index = ClockWords; index < FillWords; ++index) values[index] = index * 7u + FillOffset;
    Pages depthPages;
    for (std::size_t offset = 0; offset < drawn.size(); offset += PageBytes) {
        const auto page = std::span(drawn).subspan(offset, PageBytes);
        if (!std::equal(page.begin(), page.end(), untouched.begin())) depthPages.emplace(at(depthCopy) + offset, digest(page));
    }
    check(!depthPages.empty(), "the driver did not copy the drawn depth");

    const auto record = recordPasses(tool, capture, "record");
    Pages latest;
    std::vector<PassEntry> passes;
    for (const auto& entry : record.entries) {
        for (const auto& [page, before] : entry.before) check(latest.emplace(page, before).first->second == before, "an entry does not start from the page that an earlier entry left: " + entry.line);
        for (const auto& [page, after] : entry.after) latest[page] = after;
        if (entry.line.find("\"kind\":\"cpu\"") == std::string::npos) passes.push_back(entry);
    }
    constexpr std::array<std::string_view, 9> Kinds{"copy", "dispatch", "draw", "draw", "flip", "copy", "copy", "copy", "flip"};
    check(passes.size() == Kinds.size(), "the record holds " + std::to_string(passes.size()) + " passes, expected " + std::to_string(Kinds.size()));
    for (std::size_t index = 0; index < Kinds.size(); ++index) {
        const auto queue = index == 6 ? std::to_string(ComputeQueue) : "0";
        check(passes[index].line.starts_with("{\"pass\":\"" + queue + ".") && passes[index].line.find("\"kind\":\"" + std::string(Kinds[index]) + "\"") != std::string::npos, "pass " + std::to_string(index) + " is not a " + std::string(Kinds[index]) + " of queue " + queue + ": " + passes[index].line);
    }
    check(record.lines.back().find("\"unattributed_pages\":0,") != std::string::npos, "memory changed outside every recorded pass and write: " + record.lines.back());
    check(passes[0].after == Pages{{at(layout.firstTarget), digest(first)}, {at(layout.label), digest(labels)}}, "the first copy's pass does not hold the copied page and the label's page without its clock: " + passes[0].line);
    check(passes[0].before.at(at(layout.firstTarget)) == digest(untouched), "the first copy's pass does not name the page's content before the copy: " + passes[0].line);
    check(passes[1].after == Pages{{at(filled), digest(std::as_bytes(std::span(values)))}}, "the dispatch's pass does not hold the filled page without its clock: " + passes[1].line);
    check(passes[1].line.find("\"stage\":\"compute\",\"address\":" + std::to_string(at(fill)) + ",") != std::string::npos && passes[1].line.find("\"groups\":[" + std::to_string(FillGroups) + ",1,1]") != std::string::npos, "the dispatch's pass does not name its program and size: " + passes[1].line);
    const auto& depth = passes[2].after;
    check(passValues(passes[2].line, "work").at(0) == 2 && !depth.empty() && depth.begin()->first >= at(planes.base) && depth.rbegin()->first < at(planes.base) + BlockBytes, "the two depth draws did not share a pass that changes the depth plane: " + passes[2].line);
    check(passes[3].after == depthPages, "the depth copy's pass does not hold the pages that the driver wrote while capturing: " + passes[3].line);

    check(recordPasses(tool, capture, "record again").lines == record.lines, "two records of one capture differ");
    char program[17];
    std::snprintf(program, sizeof(program), "%llx", static_cast<unsigned long long>(at(fill)));
    const auto bytesFile = (capture / "pass bytes.bin").string();
    const auto apart = [&](const PassEntry& entry) {
        const auto found = entry.line.find("\"compared\":{");
        check(found != std::string::npos, "a pass was not compared with the reference: " + entry.line);
        const auto compared = entry.line.substr(found);
        return passValues(compared, "rounding").at(0) + passValues(compared, "minor").at(0) + passValues(compared, "major").at(0);
    };
    check(recordPasses(tool, capture, "record with bytes", " --pass-bytes \"" + bytesFile + "\"").lines == record.lines, "sending the bytes of each pass changed the record");
    for (const auto& entry : recordPasses(tool, capture, "record against itself", " --against \"" + bytesFile + "\"").entries) {
        if (entry.line.find("\"kind\":\"cpu\"") == std::string::npos) check(apart(entry) == 0, "a pass differs from the same pass of an equal replay: " + entry.line);
    }
    const auto name = [&](std::size_t index) { return passes[index].line.substr(9, passes[index].line.find('"', 9) - 9); };
    std::vector<AgcDriver::StreamedPass> streamed;
    {
        auto stream = AgcDriver::PassStream::Reader(bytesFile);
        for (std::size_t index = 0; index < passes.size(); ++index) streamed.push_back(stream.Take(name(index)));
        stream.End();
    }
    const auto holds = [&](std::size_t index, const std::uint32_t* word) { return std::ranges::any_of(streamed[index].runs, [&](const auto& run) { return at(word) >= run.address && at(word) < run.address + run.bytes; }); };
    check(holds(5, layout.label + 4) && !holds(5, layout.label + 5) && holds(6, layout.label + 5) && !holds(6, layout.label + 4) && !holds(5, layout.label + 8) && !holds(6, layout.label + 8), "the passes of two queues that store into one page do not hold their own label only, without the word that the CPU stored there");
    check(holds(1, filled) && holds(5, filled) && !passes[5].after.contains(at(filled)), "the pass that clears a clock does not send the cleared word: " + passes[5].line);
    const auto otherFile = (capture / "other order.bin").string();
    const auto sendOtherOrder = [&](bool extra) {
        auto stream = AgcDriver::PassStream::Writer(otherFile);
        for (const std::size_t index : {0, 1, 2, 3, 4, 6, 5, 7, 8}) stream.Send(name(index), streamed[index]);
        if (extra) stream.Send("0.9.9", {});
        stream.Finish();
    };
    sendOtherOrder(false);
    for (const auto& entry : recordPasses(tool, capture, "record against another order", " --against \"" + otherFile + "\"").entries) {
        if (entry.line.find("\"kind\":\"cpu\"") == std::string::npos) check(apart(entry) == 0, "a pass differs when the reference ran two queues in another order: " + entry.line);
    }
    sendOtherOrder(true);
    const auto extraLog = capture / "extra.log";
    const auto extraCode = runTool("\"" + tool.string() + "\" \"" + capture.string() + "\" --gpu-passes \"" + (capture / "extra").string() + "\" --against \"" + otherFile + "\" 2> \"" + extraLog.string() + "\"");
    const auto extraText = readFile(extraLog);
    check(extraCode != 0 && std::string_view(reinterpret_cast<const char*>(extraText.data()), extraText.size()).find("holds pass 0.9.9, which this replay did not run") != std::string_view::npos, "a reference with a pass that the replay did not run was accepted");
    setVariable("APS5_SKIP_SHADER", program);
    const auto skipped = recordPasses(tool, capture, "record without the fill");
    const auto against = recordPasses(tool, capture, "record without the fill against the first", " --against \"" + bytesFile + "\"");
    setVariable("APS5_SKIP_SHADER", "");
    std::vector<PassEntry> compared;
    std::ranges::copy_if(against.entries, std::back_inserter(compared), [](const PassEntry& entry) { return entry.line.find("\"kind\":\"cpu\"") == std::string::npos; });
    check(compared.size() == passes.size(), "the replay without the fill compared " + std::to_string(compared.size()) + " passes, expected " + std::to_string(passes.size()));
    for (std::size_t index = 0; index < compared.size(); ++index) check(apart(compared[index]) == (index == 1 ? FillWords - ClockWords : 0), "pass " + std::to_string(index) + " of a replay without the fill has " + std::to_string(apart(compared[index])) + " words that differ: " + compared[index].line);
    const auto restored = [&](const PassEntry& entry) { return entry.line.find("\"kind\":\"cpu\"") != std::string::npos && entry.after.contains(at(filled)); };
    check(std::ranges::any_of(skipped.entries, restored) && std::ranges::none_of(against.entries, restored), "the bytes of a wrong pass were not replaced by the reference's before the next frame");
    check(compared[6].before.at(at(filled)) == digest(std::as_bytes(std::span(values))), "a later pass does not start from the reference's bytes after a wrong pass: " + compared[6].line);
    const auto differing = std::mismatch(record.entries.begin(), record.entries.end(), skipped.entries.begin(), skipped.entries.end(), [](const PassEntry& expected, const PassEntry& found) { return expected.line == found.line; });
    check(differing.first != record.entries.end() && differing.first->line == passes[1].line && differing.second->line.find("\"skipped\":1,") != std::string::npos, "the first entry that differs is not the dispatch that was left out: " + (differing.first == record.entries.end() ? std::string("none") : differing.first->line));

    for (const std::string option : {" --repeat 2", " --no-pace", " --pass-bytes unused --against unused"}) {
        const auto log = capture / "refused.log";
        const auto code = runTool("\"" + tool.string() + "\" \"" + capture.string() + "\" --gpu-passes \"" + (capture / "refused").string() + "\"" + option + " 2> \"" + log.string() + "\"");
        const auto text = readFile(log);
        check(code != 0 && std::string_view(reinterpret_cast<const char*>(text.data()), text.size()).find("usage: agc_frame_replay ") != std::string_view::npos, "agc_frame_replay did not refuse --gpu-passes with" + option);
    }
}

void testUnfinishedReplayExits(const std::filesystem::path& tool) {
    const auto layout = allocate();
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);

    flip();
    auto* const control = submitRewound(layout.firstCommands, [](CommandBuffer&) {}, [&](CommandBuffer& buffer) { writeDone(buffer, layout.label); });
    waitUntil([&] { return parkedOn(control); }, "the queue did not park at the unreleased REWIND");
    flip();
    flip();
    release(control);
    AgcDriverWaitIdle_nid_postfix();

    const char* directory = std::getenv("APS5_FRAME_CAPTURE");
    check(directory != nullptr && *directory != '\0', "APS5_FRAME_CAPTURE is not set");
    const std::filesystem::path capture(directory);
    const auto result = capture / "unfinished.json";
    const auto log = capture / "unfinished.log";
    auto command = "\"" + tool.string() + "\" \"" + capture.string() + "\" --no-release > \"" + result.string() + "\" 2> \"" + log.string() + "\"";
    const auto status = runTool(command);
#ifdef _WIN32
    const auto code = status;
#else
    const auto code = status != -1 && WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
    const auto errors = readFile(log);
    const std::string errorText(reinterpret_cast<const char*>(errors.data()), errors.size());
    check(code == 3, "the replay with unfinished work exited with " + std::to_string(code) + ": " + errorText);
    check(errorText.find("(REWIND, control 0x0)") != std::string::npos, "the replay did not report the blocking REWIND: " + errorText);
    const auto report = readFile(result);
    const std::string_view reportText(reinterpret_cast<const char*>(report.data()), report.size());
    check(reportText.find("\"unfinished\":") != std::string::npos && reportText.find("\"unfinished\":0,") == std::string::npos,
        "the replay report does not count the unfinished submission");
}

void testSharedRewindTail() {
    const auto layout = allocate();
    auto output = std::make_shared<HeldOutput>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);
    AgcDriverTrackRewindTails_nid_postfix();
    auto* const words = layout.firstCommands;
    auto buffer = commands(words);
    auto* const control = sceAgcDcbRewind(&buffer, 0) + 1;
    const std::array<std::uint32_t, 6> flip{AgcDriver::FlipPacketHeader, Handle, 0, 1, 0, 0};
    std::memcpy(buffer.cursor_up, flip.data(), sizeof(flip));
    buffer.cursor_up += flip.size();
    Packet packet{words, static_cast<std::uint32_t>(buffer.cursor_up - words), 0, {}};
    check(sceAgcDriverSubmitDcb(&packet) == 0, "the first submission of the REWIND buffer failed");
    check(sceAgcDriverSubmitDcb(&packet) == 0, "the second submission of the REWIND buffer failed");
    waitUntil([&] { return parkedOn(control); }, "the queue did not park at the unreleased REWIND");
    check(!AgcDriverRewindTailsUnread_nid_postfix(), "a tail behind an unreleased REWIND counts as unread");
    release(control);
    const bool held = output->WaitUntilHeld();
    const bool secondUnread = AgcDriverRewindTailsUnread_nid_postfix();
    output->Open();
    AgcDriverWaitIdle_nid_postfix();
    check(held, "the first submission's tail did not wait for flip room");
    check(secondUnread, "after the first of two submissions sharing a REWIND buffer copied its tail, the second submission's unread copy of the same tail was forgotten");
    check(!AgcDriverRewindTailsUnread_nid_postfix(), "a tail counts as unread after both submissions copied it");
    check(output->ready.load() == 2, "the flips in both copies of the tail did not run");
}


void testSettledBesideReleasedTail() {
    const auto layout = allocate();
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);
    AgcDriverTrackRewindTails_nid_postfix();
    AgcDriver::UnsettledState idle;
    AgcDriverUnsettledState_nid_postfix(&idle);
    check(idle.runningCount == 0 && idle.buildCount == 0 && idle.runningWorkers == 0 && !idle.drawPipelineBusy && !idle.drawFinisherBusy, "the idle driver reported running work or pipeline builds");
    auto* const control = submitRewound(layout.firstCommands, [](CommandBuffer&) {}, [&](CommandBuffer& buffer) { writeDone(buffer, layout.label); });
    waitUntil([&] { return parkedOn(control); }, "the queue did not park at the unreleased REWIND");
    AgcDriver::UnsettledState parked;
    AgcDriverUnsettledState_nid_postfix(&parked);
    check(parked.runningCount == 0 && parked.buildCount == 0, "a queue parked at an unreleased REWIND was reported as running");
    check(AgcDriverHoldSettled_nid_postfix(10000), "the driver did not settle with its queue parked at an unreleased REWIND");
    release(control);
    const bool settledUnread = AgcDriverSettled_nid_postfix();
    AgcDriverReleaseSettled_nid_postfix();
    check(!settledUnread, "the driver counted as settled while a released REWIND tail was unread, so a replay holding it would wait for a tail its queue cannot copy");
    const bool settled = AgcDriverHoldSettled_nid_postfix(10000);
    const bool unread = AgcDriverRewindTailsUnread_nid_postfix();
    AgcDriverReleaseSettled_nid_postfix();
    check(settled, "the driver did not settle once its queue could copy the released REWIND tail");
    check(!unread, "a settled hold was taken while a released REWIND tail was unread");
    AgcDriverWaitIdle_nid_postfix();
    check(std::atomic_ref<std::uint32_t>(*layout.label).load() == Done, "the driver did not run the released REWIND tail");
    const auto noneRunning = [] {
        AgcDriver::UnsettledState finished;
        AgcDriverUnsettledState_nid_postfix(&finished);
        return finished.runningCount == 0;
    };
    waitUntil(noneRunning, "a queue that finished its submission was still reported as running", std::chrono::seconds(10));

    constexpr std::uint32_t ComputeQueue = 0x20;
    auto compute = commands(layout.secondCommands);
    sceAgcAcbDmaData(&compute, DmaMemory, 0, at(layout.secondTarget), DmaMemory, 0, at(layout.source), DataBytes, 0, 1);
    Packet copy{layout.secondCommands, static_cast<std::uint32_t>(compute.cursor_up - layout.secondCommands), 0, {}};
    AgcDriver::UnsettledState blocked;
    {
        std::lock_guard held(AgcDriver::GuestMemory::GpuMutex());
        check(sceAgcDriverSubmitAcb(ComputeQueue, &copy) == 0, "compute submission failed");
        waitUntil([&] {
            blocked = {};
            AgcDriverUnsettledState_nid_postfix(&blocked);
            return blocked.running[0].executing;
        }, "a queue blocked inside its submission was not reported as executing", std::chrono::seconds(10));
    }
    check(blocked.runningCount == 1 && blocked.running[0].queue == ComputeQueue && blocked.running[0].dword == 0 && blocked.running[0].opcode == 0x50, "the driver did not name only the blocked compute queue and its DMA_DATA packet");
    AgcDriverWaitIdle_nid_postfix();
    waitUntil(noneRunning, "the compute queue was still reported as running after its submission finished", std::chrono::seconds(10));
}

void testFillClearedBeforeRange(const std::filesystem::path& tool) {
    constexpr std::uint32_t Filled = 0x5a5a5a5au;
    const auto layout = allocate();
    auto output = std::make_shared<Output>();
    AgcDriverRegisterVideoOutput_nid_postfix(Handle, output);

    flip();
    auto* const block = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(BlockBytes, 65536));
    check(block != nullptr, "cannot allocate guest memory");
    GuestArena::GuestArenaCommit_nid_postfix(block, BlockBytes, 0x04, BlockBytes);
    auto graphics = commands(layout.firstCommands);
    sceAgcDcbDmaData(&graphics, 0, DmaMemory, 0, at(block), 2, 0, Filled, BlockBytes, 0, 1, 0);
    writeDone(graphics, layout.label);
    Packet packet{layout.firstCommands, static_cast<std::uint32_t>(graphics.cursor_up - layout.firstCommands), 0, {}};
    check(sceAgcDriverSubmitDcb(&packet) == 0, "graphics submission failed");
    AgcDriverWaitIdle_nid_postfix();
    check(*reinterpret_cast<const std::uint32_t*>(block) == Filled, "the driver did not fill the block");
    std::memset(block, 0, BlockBytes);
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(block, BlockBytes, true, true, true);
    }
    copy(layout.secondCommands, CommandBytes, block, layout.firstTarget, layout.label);
    flip();
    flip();
    AgcDriverWaitIdle_nid_postfix();
    check(replayed(tool, checkCapture(0), layout.firstTarget, DataBytes) == std::vector<std::byte>(DataBytes), "the replay copied the GPU fill of a block the title cleared before its range was first recorded");
}
}

int main(int argc, char** argv) {
    const std::string mode = argc == 3 ? argv[2] : "";
    const std::map<std::string, void (*)(const std::filesystem::path&)> rewound{
        {"rewind_store", testStoreAfterGatedCopy}, {"store_idle", testStoreAfterGatedCopyIdle}, {"store_idle_rewind", testStoreAfterRewoundCopyIdle}, {"store_idle_unwatched", testUnwatchedStoreBeforeReservation}, {"store_second_wait", testStoreBeforeSecondWaitOnGate}, {"rewind_copy", testCopyInFlightAtDelta}, {"rewind_copy_held", testStoreBesideHeldCopy}, {"rewind_compute", testComputeWaitBehindRewind}, {"rewind_release", testReleaseDuringDelta}, {"rewind_fill", testFilledRewindTail}, {"rewind_split", testRewindFilledAcrossChunks}, {"wait_label", testLabelFromLaterSubmission}, {"busy_start", testBusyStart}, {"gpu_store", testGpuStoreBehindRewind}, {"gpu_store_half", testGpuStoreOverHalfLabel}, {"gpu_fill", testFillRewrittenByTitle}, {"gpu_fill_half", testFillWordHalfStored}, {"gpu_restore_cached", testGpuFillRestoredToCachedValue}, {"unwatched_start", testInitiallyUnwatchedTitleStores}, {"unwatched_late", testLaterUnwatchedTitleStores}, {"unwatched_shared", testSharedTitleStores}, {"section_once", testUnchangedSectionStoredOnce}, {"partly_watched_once", testPartlyWatchedBlockOnce}, {"gpu_cleared", testFillClearedBeforeRange}, {"fence_reuse", testFenceReused}, {"busy_queue", testQueueBusyPastPacing}, {"held_label_byte", testHeldLabelByte}, {"held_shared_byte", testHeldSharedByte}, {"held_unrestored_bytes", testHeldUnrestoredBytes}, {"rewind_page", testRewindPageRestored}, {"allocation_ranges", testRegisteredRangeBoundaries}, {"gpu_only", testGpuOnlyRange}, {"rewind_after_last_call", testRewindReleasedAfterLastCall}, {"rewind_release_gpu_store", testReleaseDeltaKeepsControl}, {"unfinished_exit", testUnfinishedReplayExits},
        {"capture_driver_failure", [](const std::filesystem::path& tool) { testCaptureStoppedByFailure(tool, false); }},
        {"capture_terminated", [](const std::filesystem::path& tool) { testCaptureStoppedByFailure(tool, true); }},
        {"direct_memory_aliases", testDirectMemoryAliases},
        {"direct_memory_alias_labels", testAliasLabelByte},
        {"capture_multiline_failure", testCaptureStoppedByMultilineFailure},
        {"capture_long_failure", testCaptureStoppedByLongFailure}};
    const std::map<std::string, void (*)(const std::filesystem::path&)> restored{
        {"rewind_chained", testChainedRewindGates}, {"rewind_page_start", testRewindControlAtPageStart}, {"rewind_zero_control", testZeroRewindControlRewritten}, {"rewind_zero_control_parked", testZeroRewindControlRestoredAtPark}, {"rewind_in_order", testEarlyReleaseRestoredInOrder}, {"rewind_kept_words", testRewindControlsKeptAnywhere}, {"multisample_depth", testMultisampleDepthPasses}, {"multisample_depth_faults", testMultisampleDepthFaults}, {"passes", testPassRecord}, {"single_sample_depth", testSingleSampleDepthPasses}, {"depth_before_capture", [](const std::filesystem::path& tool) { testDepthDrawnBeforeCapture(tool, DepthCapture::Plain); }}, {"depth_unobserved_stencil_before_capture", [](const std::filesystem::path& tool) { testDepthDrawnBeforeCapture(tool, DepthCapture::UnobservedStencil); }}, {"depth16_before_capture", [](const std::filesystem::path& tool) { testDepthDrawnBeforeCapture(tool, DepthCapture::Plain16); }}, {"depth16_stored_before_capture", [](const std::filesystem::path& tool) { testDepthDrawnBeforeCapture(tool, DepthCapture::Stored16); }}, {"depth16_unobserved_before_capture", [](const std::filesystem::path& tool) { testDepthDrawnBeforeCapture(tool, DepthCapture::Unobserved16); }}, {"depth16_rebound_before_capture", [](const std::filesystem::path& tool) { testDepthDrawnBeforeCapture(tool, DepthCapture::Rebound16); }}, {"depth16_redrawn_before_capture", [](const std::filesystem::path& tool) { testDepthDrawnBeforeCapture(tool, DepthCapture::Redrawn16); }}, {"depth16_late_before_capture", [](const std::filesystem::path& tool) { testDepthDrawnBeforeCapture(tool, DepthCapture::Late16); }}, {"depth16_late_unobserved_before_capture", [](const std::filesystem::path& tool) { testDepthDrawnBeforeCapture(tool, DepthCapture::LateUnobserved16); }}, {"depth16_cleared_before_capture", [](const std::filesystem::path& tool) { testDepthDrawnBeforeCapture(tool, DepthCapture::Cleared16); }}, {"depth16_cleared_first_before_capture", [](const std::filesystem::path& tool) { testDepthDrawnBeforeCapture(tool, DepthCapture::ClearedFirst16); }}, {"depth16_seeded_before_capture", [](const std::filesystem::path& tool) { testDepthDrawnBeforeCapture(tool, DepthCapture::Seeded16); }}, {"depth16_unwatched_before_capture", [](const std::filesystem::path& tool) { testDepthDrawnBeforeCapture(tool, DepthCapture::Unwatched16); }}, {"depth16_taken_before_capture", [](const std::filesystem::path& tool) { testDepthDrawnBeforeCapture(tool, DepthCapture::Taken16); }}, {"depth_slice_before_capture", [](const std::filesystem::path& tool) { testDepthDrawnBeforeCapture(tool, DepthCapture::Slice); }}, {"depth16_slice_before_capture", [](const std::filesystem::path& tool) { testDepthDrawnBeforeCapture(tool, DepthCapture::Slice16); }}, {"depth_unswizzled_stencil_before_capture", [](const std::filesystem::path& tool) { testDepthDrawnBeforeCapture(tool, DepthCapture::UnswizzledStencil); }}, {"depth_disk_low_before_capture", [](const std::filesystem::path& tool) { testDepthDrawnBeforeCapture(tool, DepthCapture::DiskLow); }}, {"depth_refused_before_capture", [](const std::filesystem::path& tool) { testDepthDrawnBeforeCapture(tool, DepthCapture::Refused); }}};
    if (argc != 2 && !(argc == 3 && (mode == "concurrent" || mode == "subpage" || mode == "pipelines" || mode == "reservation_error" || mode == "resumed_without_start" || mode == "rewind" || mode == "rewind_reuse" || mode == "rewind_shared_tail" || mode == "rewind_settled_tail" || rewound.contains(mode) || restored.contains(mode)))) {
        std::fprintf(stderr, "usage: agc_driver_frame_replay_tests <agc_frame_replay> [concurrent|subpage|pipelines|reservation_error|resumed_without_start|rewind|rewind_store|store_idle|store_idle_rewind|store_idle_unwatched|store_second_wait|rewind_copy|rewind_compute|rewind_release|rewind_fill|rewind_split|wait_label|busy_start|gpu_store|gpu_store_half|gpu_fill|gpu_fill_half|gpu_restore_cached|unwatched_start|unwatched_late|unwatched_shared|section_once|partly_watched_once|gpu_cleared|fence_reuse|busy_queue|held_label_byte|held_shared_byte|held_unrestored_bytes|rewind_reuse|rewind_shared_tail|rewind_settled_tail|rewind_page|rewind_chained|rewind_page_start|rewind_zero_control|rewind_zero_control_parked|rewind_in_order|rewind_kept_words|multisample_depth|multisample_depth_faults|single_sample_depth|depth_before_capture|depth16_before_capture|allocation_ranges|gpu_only|passes|rewind_after_last_call|rewind_release_gpu_store|unfinished_exit|capture_driver_failure|capture_terminated|capture_multiline_failure|capture_long_failure]\n");
        return 2;
    }
    int status = 0;
    try {
        if (!OpenVulkanTestDevice()) return VulkanTestSkipped;
        if (const auto test = rewound.find(mode); test != rewound.end()) {
            try {
                AgcDriver::DriverDetail::DriverTestAccess::OpenDevice();
            } catch (const std::exception& error) {
                if (std::getenv("ANYPS5_REQUIRE_VULKAN") != nullptr) throw;
                throw Inconclusive(std::string("no usable Vulkan device: ") + error.what());
            }
            test->second(argv[1]);
        } else if (mode == "concurrent") {
            testConcurrentCopies(argv[1]);
            testConcurrentRecords(argv[1]);
        } else if (mode == "subpage") testSubpageRanges(argv[1]);
        else if (mode == "reservation_error") testReservationError(argv[1]);
        else if (mode == "resumed_without_start") testResumedWithoutStart(argv[1]);
        else if (mode == "rewind") testParkedRewindReplays(argv[1]);
        else if (mode == "rewind_reuse") testRewindTargetReuse(argv[1]);
        else if (mode == "rewind_shared_tail") testSharedRewindTail();
        else if (mode == "rewind_settled_tail") testSettledBesideReleasedTail();
        else if (const auto test = restored.find(mode); test != restored.end()) test->second(argv[1]);
        else testCaptureAndReplay(argv[1], mode == "pipelines");
    } catch (const Inconclusive& error) {
        std::printf("skipped, %s\n", error.what());
        status = 77;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "FAILED: %s\n", error.what());
        status = 1;
    }
    const std::string injected = injectedFailure(mode);
    try {
        AgcDriverShutdown_nid_postfix();
        if (!injected.empty() && status == 0) {
            std::fprintf(stderr, "FAILED shutdown: the injected driver failure was not propagated\n");
            return 1;
        }
    } catch (const std::exception& error) {
        if (injected.empty() || error.what() != injected) {
            std::fprintf(stderr, "FAILED shutdown: %s\n", error.what());
            return 1;
        }
    }
    if (status != 0) return status;
    std::puts("frame replay tests passed");
    return 0;
}
