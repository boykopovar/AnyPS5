#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BindlessResolvers.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureService.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <exception>
#include <iostream>
#include <memory>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Height = 4;
constexpr std::uint32_t TextureBytes = Width * Height * 4;
constexpr std::uint32_t Stride = 48;
constexpr std::uint32_t Records = 48;
constexpr std::uint32_t Moved = 64;
constexpr std::uint32_t Viewed = 32;
constexpr std::uint32_t EntryLimit = 4;
constexpr std::uint32_t Lanes = 64;
constexpr std::uint32_t Format32Float = 22;
constexpr std::uint32_t Type2D = 9;
constexpr std::size_t TexturesOffset = 65536;
constexpr std::size_t BlockBytes = TexturesOffset + 2 * 65536;
constexpr std::size_t UnimportableBytes = BlockBytes - 256;
constexpr std::uint32_t LargeRecords = 1152;
constexpr std::size_t LargeBlockBytes = TexturesOffset + static_cast<std::size_t>(LargeRecords + 64u) * TextureBytes;
constexpr std::uint64_t CpuWriteResolutions = 1;
constexpr std::uint32_t RetakenEntry = 0;
constexpr float RetakenClearDepth = 0.0625f;
constexpr float ReplacedClearDepth = 0.375f;
constexpr float LoadedDepth = 0.75f;
constexpr float FilledDepth = 0.5f;
constexpr float LayeredClearDepth = 0.875f;
constexpr std::size_t MultisamplePlaneBytes = 65536;

bool chained = false;
bool HeapPath = false;

std::uint64_t HeapPinnedBytes(const AgcDriver::VulkanDevice& device) {
    const auto* service = device.BindlessService();
    return service != nullptr ? service->Totals().pinnedBytes : 0u;
}

alignas(256) std::array<std::uint32_t, Records> Keys = [] { std::array<std::uint32_t, Records> keys{}; for (std::uint32_t key = 0; key < Records; ++key) keys[key] = key; return keys; }();
alignas(256) std::array<std::uint32_t, Lanes * 4> Output{};
alignas(256) std::array<std::uint32_t, LargeRecords> LargeKeys{};
alignas(256) std::array<std::uint32_t, 32> Srt{};

alignas(256) constexpr std::array<std::uint32_t, 28> TableCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0x8f108202u, 0xf4200444u,
    0x20000000u, 0x9312b011u, 0xf42c0802u, 0x24000000u, 0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu,
    0x3c800000u, 0x7e0402ffu, 0x3e000000u, 0xf09c8f08u, 0x01090401u, 0x7e120202u, 0x34101286u, 0x4a101100u,
    0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 7> StoreCode{
    0x7e020d00u, 0x082802f7u, 0x7e3c0300u, 0x7e3e0280u, 0xf0201108u, 0x0001141eu, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 7> RestoreCode{
    0x7e020d00u, 0x082802f6u, 0x7e3c0300u, 0x7e3e0280u, 0xf0201108u, 0x0001141eu, 0xbf810000u,
};

constexpr std::array<std::uint32_t, 4> PointClamp{0x92u, (4u * 256u) << 12u, 0u, 0u};

std::uint64_t AddressOf(const void* data) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
}

std::array<std::uint32_t, 4> Image(const void* texels, std::uint32_t height = Height) {
    const auto address = AddressOf(texels);
    return {static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format32Float << 20u) | (((Width - 1u) & 3u) << 30u), ((Width - 1u) >> 2u) | ((height - 1u) << 14u) | (1u << 31u), 0xfacu | (Type2D << 28u)};
}

std::array<std::uint32_t, 4> Buffer(const void* base, std::uint32_t bytes) {
    const auto address = AddressOf(base);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

class GuestBlock {
public:
    explicit GuestBlock(std::size_t registered = BlockBytes, std::size_t bytes = BlockBytes) : size(bytes) {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(size, 65536));
        if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, size, PAGE_READWRITE, size);
#else
        constexpr std::uintptr_t alignment = 65536;
        void* mapped = mmap(nullptr, size + alignment, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped != MAP_FAILED) {
            const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
            const auto aligned = (begin + alignment - 1) & ~(alignment - 1);
            if (aligned != begin) munmap(mapped, aligned - begin);
            if (aligned != begin + alignment) munmap(reinterpret_cast<void*>(aligned + size), begin + alignment - aligned);
            block = reinterpret_cast<std::uint8_t*>(aligned);
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, size);
        }
#endif
        Require(block != nullptr, "image table reuse: cannot allocate the guest block");
        GuestAllocations::Mutation().Add(block, registered, true, true, true);
    }

    ~GuestBlock() {
        if (registeredWithGuest) Detach();
#ifdef _WIN32
        GuestArena::GuestArenaRelease_nid_postfix(block, size);
#else
        munmap(block, size);
#endif
    }

    void KeepUnavailable() {
        Detach();
#ifndef _WIN32
        Require(mprotect(block, size, PROT_NONE) == 0, "image table reuse: cannot protect the discarded guest block");
#endif
    }

    std::uint32_t* Table() const { return reinterpret_cast<std::uint32_t*>(block); }
    float* Texels(std::uint32_t texture) const { return reinterpret_cast<float*>(block + TexturesOffset + static_cast<std::size_t>(texture) * TextureBytes); }

private:
    void Detach() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(block, size);
#else
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(block, size);
#endif
        registeredWithGuest = false;
    }

    std::uint8_t* block = nullptr;
    bool registeredWithGuest = true;
    std::size_t size;
};

void SetRecord(const GuestBlock& block, std::uint32_t record, std::uint32_t texture, const GuestBlock* texels = nullptr) {
    auto* words = block.Table() + record * (Stride / 4u);
    std::fill(words, words + Stride / 4u, 0u);
    std::copy(PointClamp.begin(), PointClamp.end(), words);
    const auto image = Image((texels != nullptr ? *texels : block).Texels(texture));
    std::copy(image.begin(), image.end(), words + 4);
}

void Fill(const GuestBlock& block, std::uint32_t texture, float bias) {
    for (std::uint32_t texel = 0; texel < Width * Height; ++texel) block.Texels(texture)[texel] = bias + static_cast<float>(texture) * 100.0f + static_cast<float>(texel);
}

ShaderRecompiler::RecompileResult Compile(AgcDriver::VulkanDevice& device, const GuestBlock& block, const std::uint32_t* srt = Srt.data(), const std::uint32_t* keys = Keys.data(), std::uint32_t entries = Records) {
    const auto srtAddress = AddressOf(srt);
    const std::array<std::uint32_t, 2> userData{static_cast<std::uint32_t>(srtAddress), static_cast<std::uint32_t>(srtAddress >> 32u)};
    const std::span<const std::uint32_t> code(TableCode);
    const std::span<const std::uint32_t> table(block.Table(), entries * Stride / 4u);
    const std::array<ShaderRecompiler::MemoryRegion, 4> memory{{
        {AddressOf(code.data()), std::as_bytes(code)},
        {srtAddress, std::as_bytes(std::span(srt, Srt.size()))},
        {AddressOf(table.data()), std::as_bytes(table)},
        {AddressOf(keys), std::as_bytes(std::span(keys, entries))},
    }};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Lanes, 1, 1}, 0u, {true, false, false}, false, 1};
    const ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, AddressOf(code.data()), code, 0, {}},
        {64, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    auto result = ShaderRecompiler::Recompile(request);
    const auto binding = std::find_if(result.bindings.begin(), result.bindings.end(), [](const ShaderRecompiler::DescriptorBinding& candidate) { return candidate.role == ShaderRecompiler::DescriptorRole::ImageTable; });
    HeapPath = result.bindlessHeap;
    if (HeapPath) Require(binding == result.bindings.end(), "image table reuse: the heap-lowered shader also binds an image table");
    else Require(binding != result.bindings.end() && binding->guestDescriptor.size() == static_cast<std::size_t>(entries) * 8u, "image table reuse: the shader does not bind the whole table");
    return result;
}

void SetOutput(const void* output) {
    const auto view = Buffer(output, static_cast<std::uint32_t>(sizeof(Output)));
    std::copy(view.begin(), view.end(), Srt.begin() + 8);
}

void Store(AgcDriver::VulkanDevice& device, const GuestBlock& block, std::uint32_t texture, std::span<const std::uint32_t> code = StoreCode) {
    std::vector<std::uint32_t> userData(16, 0u);
    const auto image = Image(block.Texels(texture));
    std::copy(image.begin(), image.end(), userData.begin() + 4);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{AddressOf(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Lanes, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, AddressOf(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, AddressOf(code.data()));
    device.WaitIdle();
}

bool LazyHeapPath() {
    const char* value = std::getenv("APS5_BINDLESS_LAZY");
    return HeapPath && value != nullptr && std::string(value) == "1";
}

bool NullSampleWord(std::uint32_t word) {
    return word == 0u || word == 1u || word == std::bit_cast<std::uint32_t>(1.0f);
}

std::vector<std::uint32_t> DispatchOnce(AgcDriver::VulkanDevice& device, const ShaderRecompiler::RecompileResult& result, std::uint32_t record, std::uint32_t* keys = Keys.data()) {
    keys[0] = record;
    std::fill(Output.begin(), Output.end(), 0xdeadbeefu);
    device.Dispatch(result, 1, 1, 1, {}, AddressOf(TableCode.data()));
    device.WaitIdle();
    std::vector<std::uint32_t> red(Lanes);
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) red[lane] = Output[lane * 4u];
    return red;
}

std::vector<std::uint32_t> Dispatch(AgcDriver::VulkanDevice& device, const ShaderRecompiler::RecompileResult& result, std::uint32_t record, std::uint32_t* keys = Keys.data()) {
    if (!LazyHeapPath()) return DispatchOnce(device, result, record, keys);
    const auto first = DispatchOnce(device, result, record, keys);
    const auto second = DispatchOnce(device, result, record, keys);
    for (std::size_t word = 0; word < first.size(); ++word) Require(first[word] == second[word] || NullSampleWord(first[word]), "image table reuse, lazy: the first dispatch read a word that is neither the null sample nor the resolved one");
    return second;
}

std::vector<std::uint32_t> DispatchOnQueue(AgcDriver::VulkanDevice& device, const ShaderRecompiler::RecompileResult& program, std::uint32_t element) {
    std::vector<std::uint32_t> row;
    std::exception_ptr failure;
    std::thread queue([&] {
        try {
            AgcDriver::GuestMemory::BumpCollectEpoch();
            row = Dispatch(device, program, element);
        } catch (...) {
            failure = std::current_exception();
        }
    });
    queue.join();
    if (failure) std::rethrow_exception(failure);
    return row;
}

std::vector<std::uint32_t> Row(const float* texels) {
    std::vector<std::uint32_t> row(Lanes);
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) row[lane] = std::bit_cast<std::uint32_t>(texels[lane % Width]);
    return row;
}

struct Step {
    std::uint64_t reused;
    std::uint64_t resolved;
};

Step Since(const AgcDriver::Graphics::ImageTableReuseCounts& before) {
    const auto now = AgcDriver::Graphics::ImageTableReuses();
    return {now.reused - before.reused, now.resolved - before.resolved};
}

