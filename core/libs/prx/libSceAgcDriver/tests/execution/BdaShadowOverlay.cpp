#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/UnitShadow.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "Recompiler.hpp"
#include "HostImportWatch.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <io.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <mutex>
#include <semaphore>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using AgcDriver::Graphics::PublishReason;
using AgcDriver::Graphics::PublishScope;
using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

class StderrCapture {
public:
    StderrCapture() {
        std::fflush(stderr);
        file = std::tmpfile();
        Require(file != nullptr, "cannot open a temporary file for stderr");
#ifdef _WIN32
        saved = _dup(_fileno(stderr));
        _dup2(_fileno(file), _fileno(stderr));
#else
        saved = dup(fileno(stderr));
        dup2(fileno(file), fileno(stderr));
#endif
    }

    ~StderrCapture() {
        if (saved != -1) static_cast<void>(Finish());
    }

    StderrCapture(const StderrCapture&) = delete;
    StderrCapture& operator=(const StderrCapture&) = delete;

    std::string Finish() {
        if (saved == -1) return {};
        std::fflush(stderr);
#ifdef _WIN32
        _dup2(saved, _fileno(stderr));
        _close(saved);
#else
        dup2(saved, fileno(stderr));
        close(saved);
#endif
        saved = -1;
        std::rewind(file);
        std::string text;
        char buffer[4096];
        for (std::size_t read = 0; (read = std::fread(buffer, 1, sizeof(buffer), file)) != 0;) text.append(buffer, read);
        std::fclose(file);
        file = nullptr;
        std::fwrite(text.data(), 1, text.size(), stderr);
        return text;
    }

private:
    std::FILE* file = nullptr;
    int saved = -1;
};

constexpr std::uint32_t Threads = 1;
constexpr std::size_t BlockBytes = 1u << 20u;
constexpr std::uint64_t Unit = 65536;
constexpr std::size_t PartialShadowBytes = 4096;
constexpr std::uint32_t InitialUnit1 = 0x11111111u;
constexpr std::uint32_t ShadowUnit1 = 0x5A5A5A5Au;
constexpr std::uint32_t BdaWrite1 = 0xCAFEBABEu;
constexpr std::uint32_t InitialUnit2 = 0x22222222u;
constexpr std::uint32_t ShadowUnit2 = 0x33333333u;
constexpr std::uint32_t BdaWrite2 = 0xDEADBEEFu;
constexpr std::uint64_t Unit1StoreOffset = 64;
constexpr std::uint64_t Unit2ReadOffset = 8192;
constexpr std::uint32_t InitialUnit4 = 0x44444444u;
constexpr std::uint32_t ShadowUnit4 = 0x4B4B4B4Bu;

alignas(256) constexpr std::array<std::uint32_t, 12> LoadTwoCode{
    0x7e020280u, 0x7e0a0284u,
    0xdc308000u, 0x03000001u,
    0xdc308000u, 0x04020001u,
    0xbf8c3f70u,
    0xe0701000u, 0x80010301u,
    0xe0701000u, 0x80010405u,
    0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 12> LoadAddressAndDescriptorCode{
    0x7e020280u, 0x7e0a0284u,
    0xdc308000u, 0x03000001u,
    0xe0301000u, 0x80020401u,
    0xbf8c3f70u,
    0xe0701000u, 0x80010301u,
    0xe0701000u, 0x80010405u,
    0xbf810000u,
};

std::array<std::uint32_t, 16> MakeReadTwoAndWriteBCode(std::uint32_t writeValue) {
    return {
        0x7e020280u, 0x7e0a0284u,
        0x7e0402ffu, writeValue,
        0xdc308000u, 0x03000001u,
        0xdc308000u, 0x04020001u,
        0xbf8c3f70u,
        0xe0701000u, 0x80010301u,
        0xe0701000u, 0x80010405u,
        0xdc708000u, 0x00020201u,
        0xbf810000u,
    };
}

std::array<std::uint32_t, 9> MakeWriteAThenBCode(std::uint32_t writeValue) {
    return {
        0x7e020280u,
        0x7e0402ffu, writeValue,
        0xdc708000u, 0x00000201u,
        0xbf8c3f70u,
        0xdc708000u, 0x00020201u,
        0xbf810000u,
    };
}

class GuestBlock {
public:
    explicit GuestBlock(std::size_t bytes = BlockBytes) : bytes(bytes) {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, Unit));
        if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, bytes, PAGE_READWRITE, bytes);
#else
        void* mapped = mmap(nullptr, bytes + Unit, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped != MAP_FAILED) {
            const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
            const auto aligned = (begin + Unit - 1) & ~(Unit - 1);
            if (aligned != begin) munmap(mapped, aligned - begin);
            if (aligned + bytes != begin + bytes + Unit) munmap(reinterpret_cast<void*>(aligned + bytes), begin + Unit - aligned);
            block = reinterpret_cast<std::uint8_t*>(aligned);
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, bytes);
        }
#endif
        Require(block != nullptr, "BDA shadow overlay: cannot allocate the guest block");
        Require(AgcDriver::GuestMemory::Watched(Address(), bytes), "BDA shadow overlay: the guest block is not write-watched");
        GuestAllocations::Mutation().Add(block, bytes, true, true, true);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(block, bytes);
        GuestArena::GuestArenaRelease_nid_postfix(block, bytes);
#else
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(block, bytes);
        munmap(block, bytes);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint32_t* Words() const { return reinterpret_cast<std::uint32_t*>(block); }
    std::uint64_t Address() const { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(block)); }
    std::size_t Bytes() const { return bytes; }

private:
    std::size_t bytes = 0;
    std::uint8_t* block = nullptr;
};

