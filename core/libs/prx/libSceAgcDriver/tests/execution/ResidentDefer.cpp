#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureDetiler.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include "../WatchedBlock.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <limits>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using namespace AgcDriver::Graphics;
using AgcDriver::PerformanceTrace;
using AgcDriver::TransferReason;
using ShaderRecompiler::ShaderStage;
namespace Memory = AgcDriver::GuestMemory;

constexpr std::size_t PageBytes = 65536;
constexpr std::size_t PageWords = PageBytes / sizeof(std::uint32_t);
constexpr std::size_t ElementPages = 192;
constexpr std::size_t ElementBytes = ElementPages * PageBytes;
constexpr std::size_t SparePages = 8;
constexpr std::size_t BlockBytes = ElementBytes + SparePages * PageBytes;
constexpr std::uint32_t PromoteAfter = 8;
constexpr std::uint32_t Lanes = 64;
constexpr std::uint32_t CopyBytes = Lanes * 16u;

struct Skip {
    std::string why;
};

struct Span {
    std::uint64_t address;
    std::size_t bytes;
};

class GuestBlock {
public:
    explicit GuestBlock(const Context& context) : context(context), block(AllocateWatched(BlockBytes, PageBytes)) {
        if (block == nullptr) throw Skip{"guest write watching is unavailable"};
        std::memset(block, 0, BlockBytes);
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    }
    ~GuestBlock() {
        ClearResidentRanges(context.device);
        GuestAllocations::Mutation().Remove(block);
        HostImportFor(context, Address(), BlockBytes);
        ReleaseWatched(block, BlockBytes);
    }
    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;
    void* Data() const { return block; }
    std::uint64_t Address() const { return reinterpret_cast<std::uint64_t>(block); }

private:
    const Context& context;
    void* block;
};

Context StagingContext(const AgcDriver::VulkanDevice& device) {
    auto context = device.graphicsContext();
    if (context.hostImportAlignment == 0) throw Skip{"host imports are unavailable"};
    if (RuntimeSwitches::Set(RuntimeSwitch::NoResidentRanges)) throw Skip{"resident ranges are disabled"};
    if (!(context.pushDescriptors || context.bufferDeviceAddress) || std::getenv("APS5_NO_CHANGED_COPY_BACK") != nullptr) throw Skip{"changed copy-backs are unavailable"};
    const auto chosen = ChooseMemoryPolicy({.type = VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU});
    context.memoryPolicy.writtenShadowMax = chosen.writtenShadowMax;
    context.memoryPolicy.sweptShadowMax = chosen.sweptShadowMax;
    context.memoryPolicy.residentOnlyStaging = chosen.residentOnlyStaging;
    return context;
}

struct Fixture {
    struct Settled {
        Fixture& f;
        ~Settled() {
            f.recorder->Activate();
            f.device.WaitIdle();
        }
    };

    AgcDriver::VulkanDevice& device;
    std::unique_lock<std::remove_reference_t<decltype(Memory::GpuMutex())>> gpu{Memory::GpuMutex()};
    Context context;
    GuestBlock block;
    Recorder* recorder;
    std::vector<std::uint32_t> expected = std::vector<std::uint32_t>(ElementBytes / sizeof(std::uint32_t));
    std::vector<std::unique_ptr<GuestBufferMemory>> kept;

    explicit Fixture(AgcDriver::VulkanDevice& device) : device(device), context(StagingContext(device)), block(context), recorder(context.recorder) {
        recorder->Activate();
        if (HostImportFor(context, block.Address(), BlockBytes) == nullptr) throw Skip{"host import of the test block refused"};
        if (!WatchedAfterSettle(context, block.Address(), BlockBytes)) throw Skip{"host imports are compared, not write-watched"};
        ClearResidentRanges(context.device);
        Promote(Element());
    }
    ~Fixture() {
        recorder->Activate();
        device.WaitIdle();
        kept.clear();
    }
    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;

    Span Element() const { return {block.Address(), ElementBytes}; }
    std::uint64_t Page(std::size_t page) const { return block.Address() + page * PageBytes; }
    std::uint64_t Spare(std::size_t page) const { return Page(ElementPages + page); }
    std::uint32_t* Words(std::uint64_t address) const { return reinterpret_cast<std::uint32_t*>(address); }

    void Switch(Recorder& other) {
        recorder = &other;
        context.recorder = &other;
        other.Activate();
    }

    GuestBufferMemory& Build(Span span) {
        Memory::BumpCollectEpoch();
        auto& memory = *kept.emplace_back(std::make_unique<GuestBufferMemory>(context));
        memory.AllowDeviceStaging();
        memory.AllowResidentDefer();
        memory.AddWritable(span.address, span.bytes, false, false);
        memory.Upload(false);
        return memory;
    }

    GuestBufferMemory& Use(Span span) {
        auto& memory = Build(span);
        Require(memory.InPlaceReads().empty(), "a promoted range was bound in place");
        return memory;
    }
    GuestBufferMemory& Use() { return Use(Element()); }

    void Reuse(GuestBufferMemory& memory) {
        Memory::BumpCollectEpoch();
        Require(memory.StagingDecisionsCurrent(), "a cached build over a resident range was not reusable");
        memory.RecordStagingCopies(*recorder);
    }

    void Promote(Span span) {
        for (std::uint32_t round = 0; round < PromoteAfter; ++round) {
            auto& memory = Build(span);
            Require(!memory.InPlaceReads().empty(), "a written 12 MiB element was staged before its eighth use");
            Finish(memory);
            recorder->Sync();
        }
        kept.clear();
    }

    void Finish(GuestBufferMemory& memory) {
        memory.DeferResidentCopyBacks(*recorder);
        memory.RecordCopyBacks(*recorder);
        recorder->NotePendingWrites(memory.Writes());
        memory.MarkDirectWrites(*recorder);
        memory.NoteCarriedShadows(*recorder);
    }

    void Write(GuestBufferMemory& memory, Span span, std::size_t page, std::span<const std::uint32_t> words) {
        std::uint32_t adjustment = 0;
        const auto view = memory.Descriptor(span.address, span.bytes, adjustment);
        const auto offset = view.offset + adjustment + (Page(page) - span.address);
        const auto commands = recorder->Commands(PassBreak::Dispatch);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        auto* results = expected.data() + page * PageWords;
        if (words.size() == 1) {
            context.Function<PFN_vkCmdFillBuffer>("vkCmdFillBuffer")(commands, view.buffer, offset, PageBytes, words[0]);
            std::fill_n(results, PageWords, words[0]);
        } else {
            context.Function<PFN_vkCmdUpdateBuffer>("vkCmdUpdateBuffer")(commands, view.buffer, offset, words.size_bytes(), words.data());
            std::copy(words.begin(), words.end(), results);
        }
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
        Finish(memory);
    }
    void Write(GuestBufferMemory& memory, std::size_t page, std::uint32_t value) { Write(memory, Element(), page, std::span(&value, 1)); }