void ExpectWrites(const AgcDriver::Graphics::ImageTableReuseCounts& before, std::uint64_t kept, std::uint64_t made, const std::string& what) {
    static const bool keptSets = std::getenv("APS5_KEPT_DESCRIPTOR_SETS") == nullptr || std::string(std::getenv("APS5_KEPT_DESCRIPTOR_SETS")) != "0";
    const auto now = AgcDriver::Graphics::ImageTableReuses();
    const auto keptNow = now.writesKept - before.writesKept;
    const auto madeNow = now.writesMade - before.writesMade;
    if (HeapPath) {
        Require(keptNow == 0u && madeNow == 0u, "image table reuse: " + what + ": the heap path recorded per-draw table descriptors");
        return;
    }
    if (chained) {
        Require(keptNow == 0u && madeNow == 0u, "image table reuse: " + what + ": table descriptors were recorded for a set from the shared pool chain");
        return;
    }
    if (!keptSets) {
        Require(keptNow == 0u && madeNow == kept + made, "image table reuse: " + what + ": table descriptors were kept with kept sets turned off");
        return;
    }
    Require(keptNow == kept && madeNow == made, "image table reuse: " + what + ": " + std::to_string(keptNow) + " table descriptor writes kept and " + std::to_string(madeNow) + " made, expected " + std::to_string(kept) + " and " + std::to_string(made));
}

void Expect(const AgcDriver::Graphics::ImageTableReuseCounts& before, std::uint64_t reused, std::uint64_t resolved, const std::string& what) {
    const auto step = Since(before);
    if (HeapPath) reused = resolved = 0u;
    Require(step.reused == reused && step.resolved == resolved, "image table reuse: " + what + ": " + std::to_string(step.reused) + " reused and " + std::to_string(step.resolved) + " resolved tables, expected " + std::to_string(reused) + " and " + std::to_string(resolved));
}

void RunImageStore(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    for (std::uint32_t texture = 0; texture < Records; ++texture) {
        Fill(block, texture, 0.125f);
        SetRecord(block, texture, texture);
    }
    const auto srt = Buffer(block.Table(), Records * Stride);
    std::copy(srt.begin(), srt.end(), Srt.begin());
    const auto result = Compile(device, block);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto before = AgcDriver::Graphics::ImageTableReuses();
    Require(Dispatch(device, result, 25) == Row(block.Texels(25)), "image table reuse: the table before an image store sampled the wrong entry");
    Require(Dispatch(device, result, 27) == Row(block.Texels(27)), "image table reuse: the table resolved again before an image store sampled the wrong entry");
    Require(Dispatch(device, result, 23) == Row(block.Texels(23)), "image table reuse: the table reused before an image store sampled the wrong entry");
    Store(device, block, 23);
    std::vector<float> stored(Width);
    for (std::uint32_t x = 0; x < Width; ++x) stored[x] = -4.0f - static_cast<float>(x);
    Require(Dispatch(device, result, 23) == Row(stored.data()), "image table reuse: an entry an image store left results pending over kept its old texels");
    Expect(before, 3 - CpuWriteResolutions, CpuWriteResolutions + 1, "CPU writes to a new table's 64 KiB block, then an image store leaving results pending over an entry");
    AgcDriver::Graphics::StorageTexture::FlushPending(AddressOf(block.Texels(23)), TextureBytes, nullptr, "test");
    device.WaitIdle();
    Require(Row(block.Texels(23)) == Row(stored.data()), "image table reuse: the image store wrote the wrong values");
}

void RunUntrackedImageTableMutation(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    alignas(256) static std::array<std::array<float, Width * Height>, Records> pixels;
    for (std::uint32_t record = 0; record < Records; ++record) {
        auto& image = pixels[record];
        for (std::size_t i = 0; i < image.size(); ++i) image[i] = static_cast<float>(record * image.size() + i);
        Require(AgcDriver::GuestMemory::CollectWrites(AddressOf(image.data()), sizeof(image)) == 0, "image table mutation: the source unexpectedly has a write generation");
        SetRecord(block, record, record);
        const auto entry = Image(image.data());
        std::copy(entry.begin(), entry.end(), block.Table() + record * (Stride / 4u) + 4);
        Keys[record] = record;
    }
    const auto table = Buffer(block.Table(), Records * Stride);
    const auto keys = Buffer(Keys.data(), static_cast<std::uint32_t>(sizeof(Keys)));
    std::copy(table.begin(), table.end(), Srt.begin());
    std::copy(keys.begin(), keys.end(), Srt.begin() + 4);
    SetOutput(Output.data());
    const auto result = Compile(device, block);
    constexpr std::uint32_t changed = 13;
    constexpr std::uint32_t neighbor = changed + 1;
    const auto original = Row(pixels[changed].data());
    Require(Dispatch(device, result, changed) == original, "image table mutation: the first sample of the untracked source was wrong");
    Require(Dispatch(device, result, changed) == original, "image table mutation: an unchanged source returned different texels");
    for (auto& texel : pixels[changed]) texel += 0.5f;
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(AgcDriver::GuestMemory::CollectWrites(AddressOf(pixels[changed].data()), sizeof(pixels[changed])) == 0, "image table mutation: the CPU store unexpectedly supplied a write generation");
    Require(Dispatch(device, result, changed) == Row(pixels[changed].data()), "image table mutation: the texture contained stale texels after an untracked CPU write and epoch change");
    Require(Dispatch(device, result, neighbor) == Row(pixels[neighbor].data()), "image table mutation: an adjacent descriptor returned the changed image");
}

bool RunEntryMemo(AgcDriver::VulkanDevice& device, const GuestBlock& block, const GuestBlock& plain) {
    using AgcDriver::Graphics::ShaderResources;
    namespace RuntimeSwitches = AgcDriver::Graphics::RuntimeSwitches;
    using AgcDriver::Graphics::RuntimeSwitch;
    const auto& context = device.graphicsContext();
    auto* srt = block.Table() + 1024u;
    auto* keys = block.Table() + 2048u;
    auto* output = block.Table() + 4096u;
    for (std::uint32_t texture = 0; texture < Records; ++texture) {
        Fill(plain, texture, 0.375f);
        SetRecord(block, texture, texture, &plain);
    }
    for (std::uint32_t key = 0; key < Records; ++key) keys[key] = key;
    const auto table = Buffer(block.Table(), Records * Stride);
    const auto keyView = Buffer(keys, static_cast<std::uint32_t>(sizeof(Keys)));
    const auto outputView = Buffer(output, static_cast<std::uint32_t>(sizeof(Output)));
    std::copy(table.begin(), table.end(), srt);
    std::copy(keyView.begin(), keyView.end(), srt + 4);
    std::copy(outputView.begin(), outputView.end(), srt + 8);
    const auto program = Compile(device, block, srt, keys);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const AgcDriver::Graphics::CompiledShader shader{ShaderStage::Compute, &program, 0};
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    struct Built {
        std::shared_ptr<ShaderResources> resources;
        std::uint64_t reused = 0;
        std::uint64_t resolved = 0;
        std::uint64_t memoHits = 0;
    };
    const auto make = [&](const std::string& what) {
        const auto before = AgcDriver::Graphics::ImageTableReuses();
        Built built{std::make_shared<ShaderResources>(context, shader)};
        const auto after = AgcDriver::Graphics::ImageTableReuses();
        built.reused = after.reused - before.reused;
        built.resolved = after.resolved - before.resolved;
        built.memoHits = after.entryMemoHits - before.entryMemoHits;
        Require(built.resources->SampledTextures().size() == Records, "image table entry memo: " + what + ": the build does not hold one texture per table entry");
        Require(built.reused + built.resolved == 1u, "image table entry memo: " + what + ": the build reused " + std::to_string(built.reused) + " and resolved " + std::to_string(built.resolved) + " tables, not one table");
        return built;
    };
    const auto describe = [](const Built& built) { return std::to_string(built.reused) + " reused, " + std::to_string(built.resolved) + " resolved, " + std::to_string(built.memoHits) + " memo hits"; };
    const auto build = [&](std::uint64_t reused, std::uint64_t memoHits, const std::string& what) {
        auto built = make(what);
        Require(built.reused == reused && built.memoHits == memoHits, "image table entry memo: " + what + ": " + describe(built) + "; expected " + std::to_string(reused) + " reused and " + std::to_string(memoHits) + " memo hits");
        return built.resources;
    };
    const auto settle = [&](const std::string& what) {
        for (std::uint64_t attempt = 0; attempt <= CpuWriteResolutions; ++attempt) {
            auto built = make(what);
            Require(built.memoHits == 0u, "image table entry memo: " + what + ": the memo served a build before any reuse checked the cache by key (" + describe(built) + ")");
            if (built.reused == 1u) return built.resources;
        }
        Require(false, "image table entry memo: " + what + ": the table was not reused within " + std::to_string(CpuWriteResolutions + 1u) + " builds after it was resolved");
        return std::shared_ptr<ShaderResources>{};
    };
    const auto first = build(0, 0, "the first build");
    const auto second = settle("the first reuse, which checks the cache by key");
    const auto third = build(1, 1, "the next build, with no cache entry erased since the first reuse");
    Require(third->SampledTextures() == second->SampledTextures(), "image table entry memo: the build through the memo holds other textures than the reuse that checked the cache by key");
    AgcDriver::Graphics::ClearCachedTextures(device.Device());
    const auto cleared = build(0, 0, "the build after the sampled-texture cache was cleared");
    for (std::size_t texture = 0; texture < Records; ++texture) Require(cleared->SampledTextures()[texture] != first->SampledTextures()[texture], "image table entry memo: the build after the cache was cleared kept texture " + std::to_string(texture) + " of the erased entries");
    const auto again = settle("the first reuse after the clear, which checks the cache by key");
    const auto memo = build(1, 1, "the next reuse after the clear");
    Require(memo->SampledTextures() == again->SampledTextures(), "image table entry memo: the memo after the clear holds other textures than the reuse before it");
    RuntimeSwitches::Assign(RuntimeSwitch::NoTableEntryMemo, true);
    const auto control = build(1, 0, "under APS5_NO_TABLE_ENTRY_MEMO");
    RuntimeSwitches::Assign(RuntimeSwitch::NoTableEntryMemo, false);
    Require(control->SampledTextures() == again->SampledTextures(), "image table entry memo: under APS5_NO_TABLE_ENTRY_MEMO the reuse holds other textures");
    AgcDriver::Graphics::ClearCachedTextures(device.Device());
    return true;
}

bool RunReusedTableRecords(AgcDriver::VulkanDevice& device, const GuestBlock& block, const GuestBlock& plain) {
    using AgcDriver::Graphics::ShaderResources;
    const bool extended = std::getenv("APS5_NO_EXTENDED_FAST_PROOFS") == nullptr;
    const auto& context = device.graphicsContext();
    if (context.hostImportAlignment == 0 || AgcDriver::Graphics::HostImportFor(context, AddressOf(block.Table()), BlockBytes) == nullptr) {
        Require(std::getenv("ANYPS5_REQUIRE_VULKAN") == nullptr, "image table reuse records: the table block needs a host import");
        std::puts("host imports are unavailable: the records of a reused table are not tested");
        return false;
    }
    auto* srt = block.Table() + 1024u;
    auto* keys = block.Table() + 2048u;
    auto* firstOutput = block.Table() + 4096u;
    auto* secondOutput = firstOutput + Lanes * 4u;
    for (std::uint32_t texture = 0; texture < Records; ++texture) {
        Fill(plain, texture, 0.625f);
        SetRecord(block, texture, texture, &plain);
    }
    for (std::uint32_t key = 0; key < Records; ++key) keys[key] = key;
    const auto table = Buffer(block.Table(), Records * Stride);
    const auto keyView = Buffer(keys, static_cast<std::uint32_t>(sizeof(Keys)));
    std::copy(table.begin(), table.end(), srt);
    std::copy(keyView.begin(), keyView.end(), srt + 4);
    const auto firstView = Buffer(firstOutput, static_cast<std::uint32_t>(sizeof(Output)));
    std::copy(firstView.begin(), firstView.end(), srt + 8);
    const auto first = Compile(device, block, srt, keys);
    const auto secondView = Buffer(secondOutput, static_cast<std::uint32_t>(sizeof(Output)));
    std::copy(secondView.begin(), secondView.end(), srt + 8);
    const auto second = Compile(device, block, srt, keys);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const AgcDriver::Graphics::CompiledShader firstShader{ShaderStage::Compute, &first, 0};
    const AgcDriver::Graphics::CompiledShader secondShader{ShaderStage::Compute, &second, 0};
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto before = AgcDriver::Graphics::ImageTableReuses();
    auto firstResources = std::make_shared<ShaderResources>(context, firstShader);
    auto secondResources = std::make_shared<ShaderResources>(context, secondShader);
    const auto built = Since(before);
    Require(built.resolved == 1u && built.reused == 1u, "image table reuse records: the second build did not reuse the first one's table (" + std::to_string(built.reused) + " reused and " + std::to_string(built.resolved) + " resolved tables)");
    Require(firstResources->Reusable() && secondResources->Reusable(), "image table reuse records: the builds over the table are not reusable");
    ShaderResources::ProofReport report{};
    Require(secondResources->Revalidate(secondShader, &report), "image table reuse records: the build over the reused table did not prove current");
    if (extended) Require(report.path == ShaderResources::ProofPath::Fast, "image table reuse records: the build over the reused table took the full walk instead of the fast proof");
    else Require(report.path == ShaderResources::ProofPath::Full, "image table reuse records: with the extended fast proofs off the build over the reused table took the fast proof, so the test no longer reaches the case");
    Require(firstResources->Revalidate(firstShader, &report) && report.path == ShaderResources::ProofPath::Fast, "image table reuse records: the build that resolved the table did not take the fast proof");
    secondResources.reset();
    firstResources.reset();
    return true;
}