#ifdef _WIN32
class SharedBlock {
public:
    explicit SharedBlock(std::size_t bytes) : bytes(bytes) {
        block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(2 * bytes, Unit));
        section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, static_cast<DWORD>(bytes), nullptr);
        Require(block != nullptr && section != nullptr, "BDA shadow overlay: cannot create the shared guest block");
        GuestArena::GuestArenaForgetSection_nid_postfix(section);
        GuestArena::GuestArenaMapDirect_nid_postfix(block, bytes, section, 0, PAGE_READWRITE);
        GuestArena::GuestArenaMapDirect_nid_postfix(block + bytes, bytes, section, 0, PAGE_READWRITE);
        GuestAllocations::Mutation mutation;
        mutation.Add(block, bytes, true, true, true);
        mutation.Add(block + bytes, bytes, true, true, true);
    }

    ~SharedBlock() {
        {
            GuestAllocations::Mutation mutation;
            mutation.Remove(block + bytes);
            mutation.Remove(block);
        }
        GuestArena::GuestArenaReset_nid_postfix(block, 2 * bytes);
        GuestArena::GuestArenaRelease_nid_postfix(block, 2 * bytes);
        GuestArena::GuestArenaForgetSection_nid_postfix(section);
        CloseHandle(section);
    }

    SharedBlock(const SharedBlock&) = delete;
    SharedBlock& operator=(const SharedBlock&) = delete;

    std::uint32_t* Words() const { return reinterpret_cast<std::uint32_t*>(block); }
    std::uint64_t Address() const { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(block)); }
    std::size_t Bytes() const { return bytes; }

private:
    std::size_t bytes = 0;
    std::uint8_t* block = nullptr;
    HANDLE section = nullptr;
};
#endif

