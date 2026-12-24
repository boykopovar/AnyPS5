#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp"
#include "prx/libSceAgcDriver/Execution/include/PresentationPass.hpp"
#include "prx/libSceAgcDriver/Execution/include/ToneMapLuminance.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GpuColorTransfer.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureDetiler.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libSceAgcDriver/Submit/include/Acb.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif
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
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace AgcDriver {

struct PerformanceTraceTestAccess {
    static std::mutex& GpuMutex() { return PerformanceTrace::gpuMutex; }
    static bool Buffering() { return PerformanceTrace::buffering.load(); }
};

}

namespace {

using AgcDriver::PerformanceTrace;
using AgcDriver::TransferBytes;
using AgcDriver::TransferReason;
using AgcDriver::TransferReasonNames;

constexpr std::uint32_t Lanes = 64;
constexpr std::uint32_t BufferBytes = Lanes * 4u;
constexpr std::uint32_t ComputeQueue = 0x20;
constexpr std::size_t BlockBytes = 65536;
constexpr std::uint32_t Format32Float = 22;

alignas(256) constexpr std::array<std::uint32_t, 5> StoreOne{0x34020082u, 0x4a040081u, 0xe0701000u, 0x80000201u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 7> CopyCode{0x34020082u, 0xe0301000u, 0x80000201u, 0xbf8c3f70u, 0xe0701000u, 0x80010201u, 0xbf810000u};
alignas(4096) constexpr std::array<std::uint32_t, Lanes> MirroredInput = [] {
    std::array<std::uint32_t, Lanes> values{};
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) values[lane] = lane * 11u + 3u;
    return values;
}();

void check(bool condition, const std::string& what) {
    if (!condition) throw std::runtime_error("transfer bytes summary: " + what);
}

std::uint64_t at(const TransferBytes& bytes, TransferReason reason) {
    return bytes[static_cast<std::size_t>(reason)];
}

std::uint64_t total(const TransferBytes& bytes) {
    std::uint64_t sum = 0;
    for (const auto value : bytes) sum += value;
    return sum;
}

std::string describe(const TransferBytes& bytes) {
    std::string text;
    for (std::size_t index = 0; index < bytes.size(); ++index) text += " " + std::string(TransferReasonNames[index]) + "=" + std::to_string(bytes[index]);
    return text;
}

class GuestBlock {
public:
    explicit GuestBlock(std::size_t bytes) : bytes(bytes) {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, BlockBytes));
        if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, bytes, PAGE_READWRITE, bytes);
#else
        void* mapped = mmap(nullptr, bytes + BlockBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped != MAP_FAILED) {
            const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
            const auto aligned = (begin + BlockBytes - 1) & ~(static_cast<std::uintptr_t>(BlockBytes) - 1);
            if (aligned != begin) munmap(mapped, aligned - begin);
            if (aligned + bytes != begin + bytes + BlockBytes) munmap(reinterpret_cast<void*>(aligned + bytes), begin + BlockBytes - aligned);
            block = reinterpret_cast<std::uint8_t*>(aligned);
            if (AgcDriver::GuestMemory::WriteWatched()) GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, bytes);
        }
#endif
        check(block != nullptr, "cannot allocate a guest block");
        std::memset(block, 0, bytes);
        GuestAllocations::Mutation().Add(block, bytes, true, true, true);
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint8_t* Data() { return block; }

private:
    std::uint8_t* block = nullptr;
    std::size_t bytes = 0;
};