void RunPendingWriteBack(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    if (!AgcDriver::GuestMemory::WriteWatched()) return;
    for (std::uint32_t texture = 0; texture < Records; ++texture) {
        Fill(block, texture, 0.875f);
        SetRecord(block, texture, texture);
    }
    const auto srt = Buffer(block.Table(), Records * Stride);
    const auto keys = Buffer(Keys.data(), static_cast<std::uint32_t>(sizeof(Keys)));
    std::copy(srt.begin(), srt.end(), Srt.begin());
    std::copy(keys.begin(), keys.end(), Srt.begin() + 4);
    SetOutput(Output.data());
    const auto result = Compile(device, block);
    SetOutput(block.Texels(13));
    const auto writer = Compile(device, block);
    SetOutput(Output.data());
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto before = AgcDriver::Graphics::ImageTableReuses();
    const auto old = Row(block.Texels(13));
    Require(Dispatch(device, result, 25) == Row(block.Texels(25)), "image table reuse: the table before a write-back was left pending sampled the wrong entry");
    Require(Dispatch(device, result, 13) == old, "image table reuse: the table reused before a write-back was left pending sampled the wrong entry");
    Expect(before, 2 - CpuWriteResolutions, CpuWriteResolutions, "two dispatches of a table before a write-back is left pending");
    Keys[0] = 13;
    device.Dispatch(writer, 1, 1, 1, {}, AddressOf(TableCode.data()));
    const auto& context = device.graphicsContext();
    if (AgcDriver::Graphics::HostImportCovers(context, AddressOf(block.Texels(13)), TextureBytes) || !AgcDriver::Graphics::AnyPendingCpuWrites(context) || Row(block.Texels(13)) != old) {
        device.WaitIdle();
        std::puts("a dispatch's write-back over a table entry was not left pending: a table used over a pending write-back is not tested");
        return;
    }
    const auto sampled = Dispatch(device, result, 13);
    const auto written = Row(block.Texels(13));
    Require(written != old && written[4] == old[1], "image table reuse: the dispatch writing into an entry's texels with its write-back left pending stored the wrong values");
    const auto step = Since(before);
    Require(sampled == written, std::string("image table reuse: a table used while a dispatch's write-back was pending over an entry sampled ") + (sampled == old ? "the entry's old texels" : "neither the entry's old texels nor the written ones") + " (" + std::to_string(step.reused) + " reused and " + std::to_string(step.resolved) + " resolved tables in the step)");
    Expect(before, 3 - CpuWriteResolutions, CpuWriteResolutions + 1, "a write-back pending over an entry when its table is used again");
}

void RunViewedStore(AgcDriver::VulkanDevice& device, const GuestBlock& block, const GuestBlock& plain) {
    const auto& context = device.graphicsContext();
    if (context.hostImportAlignment == 0 || AgcDriver::Graphics::HostImportFor(context, AddressOf(block.Table()), BlockBytes) == nullptr) {
        Require(std::getenv("ANYPS5_REQUIRE_VULKAN") == nullptr, "image table reuse: storage-viewed entries require host imports");
        std::puts("host imports are unavailable: a table of storage-viewed entries is not tested");
        return;
    }
    if (!AgcDriver::GuestMemory::WriteWatched()) {
        std::puts("guest memory has no write watch: a table of storage-viewed entries is not tested");
        return;
    }
    for (std::uint32_t texture = 0; texture < Records; ++texture) {
        const auto& texels = texture < Viewed ? block : plain;
        Fill(texels, texture, 0.375f);
        SetRecord(block, texture, texture, &texels);
    }
    if (!device.BindlessImagesEnabled()) Require(!AgcDriver::Graphics::HostImportCovers(context, AddressOf(plain.Texels(Viewed)), TextureBytes), "image table reuse: the entries outside the storage-viewed block are host-imported");
    const auto srt = Buffer(block.Table(), Records * Stride);
    std::copy(srt.begin(), srt.end(), Srt.begin());
    const auto result = Compile(device, block);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(Dispatch(device, result, 23) == Row(block.Texels(23)), "image table reuse: a table of storage-viewed entries sampled the wrong entry");
    Store(device, block, 23);
    std::vector<float> stored(Width);
    for (std::uint32_t x = 0; x < Width; ++x) stored[x] = -4.0f - static_cast<float>(x);
    const auto before = AgcDriver::Graphics::ImageTableReuses();
    Require(DispatchOnQueue(device, result, 23) == Row(stored.data()), "image table reuse: a table used on another queue sampled stale texels from a storage-viewed entry with a pending write");
    Store(device, block, 23, RestoreCode);
    std::vector<float> restored(Width);
    for (std::uint32_t x = 0; x < Width; ++x) restored[x] = 4.0f - static_cast<float>(x);
    Require(Dispatch(device, result, 23) == Row(restored.data()), "image table reuse: a reused table kept the old texels of a storage-viewed entry a second image store left pending");
    Require(Dispatch(device, result, 21) == Row(block.Texels(21)), "image table reuse: a reused table of storage-viewed entries sampled the wrong entry");
    Require(Dispatch(device, result, 40) == Row(plain.Texels(40)), "image table reuse: a reused table sampled the wrong entry outside the storage-viewed block");
    Expect(before, 4, 0, "a table of storage-viewed and other entries, image stores leaving results pending over one between dispatches");
    AgcDriver::Graphics::StorageTexture::FlushPending(AddressOf(block.Texels(23)), TextureBytes, nullptr, "test");
    device.WaitIdle();
    Require(Row(block.Texels(23)) == Row(restored.data()), "image table reuse: the image stores over a storage-viewed entry wrote the wrong values");

    for (std::uint32_t texture = Viewed; texture < Records; ++texture) {
        Fill(block, texture, 0.625f);
        SetRecord(block, texture, texture);
    }
    const auto viewedOnly = Compile(device, block);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto kept = AgcDriver::Graphics::ImageTableReuses();
    Require(Dispatch(device, viewedOnly, 40) == Row(block.Texels(40)), "image table reuse: a table of only storage-viewed entries sampled the wrong entry");
    Require(Dispatch(device, viewedOnly, 41) == Row(block.Texels(41)), "image table reuse: a table of only storage-viewed entries resolved again sampled the wrong entry");
    Expect(kept, 0, 2, "a table of only storage-viewed entries, which has nothing to reuse");
}

bool RunEntryLimit(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    using AgcDriver::Graphics::StorageTexture;
    const auto& context = device.graphicsContext();
    if (context.hostImportAlignment == 0 || AgcDriver::Graphics::HostImportFor(context, AddressOf(block.Table()), BlockBytes) == nullptr) {
        Require(std::getenv("ANYPS5_REQUIRE_VULKAN") == nullptr, "image table reuse: storage-viewed entries require host imports");
        std::puts("host imports are unavailable: a table of more storage-viewed entries than the storage cache's entry limit is not tested");
        return false;
    }
    if (!AgcDriver::GuestMemory::WriteWatched()) {
        std::puts("guest memory has no write watch: a table of more storage-viewed entries than the storage cache's entry limit is not tested");
        return false;
    }
    AgcDriver::Graphics::Recorder::CountPresent();
    for (std::uint32_t texture = 0; texture < Records; ++texture) {
        Fill(block, texture, 0.875f);
        SetRecord(block, texture, texture);
    }
    const auto srt = Buffer(block.Table(), Records * Stride);
    const auto keys = Buffer(Keys.data(), static_cast<std::uint32_t>(sizeof(Keys)));
    std::copy(srt.begin(), srt.end(), Srt.begin());
    std::copy(keys.begin(), keys.end(), Srt.begin() + 4);
    SetOutput(Output.data());
    const auto result = Compile(device, block);
    const auto live = [&](std::uint32_t texture) { return StorageTexture::FindLive(AddressOf(block.Texels(texture)), TextureBytes); };
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(Dispatch(device, result, 23) == Row(block.Texels(23)), "image table reuse: a table of more storage-viewed entries than the entry limit sampled the wrong entry");
    std::vector<std::weak_ptr<StorageTexture>> images(Records);
    const bool lazy = LazyHeapPath();
    for (std::uint32_t texture = 0; texture < Records; ++texture) {
        if (lazy && texture != 23u) continue;
        images[texture] = live(texture);
        Require(!images[texture].expired(), "image table reuse: entry " + std::to_string(texture) + " of a table of " + std::to_string(Records) + " storage-viewed entries was evicted inside the dispatch that selected the table, under a limit of " + std::to_string(EntryLimit) + " entries");
    }
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(Dispatch(device, result, 41) == Row(block.Texels(41)), "image table reuse: the second dispatch of a table of more storage-viewed entries than the entry limit sampled the wrong entry");
    for (std::uint32_t texture = 0; texture < Records; ++texture) {
        if (lazy && texture != 23u) continue;
        const auto again = live(texture);
        Require(again != nullptr && again == images[texture].lock(), "image table reuse: entry " + std::to_string(texture) + " of a table of " + std::to_string(Records) + " storage-viewed entries was made again by the next dispatch of the same table in the same present, under a limit of " + std::to_string(EntryLimit) + " entries");
    }
    return true;
}

std::array<std::uint32_t, 8> EntryWords(const GuestBlock& block, std::uint32_t texture) {
    std::array<std::uint32_t, 8> words{};
    const auto image = Image(block.Texels(texture));
    std::copy(image.begin(), image.end(), words.begin());
    return words;
}

std::vector<std::uint32_t> FilledRow(float value) {
    const std::vector<float> texels(Width, value);
    return Row(texels.data());
}

void SetTableInputs(const GuestBlock& block, std::uint32_t entries, const std::uint32_t* keys) {
    const auto srt = Buffer(block.Table(), entries * Stride);
    const auto keyBuffer = Buffer(keys, entries * static_cast<std::uint32_t>(sizeof(*keys)));
    std::copy(srt.begin(), srt.end(), Srt.begin());
    std::copy(keyBuffer.begin(), keyBuffer.end(), Srt.begin() + 4);
    SetOutput(Output.data());
}