    void Store(std::size_t word, std::uint32_t value) {
        std::atomic_ref<std::uint32_t>(Words(Page(0))[word]).store(value, std::memory_order_release);
        expected[word] = value;
    }

    std::vector<std::uint32_t> Load(VkBuffer buffer, VkDeviceSize offset, std::size_t words) {
        auto readback = std::make_shared<Buffer>(context, words * sizeof(std::uint32_t), VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        const auto commands = recorder->Commands(PassBreak::Copy);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        const VkBufferCopy copy{offset, 0, readback->Size()};
        context.Function<PFN_vkCmdCopyBuffer>("vkCmdCopyBuffer")(commands, buffer, readback->Handle(), 1, &copy);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT | VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
        recorder->Keep(readback);
        recorder->Sync();
        readback->Invalidate();
        std::vector<std::uint32_t> loaded(words);
        std::memcpy(loaded.data(), readback->Bytes().data(), readback->Size());
        return loaded;
    }

    std::uint32_t LoadStaged(const GuestBufferMemory& memory, Span span, std::size_t word) {
        std::uint32_t adjustment = 0;
        const auto view = memory.Descriptor(span.address, span.bytes, adjustment);
        return Load(view.buffer, view.offset + adjustment + (Page(0) + word * sizeof(std::uint32_t) - span.address), 1).front();
    }

    void Same(const std::string& what) const {
        const auto* words = Words(Page(0));
        for (std::size_t word = 0; word < expected.size(); ++word) {
            const auto value = std::atomic_ref<std::uint32_t>(const_cast<std::uint32_t&>(words[word])).load(std::memory_order_acquire);
            Require(value == expected[word], what + ": word " + std::to_string(word) + " of the range is " + std::to_string(value) + ", expected " + std::to_string(expected[word]));
        }
    }
};

struct Counting {
    ResidentDeferStatistics before = ResidentDeferCounts();