void StorageImage(AgcDriver::VulkanDevice& device) {
    using namespace AgcDriver::Graphics;
    GuestTextureResource resource{};
    resource.width = 128;
    resource.height = 128;
    resource.mipCount = 1;
    resource.tileMode = TextureTileMode::kStandard64KB;
    resource.dimension = TextureDimension::k2D;
    resource.format = Format32Float;
    resource.dstSelX = 4;
    resource.dstSelY = 5;
    resource.dstSelZ = 6;
    resource.dstSelW = 7;
    const auto geometry = DescribeSurface(resource);
    check(geometry.guestBytes != 0 && geometry.guestBytes < (1u << 20u), "the storage image fixture is not under 1 MiB");

    static GuestBlock block(static_cast<std::size_t>(geometry.guestBytes));
    resource.baseAddress = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(block.Data()));
    for (std::size_t index = 0; index < geometry.guestBytes; ++index) block.Data()[index] = static_cast<std::uint8_t>(index * 7u + 1u);
    AgcDriver::GuestMemory::CollectWrites(resource.baseAddress, static_cast<std::size_t>(geometry.guestBytes));
    AgcDriver::GuestMemory::BumpCollectEpoch();

    auto context = device.graphicsContext();
    TextureDetiler detiler(context);
    context.detiler = &detiler;

    const auto beforeUpload = PerformanceTrace::TransferredBytes();
    const auto texture = StorageTexture::Create(context, detiler, resource, 0);
    device.WaitIdle();
    const auto uploaded = AgcDriver::TransferBytesSince(PerformanceTrace::TransferredBytes(), beforeUpload);
    check(at(uploaded, TransferReason::DetileUpload) == geometry.guestBytes, "creating a storage image of " + std::to_string(geometry.guestBytes) + " bytes counted" + describe(uploaded));

    texture->MarkDirty();
    const auto beforeStore = PerformanceTrace::TransferredBytes();
    check(StorageTexture::FlushPending(resource.baseAddress, static_cast<std::size_t>(geometry.guestBytes), nullptr, "test"), "the dirty storage image was not flushed");
    device.WaitIdle();
    const auto stored = AgcDriver::TransferBytesSince(PerformanceTrace::TransferredBytes(), beforeStore);
    check(at(stored, TransferReason::StorageImageWriteBack) == geometry.guestBytes, "writing back a storage image of " + std::to_string(geometry.guestBytes) + " bytes counted" + describe(stored));
    std::printf("transfer bytes summary: storage image upload and write-back of %llu bytes counted\n", static_cast<unsigned long long>(geometry.guestBytes));
}

void PresentUploads(AgcDriver::VulkanDevice& device) {
    using namespace AgcDriver::Graphics;
    constexpr std::uint32_t Width = 64;
    constexpr std::uint32_t Height = 48;
    constexpr std::uint64_t Bgra8 = 0x8000000000000000ull;
    const auto context = device.graphicsContext();

    const ColorTargetLayout layout(Width, Height, ColorTileMode::RenderTarget);
    check(layout.Bytes() == BlockBytes && layout.Alignment() <= BlockBytes, "the display buffer fixture is not one 64 KiB block");
    static GuestBlock display(BlockBytes);
    GpuColorTransfer transfer(context);
    const auto beforeDisplay = PerformanceTrace::TransferredBytes();
    transfer.Upload(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(display.Data())), Width, Height, ColorTileMode::RenderTarget);
    const auto displayed = AgcDriver::TransferBytesSince(PerformanceTrace::TransferredBytes(), beforeDisplay);
    check(at(displayed, TransferReason::PresentUpload) == BlockBytes && total(displayed) == BlockBytes, "uploading a display buffer of " + std::to_string(BlockBytes) + " bytes counted" + describe(displayed));

    AgcDriver::PresentationPass planes(context, 1);
    const std::vector<std::byte> texels(static_cast<std::size_t>(Width) * Height * 4u, std::byte{0x40});
    for (int present = 0; present < 2; ++present) {
        const auto beforePlane = PerformanceTrace::TransferredBytes();
        {
            CommandBatch batch(context);
            planes.BindTexels(0, batch.Handle(), texels, Width, Height, Bgra8, AgcDriver::SdrToneMapLuminanceNits);
            batch.SubmitAndWait();
        }
        const auto plane = AgcDriver::TransferBytesSince(PerformanceTrace::TransferredBytes(), beforePlane);
        check(at(plane, TransferReason::PresentUpload) == texels.size() && total(plane) == texels.size(), "present " + std::to_string(present + 1) + " of an overlay plane of " + std::to_string(texels.size()) + " bytes counted" + describe(plane));
        planes.Release(0);
    }
    std::printf("transfer bytes summary: a display buffer of %llu bytes and an overlay plane of %llu bytes per present counted as present_upload\n", static_cast<unsigned long long>(BlockBytes), static_cast<unsigned long long>(texels.size()));
}