ShaderRecompiler::RecompileResult CompileTable(AgcDriver::VulkanDevice& device, const GuestBlock& block, std::uint32_t first = 0) {
    for (std::uint32_t texture = 0; texture < Records; ++texture) {
        Fill(block, texture + first, 0.625f);
        SetRecord(block, texture, texture + first);
    }
    SetTableInputs(block, Records, Keys.data());
    return Compile(device, block);
}

bool RunRetakenDepthSurface(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    const auto context = device.graphicsContext();
    const auto address = AddressOf(block.Texels(RetakenEntry));
    const auto planeBytes = static_cast<std::size_t>(AgcDriver::Graphics::DepthSliceBytes({Width, Height}, 4u));
    if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(address, planeBytes)) {
        std::puts("guest memory has no write watch: a depth surface taken again under a kept image table is not tested");
        return false;
    }
    const auto result = CompileTable(device, block);
    const auto words = EntryWords(block, RetakenEntry);
    const auto resource = AgcDriver::Graphics::DecodeTextureResource(words);
    const AgcDriver::Graphics::DepthTarget target{address, 0, {Width, Height}, VK_FORMAT_D32_SFLOAT, RetakenClearDepth, 0};
    Require(AgcDriver::Graphics::DepthSurfaceView(context, target, false) != VK_NULL_HANDLE, "image table reuse: the depth surface at an entry was not created");
    AgcDriver::Graphics::RetireDepthSurfaces(context.device, address, TextureBytes);

    AgcDriver::GuestMemory::BumpCollectEpoch();
    auto before = AgcDriver::Graphics::ImageTableReuses();
    std::vector<std::uint32_t> remembered;
    for (std::uint64_t dispatch = 0; dispatch <= CpuWriteResolutions; ++dispatch) {
        remembered = Dispatch(device, result, RetakenEntry);
        Require(remembered == Row(block.Texels(RetakenEntry)), "image table reuse: the table over a retired depth surface sampled the wrong entry");
    }
    if (AgcDriver::Graphics::HostImportCovers(context, address, TextureBytes)) {
        std::puts("the entry over the retired depth surface is host-imported: a depth surface taken again under a kept image table is not tested");
        return false;
    }
    Expect(before, 1, CpuWriteResolutions, "a new table's dispatches over a retired depth surface");

    const auto stamp = AgcDriver::GuestMemory::NewestStamp(address, planeBytes);
    const auto serial = AgcDriver::Graphics::DepthSurfacesSerial();
    Require(AgcDriver::Graphics::DepthSurfaceTexture(context, words, resource, {}) == nullptr, "image table reuse: the retired depth surface at an entry serves it before it is taken again");
    Require(AgcDriver::Graphics::DepthSurfaceView(context, target, false) != VK_NULL_HANDLE, "image table reuse: the retired depth surface at an entry was not taken again");
    const auto retakenSerial = AgcDriver::Graphics::DepthSurfacesSerial();
    const auto served = AgcDriver::Graphics::DepthSurfaceTexture(context, words, resource, {});
    Require(served != nullptr && AgcDriver::Graphics::DepthSurfaceHolds(context, resource, served.get()), "image table reuse: the depth surface taken again at an entry does not serve it, so the step tests nothing");
    const auto retakenStamp = AgcDriver::GuestMemory::NewestStamp(address, planeBytes);

    before = AgcDriver::Graphics::ImageTableReuses();
    const auto kept = Dispatch(device, result, RetakenEntry);
    const auto step = Since(before);
    std::printf("a depth surface taken again at a kept table's entry: depth surfaces serial %llu before the take and %llu after, newest stamp over its plane %llu before and %llu after, %llu reused and %llu resolved tables in the dispatch after the take\n", static_cast<unsigned long long>(serial), static_cast<unsigned long long>(retakenSerial), static_cast<unsigned long long>(stamp), static_cast<unsigned long long>(retakenStamp), static_cast<unsigned long long>(step.reused), static_cast<unsigned long long>(step.resolved));

    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto walked = Dispatch(device, result, RetakenEntry);
    Require(walked != remembered, "image table reuse: the walk after the depth surface at an entry was taken again sampled what the kept table holds, so the step tests nothing");
    Require(walked == FilledRow(RetakenClearDepth), "image table reuse: the walk after the depth surface at an entry was taken again did not sample its cleared depth plane");
    Require(kept == walked, std::string("image table reuse: a table kept while the depth surface at an entry was retired sampled ") + (kept == remembered ? "the entry's guest memory" : "neither the entry's guest memory nor the depth plane") + " after the surface was taken again, where a walk samples the depth plane (" + std::to_string(step.reused) + " reused and " + std::to_string(step.resolved) + " resolved tables in that dispatch)");
    AgcDriver::Graphics::NoteDepthMetadataFill(address, planeBytes, std::bit_cast<std::uint32_t>(FilledDepth));
    const auto filled = Dispatch(device, result, RetakenEntry);
    Require(filled == FilledRow(FilledDepth), std::string("image table reuse: a table kept over a depth surface whose plane was filled sampled ") + (filled == walked ? "the depth from before the fill" : "neither depth"));
    return true;
}

bool RunMirroredDepthSurface(AgcDriver::VulkanDevice& device, const GuestBlock& block, bool cleared) {
    const auto context = device.graphicsContext();
    const auto address = AddressOf(block.Texels(RetakenEntry));
    const VkExtent2D extent{Width, Height};
    const auto planeBytes = static_cast<std::size_t>(AgcDriver::Graphics::DepthSliceBytes(extent, 4u));
    const auto htileBytes = static_cast<std::size_t>(AgcDriver::Graphics::HtileMetadataBytes(extent));
    if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(address, planeBytes + htileBytes)) {
        std::puts("guest memory has no write watch: a Z64KBX depth surface taken again under a kept image table is not tested");
        return false;
    }
    const auto result = CompileTable(device, block);
    const auto words = EntryWords(block, RetakenEntry);
    const auto resource = AgcDriver::Graphics::DecodeTextureResource(words);
    AgcDriver::Graphics::DepthTarget target{address, 0, extent, VK_FORMAT_D32_SFLOAT, RetakenClearDepth, 0};
    target.htileAddress = address + planeBytes;
    target.depthSwizzle = AgcDriver::Graphics::XorSwizzleMode(AgcDriver::Graphics::TextureTileMode::kZ64KBX);
    Require(AgcDriver::Graphics::DepthSurfaceView(context, target, false) != VK_NULL_HANDLE, "image table reuse: the Z64KBX depth surface at an entry was not created");
    std::fill_n(block.Texels(RetakenEntry), planeBytes / sizeof(float), LoadedDepth);
    Require(Dispatch(device, result, RetakenEntry) == FilledRow(LoadedDepth), "image table reuse: the Z64KBX depth surface at an entry did not load the depth the CPU wrote over its plane");
    const auto loaded = AgcDriver::Graphics::CachedSampledTexture(context, words);
    Require(loaded != nullptr && AgcDriver::Graphics::DepthSurfaceHolds(context, resource, loaded.get()), "image table reuse: the walk that loaded the Z64KBX depth surface's plane at an entry did not bind the surface's own view");
    AgcDriver::Graphics::RetireDepthSurfaces(context.device, address, TextureBytes);

    AgcDriver::GuestMemory::BumpCollectEpoch();
    auto before = AgcDriver::Graphics::ImageTableReuses();
    std::vector<std::uint32_t> remembered;
    for (std::uint64_t dispatch = 0; dispatch <= CpuWriteResolutions; ++dispatch) {
        remembered = Dispatch(device, result, RetakenEntry);
        Require(remembered == FilledRow(LoadedDepth), "image table reuse: the table over a retired Z64KBX depth surface sampled the wrong entry");
    }
    if (AgcDriver::Graphics::HostImportCovers(context, address, TextureBytes)) {
        std::puts("the entry over the retired depth surface is host-imported: a Z64KBX depth surface taken again under a kept image table is not tested");
        return false;
    }
    Expect(before, 1, CpuWriteResolutions, "a new table's dispatches over a retired Z64KBX depth surface");
    const auto snapshot = AgcDriver::Graphics::CachedSampledTexture(context, words);

    const auto stamp = AgcDriver::GuestMemory::NewestStamp(address, planeBytes);
    const auto serial = AgcDriver::Graphics::DepthSurfacesSerial();
    Require(!AgcDriver::Graphics::DepthPlanesStale(), "image table reuse: a depth plane is stale before the Z64KBX depth surface at an entry is taken again");
    Require(AgcDriver::Graphics::DepthSurfaceTexture(context, words, resource, {}) == nullptr, "image table reuse: the retired Z64KBX depth surface at an entry serves it before it is taken again");
    if (cleared) AgcDriver::Graphics::NoteHtileDepthClear(target.htileAddress, htileBytes, htileBytes);
    Require(AgcDriver::Graphics::DepthSurfaceView(context, target, cleared) != VK_NULL_HANDLE, "image table reuse: the retired Z64KBX depth surface at an entry was not taken again");
    const auto retakenSerial = AgcDriver::Graphics::DepthSurfacesSerial();
    Require(AgcDriver::Graphics::DepthPlanesStale() == cleared, cleared ? "image table reuse: the Z64KBX depth surface taken again after an HTILE clear with depth written left its plane current" : "image table reuse: the Z64KBX depth surface taken again with no depth work left its plane stale");
    const auto served = AgcDriver::Graphics::DepthSurfaceTexture(context, words, resource, {});
    Require(served != nullptr && AgcDriver::Graphics::DepthSurfaceHolds(context, resource, served.get()), "image table reuse: the Z64KBX depth surface taken again at an entry does not serve it, so the step tests nothing");
    const auto retakenStamp = AgcDriver::GuestMemory::NewestStamp(address, planeBytes);

    const auto storesBefore = AgcDriver::Graphics::DepthPlaneStoreCounts().stores;
    before = AgcDriver::Graphics::ImageTableReuses();
    const auto kept = Dispatch(device, result, RetakenEntry);
    const auto step = Since(before);
    const auto storesKept = AgcDriver::Graphics::DepthPlaneStoreCounts().stores;
    std::printf("%s at a kept table's entry: depth surfaces serial %llu before the take and %llu after, newest stamp over its plane %llu before and %llu after, %llu reused and %llu resolved tables in the dispatch after the take, depth plane stores %llu before that dispatch and %llu after it\n", cleared ? "a Z64KBX depth surface taken again after an HTILE clear with depth written" : "a Z64KBX depth surface taken again with no depth work", static_cast<unsigned long long>(serial), static_cast<unsigned long long>(retakenSerial), static_cast<unsigned long long>(stamp), static_cast<unsigned long long>(retakenStamp), static_cast<unsigned long long>(step.reused), static_cast<unsigned long long>(step.resolved), static_cast<unsigned long long>(storesBefore), static_cast<unsigned long long>(storesKept));

    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto walked = Dispatch(device, result, RetakenEntry);
    std::printf("depth plane stores after the walk: %llu\n", static_cast<unsigned long long>(AgcDriver::Graphics::DepthPlaneStoreCounts().stores));
    const auto walkedTexture = AgcDriver::Graphics::CachedSampledTexture(context, words);
    Require(walkedTexture != nullptr && walkedTexture != snapshot && AgcDriver::Graphics::DepthSurfaceHolds(context, resource, walkedTexture.get()), "image table reuse: the walk after the Z64KBX depth surface at an entry was taken again did not bind the surface's own view");
    if (!cleared) {
        Require(walked == remembered && kept == walked, "image table reuse: a Z64KBX depth surface whose plane was loaded from memory, taken again with no depth work, sampled other texels than its kept snapshot");
        return true;
    }
    Require(walked != remembered, "image table reuse: the walk after the HTILE-cleared Z64KBX depth surface at an entry was taken again sampled what the kept table holds, so the step tests nothing");
    Require(walked == FilledRow(RetakenClearDepth), "image table reuse: the walk after the Z64KBX depth surface at an entry was taken again did not sample the depth its HTILE clear left");
    Require(kept == walked, std::string("image table reuse: a table kept while the Z64KBX depth surface at an entry was retired sampled ") + (kept == remembered ? "the entry's guest memory" : "neither the entry's guest memory nor the depth plane") + " after the surface was taken again with an HTILE clear, where a walk samples the cleared depth plane (" + std::to_string(step.reused) + " reused and " + std::to_string(step.resolved) + " resolved tables in that dispatch)");
    return true;
}