class OutputBlock {
public:
    OutputBlock() {
#ifdef _WIN32
        block = static_cast<std::uint32_t*>(VirtualAlloc(nullptr, Unit, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint32_t*>(std::aligned_alloc(Unit, Unit));
#endif
        Require(block != nullptr, "BDA shadow overlay: cannot allocate the output block");
        GuestAllocations::Mutation().Add(block, Unit, true, true, true);
    }

    ~OutputBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        VirtualFree(block, 0, MEM_RELEASE);
#else
        std::free(block);
#endif
    }

    OutputBlock(const OutputBlock&) = delete;
    OutputBlock& operator=(const OutputBlock&) = delete;

    std::uint32_t* Data() const { return block; }

private:
    std::uint32_t* block = nullptr;
};

std::array<std::uint32_t, 4> BufferDescriptor(std::uint64_t address, std::uint32_t bytes) {
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

ShaderRecompiler::RecompileResult Compile(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, const std::vector<std::uint32_t>& userData) {
    const std::array<ShaderRecompiler::MemoryRegion, 1> regions{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, regions},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

std::vector<std::uint32_t> MakeUserData(std::uint64_t addrA, std::uint64_t addrB, const OutputBlock& output) {
    std::vector<std::uint32_t> userData(8, 0u);
    userData[0] = static_cast<std::uint32_t>(addrA);
    userData[1] = static_cast<std::uint32_t>(addrA >> 32u);
    userData[2] = static_cast<std::uint32_t>(addrB);
    userData[3] = static_cast<std::uint32_t>(addrB >> 32u);
    const auto out = BufferDescriptor(reinterpret_cast<std::uintptr_t>(output.Data()), 64u);
    std::copy(out.begin(), out.end(), userData.begin() + 4);
    return userData;
}

void ShadowFillRange(const AgcDriver::Graphics::Context& context, const AgcDriver::Graphics::HostImport& import, std::uint64_t begin, std::size_t fillBytes, std::uint32_t word) {
    using namespace AgcDriver::Graphics;
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    auto* recorder = Recorder::Active();
    Require(recorder != nullptr, "BDA shadow overlay: no active recorder");
    const auto unitBegin = begin & ~(Unit - 1u);
    const auto insideBegin = std::max(unitBegin, import.base);
    const auto insideEnd = std::min(unitBegin + Unit, import.base + import.bytes);
    AgcDriver::GuestMemory::CollectWritesUncached(insideBegin, static_cast<std::size_t>(insideEnd - insideBegin));
    const auto destination = ShadowDestinationFor(context, import, begin, begin + fillBytes);
    Require(destination.has_value(), "BDA shadow overlay: ShadowDestinationFor returned nullopt");
    const auto commands = recorder->Commands();
    recorder->Keep(destination->slab);
    context.Function<PFN_vkCmdFillBuffer>("vkCmdFillBuffer")(commands, destination->buffer, destination->offset, fillBytes, word);
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
    recorder->MarkCovered(VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
    const ShadowedRange range{begin, begin + fillBytes, destination->slab};
    MarkShadowed(import, std::span(&range, 1), AgcDriver::GuestMemory::TrackerGeneration());
    recorder->Sync();
}

void SyncRecorder() {
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    if (auto* recorder = AgcDriver::Graphics::Recorder::Active()) recorder->Sync();
}

} // namespace

int main() {
    using namespace AgcDriver::Graphics;
    try {
        auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
        if (!context.bufferDeviceAddress || context.hostImportAlignment == 0 || !UnitShadowEnabled()) {
            std::puts("skipped, BDA, host imports, or unit shadows are unavailable");
            return VulkanTestSkipped;
        }
#ifdef _WIN32
        const bool watched = GuestArena::GuestArenaWriteWatched_nid_postfix();
#else
        const bool watched = GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix();
#endif
        if (!watched) {
            std::puts("skipped, no guest write watch");
            return VulkanTestSkipped;
        }

        GuestBlock guest;
        const OutputBlock output;
        const auto unit1Begin = guest.Address() + Unit;
        const auto unit2Begin = guest.Address() + 2 * Unit;
        const auto unit3Begin = guest.Address() + 3 * Unit;
        std::fill(guest.Words() + Unit / 4u, guest.Words() + (2 * Unit) / 4u, InitialUnit1);
        std::fill(guest.Words() + (2 * Unit) / 4u, guest.Words() + (3 * Unit) / 4u, InitialUnit2);
        std::fill(guest.Words() + (3 * Unit) / 4u, guest.Words() + (4 * Unit) / 4u, InitialUnit1);
        AgcDriver::GuestMemory::CollectWritesUncached(guest.Address(), guest.Bytes());

        const HostImport* import = nullptr;
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            import = HostImportFor(context, guest.Address(), guest.Bytes(), ImportRequester::Access);
        }
        if (import == nullptr || import->address == 0) {
            std::puts("skipped, BDA host import is unavailable for this allocation");
            return VulkanTestSkipped;
        }
        if (!AgcDriver::GuestMemory::Watched(unit1Begin, 3 * Unit)) {
            std::puts("skipped, the guest units' host import is compared, not write-watched: shadow overlays cover write-watched imports only");
            return VulkanTestSkipped;
        }
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            if (!HostImportsKeepWriteWatch(context)) return VulkanTestSkipped;
        }

        ShadowFillRange(context, *import, unit1Begin, Unit, ShadowUnit1);
        Require(AnyShadowedOverlaps(unit1Begin, Unit), "BDA shadow overlay: unit1 is not shadowed before scenario 1");
        output.Data()[0] = 0u;
        output.Data()[1] = 0u;
        const auto publishedBefore1 = PublishedAddressBytes();
        {
            const auto compiled = Compile(*device, LoadTwoCode, MakeUserData(unit1Begin, unit1Begin, output));
            device->Dispatch(compiled, 1u, 1u, 1u, {}, reinterpret_cast<std::uintptr_t>(LoadTwoCode.data()));
            device->WaitIdle();
        }
        Require(output.Data()[0] == ShadowUnit1, "BDA shadow overlay scenario 1: read-only BDA read wrong word");
        Require(PublishedAddressBytes() == publishedBefore1, "BDA shadow overlay scenario 1: unexpected address publish occurred");
        Require(AnyShadowedOverlaps(unit1Begin, Unit), "BDA shadow overlay scenario 1: unit1 lost its fresh shadow");
        Require(guest.Words()[Unit / 4u] == InitialUnit1, "BDA shadow overlay scenario 1: raw guest RAM was modified");

        alignas(256) const auto rwCode1 = MakeReadTwoAndWriteBCode(BdaWrite1);
        output.Data()[0] = 0u;
        output.Data()[1] = 0u;
        const auto publishedBefore2 = PublishedAddressBytes();
        {
            const auto compiled = Compile(*device, rwCode1, MakeUserData(unit1Begin, unit1Begin + Unit1StoreOffset, output));
            device->Dispatch(compiled, 1u, 1u, 1u, {}, reinterpret_cast<std::uintptr_t>(rwCode1.data()));
            device->WaitIdle();
        }
        Require(output.Data()[0] == ShadowUnit1, "BDA shadow overlay scenario 2: read-write BDA read wrong word");
        Require(PublishedAddressBytes() == publishedBefore2, "BDA shadow overlay scenario 2: unexpected address publish occurred");
        Require(AnyShadowedOverlaps(unit1Begin, Unit), "BDA shadow overlay scenario 2: unit1 lost its fresh shadow after BDA write");
        {
            const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> runs{{{0, Unit}}};
            const auto sources = ShadowSources(context, *import, unit1Begin, runs, {}, false);
            Require(sources.size() == 1 && sources.front().shadow, "BDA shadow overlay scenario 2: ShadowSources did not keep the fresh shadow");
        }
        output.Data()[0] = 0u;
        output.Data()[1] = 0u;
        const auto publishedBefore2Verify = PublishedAddressBytes();
        {
            const auto compiled = Compile(*device, LoadTwoCode, MakeUserData(unit1Begin, unit1Begin + Unit1StoreOffset, output));
            device->Dispatch(compiled, 1u, 1u, 1u, {}, reinterpret_cast<std::uintptr_t>(LoadTwoCode.data()));
            device->WaitIdle();
        }
        Require(output.Data()[0] == ShadowUnit1 && output.Data()[1] == BdaWrite1, "BDA shadow overlay scenario 2: subsequent read-only BDA missed slab update");
        Require(PublishedAddressBytes() == publishedBefore2Verify, "BDA shadow overlay scenario 2: follow-up read triggered address publish");

        Require(StorageTexture::PublishShadowsOnly(unit1Begin, Unit, PublishScope::Whole, "memory access"), "BDA shadow overlay scenario 2: CPU publish did not publish fresh unit1 shadow");
        SyncRecorder();
        Require(guest.Words()[Unit / 4u] == ShadowUnit1 && guest.Words()[(Unit + Unit1StoreOffset) / 4u] == BdaWrite1, "BDA shadow overlay scenario 2: guest RAM missing slab values after PublishShadowsOnly");

        ShadowFillRange(context, *import, unit2Begin, PartialShadowBytes, ShadowUnit2);
        alignas(256) const auto rwCode2 = MakeReadTwoAndWriteBCode(BdaWrite2);
        output.Data()[0] = 0u;
        output.Data()[1] = 0u;
        const auto publishedBefore3 = PublishedAddressBytes();
        {
            const auto compiled = Compile(*device, rwCode2, MakeUserData(unit2Begin, unit2Begin + Unit2ReadOffset, output));
            device->Dispatch(compiled, 1u, 1u, 1u, {}, reinterpret_cast<std::uintptr_t>(rwCode2.data()));
            device->WaitIdle();
        }
        Require(PublishedAddressBytes() > publishedBefore3, "BDA shadow overlay scenario 3: partial unit did not fall back to address publish");
        Require(output.Data()[0] == ShadowUnit2 && output.Data()[1] == InitialUnit2, "BDA shadow overlay scenario 3: shader observed wrong bytes on partial unit");
        Require(guest.Words()[(2 * Unit) / 4u] == ShadowUnit2, "BDA shadow overlay scenario 3: partial shadow prefix lost in guest RAM");
        Require(guest.Words()[(2 * Unit + PartialShadowBytes) / 4u] == InitialUnit2, "BDA shadow overlay scenario 3: adjacent guest bytes past partial shadow were overwritten");
        Require(guest.Words()[(2 * Unit + Unit2ReadOffset) / 4u] == BdaWrite2, "BDA shadow overlay scenario 3: BDA write at +8192 lost in guest RAM");

        ShadowFillRange(context, *import, unit3Begin, Unit, ShadowUnit1);
        alignas(256) const auto faultCode = MakeWriteAThenBCode(BdaWrite1);
        output.Data()[0] = 0u;
        output.Data()[1] = 0u;
        const auto publishedBefore4 = PublishedAddressBytes();
        {
            const auto compiled = Compile(*device, faultCode, MakeUserData(unit3Begin + Unit1StoreOffset, 0x1000u, output));
            bool sawFault = false;
            StderrCapture log;
            try {
                device->Dispatch(compiled, 1u, 1u, 1u, {}, reinterpret_cast<std::uintptr_t>(faultCode.data()));
                device->WaitIdle();
            } catch (const std::exception& error) {
                sawFault = std::string_view(error.what()).find("BDA access failed") != std::string_view::npos;
            }
            const auto stderrText = log.Finish();
            if (!sawFault) sawFault = stderrText.find("BDA access failed") != std::string::npos;
            Require(sawFault, "BDA shadow overlay scenario 4: expected 'BDA access failed' report for unmapped BDA write");
        }
        Require(PublishedAddressBytes() == publishedBefore4, "BDA shadow overlay scenario 4: unexpected address publish occurred");
        Require(AnyShadowedOverlaps(unit3Begin, Unit), "BDA shadow overlay scenario 4: unit3 lost its fresh shadow after faulted BDA write");
        output.Data()[0] = 0u;
        output.Data()[1] = 0u;
        {
            const auto compiled = Compile(*device, LoadTwoCode, MakeUserData(unit3Begin, unit3Begin + Unit1StoreOffset, output));
            device->Dispatch(compiled, 1u, 1u, 1u, {}, reinterpret_cast<std::uintptr_t>(LoadTwoCode.data()));
            device->WaitIdle();
        }
        Require(output.Data()[0] == ShadowUnit1 && output.Data()[1] == BdaWrite1, "BDA shadow overlay scenario 4: subsequent read-only BDA missed slab update after fault");
        Require(StorageTexture::PublishShadowsOnly(unit3Begin, Unit, PublishScope::Whole, "memory access"), "BDA shadow overlay scenario 4: CPU publish did not publish fresh unit3 shadow");
        SyncRecorder();
        Require(guest.Words()[(3 * Unit) / 4u] == ShadowUnit1 && guest.Words()[(3 * Unit + Unit1StoreOffset) / 4u] == BdaWrite1, "BDA shadow overlay scenario 4: guest RAM missing slab values after faulted BDA write");

        {
            const auto unit4Begin = guest.Address() + 4 * Unit;
            std::fill(guest.Words() + (4 * Unit) / 4u, guest.Words() + (5 * Unit) / 4u, InitialUnit4);
            ShadowFillRange(context, *import, unit4Begin, Unit, ShadowUnit4);
            Require(AnyShadowedOverlaps(unit4Begin, Unit), "BDA shadow overlay scenario 6: unit4 is not shadowed");
            using AgcDriver::DriverDetail::DrawPipeline;
            std::binary_semaphore entered{0};
            std::binary_semaphore release{0};
            DrawPipeline::Queue0().Enqueue([&] {
                entered.release();
                release.acquire();
            }, {}, 0, {}, {{unit4Begin, unit4Begin + Unit}});
            entered.acquire();
            struct Release {
                std::binary_semaphore& release;
                bool done = false;
                void Now() {
                    if (done) return;
                    done = true;
                    release.release();
                    DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Flush);
                }
                ~Release() { Now(); }
            } held{release};
            Require(DrawPipeline::HeldReads(unit4Begin, Unit), "BDA shadow overlay scenario 6: the queued read of unit4 is not held");
            output.Data()[0] = 0u;
            output.Data()[1] = 0u;
            auto userData = MakeUserData(unit4Begin, 0u, output);
            const auto readable = BufferDescriptor(unit4Begin, 64u);
            userData.insert(userData.end(), readable.begin(), readable.end());
            const auto compiled = Compile(*device, LoadAddressAndDescriptorCode, userData);
            device->Dispatch(compiled, 1u, 1u, 1u, {}, reinterpret_cast<std::uintptr_t>(LoadAddressAndDescriptorCode.data()));
            device->WaitIdle();
            held.Now();
            Require(output.Data()[0] == output.Data()[1], "BDA shadow overlay scenario 6: BDA and descriptor reads of one held unit saw different bytes");
            Require(output.Data()[0] == ShadowUnit4, "BDA shadow overlay scenario 6: reads of a held unit missed its shadow");
        }

#ifdef _WIN32
        {
            const auto unit0Begin = guest.Address();
            AgcDriver::GuestMemory::CollectWritesUncached(unit0Begin, Unit);
            std::uint64_t baseline = 0;
            static_cast<void>(AgcDriver::GuestMemory::MarkPossiblyWritten(unit0Begin, sizeof(std::uint32_t), baseline));
            Require(baseline != 0, "BDA shadow overlay scenario 5: baseline generation was zero");
            struct FreshHookReset {
                ~FreshHookReset() { AgcDriver::GuestMemory::SetFreshCollectHook(nullptr); }
            } reset;
            AgcDriver::GuestMemory::SetFreshCollectHook([](std::uintptr_t address, std::size_t bytes, void (*written)(void*, std::uintptr_t, std::uintptr_t), void* context) {
                std::array<void*, 64> pages{};
                std::size_t count = pages.size();
                if (!GuestArena::GuestArenaCollectWrites_nid_postfix(address, bytes, pages.data(), &count, true)) return false;
                for (std::size_t i = 0; i < count; ++i) {
                    const auto page = reinterpret_cast<std::uintptr_t>(pages[i]);
                    written(context, page, page + 4096u);
                }
                return true;
            });
            guest.Words()[0] = InitialUnit1 ^ 0x1u;
            std::uint64_t afterOrder = 0;
            static_cast<void>(AgcDriver::GuestMemory::MarkPossiblyWritten(unit0Begin + Unit1StoreOffset, sizeof(std::uint32_t), afterOrder));
            AgcDriver::GuestMemory::SetFreshCollectHook(nullptr);
            Require(!AgcDriver::GuestMemory::CpuUnchangedSinceLastCollect(unit0Begin, Unit, baseline), "BDA shadow overlay scenario 5: CPU write consumed by Fresh MarkPossiblyWritten was not reported by CpuUnchangedSinceLastCollect");
        }
#endif

        {
            const auto unit5Begin = guest.Address() + 5 * Unit;
            const auto unit6Begin = guest.Address() + 6 * Unit;
            const bool savedNoCache = RuntimeSwitches::Set(RuntimeSwitch::NoShadowOverlayCache);
            struct RestoreSwitch {
                bool previous;
                ~RestoreSwitch() { RuntimeSwitches::Assign(RuntimeSwitch::NoShadowOverlayCache, previous); }
            } restoreSwitch{savedNoCache};

            const auto sameOverlays = [](const std::vector<ShadowBdaOverlay>& a, const std::vector<ShadowBdaOverlay>& b) {
                if (a.size() != b.size()) return false;
                for (std::size_t i = 0; i < a.size(); ++i) {
                    if (a[i].begin != b[i].begin || a[i].end != b[i].end || a[i].deviceAddress != b[i].deviceAddress || a[i].importBase != b[i].importBase || a[i].importAddress != b[i].importAddress || a[i].generation != b[i].generation) return false;
                }
                return true;
            };

            static_cast<void>(StorageTexture::PublishShadowsOnly(guest.Address(), guest.Bytes(), PublishScope::Whole, "memory access"));
            SyncRecorder();
            std::fill(guest.Words() + (5 * Unit) / 4u, guest.Words() + (7 * Unit) / 4u, InitialUnit1);
            AgcDriver::GuestMemory::CollectWritesUncached(unit5Begin, 2 * Unit);
            ShadowFillRange(context, *import, unit5Begin, Unit, ShadowUnit1);
            static_cast<void>(AgcDriver::GuestMemory::MarkWritten(unit6Begin, 4u));
            ShadowFillRange(context, *import, unit6Begin, Unit, ShadowUnit2);

            RuntimeSwitches::Assign(RuntimeSwitch::NoShadowOverlayCache, false);
            std::vector<ShadowBdaOverlay> cachedFirst;
            std::vector<ShadowBdaOverlay> cachedSecond;
            std::vector<ShadowBdaOverlay> uncached;
            {
                std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                cachedFirst = CollectShadowBdaOverlays(context.device, guest.Address(), guest.Bytes(), true);
                cachedSecond = CollectShadowBdaOverlays(context.device, guest.Address(), guest.Bytes(), true);
                RuntimeSwitches::Assign(RuntimeSwitch::NoShadowOverlayCache, true);
                uncached = CollectShadowBdaOverlays(context.device, guest.Address(), guest.Bytes(), true);
                RuntimeSwitches::Assign(RuntimeSwitch::NoShadowOverlayCache, false);
            }
            Require(cachedFirst.size() == 1 && cachedFirst.front().begin == unit5Begin && cachedFirst.front().end == unit6Begin + Unit, "BDA shadow overlay cache: mixed-generation slab did not merge units 5 and 6");
            Require(sameOverlays(cachedFirst, cachedSecond) && sameOverlays(cachedFirst, uncached), "BDA shadow overlay cache: cached fast path diverged from uncached overlays");

            if (AddressSpaceCounters().enabled) {
                static_cast<void>(AgcDriver::DriverDetail::Driver::Get());
                using Range = ShaderRecompiler::BdaAbi::Range;
                struct Table {
                    std::uint64_t serial = 0;
                    std::vector<Range> ranges;
                };
                alignas(256) static std::array<std::byte, 512> source{};
                const auto sourceAddress = reinterpret_cast<std::uint64_t>(source.data());
                const auto sameTable = [](const std::vector<Range>& a, const std::vector<Range>& b) { return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(Range)) == 0; };
                const auto table = [&](std::uint64_t written) {
                    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                    GuestBufferMemory memory(context);
                    memory.AllowAddressStores();
                    memory.AllowShadowOverlay();
                    memory.AcquireRegistered();
                    if (written != 0) memory.AddWritable(written, 64);
                    memory.AddSnapshot({sourceAddress, source});
                    memory.Upload(true);
                    const auto cached = memory.CachedAddressTable();
                    Require(cached.has_value(), "BDA shadow overlay table: a build with overlays and its own regions has no cached BDA table");
                    Require(sameTable(*cached->ranges, memory.AddressRanges()), "BDA shadow overlay table: the cached BDA table differs from the build's ranges");
                    return Table{cached->serial, *cached->ranges};
                };
                const auto deviceAddressOf = [](const Table& built, std::uint64_t address) {
                    const auto found = std::find_if(built.ranges.begin(), built.ranges.end(), [&](const Range& range) { return range.begin <= address && address < range.end; });
                    Require(found != built.ranges.end(), "BDA shadow overlay table: a guest unit has no BDA range");
                    return found->deviceAddress + (address - found->begin);
                };
                const auto imported = [&](std::uint64_t address) { return import->address + (address - import->base); };
                const auto first = table(0);
                const auto repeated = table(0);
                Require(first.serial == repeated.serial && sameTable(first.ranges, repeated.ranges), "BDA shadow overlay table: two builds with the same overlays and regions do not share their BDA table");
                Require(deviceAddressOf(first, unit5Begin) == cachedFirst.front().deviceAddress && deviceAddressOf(first, unit6Begin) == cachedFirst.front().deviceAddress + Unit, "BDA shadow overlay table: the BDA table does not send shadowed units to their slab");
                const auto written = table(guest.Address() + 7 * Unit);
                Require(written.serial == first.serial, "BDA shadow overlay table: a build that writes memory its table already lets it write does not share the BDA table");
                {
                    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                    static_cast<void>(StorageTexture::PublishShadowsOnly(unit5Begin, Unit, PublishScope::Whole, "memory access"));
                }
                SyncRecorder();
                const auto published = table(0);
                Require(published.serial != first.serial, "BDA shadow overlay table: a build after a shadow was published took the BDA table of the earlier overlays");
                Require(deviceAddressOf(published, unit5Begin) == imported(unit5Begin) && deviceAddressOf(published, unit6Begin) == deviceAddressOf(first, unit6Begin), "BDA shadow overlay table: the BDA table does not follow the shadows that remain");
                ShadowFillRange(context, *import, unit5Begin, Unit, ShadowUnit1);

                static_cast<void>(StorageTexture::PublishShadowsOnly(guest.Address(), guest.Bytes(), PublishScope::Whole, "memory access"));
                SyncRecorder();
                {
                    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                    DestroyShadows(context.device);
                }
                ShadowFillRange(context, *import, unit5Begin, Unit, ShadowUnit1);
                ShadowFillRange(context, *import, unit6Begin, Unit, ShadowUnit2);
                const auto replaced = table(0);
                const auto sameEndpoints = std::ranges::equal(first.ranges, replaced.ranges, [](const Range& a, const Range& b) { return a.begin == b.begin && a.end == b.end; });
                std::vector<ShadowBdaOverlay> current;
                {
                    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                    current = CollectShadowBdaOverlays(context.device, guest.Address(), guest.Bytes(), true);
                }
                Require(current.size() == 1 && current.front().begin == unit5Begin && current.front().end == unit6Begin + Unit && current.front().deviceAddress != cachedFirst.front().deviceAddress, "BDA shadow overlay table: the units were not shadowed again in another slab");
                Require(replaced.serial != first.serial, "BDA shadow overlay table: a build whose shadows moved to another slab took the BDA table of the earlier slab");
                Require(sameEndpoints && deviceAddressOf(replaced, unit5Begin) == current.front().deviceAddress && deviceAddressOf(replaced, unit6Begin) == current.front().deviceAddress + Unit, "BDA shadow overlay table: the BDA table does not follow the shadows to their new slab");
            }

            static_cast<void>(AgcDriver::GuestMemory::MarkWritten(unit5Begin + 16u, 4u));
            std::vector<ShadowBdaOverlay> afterDriverWrite;
            std::vector<ShadowBdaOverlay> afterDriverWriteUncached;
            {
                std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                afterDriverWrite = CollectShadowBdaOverlays(context.device, guest.Address(), guest.Bytes(), false);
                RuntimeSwitches::Assign(RuntimeSwitch::NoShadowOverlayCache, true);
                afterDriverWriteUncached = CollectShadowBdaOverlays(context.device, guest.Address(), guest.Bytes(), false);
                RuntimeSwitches::Assign(RuntimeSwitch::NoShadowOverlayCache, false);
            }
            Require(afterDriverWrite.size() == 1 && afterDriverWrite.front().begin == unit6Begin && afterDriverWrite.front().end == unit6Begin + Unit, "BDA shadow overlay cache: driver write did not drop only unit 5");
            Require(sameOverlays(afterDriverWrite, afterDriverWriteUncached), "BDA shadow overlay cache: post-driver-write overlays diverged from uncached");

            guest.Words()[(6 * Unit) / 4u] = BdaWrite2;
            AgcDriver::GuestMemory::BumpCollectEpoch();
            std::vector<ShadowBdaOverlay> afterCpuWrite;
            {
                std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                afterCpuWrite = CollectShadowBdaOverlays(context.device, guest.Address(), guest.Bytes(), false);
            }
            Require(afterCpuWrite.empty(), "BDA shadow overlay cache: CPU write did not drop unit 6 on cached fast path");
            output.Data()[0] = 0u;
            output.Data()[1] = 0u;
            {
                const auto compiled = Compile(*device, LoadTwoCode, MakeUserData(unit6Begin, unit6Begin, output));
                device->Dispatch(compiled, 1u, 1u, 1u, {}, reinterpret_cast<std::uintptr_t>(LoadTwoCode.data()));
                device->WaitIdle();
            }
            Require(output.Data()[0] == BdaWrite2, "BDA shadow overlay cache: BDA read missed CPU write after cached slab invalidation");

            ShadowFillRange(context, *import, unit5Begin, Unit, ShadowUnit1);
            ShadowFillRange(context, *import, unit6Begin, Unit, ShadowUnit2);
            std::vector<ShadowBdaOverlay> clippedCached;
            std::vector<ShadowBdaOverlay> clippedUncached;
            {
                std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                clippedCached = CollectShadowBdaOverlays(context.device, unit5Begin, Unit, false);
                RuntimeSwitches::Assign(RuntimeSwitch::NoShadowOverlayCache, true);
                clippedUncached = CollectShadowBdaOverlays(context.device, unit5Begin, Unit, false);
                RuntimeSwitches::Assign(RuntimeSwitch::NoShadowOverlayCache, false);
            }
            Require(clippedCached.size() == 1 && clippedCached.front().begin == unit5Begin && clippedCached.front().end == unit5Begin + Unit, "BDA shadow overlay cache: clipped query returned wrong span");
            Require(sameOverlays(clippedCached, clippedUncached), "BDA shadow overlay cache: clipped query diverged from uncached");

            Require(StorageTexture::PublishShadowsOnly(unit5Begin, Unit, PublishScope::Whole, "memory access"), "BDA shadow overlay cache: publish of unit 5 failed");
            SyncRecorder();
            std::vector<ShadowBdaOverlay> afterPublish;
            {
                std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                afterPublish = CollectShadowBdaOverlays(context.device, guest.Address(), guest.Bytes(), false);
            }
            Require(afterPublish.size() == 1 && afterPublish.front().begin == unit6Begin && afterPublish.front().end == unit6Begin + Unit, "BDA shadow overlay cache: PublishShadowsOnly did not invalidate unit 5 in slab cache");
            {
                std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                const auto collect = [&](bool uncached) {
                    RuntimeSwitches::Assign(RuntimeSwitch::NoShadowOverlayCache, uncached);
                    auto overlays = CollectShadowBdaOverlays(context.device, guest.Address(), guest.Bytes(), false);
                    RuntimeSwitches::Assign(RuntimeSwitch::NoShadowOverlayCache, false);
                    return overlays;
                };
                const auto state = [] { return std::pair{AgcDriver::GuestMemory::CollectEpoch(), AgcDriver::GuestMemory::ProofSerial()}; };
                AgcDriver::GuestMemory::BumpCollectEpoch();
                ShadowFillRange(context, *import, unit5Begin, Unit, ShadowUnit1);
                static_cast<void>(collect(false));
                const auto before = state();
                const auto known = collect(false);
                Require(!known.empty() && known.front().begin == unit5Begin && sameOverlays(known, collect(false)), "BDA shadow overlay reuse: an unchanged range gave another list");
                Require(state() == before, "BDA shadow overlay reuse: the epoch or the proof serial moved between two lists of an unchanged range");
                ShadowFillRange(context, *import, unit6Begin, Unit, ShadowUnit2);
                ShadowFillRange(context, *import, unit5Begin, Unit, ShadowUnit2);
                const auto rewritten = collect(false);
                Require(!sameOverlays(rewritten, known) && sameOverlays(rewritten, collect(true)), "BDA shadow overlay reuse: live units written again kept the earlier list");
                static_cast<void>(collect(false));
                const auto beforeStore = state();
                guest.Words()[(5 * Unit) / 4u + 4u] = BdaWrite1;
                Require(AgcDriver::GuestMemory::CollectWritesUncached(unit5Begin, Unit) != 0, "BDA shadow overlay reuse: the CPU store was not collected");
                const auto cpuStored = collect(false);
                Require(state() == beforeStore, "BDA shadow overlay reuse: the CPU store moved the epoch or the proof serial");
                Require(cpuStored.size() == 1 && cpuStored.front().begin == unit6Begin && sameOverlays(cpuStored, collect(true)), "BDA shadow overlay reuse: a CPU store collected by another walk of the same epoch kept the earlier list");
                ShadowFillRange(context, *import, unit5Begin, Unit, ShadowUnit1);
                Require(collect(false).front().begin == unit5Begin, "BDA shadow overlay reuse: unit 5 was not shadowed again");
                static_cast<void>(AgcDriver::GuestMemory::MarkWritten(unit5Begin + 16u, 4u));
                const auto stored = collect(false);
                Require(stored.size() == 1 && stored.front().begin == unit6Begin && sameOverlays(stored, collect(true)), "BDA shadow overlay reuse: a driver store in the same epoch kept the earlier list");
            }
            Require(StorageTexture::PublishShadowsOnly(unit6Begin, Unit, PublishScope::Whole, "memory access"), "BDA shadow overlay cache: publish of unit 6 failed");
            SyncRecorder();
        }