std::uint32_t* NewBuffer() {
    static std::vector<std::unique_ptr<GuestBlock>> blocks;
    blocks.push_back(std::make_unique<GuestBlock>(BlockBytes));
    return reinterpret_cast<std::uint32_t*>(blocks.back()->Data());
}

void Register(const std::uint32_t* code, std::size_t bytes) {
    Shader shader{};
    shader.file_header = 0x34333231;
    shader.version = 0x18;
    shader.header_size = sizeof(Shader);
    shader.shader_size = static_cast<std::uint32_t>(bytes);
    shader.code = code;
    AgcDriverRegisterShader_nid_postfix(&shader);
}

void Submit(std::vector<std::uint32_t>& words) {
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    check(sceAgcDriverSubmitAcb(ComputeQueue, &packet) == 0, "submission failed");
    AgcDriverWaitIdle_nid_postfix();
}

std::vector<std::uint32_t> StoreDispatch(std::uint32_t* target) {
    const auto data = reinterpret_cast<std::uintptr_t>(target);
    const auto codeAddress = reinterpret_cast<std::uintptr_t>(StoreOne.data());
    return {
        0xc0037600u, 0x207u, Lanes, 1u, 1u,
        0xc0017600u, 0x213u, 4u << 1u,
        0xc0047600u, 0x240u, static_cast<std::uint32_t>(data), static_cast<std::uint32_t>((data >> 32u) & 0xffffu), BufferBytes, 0x31016facu,
        0xc0027600u, 0x20cu, static_cast<std::uint32_t>(codeAddress >> 8u), static_cast<std::uint32_t>(codeAddress >> 40u),
        0xc0031500u, 1u, 1u, 1u, 0x8041u,
    };
}

std::vector<std::uint32_t> CopyDispatch(std::uint32_t* source, std::uint32_t* target) {
    const auto from = reinterpret_cast<std::uintptr_t>(source);
    const auto to = reinterpret_cast<std::uintptr_t>(target);
    const auto codeAddress = reinterpret_cast<std::uintptr_t>(CopyCode.data());
    return {
        0xc0037600u, 0x207u, Lanes, 1u, 1u,
        0xc0017600u, 0x213u, 8u << 1u,
        0xc0087600u, 0x240u, static_cast<std::uint32_t>(from), static_cast<std::uint32_t>((from >> 32u) & 0xffffu), BufferBytes, 0x31016facu,
        static_cast<std::uint32_t>(to), static_cast<std::uint32_t>((to >> 32u) & 0xffffu), BufferBytes, 0x31016facu,
        0xc0027600u, 0x20cu, static_cast<std::uint32_t>(codeAddress >> 8u), static_cast<std::uint32_t>(codeAddress >> 40u),
        0xc0031500u, 1u, 1u, 1u, 0x8041u,
    };
}

void CheckStored(std::uint32_t* target, std::uint32_t expected(std::uint32_t), const std::string& what) {
    AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(target), BufferBytes);
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
        const auto value = std::atomic_ref<std::uint32_t>(target[lane]).load(std::memory_order_acquire);
        check(value == expected(lane), what + ": lane " + std::to_string(lane) + " is " + std::to_string(value));
    }
}

void Untraced() {
    auto* target = NewBuffer();
    const auto before = PerformanceTrace::TransferredBytes();
    auto words = StoreDispatch(target);
    Submit(words);
    CheckStored(target, [](std::uint32_t lane) { return lane + 1u; }, "untraced store");
    const auto after = PerformanceTrace::TransferredBytes();
    check(after == before, "bytes were counted while no trace switch was set:" + describe(AgcDriver::TransferBytesSince(after, before)));
    std::puts("transfer bytes summary: nothing counted while no trace switch was set");
}

