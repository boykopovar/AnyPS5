#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_SHADERMEMORY_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_SHADERMEMORY_HPP

#include "Recompiler.hpp"
#include "IntermediateRepresentation/IrMetadata/ResourcePlan.hpp"
#include <algorithm>
#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace ShaderRecompiler {
struct SourceHandle;
class PreparedShaderInvocation;
struct DrawStageReplay;
struct ResourceSnapshot;
struct SrtRuntime;
struct SrtWriteStamp;
struct SrtGuestWords;
}

namespace AgcDriver {

// Records the guest words a shader's resource analysis reads, as the memory regions its recompile
// request carries. Guest memory is fetched a 4 KiB page at a time; the regions report exactly the
// dwords read, so cache keys built from them do not change with unrelated bytes nearby. A page that
// `pendingWrite` reports as written by recorded GPU work is read word by word instead, so only a
// dword the capture needs waits for that work through the flush hook, not the whole page; a dword
// the query knows to be left unchanged by that work (Driver.cpp's written-element evidence) is read
// raw, without the hook. Debug aid: APS5_NO_WORDWISE_CAPTURE=1 fetches every page whole.
class ShaderMemory {
public:
    // The driver's answer for a range: nothing recorded writes it; recorded work writes it and the
    // read must go through the flush hook; recorded work writes it but leaves it unchanged, so the
    // bytes are read raw; VerifyRaw reads raw and through the hook, counting a difference;
    // KnownValue: recorded work writes it with bytes the driver already knows (a copy HLE's
    // destination, Driver.cpp's known-value ring entries), copied into `known` when the caller
    // passes a span of exactly `bytes` (empty: the answer alone); VerifyKnownValue serves them and
    // reads through the hook too, counting a difference.
    enum class PendingWrite : std::uint8_t { None, Sync, Raw, VerifyRaw, KnownValue, VerifyKnownValue };
    using PendingWriteQuery = PendingWrite (*)(std::uint64_t address, std::size_t bytes, std::span<std::byte> known);
    // Words served from known values by every capture, and the verified ones and their mismatches
    // (APS5_VERIFY_KNOWN_VALUES=1), for Driver.cpp's [copy] line.
    struct KnownValueCounts {
        std::uint64_t served, verified, mismatches;
    };
    static KnownValueCounts KnownValues();
    // Told, for a dword read that went through the hook, whether the bytes read before the hook's
    // wait were still there after it (the driver's evidence for later raw reads).
    using PendingWriteObserver = void (*)(std::uint64_t address, bool unchanged);
    // The calling thread's count of hook syncs that waited for unfinished GPU work: a read is only
    // observed when the count moved across it (against finished work both reads see the GPU's
    // bytes, and "unchanged" would be no evidence). Null observes every read that went through
    // the hook.
    using HookWaitCounter = std::uint64_t (*)();
    // The calling thread's GPU waits so far in milliseconds (Recorder::ThreadWaitedMs), set once
    // by the driver: the [capture] line charges the waits made inside a capture to it.
    using WaitedMsProvider = double (*)();
    static void SetWaitedMsProvider(WaitedMsProvider provider);
    explicit ShaderMemory(std::span<const ShaderRecompiler::MemoryRegion> initial, PendingWriteQuery pendingWrite = nullptr, PendingWriteObserver observe = nullptr, HookWaitCounter hookWaits = nullptr, PendingWriteQuery pendingSpan = nullptr);
    ~ShaderMemory();
    static constexpr std::size_t KeepBytes = 256;
    bool KeepTable(std::uint64_t address);
    static std::uint64_t TablesKept();
    ShaderMemory(const ShaderMemory&) = delete;
    ShaderMemory& operator=(const ShaderMemory&) = delete;
    // Returns what the capture resolved (plan, snapshot, specialization) for
    // ShaderRecompiler::Recompile(request, capture), which then skips its own materialization. One
    // result per call: the draw path captures several stages on one ShaderMemory. With `handle`
    // (the driver's memoized ShaderRecompiler::ResolveSource result) the capture skips the source
    // resolution.
    std::shared_ptr<const ShaderRecompiler::ResourceCapture> Capture(const ShaderRecompiler::RecompileRequest& request, const ShaderRecompiler::SourceHandle* handle = nullptr);
    std::shared_ptr<const ShaderRecompiler::ResourceCapture> Capture(const ShaderRecompiler::PreparedShaderInvocation& invocation, bool recordReplay = false);
    std::shared_ptr<const ShaderRecompiler::RecompileResult> Replay(const ShaderRecompiler::PreparedShaderInvocation& invocation, const ShaderRecompiler::DrawStageReplay& replay, ShaderRecompiler::DrawReplayMiss& miss, ShaderRecompiler::ResourceSnapshot* snapshot = nullptr, bool* imagesPatched = nullptr);
    [[nodiscard]] std::vector<ShaderRecompiler::MemoryRegion> Regions() const;
    void Regions(std::vector<ShaderRecompiler::MemoryRegion>& result) const;
    // The page regions read since the previous call (or construction), a word read again
    // included, the initial regions excluded: one stage's own reads on the draw path's shared
    // ShaderMemory (Regions() stays the union). The spans point into the pages, as Regions()'s do.
    [[nodiscard]] std::vector<ShaderRecompiler::MemoryRegion> TakeRecentRegions();
    void ClearRecentReads();
    // The driver's source handle memo outcomes, for the [capture] line (APS5_PROFILE_DRAW).
    static void CountHandleMemo(bool hit);
    struct SupplyCounts {
        std::uint64_t shared, copied, spilled;
    };
    static SupplyCounts Supplies();
    [[nodiscard]] std::vector<std::shared_ptr<const ShaderRecompiler::SrtGuestWords>> SuppliedBlocks() const;
    [[nodiscard]] std::size_t Bytes() const;
    struct VouchCounts {
        std::uint64_t calls, blocks, refused, words;
    };
    static VouchCounts Vouches();
    static bool Vouched(PendingWriteQuery pending, std::uint64_t address, std::uint64_t bytes, const ShaderRecompiler::SrtWriteStamp& stamp, bool uncached = false);
    static std::uint64_t descriptorScope(void* context, std::size_t bytes);

private:
    ShaderRecompiler::SrtRuntime captureRuntime(const ShaderRecompiler::RecompileRequest& request);
    std::shared_ptr<const ShaderRecompiler::ResourceCapture> capture(const ShaderRecompiler::RecompileRequest& request, const ShaderRecompiler::SourceHandle* handle, const ShaderRecompiler::PreparedShaderInvocation* invocation, bool recordReplay = false);
    std::shared_ptr<const ShaderRecompiler::ResourceCapture> captureWaitingOnFailure(const ShaderRecompiler::RecompileRequest& request, const ShaderRecompiler::SourceHandle* handle, const ShaderRecompiler::PreparedShaderInvocation* invocation, bool recordReplay = false);
    static constexpr std::size_t PageBytes = 4096;
    static constexpr std::size_t PageWords = PageBytes / sizeof(std::uint32_t);