bool RunMultisampleRetry(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    const auto context = device.graphicsContext();
    if ((context.limits.framebufferColorSampleCounts & VK_SAMPLE_COUNT_4_BIT) == 0) {
        std::puts("the device has no 4x color targets: the bindless retry over a multisample target is not tested");
        return false;
    }
    struct Cleanup {
        VkDevice device;
        ~Cleanup() { AgcDriver::Graphics::ClearMultisampleTargets(device); }
    } cleanup{context.device};
    AgcDriver::Graphics::DriverBindlessResolver resolver(context);
    AgcDriver::Graphics::ColorTarget target{};
    target.address = AddressOf(block.Texels(0));
    target.surfaceAddress = target.address;
    target.extent = {Width, Height};
    target.surfaceExtent = target.extent;
    target.format = VK_FORMAT_R8G8B8A8_UNORM;
    target.tileMode = AgcDriver::Graphics::ColorTileMode::RenderTarget;
    target.elementBytes = 4;
    target.bytes = Width * Height * 4u;
    target.samples = 4;
    const auto before = resolver.RetrySerial();
    Require(AgcDriver::Graphics::MultisampleTargetView(context, target) != VK_NULL_HANDLE, "image table reuse: the multisample target over an entry has no view");
    device.SubmitRecorded(true);
    device.WaitIdle();
    const auto resident = resolver.RetrySerial();
    Require(resident != before, "image table reuse: a multisample target that became resident did not move the bindless retry serial, so a compressed FMASK refusal that waited for it is not retried");
    AgcDriver::Graphics::ClearMultisampleTargets(context.device);
    Require(resolver.RetrySerial() != resident, "image table reuse: a multisample target that went away did not move the bindless retry serial, so a refusal made while it held the address is not retried");
    return true;
}

void ExpectRefused(AgcDriver::VulkanDevice& device, const GuestBlock& block, const ShaderRecompiler::RecompileResult& result, const std::string& what) {
    AgcDriver::GuestMemory::BumpCollectEpoch();
    if (LazyHeapPath()) device.BindlessPresentWait();
    std::vector<std::uint32_t> sampled;
    try {
        sampled = Dispatch(device, result, RetakenEntry);
    } catch (const std::runtime_error&) {
    }
    Require(sampled != Row(block.Texels(RetakenEntry)), "image table reuse: the entry was not refused " + what);
}

void ExpectLive(AgcDriver::VulkanDevice& device, const GuestBlock& block, const ShaderRecompiler::RecompileResult& result, const std::string& what) {
    AgcDriver::GuestMemory::BumpCollectEpoch();
    if (LazyHeapPath()) device.BindlessPresentWait();
    const auto sampled = Dispatch(device, result, RetakenEntry);
    Require(sampled == Row(block.Texels(RetakenEntry)), "image table reuse: the entry did not sample its guest memory " + what);
}

template <typename Event>
void ExpectRetried(AgcDriver::VulkanDevice& device, const GuestBlock& block, const ShaderRecompiler::RecompileResult& result, const std::string& refused, const std::string& what, Event event) {
    AgcDriver::Graphics::DriverBindlessResolver resolver(device.graphicsContext());
    device.BindlessPresentWait();
    ExpectRefused(device, block, result, refused);
    const auto serial = resolver.RetrySerial();
    event();
    Require(resolver.RetrySerial() == serial, "image table reuse: the retry serial moved " + what + ", so the step tests nothing");
    device.BindlessPresentWait();
    ExpectLive(device, block, result, what);
}

ShaderRecompiler::RecompileResult CompileTableOverPlane(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    constexpr std::uint32_t PlaneTextures = MultisamplePlaneBytes / TextureBytes;
    static_cast<void>(CompileTable(device, block, PlaneTextures));
    SetRecord(block, RetakenEntry, RetakenEntry);
    for (std::uint32_t texture = 0; texture < PlaneTextures; ++texture) Fill(block, texture, 0.625f);
    return Compile(device, block);
}

AgcDriver::Graphics::ColorTarget MultisampleColorOver(const GuestBlock& block) {
    AgcDriver::Graphics::ColorTarget target{};
    target.address = AddressOf(block.Texels(RetakenEntry));
    target.surfaceAddress = target.address;
    target.extent = {Width, Height};
    target.surfaceExtent = target.extent;
    target.format = VK_FORMAT_R8G8B8A8_UNORM;
    target.tileMode = AgcDriver::Graphics::ColorTileMode::RenderTarget;
    target.elementBytes = 4;
    target.bytes = Width * Height * 4u;
    target.samples = 4;
    return target;
}

bool RunMultisampleColorRefusal(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    const auto context = device.graphicsContext();
    const auto address = AddressOf(block.Texels(RetakenEntry));
    if ((context.limits.framebufferColorSampleCounts & VK_SAMPLE_COUNT_4_BIT) == 0 || !AgcDriver::GuestMemory::Watched(address, MultisamplePlaneBytes)) {
        std::puts("no 4x color targets or no write watch: a refusal over a multisample color target is not tested");
        return false;
    }
    struct Cleanup {
        AgcDriver::VulkanDevice& device;
        ~Cleanup() { device.WaitIdle(); AgcDriver::Graphics::ClearMultisampleTargets(device.Device()); }
    } cleanup{device};
    const auto result = CompileTableOverPlane(device, block);
    auto target = MultisampleColorOver(block);
    const auto draw = [&] {
        Require(AgcDriver::Graphics::MultisampleTargetView(context, target) != VK_NULL_HANDLE, "image table reuse: the multisample target over an entry has no view");
        device.SubmitRecorded(true);
        device.WaitIdle();
    };
    ExpectLive(device, block, result, "before a multisample target took it");
    AgcDriver::Graphics::PrepareMultisampleTargetForDraw_nid_no_patch(context, target);
    draw();
    const auto fill = std::bit_cast<std::uint32_t>(FilledDepth);
    Require(AgcDriver::Graphics::MultisampledColorFillAbsorbs(address, MultisamplePlaneBytes, fill), "image table reuse: the multisample target over an entry did not take a fill of its memory");
    AgcDriver::Graphics::NoteColorMetadataFill(address, MultisamplePlaneBytes, fill);
    draw();
    ExpectLive(device, block, result, "after a multisample target over it was cleared on the host");
    Require(block.Texels(RetakenEntry)[0] == FilledDepth, "image table reuse: reading the entry did not publish the multisample target over it");
    AgcDriver::Graphics::ClearMultisampleTargets(context.device);
    for (std::uint32_t texture = 0; texture < MultisamplePlaneBytes / TextureBytes; ++texture) Fill(block, texture, 0.625f);
    device.BindlessPresentWait();
    ExpectLive(device, block, result, "after the published multisample target went away");
    target.tileMode = AgcDriver::Graphics::ColorTileMode::Z64KBX;
    draw();
    ExpectRetried(device, block, result, "after a multisample target took the memory of a kept entry", "after the guest wrote a texture over the multisample target", [&] {
        for (std::uint32_t texture = 0; texture < MultisamplePlaneBytes / TextureBytes; ++texture) Fill(block, texture, 0.375f);
    });
    AgcDriver::Graphics::ClearMultisampleTargets(context.device);
    device.BindlessPresentWait();
    draw();
    ExpectRetried(device, block, result, "while a multisample target holds its memory", "after a storage image store claimed the multisample target's memory", [&] {
        AgcDriver::Graphics::ClaimMultisampleTargetStore(address, TextureBytes);
    });
    return true;
}

bool RunMultisampleDepthRefusal(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    const auto context = device.graphicsContext();
    const auto address = AddressOf(block.Texels(RetakenEntry));
    GuestBlock metadata(UnimportableBytes);
    const auto htile = AddressOf(metadata.Texels(0));
    const VkExtent2D extent{5u, 3u};
    const auto metadataBytes = static_cast<std::size_t>(AgcDriver::Graphics::HtileMetadataBytes(extent));
    constexpr auto samples = VK_SAMPLE_COUNT_4_BIT;
    if ((context.limits.framebufferDepthSampleCounts & context.limits.sampledImageDepthSampleCounts & samples) == 0 || !AgcDriver::GuestMemory::Watched(address, MultisamplePlaneBytes) || !AgcDriver::GuestMemory::Watched(htile, metadataBytes)) {
        std::puts("no sampled 4x depth targets or no write watch: a refusal over a multisample depth surface is not tested");
        return false;
    }
    struct Cleanup {
        AgcDriver::VulkanDevice& device;
        ~Cleanup() { AgcDriver::Graphics::SetDepthPublicationHookForTest(nullptr); device.WaitIdle(); AgcDriver::Graphics::ClearDepthSurfaces(device.Device()); }
    } cleanup{device};
    std::memset(metadata.Texels(0), 0, metadataBytes);
    const auto result = CompileTableOverPlane(device, block);
    AgcDriver::Graphics::DepthTarget target{address, 0, extent, VK_FORMAT_D32_SFLOAT, 0.0f, 0, htile, false, samples};
    target.depthSwizzle = 24u;
    target.htileDepthOnly = target.iterate256 = target.htilePipeAligned = true;
    const auto draw = [&] {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Require(AgcDriver::Graphics::DepthSurfaceView(context, target) != VK_NULL_HANDLE, "image table reuse: the multisample depth surface over an entry has no view");
        static_cast<void>(AgcDriver::Graphics::NoteDepthSurfaceWrite(context, target));
        Require(AgcDriver::Graphics::ResidentDepthGuardOverlaps_nid_no_patch(address, TextureBytes), "image table reuse: the multisample depth surface over an entry guards no memory");
    };
    draw();
    ExpectLive(device, block, result, "after a draw into the multisample depth surface over it");
    Require(block.Texels(RetakenEntry)[0] == 0.0f, "image table reuse: reading the entry did not publish the multisample depth surface over it");
    block.Texels(RetakenEntry)[0] = 0.25f;
    ExpectLive(device, block, result, "after the guest wrote a published multisample depth surface");
    AgcDriver::Graphics::ClearDepthSurfaces(context.device);
    draw();
    ExpectLive(device, block, result, "after a multisample depth surface was drawn again");
    draw();
    AgcDriver::Graphics::NoteDepthMetadataFill(htile, metadataBytes, 0u);
    ExpectRetried(device, block, result, "while the HTILE fill of a kept entry's multisample depth surface has no store", "after the store of the multisample depth surface's HTILE fill", [&] {
        AgcDriver::GuestMemory::StoreOwnBytes(htile, metadataBytes, [&] { std::memset(metadata.Texels(0), 0, metadataBytes); });
    });
    draw();
    static float* raced = nullptr;
    raced = block.Texels(RetakenEntry) + 1;
    AgcDriver::Graphics::SetDepthPublicationHookForTest([](AgcDriver::Graphics::DepthPublicationStage stage) {
        if (stage == AgcDriver::Graphics::DepthPublicationStage::GuestCopied) *raced += 1.0f;
    });
    ExpectRetried(device, block, result, "while guest writes race its multisample depth surface's publication", "after a publication the guest raced", [&] {
        AgcDriver::Graphics::SetDepthPublicationHookForTest(nullptr);
    });
    const auto releasedAddress = address + MultisamplePlaneBytes / 2u;
    constexpr std::size_t releasedBytes = 4096u;
    for (const bool released : {false, true}) {
        device.WaitIdle();
        AgcDriver::Graphics::ClearDepthSurfaces(context.device);
        for (std::uint32_t texture = 0; texture < MultisamplePlaneBytes / TextureBytes; ++texture) Fill(block, texture, 0.625f);
        std::memset(metadata.Texels(0), 0, metadataBytes);
        device.BindlessPresentWait();
        draw();
        if (released) {
            AgcDriver::GuestMemory::Unwatch(releasedAddress, releasedBytes);
            AgcDriver::Graphics::RetireUnmappedDepth_nid_no_patch(releasedAddress, releasedBytes);
            Require(!AgcDriver::GuestMemory::Watched(releasedAddress, releasedBytes) && AgcDriver::Graphics::ResidentDepthGuardOverlaps_nid_no_patch(address, TextureBytes), "image table reuse: the released page of a multisample depth plane is still watched, or its surface went away");
        }
        AgcDriver::Graphics::SetDepthPublicationHookForTest([](AgcDriver::Graphics::DepthPublicationStage stage) {
            if (stage == AgcDriver::Graphics::DepthPublicationStage::GuestCopied) throw std::runtime_error("image table reuse: the publication is refused");
        });
        const std::string plane = released ? " a multisample depth plane with a released page" : " a whole multisample depth plane";
        ExpectRetried(device, block, result, "while the publication of" + plane + " is refused", "after the guest wrote a mapped page of" + plane, [&] {
            AgcDriver::Graphics::SetDepthPublicationHookForTest(nullptr);
            block.Texels(RetakenEntry)[1] += 1.0f;
        });
    }
    return true;
}