void MirroredInputs(TransferBytes& moved) {
    GuestAllocations::Mutation().RegisterMainImage();
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(MirroredInput.data()));
    std::uint64_t rangeBytes = 0;
    for (const auto& range : GuestAllocations::GuestAllocationsAcquire_nid_postfix()) {
        if (range->address > address || address - range->address >= range->bytes) continue;
        check(range->readable && !range->HostWritable() && !range->releasable, "the read-only input does not lie in a read-only image range");
        rangeBytes = range->bytes;
    }
    check(rangeBytes != 0, "the read-only input lies in no registered image range");
    auto* source = const_cast<std::uint32_t*>(MirroredInput.data());
    for (int use = 0; use < 2; ++use) {
        auto* target = NewBuffer();
        const auto before = PerformanceTrace::TransferredBytes();
        auto copies = CopyDispatch(source, target);
        Submit(copies);
        CheckStored(target, [](std::uint32_t lane) { return lane * 11u + 3u; }, "mirrored input, use " + std::to_string(use + 1));
        const auto bytes = AgcDriver::TransferBytesSince(PerformanceTrace::TransferredBytes(), before);
        const auto expected = use == 0 ? rangeBytes : 0;
        check(at(bytes, TransferReason::InputMirror) == expected, "use " + std::to_string(use + 1) + " of an input mirror over an image range of " + std::to_string(rangeBytes) + " bytes counted" + describe(bytes));
        for (std::size_t index = 0; index < moved.size(); ++index) moved[index] += bytes[index];
    }
    std::printf("transfer bytes summary: an input mirror of %llu bytes counted once and not again while unchanged\n", static_cast<unsigned long long>(rangeBytes));
}

TransferBytes Traced() {
    TransferBytes moved{};
    auto* staged = NewBuffer();
    std::memset(staged, 0xff, BufferBytes);
    const auto beforeStaged = PerformanceTrace::TransferredBytes();
    auto stores = StoreDispatch(staged);
    Submit(stores);
    CheckStored(staged, [](std::uint32_t lane) { return lane + 1u; }, "staged store");
    const auto stagedBytes = AgcDriver::TransferBytesSince(PerformanceTrace::TransferredBytes(), beforeStaged);
    check(at(stagedBytes, TransferReason::StagingCopyIn) == BufferBytes, "a written buffer of " + std::to_string(BufferBytes) + " bytes counted" + describe(stagedBytes));
    check(at(stagedBytes, TransferReason::StagingCopyBack) == BufferBytes, "a written buffer of " + std::to_string(BufferBytes) + " bytes counted" + describe(stagedBytes));
    for (std::size_t index = 0; index < moved.size(); ++index) moved[index] += stagedBytes[index];

    auto* source = NewBuffer();
    auto* target = NewBuffer();
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) source[lane] = lane * 3u + 5u;
    const auto beforeCopy = PerformanceTrace::TransferredBytes();
    auto copies = CopyDispatch(source, target);
    Submit(copies);
    CheckStored(target, [](std::uint32_t lane) { return lane * 3u + 5u; }, "copied input");
    const auto copyBytes = AgcDriver::TransferBytesSince(PerformanceTrace::TransferredBytes(), beforeCopy);
    const auto input = at(copyBytes, TransferReason::BufferUpload) + at(copyBytes, TransferReason::InputMirror) + at(copyBytes, TransferReason::StagingCopyIn) + at(copyBytes, TransferReason::HostImportBound);
    check(input >= 2u * BufferBytes, "a read and a written buffer of " + std::to_string(BufferBytes) + " bytes each reached the GPU with only" + describe(copyBytes));
    for (std::size_t index = 0; index < moved.size(); ++index) moved[index] += copyBytes[index];
    std::puts("transfer bytes summary: staging copy-in, copy-back and input bytes of buffers under 1 MiB counted");
    MirroredInputs(moved);
    return moved;
}

void CheckSummaryLine(const TransferBytes& moved) {
    AgcDriver::TraceSummary summary;
    summary.commit = "test";
    summary.transferBytes = moved;
    const auto origin = std::chrono::steady_clock::time_point{};
    const std::vector<std::chrono::steady_clock::time_point> presents{origin, origin + std::chrono::milliseconds(16), origin + std::chrono::milliseconds(32)};
    const auto line = AgcDriver::TraceFormat::Summary(summary, {}, presents);
    std::uint64_t total = 0;
    for (std::size_t index = 0; index < moved.size(); ++index) {
        total += moved[index];
        const auto field = "\"" + std::string(TransferReasonNames[index]) + "\":" + std::to_string(moved[index]);
        check(line.find("\"transfer_bytes\":{") != std::string::npos && line.find(field) != std::string::npos, "the summary line has no " + field + ": " + line);
    }
    check(line.find("\"total\":" + std::to_string(total) + "}") != std::string::npos, "the summary line's transfer total is not " + std::to_string(total) + ": " + line);
    char perPresent[64];
    std::snprintf(perPresent, sizeof perPresent, "\"staging_copy_in\":%.3f", static_cast<double>(at(moved, TransferReason::StagingCopyIn)) / 2.0);
    check(line.find(perPresent) != std::string::npos, std::string("the summary line has no ") + perPresent + ": " + line);
}