    class WordMask {
    public:
        [[nodiscard]] bool Test(std::size_t index) const { return (bits[index / 64u] >> (index % 64u) & 1u) != 0u; }
        [[nodiscard]] bool TestBlock(std::size_t index) const {
            const auto block = ((std::uint64_t{1} << BlockWords) - 1u) << (index % 64u / BlockWords * BlockWords);
            return (bits[index / 64u] & block) == block;
        }
        void Set(std::size_t index) { bits[index / 64u] |= std::uint64_t{1} << (index % 64u); }
        void Clear(std::size_t index) { bits[index / 64u] &= ~(std::uint64_t{1} << (index % 64u)); }
        void ClearMask(const WordMask& other) {
            for (std::size_t i = 0; i < bits.size(); ++i) bits[i] &= ~other.bits[i];
        }
        void SetAll() { bits.fill(~std::uint64_t{0}); }
        void SetBlock(std::size_t index) { bits[index / 64u] |= ((std::uint64_t{1} << BlockWords) - 1u) << (index % 64u / BlockWords * BlockWords); }
        void Reset() { bits.fill(0u); }
        void SetRun(std::size_t first, std::size_t count);
        [[nodiscard]] bool None() const;
        [[nodiscard]] bool All() const { return std::all_of(bits.begin(), bits.end(), [](std::uint64_t word) { return word == ~std::uint64_t{0}; }); }
        template<typename TRun>
        void ForEachRun(TRun&& run) const;

    private:
        std::array<std::uint64_t, PageWords / 64u> bits{};
    };

    static constexpr std::size_t BlockWords = 16;
    struct Page {
        std::array<std::uint32_t, PageWords> words;
        WordMask valid;
        WordMask raw;
        WordMask read;
        WordMask recent;
        WordMask kept;
        bool wordwise = false;
        bool lazy = false;
        std::uint64_t backing = 0;
    };

    struct Supplied {
        std::shared_ptr<const ShaderRecompiler::SrtGuestWords> words;
        std::uint64_t begin = 0;
        std::uint64_t end = 0;
        bool recent = true;
    };

