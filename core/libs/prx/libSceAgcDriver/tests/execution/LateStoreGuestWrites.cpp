#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "Recompiler.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "../WatchedBlock.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using AgcDriver::Graphics::StorageTexture;
constexpr std::size_t BlockBytes = 0x10000;
constexpr std::size_t SurfaceBytes = 2 * BlockBytes;
constexpr std::size_t RegionBytes = 4 * BlockBytes;
constexpr std::size_t ReadBytes = 64;
constexpr std::size_t CpuPage = 0x2000;
constexpr std::size_t SecondBlockTexel = 0x19000;
constexpr std::uint8_t ReusedByte = 0x5a;
constexpr std::uint8_t GuestByte = 0xa5;
constexpr std::uint32_t RawBuffer = 0x31016facu;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t Type2DArray = 13;
constexpr std::uint32_t WrittenTexel = 0x11111111u;
constexpr std::uint32_t RewrittenTexel = 0x22222222u;
alignas(256) constexpr std::array<std::uint32_t, 15> WriteCode{
    0x7e000280u, 0x7e020280u, 0x7e0402ffu, WrittenTexel, 0xf0200108u, 0x00010200u,
    0x7e0202ffu, 0x00000064u, 0xf0200108u, 0x00010200u,
    0x7e0002ffu, 0x000000c8u, 0xf0200108u, 0x00010200u, 0xbf810000u,
};
alignas(256) constexpr auto RewriteCode = [] {
    auto code = WriteCode;
    code[3] = RewrittenTexel;
    return code;
}();
alignas(256) constexpr std::array<std::uint32_t, 8> WriteSliceCode{
    0x7e000280u, 0x7e020280u, 0x7e040280u, 0x7e0602ffu, RewrittenTexel, 0xf0200128u, 0x00010300u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 8> LoadSecondSliceCode{
    0x7e000280u, 0x7e020280u, 0x7e040281u, 0xf0000128u, 0x00010300u, 0xe0702000u, 0x80000300u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 6> CopyCode{
    0x7e000280u, 0xe0302000u, 0x80000100u, 0xe0702000u, 0x80010100u, 0xbf810000u,
};

struct Shape {
    const char* name;
    std::uint32_t tileMode;
    std::size_t offset;
};

constexpr Shape Linear{"linear", 0, 0};
constexpr Shape TiledOffBlock{"tiled off a 64 KiB base", 21, 0x1000};

struct GuestRange {
    std::size_t begin;
    std::size_t end;
};

class GuestBlock {
public:
    explicit GuestBlock(std::size_t bytes) : bytes(bytes), block(static_cast<std::uint8_t*>(AllocateWatched(bytes, BlockBytes))) {
        GuestAllocations::Mutation mutation;
        mutation.Add(block, bytes, true, true, true);
    }

    ~GuestBlock() {
        {
            GuestAllocations::Mutation mutation;
            mutation.Remove(block);
        }
        ReleaseWatched(block, bytes);
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;
    std::uint8_t* Data() { return block; }
    std::uint64_t Address() const { return reinterpret_cast<std::uintptr_t>(block); }

private:
    std::size_t bytes;
    std::uint8_t* block;
};

struct CaseBlocks {
    GuestBlock reference{RegionBytes};
    GuestBlock reused{RegionBytes};
    GuestBlock output{BlockBytes};
};

auto Compile(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, std::span<const std::uint32_t> data) {
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{64u, 1u, 1u}, 0u, {false, false, false}, false, 1u};
    ShaderRecompiler::RecompileRequest request{
        {ShaderRecompiler::ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {64u, 0, data, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

void Dispatch(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, std::span<const std::uint32_t> data) {
    device.Dispatch(Compile(device, code, data), 1u, 1u, 1u, {}, reinterpret_cast<std::uintptr_t>(code.data()));
}

std::vector<std::uint32_t> ImageData(std::uint64_t address, std::uint32_t tileMode, std::uint32_t type, std::uint32_t lastSlice) {
    constexpr std::uint32_t width = 256;
    constexpr std::uint32_t height = 128;
    std::vector<std::uint32_t> data(12, 0u);
    data[4] = static_cast<std::uint32_t>(address >> 8u);
    data[5] = static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (20u << 20u) | (((width - 1u) & 3u) << 30u);
    data[6] = ((width - 1u) >> 2u) | ((height - 1u) << 14u);
    data[7] = 0xfacu | (tileMode << 20u) | (type << 28u);
    data[8] = lastSlice;
    return data;
}

void StoreImage(AgcDriver::VulkanDevice& device, std::uint64_t address, const Shape& shape, std::span<const std::uint32_t> code = WriteCode) {
    Dispatch(device, code, ImageData(address, shape.tileMode, Type2D, 0u));
}

std::array<std::uint32_t, 8> CopyRange(std::uint64_t from, std::uint64_t to) {
    return {
        static_cast<std::uint32_t>(from), static_cast<std::uint32_t>(from >> 32u) & 0xffffu, static_cast<std::uint32_t>(ReadBytes), RawBuffer,
        static_cast<std::uint32_t>(to), static_cast<std::uint32_t>(to >> 32u) & 0xffffu, static_cast<std::uint32_t>(ReadBytes), RawBuffer,
    };
}

void CopyBuffer(AgcDriver::VulkanDevice& device, std::uint64_t from, std::uint64_t to) {
    Dispatch(device, CopyCode, CopyRange(from, to));
}

std::string Check(AgcDriver::VulkanDevice& device, CaseBlocks& blocks, const Shape& shape, bool reuse, GuestRange guest) {
    const std::string name = std::string("late store beside guest writes: ") + shape.name + (reuse ? ", read bytes rewritten" : ", read bytes left") + ", guest writes to [" + std::to_string(guest.begin) + ", " + std::to_string(guest.end) + ") of the second block";
    for (auto* block : {&blocks.reference, &blocks.reused}) std::memset(block->Data(), 0, RegionBytes);
    std::memset(blocks.output.Data(), 0, BlockBytes);
    StoreImage(device, blocks.reference.Address() + shape.offset, shape);
    device.WaitIdle();
    StorageTexture::FlushPending(blocks.reference.Address() + shape.offset, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    const std::vector<std::uint8_t> results(blocks.reference.Data(), blocks.reference.Data() + RegionBytes);
    if (std::all_of(results.begin() + BlockBytes, results.end(), [](std::uint8_t byte) { return byte == 0u; })) return name + ": the producer left every block behind the first empty";
    auto* reused = blocks.reused.Data();
    StoreImage(device, blocks.reused.Address() + shape.offset, shape);
    device.WaitIdle();
    if (StorageTexture::FindPending(blocks.reused.Address() + shape.offset, SurfaceBytes) == nullptr) return name + ": the producer left no pending image";
    if (reuse) std::memset(reused + shape.offset, ReusedByte, ReadBytes);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        CopyBuffer(device, blocks.reused.Address() + shape.offset, blocks.output.Address());
        std::memset(reused + BlockBytes + guest.begin, GuestByte, guest.end - guest.begin);
    }
    device.WaitIdle();
    AgcDriver::GuestMemory::FlushGpuWrites(blocks.output.Address(), ReadBytes);
    std::array<std::uint8_t, 4> wanted{};
    std::memcpy(wanted.data(), results.data() + shape.offset, wanted.size());
    if (reuse) wanted.fill(ReusedByte);
    if (std::memcmp(blocks.output.Data(), wanted.data(), wanted.size()) != 0) return name + ": the reader did not copy the bytes of its range";
    device.StoreIdleResults();
    device.WaitIdle();
    std::size_t lost = 0;
    std::size_t missing = 0;
    for (std::size_t at = BlockBytes; at < shape.offset + SurfaceBytes; ++at) {
        const bool written = at >= BlockBytes + guest.begin && at < BlockBytes + guest.end;
        const bool besideWrites = guest.begin != guest.end && at < 2 * BlockBytes;
        if (written) lost += reused[at] != GuestByte ? 1u : 0u;
        else if (!besideWrites) missing += reused[at] != results[at] ? 1u : 0u;
    }
    if (lost != 0 || missing != 0) return name + ": " + std::to_string(lost) + " guest bytes lost, " + std::to_string(missing) + " bytes of the image's results missing after the idle store";
    return {};
}

std::atomic<std::uint64_t> watchedImage{0};
std::atomic<int> unchangedRefreshes{0};

void CountUnchangedRefresh(std::uint64_t address, std::size_t) {
    if (address == watchedImage.load()) unchangedRefreshes.fetch_add(1);
}

std::string CheckRefresh(AgcDriver::VulkanDevice& device, CaseBlocks& blocks, const Shape& shape, bool guestWrites) {
    const std::string name = std::string("refresh after a partial store: ") + shape.name + (guestWrites ? ", guest writes in the second block" : ", no guest writes");
    std::memset(blocks.reused.Data(), 0, RegionBytes);
    const auto image = blocks.reused.Address() + shape.offset;
    StoreImage(device, image, shape);
    device.WaitIdle();
    StorageTexture::FlushPendingForGpuAccess(image, ReadBytes, "test");
    device.WaitIdle();
    if (StorageTexture::FindPending(image, SurfaceBytes) == nullptr) return name + ": the store left no part of the image pending";
    if (guestWrites) std::memset(blocks.reused.Data() + BlockBytes, GuestByte, ReadBytes);
    watchedImage.store(image);
    unchangedRefreshes.store(0);
    StoreImage(device, image, shape);
    device.WaitIdle();
    watchedImage.store(0);
    if ((unchangedRefreshes.load() == 0) != guestWrites) return name + (guestWrites ? ": the image kept its old contents" : ": the image was uploaded again");
    StorageTexture::FlushPending(image, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    const auto* written = blocks.reused.Data() + BlockBytes;
    if (guestWrites && !std::all_of(written, written + ReadBytes, [](std::uint8_t byte) { return byte == GuestByte; })) return name + ": the guest writes are gone after the image was written and stored again";
    return {};
}

std::string CheckNamedBesidePage(AgcDriver::VulkanDevice& device, CaseBlocks& blocks, bool inNamedBlock) {
    const std::string name = std::string("a page written by the CPU in ") + (inNamedBlock ? "the block that a partial store stored" : "a block that a partial store left");
    std::memset(blocks.reused.Data(), 0, RegionBytes);
    std::memset(blocks.output.Data(), ReusedByte, BlockBytes);
    auto* texels = blocks.reused.Data();
    const auto image = blocks.reused.Address();
    const auto texelAt = [&](std::size_t offset) {
        std::uint32_t texel = 0;
        std::memcpy(&texel, texels + offset, sizeof(texel));
        return texel;
    };
    StoreImage(device, image, Linear);
    device.WaitIdle();
    const std::size_t page = (inNamedBlock ? 0 : BlockBytes) + CpuPage;
    if (!inNamedBlock) std::memset(texels + page, GuestByte, ReadBytes);
    StorageTexture::FlushPendingForGpuAccess(image, ReadBytes, "test");
    device.WaitIdle();
    if (StorageTexture::FindPending(image, SurfaceBytes) == nullptr) return name + ": the partial store left nothing pending";
    if (texelAt(SecondBlockTexel) != 0) return name + ": the partial store stored the other block too";
    if (inNamedBlock) {
        CopyBuffer(device, blocks.output.Address(), image);
        device.WaitIdle();
        AgcDriver::GuestMemory::FlushGpuWrites(image, ReadBytes);
        std::memset(texels + page, GuestByte, ReadBytes);
    }
    StorageTexture::FlushPending(image, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    if (!std::all_of(texels + page, texels + page + ReadBytes, [](std::uint8_t byte) { return byte == GuestByte; })) return name + ": the CPU's bytes are gone";
    if (texelAt(SecondBlockTexel) != WrittenTexel) return name + ": the other block lost its result";
    std::uint32_t wanted = WrittenTexel;
    if (inNamedBlock) std::memcpy(&wanted, blocks.output.Data(), sizeof(wanted));
    if (texelAt(0) != wanted) return name + ": the first texel is " + std::to_string(texelAt(0)) + " instead of " + std::to_string(wanted);
    return {};
}

std::string CheckBothBlocksNamed(AgcDriver::VulkanDevice& device, CaseBlocks& blocks) {
    const std::string name = "a page written by the CPU in a stored block before a partial store takes the other one";
    std::memset(blocks.reused.Data(), 0, RegionBytes);
    auto* texels = blocks.reused.Data();
    const auto image = blocks.reused.Address();
    StoreImage(device, image, Linear);
    device.WaitIdle();
    StorageTexture::FlushPendingForGpuAccess(image, ReadBytes, "test");
    device.WaitIdle();
    const auto texture = StorageTexture::FindPending(image, SurfaceBytes);
    if (texture == nullptr) return name + ": the first partial store left nothing pending";
    std::memset(texels + CpuPage, GuestByte, ReadBytes);
    StorageTexture::FlushPendingForGpuAccess(image + BlockBytes, ReadBytes, "test");
    device.WaitIdle();
    if (texture->Dirty()) return name + ": both blocks are stored, but the image still has results pending";
    if (!std::all_of(texels + CpuPage, texels + CpuPage + ReadBytes, [](std::uint8_t byte) { return byte == GuestByte; })) return name + ": the CPU's bytes are gone";
    for (const std::size_t offset : {std::size_t{0}, SecondBlockTexel}) {
        std::uint32_t texel = 0;
        std::memcpy(&texel, texels + offset, sizeof(texel));
        if (texel != WrittenTexel) return name + ": the result at byte " + std::to_string(offset) + " is lost";
    }
    return {};
}

std::atomic<std::uint64_t> writtenDuringStore{0};
std::atomic<std::uint64_t> takenBackDuringStore{0};
std::array<std::uint8_t, ReadBytes> bytesBeforeStore{};

void WriteDuringStore(std::uint64_t, std::size_t) {
    if (const auto address = writtenDuringStore.exchange(0)) std::memset(reinterpret_cast<void*>(static_cast<std::uintptr_t>(address)), GuestByte, ReadBytes);
}

void WriteInsideStore(std::uint64_t address, std::size_t bytes, bool stored) {
    if (!stored) WriteDuringStore(address, bytes);
}

void TakeBackDuringStore(std::uint64_t, std::size_t) {
    if (const auto address = takenBackDuringStore.exchange(0)) std::memcpy(reinterpret_cast<void*>(static_cast<std::uintptr_t>(address)), bytesBeforeStore.data(), ReadBytes);
}

enum class TakenBack { Never, BehindTheBytes, BeforeTheRest };

struct LateWrite {
    const char* name;
    std::optional<StorageTexture::StoreStep> step;
    bool storedBefore;
    TakenBack takenBack;
};

constexpr LateWrite LateWrites[] = {
    {"before its round trip", StorageTexture::StoreStep::Prepared, false, TakenBack::Never},
    {"before its round trip, taken back before the rest is stored", StorageTexture::StoreStep::Prepared, false, TakenBack::BeforeTheRest},
    {"during its round trip", StorageTexture::StoreStep::RoundTrip, false, TakenBack::Never},
    {"behind its bytes", StorageTexture::StoreStep::Stored, false, TakenBack::Never},
    {"during its round trip, taken back behind its bytes", StorageTexture::StoreStep::RoundTrip, false, TakenBack::BehindTheBytes},
    {"during its round trip, taken back before the rest is stored", StorageTexture::StoreStep::RoundTrip, false, TakenBack::BeforeTheRest},
    {"while its bytes are written", std::nullopt, false, TakenBack::Never},
    {"while the bytes of a second one are written", std::nullopt, true, TakenBack::Never},
    {"during the round trip of a second one, taken back before the rest is stored", StorageTexture::StoreStep::RoundTrip, true, TakenBack::BeforeTheRest},
};

std::string CheckLateWrite(AgcDriver::VulkanDevice& device, CaseBlocks& blocks, const Shape& shape, const LateWrite& late) {
    const std::string name = std::string("guest write to the block a partial store names, ") + late.name + ": " + shape.name;
    std::memset(blocks.reused.Data(), 0, RegionBytes);
    auto* named = blocks.reused.Data() + shape.offset;
    const auto image = blocks.reused.Address() + shape.offset;
    if (late.storedBefore) {
        StoreImage(device, image, shape);
        StorageTexture::FlushPendingForGpuAccess(image, ReadBytes, "test");
        device.WaitIdle();
    }
    StoreImage(device, image, shape, RewriteCode);
    device.WaitIdle();
    std::memcpy(bytesBeforeStore.data(), named, ReadBytes);
    writtenDuringStore.store(image);
    if (late.step) StorageTexture::SetStoreHookForTest(*late.step, &WriteDuringStore);
    else AgcDriver::GuestMemory::SetWriteChangedHookForTest(&WriteInsideStore);
    if (late.takenBack == TakenBack::BehindTheBytes) {
        takenBackDuringStore.store(image);
        StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::Stored, &TakeBackDuringStore);
    }
    StorageTexture::FlushPendingForGpuAccess(image, ReadBytes, "test");
    if (late.step) StorageTexture::SetStoreHookForTest(*late.step, nullptr);
    AgcDriver::GuestMemory::SetWriteChangedHookForTest(nullptr);
    StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::Stored, nullptr);
    device.WaitIdle();
    if (writtenDuringStore.exchange(0) != 0) return name + ": the store made no round trip through the CPU";
    if (StorageTexture::FindPending(image, SurfaceBytes) == nullptr) return name + ": the store left no part of the image pending";
    std::array<std::uint8_t, ReadBytes> guest{};
    guest.fill(GuestByte);
    if (late.takenBack == TakenBack::BehindTheBytes) guest = bytesBeforeStore;
    if (std::memcmp(named, guest.data(), ReadBytes) != 0) return name + ": the store overwrote the write";
    if (late.takenBack == TakenBack::BeforeTheRest) {
        guest.fill(0);
        std::memcpy(named, guest.data(), ReadBytes);
        StorageTexture::FlushPending(image, SurfaceBytes, nullptr, "test");
        device.WaitIdle();
    }
    watchedImage.store(image);
    unchangedRefreshes.store(0);
    StoreImage(device, image, shape);
    device.WaitIdle();
    watchedImage.store(0);
    if (unchangedRefreshes.load() != 0) return name + ": the image kept its old contents";
    StorageTexture::FlushPending(image, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    if (std::memcmp(named, &WrittenTexel, sizeof(WrittenTexel)) != 0 || std::memcmp(named + sizeof(WrittenTexel), guest.data() + sizeof(WrittenTexel), ReadBytes - sizeof(WrittenTexel)) != 0) return name + ": the write is gone after the image was written and stored again";
    return {};
}

std::size_t CheckRefreshes(AgcDriver::VulkanDevice& device, std::vector<std::unique_ptr<CaseBlocks>>& cases) {
    std::size_t failed = 0;
    StorageTexture::SetRefreshUnchangedHookForTest(&CountUnchangedRefresh);
    for (const auto& shape : {Linear, TiledOffBlock}) {
        for (const bool guestWrites : {false, true}) {
            const auto failure = CheckRefresh(device, *cases.emplace_back(std::make_unique<CaseBlocks>()), shape, guestWrites);
            if (failure.empty()) continue;
            ++failed;
            std::cerr << failure << "\n";
        }
    }
    for (const auto& shape : {Linear, TiledOffBlock}) {
        for (const auto& late : LateWrites) {
            const auto failure = CheckLateWrite(device, *cases.emplace_back(std::make_unique<CaseBlocks>()), shape, late);
            if (failure.empty()) continue;
            ++failed;
            std::cerr << failure << "\n";
        }
    }
    StorageTexture::SetRefreshUnchangedHookForTest(nullptr);
    for (const bool inNamedBlock : {false, true}) {
        const auto failure = CheckNamedBesidePage(device, *cases.emplace_back(std::make_unique<CaseBlocks>()), inNamedBlock);
        if (failure.empty()) continue;
        ++failed;
        std::cerr << failure << "\n";
    }
    if (const auto failure = CheckBothBlocksNamed(device, *cases.emplace_back(std::make_unique<CaseBlocks>())); !failure.empty()) {
        ++failed;
        std::cerr << failure << "\n";
    }
    return failed;
}

std::string CheckRewrite(AgcDriver::VulkanDevice& device, CaseBlocks& blocks, const Shape& shape) {
    const std::string name = std::string("read after a rewrite of a partly stored image: ") + shape.name;
    std::memset(blocks.reused.Data(), 0, RegionBytes);
    std::memset(blocks.output.Data(), 0, BlockBytes);
    const auto image = blocks.reused.Address() + shape.offset;
    const auto copy = Compile(device, CopyCode, CopyRange(image, blocks.output.Address()));
    const auto read = [&] { device.Dispatch(copy, 1u, 1u, 1u, {}, reinterpret_cast<std::uintptr_t>(CopyCode.data())); };
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        StoreImage(device, image, shape);
        for (int again = 0; again < 3; ++again) read();
        if (StorageTexture::FindPending(image, SurfaceBytes) == nullptr) return name + ": the reads left no part of the image pending";
        StoreImage(device, image, shape, RewriteCode);
        read();
    }
    device.WaitIdle();
    AgcDriver::GuestMemory::FlushGpuWrites(blocks.output.Address(), ReadBytes);
    std::uint32_t texel = 0;
    std::memcpy(&texel, blocks.output.Data(), sizeof(texel));
    if (texel != RewrittenTexel) return name + ": the reader got " + std::to_string(texel) + " instead of " + std::to_string(RewrittenTexel);
    return {};
}

void WatchImports(AgcDriver::VulkanDevice& device) {
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    AgcDriver::Graphics::PrepareImportWatch(context);
    AgcDriver::Graphics::SetImportWatch(context, AgcDriver::Graphics::ImportWatch::Watch);
}

std::string CheckArray(AgcDriver::VulkanDevice& device, CaseBlocks& blocks) {
    const std::string name = "array read after a partial store of its second slice: ";
    std::memset(blocks.reused.Data(), 0, RegionBytes);
    std::memset(blocks.output.Data(), 0, BlockBytes);
    const auto array = blocks.reused.Address();
    const auto slice = array + SurfaceBytes;
    const auto output = blocks.output.Address();
    auto data = ImageData(array, Linear.tileMode, Type2DArray, 1u);
    const std::array<std::uint32_t, 4> buffer{static_cast<std::uint32_t>(output), static_cast<std::uint32_t>(output >> 32u) & 0xffffu, static_cast<std::uint32_t>(ReadBytes), RawBuffer};
    std::copy(buffer.begin(), buffer.end(), data.begin());
    Dispatch(device, WriteSliceCode, data);
    device.WaitIdle();
    StorageTexture::FlushPending(array, RegionBytes, nullptr, "test");
    device.WaitIdle();
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        StoreImage(device, slice, Linear);
        StorageTexture::FlushPendingForGpuAccess(slice + BlockBytes, ReadBytes, "test");
        if (StorageTexture::FindPending(slice, SurfaceBytes) == nullptr) return name + "the store left no part of the slice pending";
        Dispatch(device, LoadSecondSliceCode, data);
    }
    device.WaitIdle();
    AgcDriver::GuestMemory::FlushGpuWrites(output, ReadBytes);
    std::uint32_t texel = 0;
    std::memcpy(&texel, blocks.output.Data(), sizeof(texel));
    if (texel != WrittenTexel) return name + "the array read " + std::to_string(texel) + " instead of " + std::to_string(WrittenTexel);
    return {};
}

std::atomic<std::uint64_t> readBesideStore{0};
std::thread besideStore;
std::atomic<bool> readerWaits{false};
thread_local bool readsBesideStore = false;

void ReadBesideStore() {
    const auto address = readBesideStore.exchange(0);
    if (address == 0) return;
    besideStore = std::thread([address] {
        readsBesideStore = true;
        AgcDriver::GuestMemory::FlushGpuWrites(address, ReadBytes);
        readerWaits.store(true);
    });
    while (!readerWaits.load()) std::this_thread::yield();
}

void NoteReaderWaits() {
    if (readsBesideStore) readerWaits.store(true);
}

std::string CheckReadBesideStore(AgcDriver::VulkanDevice& device, CaseBlocks& blocks, const Shape& shape) {
    const std::string name = std::string("guest read of another block during a partial store: ") + shape.name;
    std::memset(blocks.reused.Data(), 0, RegionBytes);
    const auto image = blocks.reused.Address() + shape.offset;
    StoreImage(device, image, shape);
    device.WaitIdle();
    readerWaits.store(false);
    readBesideStore.store(blocks.reused.Address() + BlockBytes);
    StorageTexture::SetFlushSelectedHookForTest(&ReadBesideStore);
    AgcDriver::GuestMemory::SetGpuMutexBlockHookForTest(&NoteReaderWaits);
    StorageTexture::FlushPendingForGpuAccess(image, ReadBytes, "test");
    StorageTexture::SetFlushSelectedHookForTest(nullptr);
    if (besideStore.joinable()) besideStore.join();
    AgcDriver::GuestMemory::SetGpuMutexBlockHookForTest(nullptr);
    if (readBesideStore.exchange(0) != 0) return name + ": the store selected no image";
    device.WaitIdle();
    const auto* second = reinterpret_cast<const std::uint32_t*>(blocks.reused.Data() + BlockBytes);
    if (std::find(second, second + BlockBytes / sizeof(std::uint32_t), WrittenTexel) == second + BlockBytes / sizeof(std::uint32_t)) return name + ": the reader returned while its block was still pending";
    return {};
}

std::size_t CheckRewrites(AgcDriver::VulkanDevice& device, std::vector<std::unique_ptr<CaseBlocks>>& cases) {
    WatchImports(device);
    std::size_t failed = 0;
    for (const auto& shape : {Linear, TiledOffBlock}) {
        for (const auto check : {&CheckRewrite, &CheckReadBesideStore}) {
            const auto failure = check(device, *cases.emplace_back(std::make_unique<CaseBlocks>()), shape);
            if (failure.empty()) continue;
            ++failed;
            std::cerr << failure << "\n";
        }
    }
    if (const auto failure = CheckArray(device, *cases.emplace_back(std::make_unique<CaseBlocks>())); !failure.empty()) {
        ++failed;
        std::cerr << failure << "\n";
    }
    return failed;
}

std::size_t CheckLateStores(AgcDriver::VulkanDevice& device, std::vector<std::unique_ptr<CaseBlocks>>& cases) {
    WatchImports(device);
    std::size_t failed = 0;
    const auto check = [&](const Shape& shape, bool reuse, GuestRange guest) {
        const auto failure = Check(device, *cases.emplace_back(std::make_unique<CaseBlocks>()), shape, reuse, guest);
        if (failure.empty()) return;
        ++failed;
        std::cerr << failure << "\n";
    };
    for (const auto& shape : {Linear, TiledOffBlock}) {
        for (const auto& guest : {GuestRange{0, 0}, GuestRange{64, 128}, GuestRange{BlockBytes / 2, BlockBytes}, GuestRange{0, BlockBytes}}) check(shape, true, guest);
        check(shape, false, GuestRange{0, 0});
        check(shape, false, GuestRange{64, 128});
    }
    return failed;
}

}

int main(int argc, char** argv) {
    try {
        auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (!AgcDriver::GuestMemory::WriteWatched()) {
            std::printf("skipped, guest writes are not watched: %s\n", GuestWriteWatch::GuestWriteWatchUnavailableReason_nid_postfix());
            return VulkanTestSkipped;
        }
        std::vector<std::unique_ptr<CaseBlocks>> cases;
        const std::string_view mode = argc == 2 ? argv[1] : "";
        const auto failed = mode == "--refresh" ? CheckRefreshes(*device, cases) : mode == "--rewrite" ? CheckRewrites(*device, cases) : CheckLateStores(*device, cases);
        StorageTexture::FlushAllPending("test");
        device->WaitIdle();
        if (failed != 0) return 1;
        std::puts("late store beside guest writes tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