bool RunReplacedDepthSurface(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    const auto context = device.graphicsContext();
    const auto address = AddressOf(block.Texels(RetakenEntry));
    const VkExtent2D otherExtent{Width, 2u * Height};
    const auto planeBytes = static_cast<std::size_t>(AgcDriver::Graphics::DepthSliceBytes(otherExtent, 4u));
    if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(address, planeBytes)) {
        std::puts("guest memory has no write watch: a depth surface replaced under a kept image table is not tested");
        return false;
    }
    const auto result = CompileTable(device, block);
    const auto words = EntryWords(block, RetakenEntry);
    const auto resource = AgcDriver::Graphics::DecodeTextureResource(words);
    const AgcDriver::Graphics::DepthTarget first{address, 0, otherExtent, VK_FORMAT_D32_SFLOAT, RetakenClearDepth, 0};
    Require(AgcDriver::Graphics::DepthSurfaceView(context, first, false) != VK_NULL_HANDLE, "image table reuse: the depth surface of another extent at an entry was not created");
    Require(AgcDriver::Graphics::DepthSurfaceAt(address) && AgcDriver::Graphics::DepthSurfaceTexture(context, words, resource, {}) == nullptr, "image table reuse: the depth surface of another extent at an entry is not live, or serves the entry");

    AgcDriver::GuestMemory::BumpCollectEpoch();
    std::vector<std::uint32_t> remembered;
    for (std::uint64_t dispatch = 0; dispatch <= CpuWriteResolutions; ++dispatch) remembered = Dispatch(device, result, RetakenEntry);
    if (AgcDriver::Graphics::HostImportCovers(context, address, TextureBytes)) {
        std::puts("the entry over the depth surface is host-imported: a depth surface replaced under a kept image table is not tested");
        return false;
    }
    Require(remembered == Row(block.Texels(RetakenEntry)), "image table reuse: the table over a depth surface of another extent at an entry did not sample the entry's guest memory");

    AgcDriver::Graphics::RetireDepthSurfaces(context.device, address, TextureBytes);
    const AgcDriver::Graphics::DepthTarget second{address, 0, {Width, Height}, VK_FORMAT_D32_SFLOAT, ReplacedClearDepth, 0};
    Require(AgcDriver::Graphics::DepthSurfaceView(context, second, false) != VK_NULL_HANDLE, "image table reuse: the depth surface that replaces it at the entry was not created");
    const auto served = AgcDriver::Graphics::DepthSurfaceTexture(context, words, resource, {});
    Require(served != nullptr && AgcDriver::Graphics::DepthSurfaceHolds(context, resource, served.get()), "image table reuse: the replacing depth surface at an entry does not serve it, so the step tests nothing");

    const auto kept = Dispatch(device, result, RetakenEntry);
    Require(kept == FilledRow(ReplacedClearDepth), std::string("image table reuse: a table kept while the depth surface at an entry was replaced by another at the same address sampled ") + (kept == remembered ? "the entry's guest memory" : "neither the guest memory nor the new depth plane"));

    AgcDriver::Graphics::RetireDepthSurfaces(context.device, address, TextureBytes);
    const auto guest = Dispatch(device, result, RetakenEntry);
    Require(guest != FilledRow(LayeredClearDepth), "image table reuse: the entry over a retired depth surface already holds the layered one's depth, so the step tests nothing");
    AgcDriver::Graphics::DepthTarget layered{address, 0, {Width, Height}, VK_FORMAT_D32_SFLOAT, LayeredClearDepth, 0};
    layered.layers = 2;
    layered.lastSlice = 1;
    Require(AgcDriver::Graphics::DepthSurfaceView(context, layered, false) != VK_NULL_HANDLE, "image table reuse: the layered depth surface at the entry was not created");
    Require(Dispatch(device, result, RetakenEntry) == FilledRow(LayeredClearDepth), "image table reuse: a table kept while a layered depth surface was created at an entry did not sample it");
    return true;
}

bool RunRetiredDepthSurface(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    const auto context = device.graphicsContext();
    const auto address = AddressOf(block.Texels(RetakenEntry));
    const VkExtent2D extent{Width, 2u * Height};
    const auto planeBytes = static_cast<std::size_t>(AgcDriver::Graphics::DepthSliceBytes(extent, 4u));
    if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(address, planeBytes)) {
        std::puts("guest memory has no write watch: a depth surface of another extent retired under a kept image table is not tested");
        return false;
    }
    const auto result = CompileTable(device, block);
    const auto words = EntryWords(block, RetakenEntry);
    const auto resource = AgcDriver::Graphics::DecodeTextureResource(words);
    const AgcDriver::Graphics::DepthTarget target{address, 0, extent, VK_FORMAT_D32_SFLOAT, RetakenClearDepth, 0};
    Require(AgcDriver::Graphics::DepthSurfaceView(context, target, false) != VK_NULL_HANDLE, "image table reuse: the depth surface of another extent at an entry was not created");

    AgcDriver::GuestMemory::BumpCollectEpoch();
    auto before = AgcDriver::Graphics::ImageTableReuses();
    std::vector<std::uint32_t> remembered;
    for (std::uint64_t dispatch = 0; dispatch <= CpuWriteResolutions; ++dispatch) {
        remembered = Dispatch(device, result, RetakenEntry);
        Require(remembered == Row(block.Texels(RetakenEntry)), "image table reuse: the table over a depth surface of another extent sampled the wrong entry");
    }
    if (AgcDriver::Graphics::HostImportCovers(context, address, TextureBytes)) {
        std::puts("the entry over the depth surface of another extent is host-imported: a depth surface retired under a kept image table is not tested");
        return false;
    }
    Expect(before, 1, CpuWriteResolutions, "a new table's dispatches over a depth surface of another extent");
    const auto snapshot = AgcDriver::Graphics::CachedSampledTexture(context, words);

    const auto stamp = AgcDriver::GuestMemory::NewestStamp(address, planeBytes);
    const auto serial = AgcDriver::Graphics::DepthSurfacesSerial();
    Require(AgcDriver::Graphics::DepthSurfaceAt(address) && AgcDriver::Graphics::DepthSurfaceTexture(context, words, resource, {}) == nullptr, "image table reuse: the depth surface of another extent at an entry is not live, or serves the entry, before its retire");
    AgcDriver::Graphics::RetireDepthSurfaces(context.device, address, TextureBytes);
    const auto retiredSerial = AgcDriver::Graphics::DepthSurfacesSerial();
    Require(retiredSerial != serial, "image table reuse: retiring the depth surface of another extent at an entry did not advance the depth surfaces serial, so an entry proved over it is not proved again");
    Require(!AgcDriver::Graphics::DepthSurfaceAt(address) && AgcDriver::Graphics::DepthSurfaceTexture(context, words, resource, {}) == nullptr, "image table reuse: the depth surface of another extent at an entry is still live, or serves the entry, after its retire");
    const auto retiredStamp = AgcDriver::GuestMemory::NewestStamp(address, planeBytes);

    before = AgcDriver::Graphics::ImageTableReuses();
    const auto kept = Dispatch(device, result, RetakenEntry);
    const auto step = Since(before);
    std::printf("a depth surface of another extent retired at a kept table's entry: depth surfaces serial %llu before the retire and %llu after, newest stamp over its plane %llu before and %llu after, %llu reused and %llu resolved tables in the dispatch after the retire\n", static_cast<unsigned long long>(serial), static_cast<unsigned long long>(retiredSerial), static_cast<unsigned long long>(stamp), static_cast<unsigned long long>(retiredStamp), static_cast<unsigned long long>(step.reused), static_cast<unsigned long long>(step.resolved));

    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto walked = Dispatch(device, result, RetakenEntry);
    Require(kept == remembered && walked == remembered, "image table reuse: a table kept while a depth surface of another extent was live at an entry sampled other texels after the surface was retired");
    Require(AgcDriver::Graphics::CachedSampledTexture(context, words) == snapshot, "image table reuse: the walk after the depth surface of another extent at an entry was retired made another texture object for it");
    return true;
}