        {
            const auto slabBytes = static_cast<std::size_t>(SlabBoundary(*import, import->base) - (import->base & ~(Unit - 1u)));
            Require(slabBytes >= Unit, "BDA shadow overlay cache: computed slab size is smaller than one unit");
            GuestBlock crossSlabGuest(slabBytes + 2 * Unit);
            const HostImport* crossImport = nullptr;
            {
                std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                crossImport = HostImportFor(context, crossSlabGuest.Address(), crossSlabGuest.Bytes(), ImportRequester::Access);
            }
            Require(crossImport != nullptr && crossImport->address != 0, "BDA shadow overlay cache: cross-slab host import is unavailable");
            Require(AgcDriver::GuestMemory::Watched(crossSlabGuest.Address(), crossSlabGuest.Bytes()), "BDA shadow overlay cache: cross-slab guest block is not write-watched after import");
            const auto boundary = SlabBoundary(*crossImport, crossSlabGuest.Address());
            Require(boundary > crossSlabGuest.Address() && boundary + Unit <= crossSlabGuest.Address() + crossSlabGuest.Bytes(), "BDA shadow overlay cache: slab boundary fell outside cross-slab guest block");
            const auto leftUnit = boundary - Unit;
            const auto rightUnit = boundary;
            const auto leftWordOffset = static_cast<std::size_t>((leftUnit - crossSlabGuest.Address()) / 4u);
            const auto rightWordOffset = static_cast<std::size_t>((rightUnit - crossSlabGuest.Address()) / 4u);
            std::fill(crossSlabGuest.Words() + leftWordOffset, crossSlabGuest.Words() + leftWordOffset + Unit / 4u, InitialUnit1);
            std::fill(crossSlabGuest.Words() + rightWordOffset, crossSlabGuest.Words() + rightWordOffset + Unit / 4u, InitialUnit2);
            AgcDriver::GuestMemory::CollectWritesUncached(leftUnit, 2 * Unit);
            ShadowFillRange(context, *crossImport, leftUnit, Unit, ShadowUnit1);
            ShadowFillRange(context, *crossImport, rightUnit, Unit, ShadowUnit2);

            const bool savedNoCache = RuntimeSwitches::Set(RuntimeSwitch::NoShadowOverlayCache);
            struct RestoreCrossSwitch {
                bool previous;
                ~RestoreCrossSwitch() { RuntimeSwitches::Assign(RuntimeSwitch::NoShadowOverlayCache, previous); }
            } restoreCrossSwitch{savedNoCache};
            RuntimeSwitches::Assign(RuntimeSwitch::NoShadowOverlayCache, false);

            std::vector<ShadowBdaOverlay> initialCross;
            std::vector<ShadowBdaOverlay> cachedCross;
            {
                std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                initialCross = CollectShadowBdaOverlays(context.device, crossSlabGuest.Address(), crossSlabGuest.Bytes(), false);
                cachedCross = CollectShadowBdaOverlays(context.device, crossSlabGuest.Address(), crossSlabGuest.Bytes(), false);
            }
            Require(initialCross.size() == 2 && cachedCross.size() == 2 && cachedCross[0].begin == leftUnit && cachedCross[0].end == boundary && cachedCross[1].begin == rightUnit && cachedCross[1].end == rightUnit + Unit, "BDA shadow overlay cache: cross-slab units were not cached across slab boundary");

            crossSlabGuest.Words()[leftWordOffset] = BdaWrite1;
            AgcDriver::GuestMemory::Unwatch(rightUnit, Unit);
            AgcDriver::GuestMemory::BumpCollectEpoch();
            std::vector<ShadowBdaOverlay> afterCrossFail;
            {
                std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                afterCrossFail = CollectShadowBdaOverlays(context.device, crossSlabGuest.Address(), crossSlabGuest.Bytes(), false);
            }
            Require(afterCrossFail.empty(), "BDA shadow overlay cache: cross-slab failed CollectWrites returned a stale shadow for the left slab");

            output.Data()[0] = 0u;
            output.Data()[1] = 0u;
            {
                const auto compiled = Compile(*device, LoadTwoCode, MakeUserData(leftUnit, leftUnit, output));
                device->Dispatch(compiled, 1u, 1u, 1u, {}, reinterpret_cast<std::uintptr_t>(LoadTwoCode.data()));
                device->WaitIdle();
            }
            Require(output.Data()[0] == BdaWrite1, "BDA shadow overlay cache: BDA read after cross-slab failed CollectWrites missed CPU write");
            const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> rewatchRange{{{rightUnit, rightUnit + Unit}}};
            AgcDriver::GuestMemory::Rewatch(rewatchRange);
        }