int ClosingWindow() {
    const auto directory = std::filesystem::temp_directory_path() / ("aps5-transfer-bytes-closing-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
#ifdef _WIN32
    check(_wputenv_s(L"APS5_TRACE_DIR", directory.c_str()) == 0, "cannot set the trace directory");
#else
    check(setenv("APS5_TRACE_DIR", directory.c_str(), 1) == 0, "cannot set the trace directory");
#endif
    const auto device = OpenVulkanTestDevice();
    double gpuNs = 0;
    std::chrono::steady_clock::time_point cpu;
    if (!device || !device->CalibrateClock(gpuNs, cpu)) {
        if (device) std::puts("transfer bytes summary: skipped, the device does not report calibrated timestamps, so a closing window cannot be held");
        std::filesystem::remove_all(directory);
        return VulkanTestSkipped;
    }
    PerformanceTrace::Present(1, 1, device.get());
    check(PerformanceTrace::Recording() && AgcDriver::PerformanceTraceTestAccess::Buffering(), "the first present did not open the window");
    const auto before = PerformanceTrace::TransferredBytes();
    PerformanceTrace::Transferred(TransferReason::StagingCopyIn, 4096);
    {
        std::unique_lock hold(AgcDriver::PerformanceTraceTestAccess::GpuMutex());
        std::jthread presenter([&] { PerformanceTrace::Present(1, 1, device.get()); });
        while (AgcDriver::PerformanceTraceTestAccess::Buffering()) std::this_thread::yield();
        PerformanceTrace::Transferred(TransferReason::StagingCopyIn, 512);
        hold.unlock();
    }
    const auto moved = AgcDriver::TransferBytesSince(PerformanceTrace::TransferredBytes(), before);
    check(at(moved, TransferReason::StagingCopyIn) == 4608, "the copy made while the window closed was not counted:" + describe(moved));
    PerformanceTrace::StopOutput();
    std::string line;
    {
        std::ifstream file(directory / "aps5-summary.jsonl");
        std::getline(file, line);
    }
    check(line.find("\"transfer_bytes\":{") != std::string::npos && line.find("\"staging_copy_in\":4096,") != std::string::npos && line.find("\"total\":4096}") != std::string::npos, "the closed window's line does not count exactly the 4096 bytes copied inside it: " + line);
    std::filesystem::remove_all(directory);
    std::puts("transfer bytes closing window test passed");
    return 0;
}

}

int main(int argc, char** argv) {
    try {
        if (argc > 1) {
            check(std::string(argv[1]) == "closing", std::string("unknown mode ") + argv[1]);
            return ClosingWindow();
        }
#ifdef _WIN32
        _putenv_s("APS5_WRITTEN_SHADOW_MIN_KIB", "0");
        _putenv_s("APS5_NO_DISPATCH_RELOCATION", "1");
#else
        setenv("APS5_WRITTEN_SHADOW_MIN_KIB", "0", 1);
        setenv("APS5_NO_DISPATCH_RELOCATION", "1", 1);
#endif
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            PerformanceTrace::SetOverlayTotals(true);
            StorageImage(*device);
            PresentUploads(*device);
            PerformanceTrace::SetOverlayTotals(false);
            if (device->graphicsContext().hostImportAlignment == 0) {
                std::puts("transfer bytes summary: skipped, the device has no host memory import, so written buffers are not staged");
                return VulkanTestSkipped;
            }
        }
        Register(StoreOne.data(), sizeof(StoreOne));
        Register(CopyCode.data(), sizeof(CopyCode));
        Untraced();
        PerformanceTrace::SetOverlayTotals(true);
        const auto moved = Traced();
        PerformanceTrace::SetOverlayTotals(false);
        CheckSummaryLine(moved);
        LibcRunShutdown_nid_postfix();
        std::puts("transfer bytes summary tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        try { LibcRunShutdown_nid_postfix(); } catch (...) {}
        return 1;
    }
}