bool RunRetiringTableLookup(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    if (!AgcDriver::GuestMemory::WriteWatched() || AgcDriver::Graphics::HostImportCovers(device.graphicsContext(), AddressOf(block.Texels(0)), TextureBytes)) return false;
    const auto result = CompileTable(device, block);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(Dispatch(device, result, 5) == Row(block.Texels(5)), "image table reuse: the table before a mutation waited sampled the wrong texels");
    GuestBlock other(UnimportableBytes);
    auto before = AgcDriver::Graphics::ImageTableReuses();
    Require(Dispatch(device, result, 7) == Row(block.Texels(7)), "image table reuse: the table used again before a mutation waited sampled the wrong texels");
    Expect(before, 1, 0, "a table used again before a mutation waited");

    bool retiring = false;
    bool mutationFailed = false;
    std::vector<std::uint32_t> sampled;
    Step during{};
    {
        auto pin = GuestAllocations::GuestAllocationsPinReadable_nid_no_patch(AddressOf(other.Texels(0)), 4096);
        Require(pin != nullptr, "image table reuse: cannot pin the range a mutation waits for");
        std::thread mutation([&] {
            try {
                GuestAllocations::Mutation().RequireUnpinned(other.Texels(0), 4096);
            } catch (...) {
                mutationFailed = true;
            }
        });
        std::exception_ptr failure;
        try {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
            while (!GuestAllocations::GuestAllocationsRetiring_nid_no_patch() && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
            retiring = GuestAllocations::GuestAllocationsRetiring_nid_no_patch();
            const auto start = AgcDriver::Graphics::ImageTableReuses();
            if (retiring) {
                std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                sampled = Dispatch(device, result, 9);
            }
            during = Since(start);
        } catch (...) {
            failure = std::current_exception();
        }
        pin.reset();
        mutation.join();
        if (failure) std::rethrow_exception(failure);
    }
    Require(!mutationFailed, "image table reuse: the mutation waiting for a pinned range failed");
    Require(retiring, "image table reuse: a mutation waiting for a pinned range did not mark it retiring");
    Require(sampled == Row(block.Texels(9)), "image table reuse: a table looked up while a mutation waited sampled the wrong texels");
    Require(during.reused == 0 && during.resolved == 1, "image table reuse: a lookup while a mutation waited: " + std::to_string(during.reused) + " reused and " + std::to_string(during.resolved) + " resolved tables, expected 0 and 1");
    Require(!GuestAllocations::GuestAllocationsRetiring_nid_no_patch(), "image table reuse: a range stayed retiring after its mutation ended");

    before = AgcDriver::Graphics::ImageTableReuses();
    Require(Dispatch(device, result, 11) == Row(block.Texels(11)), "image table reuse: the table after the waiting mutation ended sampled the wrong texels");
    Expect(before, 1, 0, "a table used after a disjoint waiting mutation ended");
    return true;
}

bool RunRejectedVariant(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    if (!AgcDriver::GuestMemory::WriteWatched() || AgcDriver::Graphics::HostImportCovers(device.graphicsContext(), AddressOf(block.Texels(0)), TextureBytes)) return false;
    constexpr std::uint32_t Representative = 40;
    constexpr std::uint32_t Variant = 41;
    GuestBlock written(UnimportableBytes);
    const auto released = AddressOf(written.Texels(0));
    Store(device, written, 0);
    AgcDriver::Graphics::StorageTexture::FlushPending(released, TextureBytes, nullptr, "test");
    device.WaitIdle();
    written.KeepUnavailable();

    static_cast<void>(CompileTable(device, block));
    const auto full = Image(reinterpret_cast<const void*>(released));
    const auto narrow = Image(reinterpret_cast<const void*>(released), Height / 2u);
    std::copy(full.begin(), full.end(), block.Table() + Representative * (Stride / 4u) + 4u);
    std::copy(narrow.begin(), narrow.end(), block.Table() + Variant * (Stride / 4u) + 4u);
    const auto result = Compile(device, block);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto start = AgcDriver::Graphics::ImageTableReuses();
    for (std::uint64_t dispatch = 0; dispatch <= CpuWriteResolutions; ++dispatch) {
        Require(Dispatch(device, result, 7) == Row(block.Texels(7)), "image table reuse: a table with a rejected variant sampled the wrong sibling");
    }
    Require(AgcDriver::Graphics::ImageTableReuses().variantRejected - start.variantRejected == CpuWriteResolutions + 1u, "image table reuse: the build did not reject the unavailable representative's variant");
    const auto before = AgcDriver::Graphics::ImageTableReuses();
    Require(Dispatch(device, result, 9) == Row(block.Texels(9)), "image table reuse: a remembered table with a rejected variant sampled the wrong sibling");
    Expect(before, 1, 0, "a table with a variant whose representative is unavailable");
    const auto after = AgcDriver::Graphics::ImageTableReuses();
    Require(after.variantRejected - before.variantRejected == 1u && after.variantSubstituted == before.variantSubstituted, "image table reuse: the reuse did not reject the same variant as the build");
    return true;
}

bool RunScopedTableDrops(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    if (!AgcDriver::GuestMemory::WriteWatched() || AgcDriver::Graphics::HostImportCovers(device.graphicsContext(), AddressOf(block.Texels(0)), TextureBytes)) return false;
    const auto result = CompileTable(device, block);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(Dispatch(device, result, 5) == Row(block.Texels(5)), "image table reuse: the initial table sampled the wrong texels");

    auto before = AgcDriver::Graphics::ImageTableReuses();
    {
        GuestBlock other(UnimportableBytes);
        Require(Dispatch(device, result, 7) == Row(block.Texels(7)), "image table reuse: a disjoint mapping changed the sampled texels");
        Expect(before, 1, 0, "a disjoint mapping");

        before = AgcDriver::Graphics::ImageTableReuses();
        AgcDriver::GuestMemory::Unwatch(AddressOf(other.Texels(0)), 4096);
        Require(!AgcDriver::GuestMemory::Watched(AddressOf(other.Texels(0)), 4096), "image table reuse: the disjoint unwatch left the memory watched");
        Require(Dispatch(device, result, 9) == Row(block.Texels(9)), "image table reuse: a disjoint unwatch changed the sampled texels");
        Expect(before, 1, 0, "a disjoint unwatch");
    }

    before = AgcDriver::Graphics::ImageTableReuses();
    GuestAllocations::GuestAllocationsInvalidate_nid_postfix(AddressOf(block.Texels(13)), TextureBytes);
    Require(Dispatch(device, result, 13) == Row(block.Texels(13)), "image table reuse: a table rebuilt after a mapping change sampled the wrong texels");
    Expect(before, 0, 1, "an intersecting mapping change");

    before = AgcDriver::Graphics::ImageTableReuses();
    AgcDriver::GuestMemory::Unwatch(AddressOf(block.Texels(20)), 4096);
    Require(!AgcDriver::GuestMemory::Watched(AddressOf(block.Texels(20)), 4096), "image table reuse: the intersecting unwatch left the memory watched");
    Require(Dispatch(device, result, 21) == Row(block.Texels(21)), "image table reuse: a table rebuilt after an unwatch sampled the wrong texels");
    Expect(before, 0, 1, "an intersecting unwatch");
    return true;
}

bool RunLargeTableBudget(AgcDriver::VulkanDevice& device) {
    if (!AgcDriver::GuestMemory::WriteWatched()) return false;
    constexpr std::uint32_t SmallTables = 6;
    GuestBlock large(LargeBlockBytes - 256u, LargeBlockBytes);
    GuestBlock small(UnimportableBytes);
    for (std::uint32_t entry = 0; entry < LargeRecords; ++entry) {
        Fill(large, entry, 0.25f);
        SetRecord(large, entry, entry);
        LargeKeys[entry] = entry;
    }
    SetTableInputs(large, LargeRecords, LargeKeys.data());
    const auto largeProgram = Compile(device, large, Srt.data(), LargeKeys.data(), LargeRecords);
    std::vector<ShaderRecompiler::RecompileResult> smallPrograms;
    for (std::uint32_t table = 0; table < SmallTables; ++table) smallPrograms.push_back(CompileTable(device, small, table));

    AgcDriver::GuestMemory::BumpCollectEpoch();
    SetTableInputs(large, LargeRecords, LargeKeys.data());
    for (std::uint64_t dispatch = 0; dispatch <= CpuWriteResolutions; ++dispatch) {
        Require(Dispatch(device, largeProgram, 3, LargeKeys.data()) == Row(large.Texels(3)), "image table reuse: the large table sampled the wrong entry");
    }
    if (AgcDriver::Graphics::HostImportCovers(device.graphicsContext(), AddressOf(large.Texels(0)), TextureBytes)) return false;
    auto before = AgcDriver::Graphics::ImageTableReuses();
    Require(Dispatch(device, largeProgram, 5, LargeKeys.data()) == Row(large.Texels(5)), "image table reuse: the large table sampled the wrong entry before small tables were used");
    Expect(before, 1, 0, "a large table used again");

    SetTableInputs(small, Records, Keys.data());
    for (std::uint32_t table = 0; table < SmallTables; ++table) {
        Require(Dispatch(device, smallPrograms[table], 3) == Row(small.Texels(3 + (HeapPath ? SmallTables - 1u : table))), HeapPath ? "image table reuse: a small table on the heap did not sample the live table's entry" : "image table reuse: a small table sampled the wrong entry");
    }
    before = AgcDriver::Graphics::ImageTableReuses();
    SetTableInputs(large, LargeRecords, LargeKeys.data());
    Require(Dispatch(device, largeProgram, 9, LargeKeys.data()) == Row(large.Texels(9)), "image table reuse: the large table sampled the wrong entry after small tables were used");
    Expect(before, 1, 0, "a large table used after six other tables");
    return true;
}

bool RunSharedTable(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    if (!AgcDriver::GuestMemory::WriteWatched() || AgcDriver::Graphics::HostImportCovers(device.graphicsContext(), AddressOf(block.Texels(0)), TextureBytes)) return false;
    Fill(block, Moved, 0.5f);
    const auto result = CompileTable(device, block);

    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(Dispatch(device, result, 5) == Row(block.Texels(5)), "image table reuse: the initial queue sampled the wrong texels");
    auto before = AgcDriver::Graphics::ImageTableReuses();
    Require(DispatchOnQueue(device, result, 9) == Row(block.Texels(9)), "image table reuse: the next queue sampled the wrong texels");
    Expect(before, 1, 0, "an exact table used from another queue");

    before = AgcDriver::Graphics::ImageTableReuses();
    SetRecord(block, 19, Moved);
    const auto moved = Compile(device, block);
    Require(DispatchOnQueue(device, moved, 19) == Row(block.Texels(Moved)), "image table reuse: a changed table key sampled the old descriptor");
    if (HeapPath) Require(DispatchOnQueue(device, result, 19) == Row(block.Texels(Moved)), "image table reuse: the heap's original table did not sample the changed descriptor from the live table");
    else Require(DispatchOnQueue(device, result, 19) == Row(block.Texels(19)), "image table reuse: the original key sampled the changed descriptor");
    Expect(before, 1, 1, "two table keys that differ in one descriptor word");

    before = AgcDriver::Graphics::ImageTableReuses();
    Fill(block, 17, 0.875f);
    Require(DispatchOnQueue(device, result, 17) == Row(block.Texels(17)), "image table reuse: a new queue sampled texels from before a CPU write");
    Expect(before, 0, 1, "a tracked CPU write before a different queue samples the table");
    return true;
}

void RunTests(AgcDriver::VulkanDevice& device, const GuestBlock& block, const GuestBlock& stores) {
    for (std::uint32_t texture = 0; texture < Records; ++texture) {
        Fill(block, texture, 0.25f);
        SetRecord(block, texture, texture);
    }
    Fill(block, Moved, 0.5f);
    for (std::uint32_t key = 0; key < Records; ++key) Keys[key] = key;
    const auto srt = Buffer(block.Table(), Records * Stride);
    const auto keys = Buffer(Keys.data(), static_cast<std::uint32_t>(sizeof(Keys)));
    std::copy(srt.begin(), srt.end(), Srt.begin());
    std::copy(keys.begin(), keys.end(), Srt.begin() + 4);
    SetOutput(Output.data());
    const auto result = Compile(device, block);
    const bool watched = AgcDriver::GuestMemory::WriteWatched();

    std::vector<std::uint32_t> unbumped[2];
    auto before = AgcDriver::Graphics::ImageTableReuses();
    const auto pools = device.graphicsContext().descriptorCache->Counters();
    std::thread thread([&] {
        unbumped[0] = Dispatch(device, result, 3);
        unbumped[1] = Dispatch(device, result, 3);
    });
    thread.join();
    const auto poolsNow = device.graphicsContext().descriptorCache->Counters();
    chained = poolsNow.dedicatedPools + poolsNow.reusedSets == pools.dedicatedPools + pools.reusedSets;
    if (chained) std::puts("the table's descriptor set fits the shared pool chain: kept table sets are not tested");
    Require(unbumped[0] == Row(block.Texels(3)) && unbumped[1] == Row(block.Texels(3)), "image table reuse: a thread without a collect epoch sampled the wrong entry");
    Expect(before, 0, 2, "a thread without a collect epoch");

    AgcDriver::GuestMemory::BumpCollectEpoch();
    before = AgcDriver::Graphics::ImageTableReuses();
    Require(Dispatch(device, result, 5) == Row(block.Texels(5)), "image table reuse: the first dispatch of the epoch sampled the wrong entry");
    Require(Dispatch(device, result, 9) == Row(block.Texels(9)), "image table reuse: a dispatch reusing the table sampled the wrong entry");
    Require(Dispatch(device, result, 5) == Row(block.Texels(5)), "image table reuse: the third dispatch of the epoch sampled the wrong entry");
    if (!watched) {
        Expect(before, 0, 3, "guest memory without a write watch");
        std::puts("guest memory has no write watch: image table reuse is not tested");
        return;
    }
    Expect(before, 2, 1, "three dispatches of one table in one epoch");
    if (std::getenv("APS5_NO_TABLE_REPLAY") == nullptr) Require(AgcDriver::Graphics::ImageTableReuses().replayed - before.replayed == (HeapPath ? 0u : 2u), "image table reuse: three dispatches of one table in one epoch did not replay the bound table twice");
    ExpectWrites(before, 3, 0, "three dispatches of one table in one epoch");

    before = AgcDriver::Graphics::ImageTableReuses();
    AgcDriver::Graphics::ClearCachedTextures(device.Device());
    Require(Dispatch(device, result, 7) == Row(block.Texels(7)), "image table reuse: the table after the texture cache was cleared sampled the wrong entry");
    Require(Dispatch(device, result, 9) == Row(block.Texels(9)), "image table reuse: the table resolved after the texture cache was cleared sampled the wrong entry");
    Expect(before, 1, 1, "a kept table whose textures the texture cache dropped");
    ExpectWrites(before, 1, 1, "a kept table whose textures the texture cache dropped");

    before = AgcDriver::Graphics::ImageTableReuses();
    std::vector<float> stored(Width * Height);
    for (std::uint32_t texel = 0; texel < Width * Height; ++texel) stored[texel] = -1.0f - static_cast<float>(texel);
    AgcDriver::GuestMemory::Write(AddressOf(block.Texels(11)), std::as_bytes(std::span(stored)));
    Require(Dispatch(device, result, 11) == Row(stored.data()), "image table reuse: an entry the driver stored over in the epoch kept its old texels");
    Require(Dispatch(device, result, 11) == Row(stored.data()), "image table reuse: the table resolved after a driver store sampled the wrong entry");
    Expect(before, 1, 1, "a driver store over an entry");

    before = AgcDriver::Graphics::ImageTableReuses();
    Fill(block, 17, 0.75f);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(Dispatch(device, result, 17) == Row(block.Texels(17)), "image table reuse: an entry the CPU wrote before the epoch kept its old texels");
    Require(Dispatch(device, result, 3) == Row(block.Texels(3)), "image table reuse: an entry stamped by another entry's collect sampled the wrong texels");
    Require(Dispatch(device, result, 17) == Row(block.Texels(17)), "image table reuse: the table of the new epoch sampled the wrong entry");
    Expect(before, 3 - CpuWriteResolutions, CpuWriteResolutions, "a CPU write collected in a new epoch, then two dispatches");

    before = AgcDriver::Graphics::ImageTableReuses();
    SetRecord(block, 19, Moved);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto moved = Compile(device, block);
    Require(Dispatch(device, moved, 19) == Row(block.Texels(Moved)), "image table reuse: a record pointed at another texture sampled the old one");
    if (HeapPath) Require(Dispatch(device, result, 19) == Row(block.Texels(Moved)), "image table reuse: the heap's original table did not sample the moved record from the live table");
    else Require(Dispatch(device, result, 19) == Row(block.Texels(19)), "image table reuse: the original table sampled the moved record");
    Require(Dispatch(device, moved, 19) == Row(block.Texels(Moved)), "image table reuse: the moved table sampled the wrong entry when reused");
    Require(Dispatch(device, result, 21) == Row(block.Texels(21)), "image table reuse: the original table sampled the wrong entry when reused");
    const auto keyed = Since(before);
    if (HeapPath) Require(keyed.reused == 0 && keyed.resolved == 0, "image table reuse: the heap's two tables that differ in one record went through per-draw reuse");
    else Require((keyed.reused == 2 && keyed.resolved == 2) || (keyed.reused == 3 && keyed.resolved == 1), "image table reuse: two tables that differ in one record did not keep separate entries");
    ExpectWrites(before, 0, 4, "two tables that differ in one record, alternating");

    SetOutput(block.Texels(13));
    const auto writer = Compile(device, block);
    SetOutput(Output.data());
    before = AgcDriver::Graphics::ImageTableReuses();
    static_cast<void>(Dispatch(device, writer, 7));
    const auto sampled = Dispatch(device, result, 13);
    const std::vector<float> written(block.Texels(13), block.Texels(13) + Width * Height);
    Require(std::bit_cast<std::uint32_t>(written[0]) == Row(block.Texels(7))[0], "image table reuse: the dispatch writing into an entry's texels stored the wrong values");
    Require(sampled == Row(written.data()), "image table reuse: an entry a dispatch wrote in the epoch kept its old texels");
    Expect(before, 1, 1, "a dispatch writing an entry's texels");
    Require(Dispatch(device, result, 15) == Row(block.Texels(15)), "image table reuse: the table after a dispatch wrote an entry sampled the wrong entry");

    RunImageStore(device, stores);

    AgcDriver::Graphics::ReleaseTextureCaches(~std::uint64_t{0});
    Require(HeapPath ? AgcDriver::Graphics::SampledTextureMemory() <= HeapPinnedBytes(device) : AgcDriver::Graphics::SampledTextureMemory() == 0u, "image table reuse: " + std::to_string(AgcDriver::Graphics::SampledTextureMemory()) + " bytes of sampled textures outlived a full release of the texture caches after the kept-table steps");

    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(Dispatch(device, result, 29) == Row(block.Texels(29)), "image table reuse: the table before its textures were destroyed sampled the wrong entry");
    before = AgcDriver::Graphics::ImageTableReuses();
    Require(Dispatch(device, result, 29) == Row(block.Texels(29)), "image table reuse: the table built again before its textures were destroyed sampled the wrong entry");
    ExpectWrites(before, 1, 0, "a kept table built again before its textures were destroyed");
    AgcDriver::Graphics::ReleaseTextureCaches(~std::uint64_t{0});
    Require(HeapPath ? AgcDriver::Graphics::SampledTextureMemory() <= HeapPinnedBytes(device) : AgcDriver::Graphics::SampledTextureMemory() == 0u, "image table reuse: " + std::to_string(AgcDriver::Graphics::SampledTextureMemory()) + " bytes of sampled textures outlived a full release of the texture caches after a table's set was kept");
    before = AgcDriver::Graphics::ImageTableReuses();
    Require(Dispatch(device, result, 29) == Row(block.Texels(29)), "image table reuse: a kept table whose textures were destroyed sampled the wrong entry");
    ExpectWrites(before, 0, 1, "a kept table whose textures were destroyed");
}

}