    void Expect(const char* what, std::uint64_t owed, std::uint64_t landed, std::uint64_t whole, std::uint64_t partial, std::uint64_t current) const {
        const auto now = ResidentDeferCounts();
        const std::array<std::array<std::uint64_t, 2>, 5> counts{{{now.owed, owed}, {now.landed - before.landed, landed}, {now.whole - before.whole, whole}, {now.partial - before.partial, partial}, {now.current - before.current, current}}};
        std::string text;
        for (const auto& [counted, wanted] : counts) text += (text.empty() ? "" : ", ") + std::to_string(counted) + "/" + std::to_string(wanted);
        Require(std::all_of(counts.begin(), counts.end(), [](const auto& count) { return count[0] == count[1]; }), std::string(what) + ": owed, landed, copied whole, copied by blocks, current are (counted/expected) " + text);
    }
};

std::uint64_t Moved(TransferReason reason, const AgcDriver::TransferBytes& before) {
    return PerformanceTrace::TransferredBytes()[static_cast<std::size_t>(reason)] - before[static_cast<std::size_t>(reason)];
}

struct TransferRecording {
    TransferRecording() {
#ifndef _WIN32
        throw Skip{"transferred bytes are counted on Windows only"};
#endif
        PerformanceTrace::SetOverlayTotals(true);
    }
    ~TransferRecording() { PerformanceTrace::SetOverlayTotals(false); }
    TransferRecording(const TransferRecording&) = delete;
    TransferRecording& operator=(const TransferRecording&) = delete;
};

alignas(256) constexpr std::array<std::uint32_t, 7> CopyCode{0x34020084u, 0xe0381000u, 0x80000401u, 0xbf8c3f70u, 0xe0781000u, 0x80010401u, 0xbf810000u};
constexpr auto CopyAddress = [] { return reinterpret_cast<std::uint64_t>(CopyCode.data()); };

std::array<std::uint32_t, 4> Descriptor(Span span) {
    return {static_cast<std::uint32_t>(span.address), static_cast<std::uint32_t>(span.address >> 32u) & 0xffffu, static_cast<std::uint32_t>(span.bytes), 0x31016facu};
}

ShaderRecompiler::RecompileResult CompileCopy(const AgcDriver::VulkanDevice& device, Span from, Span to) {
    std::vector<std::uint32_t> userData(8);
    std::ranges::copy(Descriptor(from), userData.begin());
    std::ranges::copy(Descriptor(to), userData.begin() + 4);
    const std::span<const std::uint32_t> code(CopyCode);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{CopyAddress(), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Lanes, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, CopyAddress(), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

void RequireWords(const std::uint32_t* words, std::size_t count, std::uint32_t value, const std::string& what) {
    for (std::size_t word = 0; word < count; ++word) {
        const auto read = std::atomic_ref<std::uint32_t>(const_cast<std::uint32_t&>(words[word])).load(std::memory_order_acquire);
        Require(read == value, what + ": word " + std::to_string(word) + " is " + std::to_string(read) + ", expected " + std::to_string(value));
    }
}

void RequireDeviceStaging(const Fixture& f) {
    if (!f.device.graphicsContext().memoryPolicy.residentOnlyStaging) throw Skip{"this device binds large written ranges in place"};
}

void Off(Fixture& f) {
    Require(!ResidentDeferEnabled(), "the deferral is on without APS5_RESIDENT_DEFER");
    auto& memory = f.Use();
    for (std::uint32_t page = 0; page < 3; ++page) {
        if (page != 0) f.Reuse(memory);
        f.Write(memory, page, 0x01000000u + page);
        f.Store((page + 8) * PageWords + 5, 0xc0c0c000u + page);
        Require(!ResidentOwedAny() && memory.ResidentOwnerKeys().empty(), "a range owes results with the deferral off");
    }
    f.recorder->Sync();
    f.Same("without the deferral");
    const auto counts = ResidentDeferCounts();
    Require(counts.owed == 0 && counts.current == 0 && counts.whole == 0 && counts.partial == 0 && counts.copiedBytes == 0 && counts.direct == 0 && counts.landed == 0 && counts.landedBytes == 0 && counts.late == 0 && counts.dropped == 0, "a counter of the deferral moved with the deferral off");
}

void Batch(Fixture& f) {
    constexpr std::uint32_t dispatches = 6;
    const Counting counts;
    auto& memory = f.Use();
    for (std::uint32_t page = 0; page < dispatches; ++page) {
        if (page != 0) f.Reuse(memory);
        f.Write(memory, page, 0x02000000u + page);
    }
    counts.Expect("six dispatches of a batch", 1, 0, 1, 0, dispatches - 1);
    Require(ResidentDeferCounts().copiedBytes - counts.before.copiedBytes == ElementBytes, "the range was not copied in once");
    Require(memory.CopiedBytes() == 0, "the buffer all builds of a deferred range share counts as " + std::to_string(memory.CopiedBytes()) + " bytes of one build");
    Require(f.recorder->PendingWriteOverlaps(f.Page(0), ElementBytes), "the owed results are not noted as pending writes");
    f.gpu.unlock();
    Memory::FlushGpuWrites(f.Page(0), ElementBytes);
    f.Same("a CPU read after six dispatches");
    f.gpu.lock();
    counts.Expect("a CPU read after six dispatches", 0, 1, 1, 0, dispatches - 1);
    Require(ResidentDeferCounts().landedBytes - counts.before.landedBytes == ElementBytes, "the results did not land once");
    f.Reuse(memory);
    f.Write(memory, dispatches, 0x02000000u + dispatches);
    counts.Expect("a dispatch of the next batch", 1, 1, 1, 0, dispatches);
    f.recorder->Sync();
    f.Same("a dispatch of the next batch");
}

void Label(Fixture& f) {
    const bool inlineRuns = std::getenv("APS5_LABEL_RUNS_INLINE") != nullptr;
    const auto label = f.Spare(1);
    const auto* import = HostImportFor(f.context, label, 4);
    Require(import != nullptr, "the label has no import");
    auto& memory = f.Use();
    f.Write(memory, 9, 0x03000000u);
    const Counting counts;
    const std::uint32_t value = 0x600df00du;
    f.recorder->RecordStore(import->buffer, HostImportOffset(*import, label), std::as_bytes(std::span(&value, 1)), label);
    f.recorder->NotePendingWrite(label, 4);
    if (!inlineRuns) {
        counts.Expect("a queued label", 1, 0, 0, 0, 0);
        f.recorder->FlushStores();
    }
    counts.Expect("a recorded label", 0, 1, 0, 0, 0);
    f.recorder->Sync();
    RequireWords(f.Words(label), 1, value, "the label");
    f.Same("the results before a label");
}

void Queued(Fixture& f) {
    const auto* import = HostImportFor(f.context, f.block.Address(), BlockBytes);
    Require(import != nullptr, "the test block has no import");
    const auto check = [&](const GuestBufferMemory& memory, std::uint64_t address, const std::string& what) {
        const auto word = static_cast<std::size_t>(address - f.Page(0)) / sizeof(std::uint32_t);
        const auto staged = f.LoadStaged(memory, f.Element(), word);
        Require(staged == f.expected[word], what + " works on " + std::to_string(staged) + ", expected " + std::to_string(f.expected[word]));
        f.Same(what);
    };
    const auto label = f.Page(26) + 32;
    const std::uint32_t value = 0x600df00du;
    f.recorder->RecordStore(import->buffer, HostImportOffset(*import, label), std::as_bytes(std::span(&value, 1)), label);
    f.recorder->NotePendingWrite(label, 4);
    f.expected[26 * PageWords + 8] = value;
    auto& memory = f.Use();
    f.Write(memory, 27, 0x15000000u);
    check(memory, label, "a dispatch after a queued label in the range");
    constexpr std::size_t keyBytes = 256;
    const auto keys = f.Page(28);
    f.recorder->QueueKeyStore(import->buffer, HostImportOffset(*import, keys), HostImportOffset(*import, keys) + keyBytes, nullptr, keys, keys + keyBytes);
    f.recorder->NotePendingWrite(keys, keyBytes);
    std::fill_n(f.expected.begin() + 28 * PageWords, keyBytes / sizeof(std::uint32_t), 0xffffffffu);
    f.Reuse(memory);
    f.Write(memory, 29, 0x15000001u);
    check(memory, keys, "a dispatch after a queued key store in the range");
}

void Late(Fixture& f) {
    auto& memory = f.Use();
    f.Write(memory, 7, 0x16000000u);
    const auto own = memory.ResidentOwnerKeys();
    const auto note = [&](std::span<const std::pair<std::uint64_t, std::uint64_t>> reads, std::span<const std::pair<std::uint64_t, std::uint64_t>> writes, std::span<const ResidentOwed::Key> keys) {
        const auto before = ResidentDeferCounts().late;
        f.recorder->NoteAccess(Recorder::CommandClass::StagingIn, Recorder::Access{reads, writes, {}, VK_PIPELINE_STAGE_TRANSFER_BIT, false, keys});
        return ResidentDeferCounts().late - before;
    };
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> owed{{{f.Page(7) + 16, f.Page(7) + 32}}};
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> beside{{{f.Spare(1), f.Spare(2)}}};
    Require(note(beside, beside, {}) == 0, "work beside owed results was reported as late");
    Require(own.size() == 1 && note(owed, owed, own) == 0, "work on the range's own buffer was reported as late");
    Require(note(owed, {}, {}) == 1, "a read recorded over owed results was not reported");
    Require(note({}, owed, {}) == 1, "a write recorded over owed results was not reported");
    f.recorder->Sync();
    Require(note(owed, owed, {}) == 0, "work over landed results was reported as late");
    f.Same("results reported to late work");
}

void PartialWord(Fixture& f) {
    const Span cut{f.Page(0), ElementBytes - 2};
    const Counting counts;
    auto& memory = f.Use(cut);
    const std::uint32_t value = 0x17000000u;
    f.Write(memory, cut, 3, std::span(&value, 1));
    counts.Expect("a dispatch over a range that ends inside a dword", 0, 0, 0, 0, 0);
    Require(ResidentDeferCounts().direct == counts.before.direct + 1, "a range that ends inside a dword was not counted as used without the deferral");
    const auto before = ResidentCounts();
    f.Reuse(memory);
    const std::uint32_t next = 0x17000001u;
    f.Write(memory, cut, 4, std::span(&next, 1));
    Require(ResidentDeferCounts().direct == counts.before.direct + 2 && ResidentCounts().copied == before.copied && ResidentCounts().skipped == before.skipped + 1, "a range that ends inside a dword was copied in again although guest memory had not changed");
    f.recorder->Sync();
    f.Same("two dispatches over a range that ends inside a dword");
}

void Copy(Fixture& f) {
    auto& memory = f.Use();
    f.Write(memory, 7, 0x04000000u);
    const Counting counts;
    const auto outcome = f.device.CopyBuffer(f.Spare(1), f.Page(7), 4096, 0, std::numeric_limits<std::size_t>::max(), 0, 0, 0, [](std::span<const std::byte>, std::uint64_t) {});
    Require(outcome.path == 1 && !outcome.synced, "the copy was not recorded between the imports (path " + std::to_string(outcome.path) + ")");
    counts.Expect("a copy out of the range", 0, 1, 0, 0, 0);
    f.Reuse(memory);
    f.Write(memory, 8, 0x04000001u);
    counts.Expect("a dispatch after the copy", 1, 1, 0, 0, 1);
    f.recorder->Sync();
    RequireWords(f.Words(f.Spare(1)), 1024, 0x04000000u, "a copy of owed results");
    f.Same("the results around a copy");
}

void CpuStore(Fixture& f) {
    auto& memory = f.Use();
    constexpr std::array<std::uint32_t, 4> results{0x05000000u, 0x05000002u, 0x05000003u, 0x05000004u};
    f.Write(memory, f.Element(), 10, results);
    const Counting counts;
    f.Store(10 * PageWords + 5, 0xc0c0c0c0u);
    f.Store(20 * PageWords + 5, 0xc1c1c1c1u);
    f.Reuse(memory);
    counts.Expect("a dispatch after two CPU stores", 0, 1, 0, 1, 0);
    Require(ResidentDeferCounts().copiedBytes - counts.before.copiedBytes <= 4 * PageBytes, "two CPU stores copied more than their blocks in");
    f.Write(memory, 11, 0x05000001u);
    for (const auto& [word, value] : {std::pair{10 * PageWords + 5, 0xc0c0c0c0u}, std::pair{20 * PageWords + 5, 0xc1c1c1c1u}}) {
        const auto staged = f.LoadStaged(memory, f.Element(), word);
        Require(staged == value, "a dispatch after two CPU stores works on word " + std::to_string(word) + " as " + std::to_string(staged) + ", expected " + std::to_string(value));
    }
    f.Same("CPU stores between two dispatches");
}

void StoreOver(Fixture& f) {
    auto& memory = f.Use();
    f.Write(memory, 18, 0x00000001u);
    f.recorder->Sync();
    f.Reuse(memory);
    f.Write(memory, 18, 0x00000202u);
    const Counting counts;
    constexpr std::array<std::array<std::uint32_t, 3>, 3> stores{{{5, 0x04030403u, 0x04030403u}, {6, 0x00000001u, 0x00000202u}, {7, 0x00000301u, 0x00000302u}}};
    for (const auto& [word, stored, left] : stores) {
        f.Store(18 * PageWords + word, stored);
        f.expected[18 * PageWords + word] = left;
    }
    f.recorder->Sync();
    counts.Expect("CPU stores over owed results", 0, 1, 0, 0, 0);
    f.Same("CPU stores over owed results");
    f.Reuse(memory);
    f.Write(memory, 19, 0x00000003u);
    for (const auto& [word, stored, left] : stores) {
        const auto staged = f.LoadStaged(memory, f.Element(), 18 * PageWords + word);
        Require(staged == left, "a dispatch after a CPU store of " + std::to_string(stored) + " over an owed result works on " + std::to_string(staged) + ", expected " + std::to_string(left));
    }
}

void Between(Fixture& f) {
    constexpr std::array<std::uint32_t, 4> results{0x14000000u, 0x14000001u, 0x14000002u, 0x14000003u};
    auto& memory = f.Use();
    const auto staged = [&](std::size_t word, const std::string& what) {
        f.Reuse(memory);
        f.Write(memory, 13, 0x14000004u);
        const auto value = f.LoadStaged(memory, f.Element(), word);
        Require(value == f.expected[word], what + " works on " + std::to_string(value) + ", expected " + std::to_string(f.expected[word]));
        f.Same(what.c_str());
    };
    f.Write(memory, 11, 0x14000007u);
    f.recorder->Sync();
    f.Reuse(memory);
    f.Store(12 * PageWords + 100, 0xc3c3c3c3u);
    {
#ifdef _WIN32
        struct CollectAtMarks {
            CollectAtMarks() {
                Memory::SetFreshCollectHook([](std::uintptr_t address, std::size_t bytes, void (*written)(void*, std::uintptr_t, std::uintptr_t), void* context) {
                    std::array<void*, 64> pages{};
                    auto count = pages.size();
                    if (!GuestArena::GuestArenaCollectWrites_nid_postfix(address, bytes, pages.data(), &count, true)) return false;
                    for (std::size_t page = 0; page < count; ++page) written(context, reinterpret_cast<std::uintptr_t>(pages[page]), reinterpret_cast<std::uintptr_t>(pages[page]) + 4096u);
                    return true;
                });
            }
            ~CollectAtMarks() { Memory::SetFreshCollectHook(nullptr); }
        } const collectAtMarks;
#endif
        f.Write(memory, f.Element(), 12, results);
    }
    staged(12 * PageWords + 100, "a dispatch after a CPU store the last one's marks collected");
    f.Reuse(memory);
    constexpr std::array<std::uint32_t, 4> filled{0x14000005u, 0x14000005u, 0x14000005u, 0x14000005u};
    Require(f.device.FillBuffer(f.Page(40), PageBytes, filled), "the fill was not recorded on the GPU");
    std::fill_n(f.expected.data() + 40 * PageWords, PageWords, filled[0]);
    f.Write(memory, 14, 0x14000006u);
    staged(40 * PageWords + 7, "a dispatch after a fill between the last one's copy-in and its marks");
}

void Discard(Fixture& f) {
    auto& memory = f.Use();
    f.Write(memory, 1, 0x06000000u);
    f.recorder->Sync();
    const Counting counts;
    const auto delivered = f.expected;
    f.Reuse(memory);
    f.Write(memory, 14, 0x06000001u);
    Recorder::FailNextSubmitsForTest(1);
    bool failed = false;
    try {
        f.recorder->Submit();
    } catch (const std::runtime_error&) {
        failed = true;
    }
    Recorder::FailNextSubmitsForTest(0);
    f.expected = delivered;
    Require(failed, "the submit did not fail");
    Require(ResidentDeferCounts().owed == 0, "a discarded batch left results owed");
    f.Reuse(memory);
    Require(ResidentDeferCounts().whole == counts.before.whole + 1, "the buffer of a discarded batch was used without a copy-in");
    f.Write(memory, 15, 0x06000002u);
    f.recorder->Sync();
    f.Same("a dispatch after a discarded batch");
}

void Throwing(Fixture& f) {
    auto& memory = f.Use();
    f.Write(memory, 2, 0x07000000u);
    const Counting counts;
    FailNextResidentLandingsForTests(1);
    bool failed = false;
    try {
        f.recorder->Submit();
    } catch (const std::runtime_error&) {
        failed = true;
    }
    FailNextResidentLandingsForTests(0);
    Require(failed && f.recorder->Recording(), "a copy-back that threw did not keep the batch open");
    counts.Expect("a copy-back that threw", 1, 0, 0, 0, 0);
    f.recorder->Sync();
    counts.Expect("the submit after a copy-back that threw", 0, 1, 0, 0, 0);
    f.Same("the submit after a copy-back that threw");
    f.Reuse(memory);
    f.Write(memory, 3, 0x07000001u);
    counts.Expect("a dispatch after a copy-back that threw", 1, 1, 0, 0, 1);
    f.recorder->Sync();
    f.Same("a dispatch after a copy-back that threw");
}

void NoChangedCopy(Fixture& f) {
    auto& memory = f.Use();
    f.Write(memory, 1, 0x08000000u);
    f.recorder->Sync();
    const Counting counts;
    struct Refused {
        Refused() { Recorder::RefuseChangedCopiesForTest(true); }
        ~Refused() { Recorder::RefuseChangedCopiesForTest(false); }
    };
    {
        const Refused refused;
        f.Reuse(memory);
        f.Write(memory, 2, 0x08000001u);
        f.Store(50 * PageWords + 1, 0xc2c2c2c2u);
        f.recorder->Sync();
    }
    f.Same("a CPU store beside a dispatch without the changed copy");
    Require(ResidentDeferCounts().direct == counts.before.direct + 1, "a range was deferred without the pipeline of its copy-back");
    f.Reuse(memory);
    f.Write(memory, 3, 0x08000002u);
    counts.Expect("a dispatch once the changed copy is back", 1, 0, 1, 0, 0);
    f.recorder->Sync();
    f.Same("a dispatch once the changed copy is back");
}

void Transfers(Fixture& f) {
    const TransferRecording recording;
    const auto before = PerformanceTrace::TransferredBytes();
    auto& memory = f.Use();
    f.Write(memory, 1, 0x09000000u);
    f.Reuse(memory);
    f.Write(memory, 2, 0x09000001u);
    Require(Moved(TransferReason::StagingCopyIn, before) == ElementBytes, "the copy-in of a deferred range is not in the transferred bytes");
    Require(Moved(TransferReason::StagingCopyBack, before) == 0, "a copy-back was recorded before anything needed it");
    f.recorder->Sync();
    Require(Moved(TransferReason::StagingCopyIn, before) == ElementBytes && Moved(TransferReason::StagingCopyBack, before) == ElementBytes, "the copy-back of a deferred range is not in the transferred bytes");
    f.Same("two dispatches");
}

void Import(Fixture& f) {
    f.Write(f.Use(), 12, 0x0a000000u);
    const Counting counts;
    {
        GuestAllocations::Mutation mutation;
        mutation.Remove(f.block.Data());
        mutation.Add(f.block.Data(), BlockBytes, true, true, true);
    }
    Require(HostImportFor(f.context, f.block.Address(), BlockBytes) != nullptr, "the test block was not imported again");
    f.recorder->Sync();
    Require(ResidentDeferCounts().owed == 0, "results owed to a retired import stay owed");
    f.Same("results owed to a retired import");
    auto& memory = f.Build(f.Element());
    f.Write(memory, 13, 0x0a000001u);
    f.recorder->Sync();
    Require(memory.InPlaceReads().empty() && ResidentDeferCounts().whole == counts.before.whole + 1, "a use after the import was replaced did not copy the range in");
    f.Same("a dispatch after the import was replaced");
}

void SecondRecorder(Fixture& f) {
    auto& first = *f.recorder;
    f.Write(f.Use(), 3, 0x0b000000u);
    Recorder second(f.context);
    struct Back {
        Fixture& f;
        Recorder& first;
        ~Back() { f.Switch(first); }
    };
    {
        const Back back{f, first};
        const Counting counts;
        f.Switch(second);
        f.Write(f.Use(), 4, 0x0b000001u);
        counts.Expect("a dispatch of another recorder over an owed range", 1, 0, 0, 0, 0);
        Require(ResidentDeferCounts().direct == counts.before.direct + 1, "a range another recorder owes was deferred");
        first.Submit();
        counts.Expect("the owing recorder's submit", 0, 1, 0, 0, 0);
        second.Submit();
        first.Sync();
        second.Sync();
        f.Same("two recorders over one range");
        auto& memory = f.Use();
        f.Write(memory, 5, 0x0b000002u);
        counts.Expect("a dispatch of another recorder over a settled range", 1, 1, 1, 0, 0);
        second.Sync();
        f.Same("a dispatch of another recorder over a settled range");
        f.kept.clear();
    }
    const Counting counts;
    f.Write(f.Use(), 6, 0x0b000003u);
    counts.Expect("a dispatch of the first recorder again", 1, 0, 1, 0, 0);
    f.recorder->Sync();
    f.Same("a dispatch of the first recorder again");
}

void RecorderSerial(Fixture& f) {
    auto& first = *f.recorder;
    f.Write(f.Use(), 3, 0x18000000u);
    const auto serial = first.OpenSerial();
    first.Sync();
    Recorder second(f.context);
    struct Back {
        Fixture& f;
        Recorder& first;
        ~Back() { f.Switch(first); }
    };
    const auto discard = [](Recorder& recorder) {
        Recorder::FailNextSubmitsForTest(1);
        bool failed = false;
        try {
            recorder.Submit();
        } catch (const std::runtime_error&) {
            failed = true;
        }
        Recorder::FailNextSubmitsForTest(0);
        Require(failed, "the submit did not fail");
    };
    {
        const Back back{f, first};
        f.Switch(second);
        while (second.OpenSerial() < serial) {
            second.OpenBatch();
            second.Submit();
        }
        Require(second.OpenSerial() == serial, "the second recorder did not reach the serial of the first one's batch");
        const auto delivered = f.expected;
        f.Write(f.Use(), 4, 0x18000001u);
        discard(second);
        f.expected = delivered;
        const Counting counts;
        f.Write(f.Use(), 5, 0x18000002u);
        counts.Expect("a dispatch after a discarded batch with another recorder's serial", 1, 0, 1, 0, 0);
        second.Sync();
        f.Same("a dispatch after a discarded batch with another recorder's serial");
        f.Switch(first);
        const auto before = f.expected;
        f.Write(f.Use(), 6, 0x18000003u);
        LandAllResidentOwed(first, ResidentOwed::Landing::Command);
        f.expected = before;
        f.Switch(second);
        f.Write(f.Use(), 7, 0x18000004u);
        discard(first);
        Require(ResidentDeferCounts().owed == 1, "a discarded batch dropped the results another recorder owes");
        second.Sync();
        f.Same("a dispatch of another recorder beside a discarded batch");
        f.kept.clear();
    }
}

void Overlap(Fixture& f) {
    const Span inner{f.Page(32), 144 * PageBytes};
    f.Promote(inner);
    auto& outer = f.Use();
    f.Write(outer, 40, 0x0c000000u);
    const Counting counts;
    auto& nested = f.Use(inner);
    counts.Expect("a use of a second range over owed results", 0, 1, 1, 0, 0);
    const std::uint32_t value = 0x0c000001u;
    f.Write(nested, inner, 41, std::span(&value, 1));
    Require(f.LoadStaged(nested, inner, 40 * PageWords) == 0x0c000000u, "a second range over owed results was copied in without them");
    f.Same("two overlapping ranges");
    f.Reuse(outer);
    f.Write(outer, 42, 0x0c000002u);
    Require(f.LoadStaged(outer, f.Element(), 41 * PageWords) == value, "a range was used without the results of the range over it");
    f.Same("two overlapping ranges, the first again");
}

void Reader(Fixture& f) {
    const auto shader = CompileCopy(f.device, {f.Page(5), CopyBytes}, {f.Spare(1), CopyBytes});
    auto& memory = f.Use();
    for (std::uint32_t round = 0; round < 3; ++round) {
        const auto value = 0x0d000000u + round;
        if (round != 0) f.Reuse(memory);
        f.Write(memory, 5, value);
        const Counting counts;
        f.device.Dispatch(shader, 1, 1, 1, {}, CopyAddress());
        counts.Expect("a dispatch that reads owed results", 0, 1, 0, 0, 0);
        const auto outcome = f.device.CopyBuffer(f.Spare(2 + round), f.Spare(1), CopyBytes, 0, std::numeric_limits<std::size_t>::max(), 0, 0, 0, [](std::span<const std::byte>, std::uint64_t) {});
        Require(outcome.path == 1, "the reader's output was not copied on the GPU");
    }
    f.device.WaitIdle();
    for (std::uint32_t round = 0; round < 3; ++round) RequireWords(f.Words(f.Spare(2 + round)), CopyBytes / 4, 0x0d000000u + round, "a dispatch that reads owed results, round " + std::to_string(round));
    f.Same("results a dispatch read");
}

void Arguments(Fixture& f) {
    RequireDeviceStaging(f);
    std::fill_n(f.Words(f.Spare(0)), CopyBytes / 4, 0x0e000001u);
    const auto shader = CompileCopy(f.device, {f.Spare(0), CopyBytes}, f.Element());
    f.device.Dispatch(shader, 1, 1, 1, {}, CopyAddress());
    std::fill_n(f.expected.begin(), CopyBytes / 4, 0x0e000001u);
    f.device.WaitIdle();
    f.Same("a dispatch into the range");
    auto& memory = f.Use();
    constexpr std::array<std::uint32_t, 3> groups{1, 1, 1};
    f.Write(memory, f.Element(), 30, groups);
    const std::uint32_t cleared = 0;
    f.Reuse(memory);
    f.Write(memory, f.Element(), 0, std::span(&cleared, 1));
    const Counting counts;
    static_cast<void>(f.device.DispatchIndirect(shader, f.Page(30), {}, CopyAddress()));
    std::fill_n(f.expected.begin(), CopyBytes / 4, 0x0e000001u);
    counts.Expect("an indirect dispatch whose arguments are owed", 1, 1, 0, 0, 1);
    f.device.WaitIdle();
    f.Same("an indirect dispatch whose arguments were owed");
}

void Run(Fixture& f) {
    RequireDeviceStaging(f);
    std::fill_n(f.Words(f.Spare(0)), CopyBytes / 4, 0x0f000001u);
    const auto shader = CompileCopy(f.device, {f.Spare(0), CopyBytes}, f.Element());
    const TransferRecording recording;
    const auto before = PerformanceTrace::TransferredBytes();
    const auto runs = Recorder::OverlapCounts().deferred;
    const Counting counts;
    for (std::uint32_t dispatch = 0; dispatch < 3; ++dispatch) {
        Recorder::SetDispatchOrder(1u, dispatch != 0);
        f.device.Dispatch(shader, 1, 1, 1, {}, CopyAddress());
    }
    if (Recorder::OverlapCounts().deferred == runs) throw Skip{"dispatch overlap is unavailable"};
    counts.Expect("three unordered dispatches of one build", 1, 0, 1, 0, 2);
    Require(Moved(TransferReason::StagingCopyBack, before) == 0, "a run of dispatches wrote a deferred range back");
    f.device.WaitIdle();
    Require(Moved(TransferReason::StagingCopyBack, before) == ElementBytes, "the range of a run of dispatches was not written back once");
    std::fill_n(f.expected.begin(), CopyBytes / 4, 0x0f000001u);
    f.Same("three unordered dispatches of one build");
}

void Upload(Fixture& f) {
    constexpr std::uint32_t side = 64;
    GuestTextureResource resource{};
    resource.baseAddress = f.Page(17);
    resource.width = side;
    resource.height = side;
    resource.mipCount = 1;
    resource.tileMode = TextureTileMode::kLinear;
    resource.dimension = TextureDimension::k2D;
    resource.format = 56;
    resource.dstSelX = 4;
    resource.dstSelY = 5;
    resource.dstSelZ = 6;
    resource.dstSelW = 7;
    const auto bytes = static_cast<std::size_t>(DescribeSurface(resource).guestBytes);
    Require(bytes <= PageBytes, "the texture does not fit a page");
    TextureDetiler detiler(f.context);
    f.Write(f.Use(), 17, 0x10111213u);
    const Counting counts;
    const auto sources = ExistingHostImportCopies(f.context, resource.baseAddress, bytes);
    Require(!sources.empty(), "the texture has no import");
    const Texture texture(f.context, detiler, resource, VkComponentMapping{}, std::span<const std::byte>{}, false, false, nullptr, std::nullopt, sources);
    counts.Expect("a texture uploaded from owed results", 0, 1, 0, 0, 0);
    const auto uploaded = f.Load(f.recorder->UploadScratchBuffer(Recorder::UploadScratch::Tiled, bytes)->Handle(), 0, bytes / 4);
    RequireWords(uploaded.data(), uploaded.size(), 0x10111213u, "a texture uploaded from owed results");
    f.Same("results a texture was uploaded from");
}

void MovedView(Fixture& f) {
    if (std::getenv("APS5_NO_MOVED_BUFFERS_IN_PLACE") != nullptr) throw Skip{"moved buffers are not bound in place"};
    constexpr std::uint32_t bytes = 256;
    const auto reading = [&](std::uint64_t address) {
        ShaderRecompiler::RecompileResult program;
        ShaderRecompiler::DescriptorBinding binding;
        binding.kind = ShaderRecompiler::DescriptorKind::StorageBuffer;
        binding.role = ShaderRecompiler::DescriptorRole::GuestBuffers;
        binding.descriptorSet = 0;
        binding.binding = 0;
        binding.count = 1;
        binding.guestDescriptor = {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u) & 0xffffu, bytes, 0x31000000u};
        binding.bufferWritten = {false};
        program.bindings.push_back(binding);
        return program;
    };
    const auto original = reading(f.Spare(3));
    const auto moved = reading(f.Page(25));
    const CompiledShader originalShader{ShaderStage::Compute, &original, 0};
    const CompiledShader movedShader{ShaderStage::Compute, &moved, 0};
    auto context = f.context;
    DescriptorCache cache(context);
    context.descriptorCache = &cache;
    ShaderResources resources(context, originalShader);
    const Fixture::Settled settled{f};
    f.Write(f.Use(), 25, 0x11000000u);
    const auto views = resources.MovedReadOnlyBuffers(std::span(&movedShader, 1), *f.recorder, nullptr);
    Require(views.has_value() && views->size() == 1 && views->front().inPlace != VK_NULL_HANDLE, "a view moved over owed results is not bound in place");
    const Counting counts;
    const auto bound = resources.PrepareDrawBindings(*f.recorder, *views);
    Require(bound != nullptr && bound->snapshots.size() == 1, "the moved view was not bound");
    counts.Expect("a view moved over owed results", 0, 1, 0, 0, 0);
    const auto read = f.Load(bound->snapshots.front().handle, bound->snapshots.front().offset, bytes / 4);
    RequireWords(read.data(), read.size(), 0x11000000u, "a view moved over owed results");
    f.Same("results a moved view read");
}

void Repeated(Fixture& f) {
    const auto program = CompileCopy(f.device, {f.Spare(0), CopyBytes}, f.Element());
    const CompiledShader shader{ShaderStage::Compute, &program, 0};
    auto context = f.context;
    DescriptorCache cache(context);
    context.descriptorCache = &cache;
    ShaderResources resources(context, shader);
    const Fixture::Settled settled{f};
    resources.MarkGpuWrites(*f.recorder);
    f.recorder->Sync();
    Require(resources.Revalidate(shader), "a cached build over the range was not reusable");
    Recorder::FailNextSubmitsForTest(1);
    bool failed = false;
    try {
        f.recorder->Submit();
    } catch (const std::runtime_error&) {
        failed = true;
    }
    Recorder::FailNextSubmitsForTest(0);
    Require(failed, "the submit did not fail");
    const Counting counts;
    Require(resources.Revalidate(shader), "a cached build over the range was not reusable after a discarded batch");
    counts.Expect("a use repeated after its batch was discarded", 0, 0, 1, 0, 0);
    resources.MarkGpuWrites(*f.recorder);
    f.recorder->Sync();
    f.Same("a use repeated after its batch was discarded");
}

#ifdef _WIN32
std::vector<std::uint64_t> SharedViews(std::size_t count) {
    const auto section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, PageBytes, nullptr);
    Require(section != nullptr, "cannot allocate shared memory");
    const auto serial = GuestAliasSerial();
    std::vector<std::uint64_t> views;
    for (std::size_t view = 0; view < count; ++view) {
        auto* block = GuestArena::GuestArenaAllocate_nid_postfix(PageBytes, PageBytes);
        Require(block != nullptr, "cannot allocate a view of the shared memory");
        GuestArena::GuestArenaMap_nid_postfix(block, PageBytes, section, 0, PAGE_READWRITE);
        views.push_back(reinterpret_cast<std::uint64_t>(block));
    }
    Require(GuestAliasSerial() != serial, "new views of shared memory did not move the alias serial");
    return views;
}
#endif

void Mapping(Fixture& f) {
#ifdef _WIN32
    struct Registered {
        Fixture& f;
        Span view;
        explicit Registered(Fixture& f) : f(f), view{SharedViews(40).front(), PageBytes} { GuestAllocations::Mutation().Add(reinterpret_cast<void*>(view.address), PageBytes, true, true, true); }
        ~Registered() {
            f.device.WaitIdle();
            f.kept.clear();
            GuestAllocations::Mutation().Remove(reinterpret_cast<void*>(view.address));
            HostImportFor(f.context, view.address, PageBytes);
        }
        Registered(const Registered&) = delete;
        Registered& operator=(const Registered&) = delete;
    } const registered(f);
    const auto elsewhere = registered.view;
    auto& memory = f.Use();
    f.Write(memory, 1, 0x12000000u);
    Counting counts;
    static_cast<void>(f.Use(elsewhere));
    counts.Expect("a copy-in elsewhere", 1, 0, 0, 0, 0);
    static_cast<void>(SharedViews(2));
    static_cast<void>(f.Use(elsewhere));
    counts.Expect("a copy-in elsewhere after a mapping change", 0, 1, 0, 0, 0);
    f.Reuse(memory);
    f.Write(memory, 2, 0x12000001u);
    static_cast<void>(SharedViews(2));
    f.Reuse(memory);
    f.Write(memory, 3, 0x12000002u);
    f.recorder->Sync();
    f.Same("dispatches around mapping changes");
#else
    static_cast<void>(f);
    throw Skip{"the test maps its aliases on Windows only"};
#endif
}

constexpr std::uint32_t TargetWidth = 64;
constexpr std::uint32_t TargetHeight = 32;
constexpr std::uint32_t Records = 18;
constexpr std::uint32_t Stride = 16;
constexpr std::uint32_t DrawnIndices = 6;
constexpr std::uint32_t Unwritten = 0xdeadbeefu;

alignas(256) constexpr std::array<std::uint32_t, 7> VertexCode{0xbe822100, 0x34020a84, 0xe0781000, 0x80010801, 0xf80008cf, 0x0b0a0908, 0xbf810000};
alignas(256) constexpr std::array<std::uint32_t, 4> PixelCode{0x7e0e02f2, 0xf800180f, 0x07070707, 0xbf810000};

struct DrawProgram {
    ShaderRecompiler::RecompileResult vertex;
    ShaderRecompiler::RecompileResult pixel;
    std::array<CompiledShader, 2> shaders{};
};

std::unique_ptr<DrawProgram> CompileDraw(const AgcDriver::VulkanDevice& device, std::uint64_t vertices, Span output) {
    std::vector<std::uint32_t> userData(12);
    userData[0] = 0x10000000u;
    userData[1] = 0x00000001u;
    std::ranges::copy(Descriptor(output), userData.begin() + 4);
    ShaderRecompiler::ShaderVertexStageInfo info{};
    info.resourcesNum = 1;
    info.resources[0].fields = {static_cast<std::uint32_t>(vertices), (static_cast<std::uint32_t>(vertices >> 32u) & 0xffffu) | (Stride << 16u), Records, (0x0104dfacu & ~0x7ffffu) | (77u << 12u) | 0xfacu};
    info.resourcesDst[0] = {8, 4, 0, 0};
    info.fetchAttribReg = 8;
    info.fetchBufferReg = 10;
    info.fetchEmbedded = true;
    const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{reinterpret_cast<std::uint64_t>(VertexCode.data()), std::as_bytes(std::span(VertexCode))}}};
    ShaderRecompiler::RecompileRequest vertex{
        {ShaderStage::Vertex, reinterpret_cast<std::uint64_t>(VertexCode.data()), VertexCode, 0, {}},
        {64u, 0, userData, std::nullopt, std::nullopt, info, vertexMemory},
        device.Target(),
        {0, 0, 0, 64}
    };
    vertex.useCache = false;
    auto program = std::make_unique<DrawProgram>();
    program->vertex = ShaderRecompiler::Recompile(vertex);
    const auto vertexPush = static_cast<std::uint32_t>(program->vertex.pushConstants.size());
    ShaderRecompiler::ShaderPixelStageInfo info2{};
    info2.inputAddr = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionX) | ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionY);
    info2.posX = true;
    info2.posY = true;
    info2.targetOutputMode[0] = 9;
    info2.targetExportMapping.fill(0xe4u);
    const std::vector<std::uint32_t> pixelUserData(8);
    const std::array<ShaderRecompiler::MemoryRegion, 1> pixelMemory{{{reinterpret_cast<std::uint64_t>(PixelCode.data()), std::as_bytes(std::span(PixelCode))}}};
    ShaderRecompiler::RecompileRequest pixel{
        {ShaderStage::Fragment, reinterpret_cast<std::uint64_t>(PixelCode.data()), PixelCode, 0, {}},
        {64u, 0, pixelUserData, std::nullopt, info2, std::nullopt, pixelMemory},
        device.Target(),
        PixelPushLayout(vertexPush, device.Target())
    };
    pixel.useCache = false;
    program->pixel = ShaderRecompiler::Recompile(pixel);
    program->shaders = {{{ShaderStage::Vertex, &program->vertex, 0}, {ShaderStage::Fragment, &program->pixel, PixelPushOffset(vertexPush, device.Target())}}};
    return program;
}