        const auto checkFailedCollect = [&](const auto& block, std::uint64_t left, bool cached, bool refused, bool cpuWrite) {
            const std::string what = std::string("BDA shadow overlay failed collect (") + (cached ? "cached, " : "uncached, ") + (refused ? "refused, " : "unwatched, ") + (cpuWrite ? "CPU write): " : "no CPU write): ");
            const auto right = left + Unit;
            const auto leftWord = static_cast<std::size_t>((left - block.Address()) / 4u);
            const auto rightWord = leftWord + Unit / 4u;
            struct RestoreSwitch {
                bool previous = RuntimeSwitches::Set(RuntimeSwitch::NoShadowOverlayCache);
                ~RestoreSwitch() { RuntimeSwitches::Assign(RuntimeSwitch::NoShadowOverlayCache, previous); }
            } restoreSwitch;
            RuntimeSwitches::Assign(RuntimeSwitch::NoShadowOverlayCache, !cached);
            const auto readUnits = [&] {
                output.Data()[0] = 0u;
                output.Data()[1] = 0u;
                const auto compiled = Compile(*device, LoadTwoCode, MakeUserData(left, right, output));
                device->Dispatch(compiled, 1u, 1u, 1u, {}, reinterpret_cast<std::uintptr_t>(LoadTwoCode.data()));
                device->WaitIdle();
            };
            readUnits();
            const HostImport* blockImport = nullptr;
            {
                std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                blockImport = HostImportFor(context, block.Address(), block.Bytes(), ImportRequester::Access);
            }
            Require(blockImport != nullptr && blockImport->address != 0, what + "the host import is unavailable");
            Require(AgcDriver::GuestMemory::Watched(left, 2 * Unit), what + "the units are not write-watched after the import");
            std::fill(block.Words() + leftWord, block.Words() + leftWord + Unit / 4u, InitialUnit1);
            std::fill(block.Words() + rightWord, block.Words() + rightWord + Unit / 4u, InitialUnit2);
            Require(AgcDriver::GuestMemory::CollectWritesUncached(left, 2 * Unit) != 0, what + "the units cannot collect writes");
            if (refused) {
#ifdef _WIN32
                GuestArena::GuestArenaCompareWhenShared_nid_no_patch(static_cast<std::uintptr_t>(right), Unit);
#endif
                Require(AgcDriver::GuestMemory::CollectWritesUncached(right, Unit) == 0, what + "the right unit still collects writes");
            }
            ShadowFillRange(context, *blockImport, left, Unit, ShadowUnit1);
            ShadowFillRange(context, *blockImport, right, Unit, ShadowUnit2);
            const auto collect = [&] {
                AgcDriver::GuestMemory::BumpCollectEpoch();
                std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                return CollectShadowBdaOverlays(context.device, block.Address(), block.Bytes(), false);
            };
            for (int pass = 0; !refused && pass < 2; ++pass) {
                const auto before = collect();
                Require(!before.empty() && before.front().begin == left && before.back().end == right + Unit, what + "the units were not both overlaid before the failure");
            }
            if (cpuWrite) block.Words()[leftWord] = BdaWrite1;
            if (!refused) AgcDriver::GuestMemory::Unwatch(right, Unit);
            Require(AgcDriver::GuestMemory::Watched(right, Unit) == refused, what + "the right unit has the wrong watch state");
            Require(AgcDriver::GuestMemory::CollectWritesUncached(right, Unit) == 0, what + "the right unit still collects writes");
            Require(AnyShadowedOverlaps(left, Unit) && AnyShadowedOverlaps(right, Unit), what + "a unit lost its shadow before the collect");
            const auto after = collect();
            SyncRecorder();
            if (cpuWrite) {
                Require(after.empty() && !AnyShadowedOverlaps(left, Unit), what + "the CPU-written unit kept its shadow");
            } else {
                Require(after.size() == 1 && after.front().begin == left && after.front().end == right, what + "the unaffected unit lost its overlay");
                Require(AnyShadowedOverlaps(left, Unit), what + "the unaffected unit lost its shadow");
            }
            Require(!AnyShadowedOverlaps(right, Unit), what + "the unit that cannot be collected kept its shadow");
            readUnits();
            Require(output.Data()[0] == (cpuWrite ? BdaWrite1 : ShadowUnit1), what + "a BDA read of the left unit returned the wrong word");
            if (refused) Require(output.Data()[1] == ShadowUnit2 && block.Words()[rightWord] == ShadowUnit2, what + "the GPU results of the refused unit were lost");
        };
        const auto shadowSlabBytes = static_cast<std::size_t>(SlabBoundary(*import, import->base) - (import->base & ~(Unit - 1u)));
        for (const bool cached : {true, false}) {
            for (const bool cpuWrite : {false, true}) {
                {
                    const GuestBlock block;
                    checkFailedCollect(block, block.Address() + Unit, cached, false, cpuWrite);
                }
                {
                    const GuestBlock block(shadowSlabBytes + 2 * Unit);
                    const HostImport* blockImport = nullptr;
                    {
                        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                        blockImport = HostImportFor(context, block.Address(), block.Bytes(), ImportRequester::Access);
                    }
                    Require(blockImport != nullptr, "BDA shadow overlay failed collect: the cross-slab import is unavailable");
                    checkFailedCollect(block, SlabBoundary(*blockImport, block.Address()) - Unit, cached, false, cpuWrite);
                }
#ifdef _WIN32
                {
                    const SharedBlock block(BlockBytes);
                    checkFailedCollect(block, block.Address() + Unit, cached, true, cpuWrite);
                }
#endif
            }
        }

        std::puts("BDA shadow overlay tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