    static bool read(void* context, std::uint64_t address, std::uint32_t* value);
    static bool readReplay(void* context, std::uint64_t address, std::uint32_t* values, std::size_t count, std::size_t descriptorBytes);
    static bool readWords(void* context, std::uint64_t address, std::uint32_t* values, std::uint64_t count);
    static bool accessible(void* context, std::uint64_t address, std::uint64_t bytes);
    static bool pending(void* context, std::uint64_t address, std::uint64_t bytes);
    static ShaderRecompiler::SrtWriteStamp stampWrites(void* context, std::uint64_t address, std::uint64_t bytes);
    static bool unchangedSince(void* context, std::uint64_t address, std::uint64_t bytes, const ShaderRecompiler::SrtWriteStamp& stamp);
    static bool supplyWords(void* context, const std::shared_ptr<const ShaderRecompiler::SrtGuestWords>& words);
    bool invalidateRawPages();
    bool pagesCurrent();
    static bool snapshotCurrent(void* context, std::span<const ShaderRecompiler::RegisteredImageView> views);
    bool invalidateChangedRawPages();
    Page& page(std::uint64_t base);
    void preparePage(Page& page, std::uint64_t base);
    static void readLazyBlocks(Page& page, std::uint64_t base, std::size_t index, std::size_t count);
    [[nodiscard]] std::size_t pageAtOrAfter(std::uint64_t base) const;
    Page& addPage(std::size_t position, std::uint64_t base);
    [[nodiscard]] bool overlapsInitial(std::uint64_t begin, std::uint64_t end) const;
    bool place(std::uint64_t address, const std::uint32_t* values, std::uint64_t count, bool overwrite, bool recent);
    void spill(std::size_t index);
    void spillTouching(std::uint64_t begin, std::uint64_t end);
    void collect(bool recentOnly, std::vector<ShaderRecompiler::MemoryRegion>& result) const;

    // Regions given at construction (the registered shader's code and header), referenced as given:
    // the caller keeps them alive for as long as the capture is used.
    std::vector<std::pair<std::uint64_t, std::span<const std::byte>>> initial;
    std::vector<std::pair<std::uint64_t, Page*>> pages;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> keptRanges;
    std::uint64_t lastBase = ~std::uint64_t{0};
    Page* lastPage = nullptr;
    std::vector<Supplied> supplied;
    std::vector<std::shared_ptr<const ShaderRecompiler::SrtGuestWords>> spilled;
    PendingWriteQuery pendingWrite = nullptr;
    PendingWriteObserver observe = nullptr;
    HookWaitCounter hookWaits = nullptr;
    PendingWriteQuery pendingSpan = nullptr;
    bool spanQuery = false;
    std::size_t descriptorSpanBytes = 0;
    std::uint64_t rawInvalidations = 0;
    std::uint32_t forceSync = 0;
    std::uint64_t branchReadsRefused = 0;
    bool waitBranches = false;
};

// The positions, among a dispatch-cache variant's stored words, of the pure flat-SRT leaves a
// capture read (ShaderRecompiler::SrtReadTrace), for a hit that differs only there. `runs` are the
// variant's [begin, end) byte ranges in address order and `words` their dwords in that order;
// `leaves` are (flat offset, address) and `otherReads` the sorted addresses of every other read.
// A leaf is skipped when its address is among the other reads (a walk read aliases the dword,
// counted `aliased`), is not dword-aligned or lies in no run (counted `unmapped`), or its stored
// word differs from the flattened SRT's at that offset (counted `mismatched`). `positions`
// (sorted, may repeat) and `slots` (the flat offset of each) are parallel.
struct DataWordPositionCounts {
    std::uint64_t unmapped = 0;
    std::uint64_t mismatched = 0;
    std::uint64_t aliased = 0;
};
DataWordPositionCounts DataWordPositions(std::span<const std::pair<std::uint64_t, std::uint64_t>> runs, std::span<const std::pair<std::uint32_t, std::uint64_t>> leaves, std::span<const std::uint64_t> otherReads, std::span<const std::uint32_t> words, std::span<const std::uint32_t> flattenedSrt, std::vector<std::uint32_t>& positions, std::vector<std::uint32_t>& slots);

struct SharedWords {
    std::size_t first = 0;
    std::size_t count = 0;
    std::size_t offset = 0;
    std::weak_ptr<const ShaderRecompiler::SrtGuestWords> block;
    std::size_t region = 0;
    std::size_t regions = 0;
};
void AppendSharedWords(std::vector<SharedWords>& shared, std::size_t region, std::size_t first, std::span<const std::byte> bytes, std::span<const std::shared_ptr<const ShaderRecompiler::SrtGuestWords>> blocks);
bool SameCapturedWords(std::span<const std::uint32_t> left, std::span<const SharedWords> leftShared, std::span<const std::uint32_t> right, std::span<const SharedWords> rightShared, std::size_t* compared = nullptr);
struct VouchedRegions {
    std::size_t begin = 0;
    std::size_t end = 0;
    std::size_t words = 0;
    std::uint64_t low = 0;
    std::uint64_t high = 0;
};
std::size_t VouchSharedRegions(std::span<const SharedWords> shared, std::size_t regions, ShaderMemory::PendingWriteQuery pending, std::vector<VouchedRegions>& vouched, std::span<const std::shared_ptr<const ShaderRecompiler::SrtGuestWords>> restampable = {}, bool (*restamp)(const ShaderRecompiler::SrtGuestWords&, ShaderMemory::PendingWriteQuery) = nullptr);

}

#endif