int main(int argc, char** argv) {
    try {
        const std::string selected = argc > 1 ? argv[1] : "";
        if (selected == "--rejected-variant") {
            GuestBlock block(UnimportableBytes);
            const auto device = OpenVulkanTestDevice();
            if (!device || !RunRejectedVariant(*device, block)) return VulkanTestSkipped;
            std::puts("image table reuse: the rejected variant test passed");
            return 0;
        }
        if (selected == "--large-table-budget") {
            const auto device = OpenVulkanTestDevice();
            if (!device || !RunLargeTableBudget(*device)) return VulkanTestSkipped;
            std::puts("image table reuse: the large table budget test passed");
            return 0;
        }
        if (selected == "--shared-table") {
            GuestBlock block(UnimportableBytes);
            const auto device = OpenVulkanTestDevice();
            if (!device || !RunSharedTable(*device, block)) return VulkanTestSkipped;
            std::puts("image table reuse: the shared table test passed");
            return 0;
        }
        if (selected == "--retiring-table-lookup") {
            GuestBlock block(UnimportableBytes);
            const auto device = OpenVulkanTestDevice();
            if (!device || !RunRetiringTableLookup(*device, block)) return VulkanTestSkipped;
            std::puts("image table reuse: the retiring table lookup test passed");
            return 0;
        }
        if (selected == "--retaken-depth-surface" || selected == "--retaken-cleared-depth-surface" || selected == "--retaken-mirrored-depth-surface" || selected == "--retired-depth-surface" || selected == "--replaced-depth-surface") {
            GuestBlock block(UnimportableBytes + MultisamplePlaneBytes, BlockBytes + MultisamplePlaneBytes);
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            const bool tested = selected == "--retaken-depth-surface" ? RunRetakenDepthSurface(*device, block) : selected == "--retired-depth-surface" ? RunRetiredDepthSurface(*device, block) : selected == "--replaced-depth-surface" ? RunReplacedDepthSurface(*device, block) : RunMirroredDepthSurface(*device, block, selected == "--retaken-cleared-depth-surface");
            if (!tested) return VulkanTestSkipped;
            auto name = selected.substr(2);
            std::replace(name.begin(), name.end(), '-', ' ');
            std::puts(("image table reuse: the " + name + " test passed").c_str());
            return 0;
        }
        if (selected == "--multisample-retry") {
            GuestBlock block(UnimportableBytes);
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            if (!RunMultisampleRetry(*device, block)) return VulkanTestSkipped;
            std::puts("image table reuse: the multisample retry test passed");
            return 0;
        }
        if (selected == "--multisample-color-refusal" || selected == "--multisample-depth-refusal") {
            GuestBlock block(UnimportableBytes);
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            const bool color = selected == "--multisample-color-refusal";
            if (!(color ? RunMultisampleColorRefusal(*device, block) : RunMultisampleDepthRefusal(*device, block))) return VulkanTestSkipped;
            std::puts(color ? "image table reuse: the multisample color refusal test passed" : "image table reuse: the multisample depth refusal test passed");
            return 0;
        }
        if (selected == "--untracked-mutation") {
            GuestBlock block;
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            RunUntrackedImageTableMutation(*device, block);
            std::puts("untracked image table mutation test passed");
            return 0;
        }
        if (selected == "--entry-limit") {
#ifdef _WIN32
            Require(_putenv_s("APS5_STORAGE_CACHE_ENTRIES", std::to_string(EntryLimit).c_str()) == 0, "cannot set the storage cache's entry limit");
#else
            Require(setenv("APS5_STORAGE_CACHE_ENTRIES", std::to_string(EntryLimit).c_str(), 1) == 0, "cannot set the storage cache's entry limit");
#endif
            GuestBlock viewed;
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            if (!RunEntryLimit(*device, viewed)) return VulkanTestSkipped;
            std::puts("image table reuse: the entry limit test passed");
            return 0;
        }
        if (argc > 1 && std::string(argv[1]) == "entry-memo") {
            GuestBlock shared;
            GuestBlock plain;
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            if (!RunEntryMemo(*device, shared, plain)) return VulkanTestSkipped;
            std::puts("image table entry memo tests passed");
            return 0;
        }
        if (argc > 1 && std::string(argv[1]) == "records") {
            GuestBlock shared;
            GuestBlock plain;
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            if (!RunReusedTableRecords(*device, shared, plain)) return VulkanTestSkipped;
            std::puts("image table reuse record tests passed");
            return 0;
        }
        if (selected == "--scoped-table-drops") {
            GuestBlock block(UnimportableBytes);
            const auto device = OpenVulkanTestDevice();
            if (!device || !RunScopedTableDrops(*device, block)) return VulkanTestSkipped;
            std::puts("image table reuse: the scoped table drops test passed");
            return 0;
        }
        GuestBlock block;
        GuestBlock stores(UnimportableBytes);
        GuestBlock pending(UnimportableBytes);
        GuestBlock viewed;
        GuestBlock plain;
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        RunTests(*device, block, stores);
        RunPendingWriteBack(*device, pending);
        RunViewedStore(*device, viewed, plain);
        std::puts("image table reuse tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