State DrawState(std::uint64_t target) {
    State state{};
    state.stages = {ShaderPath::Vertex, 0u, 64u, 64u, std::nullopt, std::nullopt};
    state.color = {target, {TargetWidth, TargetHeight}, VK_FORMAT_R8G8B8A8_UNORM, TargetWidth * TargetHeight * 4, 0xe4u};
    state.colors = {state.color};
    state.hasColorTarget = true;
    state.renderExtent = {TargetWidth, TargetHeight};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(TargetHeight), static_cast<float>(TargetWidth), -static_cast<float>(TargetHeight), 0, 1};
    state.scissor = {{0, 0}, {TargetWidth, TargetHeight}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.colorWriteMask = 15;
    state.blends = {state.blend};
    return state;
}

void Draw(Fixture& f) {
    if (f.context.limits.maxDrawIndexedIndexValue != std::numeric_limits<std::uint32_t>::max()) throw Skip{"indices behind a pending GPU writer need the full index range"};
    struct IndexInPlace {
        bool configured = RuntimeSwitches::Set(RuntimeSwitch::IndexInPlaceBehindWriter);
        IndexInPlace() { RuntimeSwitches::Assign(RuntimeSwitch::IndexInPlaceBehindWriter, true); }
        ~IndexInPlace() { RuntimeSwitches::Assign(RuntimeSwitch::IndexInPlaceBehindWriter, configured); }
    } const indexInPlace;
    constexpr std::array<std::uint16_t, DrawnIndices + 2> indices{0, 9, 15, 3, 12, 7, 0, 9};
    std::array<std::uint32_t, Records * Stride / 4u> vertices{};
    for (std::uint32_t record = 0; record < Records; ++record) {
        const auto value = static_cast<float>(record);
        const std::array<float, 4> position{value * 0.125f - 1.0f, 0.75f - value * 0.0625f, 0.5f, 1.0f + value};
        std::memcpy(vertices.data() + record * Stride / 4u, position.data(), sizeof(position));
    }
    std::memcpy(f.Words(f.Spare(0)), vertices.data(), sizeof(vertices));
    const Span stored{f.Spare(6), Records * 16u};
    const std::span output(f.Words(stored.address), Records * 4u);
    const auto indexed = CompileDraw(f.device, f.Spare(0), stored);
    const auto listed = CompileDraw(f.device, f.Page(60), stored);
    const auto draw = [&](const DrawProgram& program, const AgcDriver::Pm4::DrawParameters& parameters) {
        const auto batch = f.recorder->OpenSerial();
        f.device.Draw(DrawState(f.Spare(7)), parameters, program.shaders);
        return f.recorder->OpenSerial() == batch;
    };
    const AgcDriver::Pm4::DrawParameters byIndex{f.Page(61), DrawnIndices, 2, 1, 0, true, 0, 0};
    const AgcDriver::Pm4::DrawParameters byOrder{0, Records, 0, 1, 0, false, 0, 0};
    static_cast<void>(draw(*listed, byOrder));
    f.recorder->OpenBatch();
    if (!draw(*listed, byOrder)) throw Skip{"draws do not join the open batch"};
    f.recorder->Sync();
    auto& memory = f.Use();
    const auto check = [&](const DrawProgram& program, const AgcDriver::Pm4::DrawParameters& parameters, const std::string& what, const std::array<std::uint32_t, Records * 4u>& drawn) {
        std::ranges::fill(output, Unwritten);
        const Counting counts;
        Require(draw(program, parameters), what + " submitted the batch");
        counts.Expect(what.c_str(), 0, 1, 0, 0, 0);
        f.device.WaitIdle();
        for (std::size_t word = 0; word < drawn.size(); ++word) Require(output[word] == drawn[word], what + ": output word " + std::to_string(word) + " is " + std::to_string(output[word]) + ", expected " + std::to_string(drawn[word]));
    };
    std::array<std::uint32_t, Records * 4u> drawn{};
    drawn.fill(Unwritten);
    for (std::uint32_t index = 0; index < DrawnIndices; ++index) std::copy_n(vertices.data() + indices[index] * Stride / 4u, 4, drawn.data() + indices[index] * 4u);
    f.Write(memory, f.Element(), 61, std::bit_cast<std::array<std::uint32_t, indices.size() / 2>>(indices));
    check(*indexed, byIndex, "a draw that reads owed indices", drawn);
    for (std::uint32_t record = 0; record < Records; ++record) std::copy_n(vertices.data() + record * Stride / 4u, 4, drawn.data() + record * 4u);
    f.Reuse(memory);
    f.Write(memory, f.Element(), 60, vertices);
    check(*listed, byOrder, "a draw that reads owed vertices", drawn);
    f.Same("results a draw read");
}

struct Case {
    std::string_view name;
    void (*run)(Fixture&);
    std::uint64_t late = 0;
};

constexpr std::array Cases{
    Case{"batch", Batch}, Case{"label", Label}, Case{"queued", Queued}, Case{"late", Late, 2}, Case{"partial-word", PartialWord}, Case{"copy", Copy}, Case{"cpu-store", CpuStore}, Case{"store-over", StoreOver}, Case{"between", Between}, Case{"discard", Discard}, Case{"throwing", Throwing},
    Case{"no-changed-copy", NoChangedCopy}, Case{"transfers", Transfers}, Case{"import", Import}, Case{"second-recorder", SecondRecorder}, Case{"recorder-serial", RecorderSerial}, Case{"overlap", Overlap},
    Case{"reader", Reader}, Case{"arguments", Arguments}, Case{"run", Run}, Case{"upload", Upload}, Case{"moved-view", MovedView}, Case{"mapping", Mapping}, Case{"draw", Draw}, Case{"repeated", Repeated},
};

}

int main(int argc, char** argv) {
    try {
        const std::string_view name = argc == 2 ? argv[1] : "";
        const auto found = std::ranges::find(Cases, name, &Case::name);
        Require(argc == 1 || found != Cases.end(), "unknown resident deferral test case");
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        {
            Fixture fixture(*device);
            if (argc == 1) {
                Off(fixture);
            } else {
                Require(ResidentDeferEnabled(), "the case needs APS5_RESIDENT_DEFER=1");
                found->run(fixture);
                Require(ResidentDeferCounts().late == found->late, "GPU work was recorded over results that had not landed");
            }
        }
        std::printf("resident deferral tests passed: %s\n", argc == 1 ? "off" : argv[1]);
        return 0;
    } catch (const Skip& skip) {
        std::printf("skipped, %s\n", skip.why.c_str());
        return VulkanTestSkipped;
    } catch (const std::exception& error) {
        std::cerr << "resident deferral: " << error.what() << '\n';
        return 1;
    }
}
