#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_DISPATCHCACHE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_DISPATCHCACHE_HPP

#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Execution/include/Recipe.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "IntermediateRepresentation/IrMetadata/ResourcePlan.hpp"
#include "UserDataUse.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <list>
#include <map>
#include <memory>
#include <set>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>
#include "prx/libc/include/general/AtomicSharedPtr.hpp"

namespace AgcDriver::DriverDetail {

inline bool CaptureRegisteredViewsCurrent(std::span<const ShaderRecompiler::RegisteredImageView> views) {
    if (views.empty()) return true;
    std::vector<std::uintptr_t> addresses;
    addresses.reserve(views.size());
    for (const auto& view : views) addresses.push_back(static_cast<std::uintptr_t>(view.address));
    std::vector<std::shared_ptr<const GuestAllocations::Range>> ranges(views.size());
    GuestAllocations::GuestAllocationsLookupEach_nid_postfix(addresses.data(), addresses.size(), ranges.data());
    for (std::size_t index = 0; index < views.size(); ++index) {
        const auto& view = views[index];
        const auto& range = ranges[index];
        if (view.hasRange != (range != nullptr)) return false;
        if (range != nullptr && (range->address != view.rangeAddress || range->bytes != view.rangeBytes || range->allocationAddress != view.allocationAddress || range->allocationBytes != view.allocationBytes || range->backingSerial != view.backingSerial || range->readable != view.readable || range->writable != view.writable || range->gpu != view.gpu)) return false;
    }
    return true;
}

inline constexpr std::size_t MaxDispatchVariants = 8;

struct CapturedChunk {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> runs;
    std::vector<std::uint32_t> words;
    std::uint64_t hash = 0;
};

std::uint64_t CapturedChunkBytes(const CapturedChunk& chunk);
bool SameCapturedChunk(const CapturedChunk& left, const CapturedChunk& right);
std::vector<std::shared_ptr<const CapturedChunk>> ChunkCapturedRuns(std::span<const std::pair<std::uint64_t, std::uint64_t>> runs, std::span<const std::uint32_t> words);

struct DispatchVariant {

    std::vector<std::pair<std::uint64_t, std::uint64_t>> runs;
    std::vector<std::uint32_t> words;
    std::vector<SharedWords> shared;
    std::uint64_t forgetSerial = 0;
    std::shared_ptr<const ShaderRecompiler::RecompileResult> compiled;
    std::shared_ptr<const std::vector<ShaderRecompiler::RegisteredImageView>> registeredViews;
    std::array<std::uint32_t, 4> meshIndexDescriptor{};

    std::shared_ptr<const ShaderSnapshot> shader;
    std::shared_ptr<const PreparedShaderState::UserDataLink> linking;

    AtomicSharedPtr<const Recipe> recipe;

    static constexpr std::uint32_t NoFlatBinding = std::numeric_limits<std::uint32_t>::max();
    std::vector<std::uint32_t> dataPositions;
    std::vector<std::uint32_t> dataSlots;
    std::uint32_t flatBinding = NoFlatBinding;

    struct BufferWordPatch {
        std::uint32_t binding;
        std::uint32_t word;
        std::uint32_t expected;
        bool high;
    };
    std::uint32_t pushOffset = 0;
    std::shared_ptr<const ShaderRecompiler::SourceHandle> prepared;
    std::vector<std::vector<BufferWordPatch>> bufferWordBuffers;
    bool specializedSelectors = false;
    std::vector<std::int8_t> runBases;
    std::uint64_t relocatableWords = 0;
    std::uint64_t userWordsWalked = 0;
    std::uint64_t valueWords = 0;
    std::uint64_t valueHalfWords = 0;
    std::uint64_t forwardedWords = 0;
    std::vector<std::array<std::uint32_t, 3>> valueSlots;
    std::vector<std::array<std::uint32_t, 3>> descriptorPatches;
    std::uint64_t calleeWords = 0;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> calleeReads;
    std::uint64_t decodePointerWords = 0;
    std::shared_ptr<DispatchVariant> donor;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> shaderDataPatches;
    std::uint64_t userDataMask = ~std::uint64_t{0};
    std::vector<std::byte> patchedPushConstants;
    bool dataPatched = false;
    std::shared_ptr<const ShaderRecompiler::ShaderVertexStageInfo> vertexInfo;

    std::shared_ptr<ShaderMemory> memory;
    std::vector<ShaderRecompiler::MemoryRegion> captured;
    std::vector<std::pair<std::uint64_t, std::size_t>> spans;
    std::atomic<std::uint64_t> generation{0};
    std::vector<std::shared_ptr<const CapturedChunk>> chunks;
    bool chunksUnpublished = false;

    bool PatchesPending() const { return !shaderDataPatches.empty() || !descriptorPatches.empty(); }
};

std::size_t CapturedWordCount(const DispatchVariant& variant);
std::vector<std::uint32_t> CapturedWords(const DispatchVariant& variant);
void ShareCapturedWords(DispatchVariant& variant);
bool SameVariantWords(const DispatchVariant& left, const DispatchVariant& right);

struct CapturedChunkFootprint {
    std::uint64_t chunks = 0;
    std::uint64_t bytes = 0;
    std::uint64_t references = 0;
    std::uint64_t referencedBytes = 0;
};

class CapturedChunkTable {
public:
    std::uint64_t Intern(DispatchVariant& variant) const;
    std::uint64_t Account(const DispatchVariant& variant, bool added);
    void Clear();
    const CapturedChunkFootprint& Footprint() const { return footprint; }

private:
    struct Reference {
        std::shared_ptr<const CapturedChunk> chunk;
        std::uint64_t references = 0;
    };
    std::unordered_map<std::uint64_t, std::vector<Reference>> held;
    CapturedChunkFootprint footprint;
};

void TagDrawBufferBases_nid_no_patch(DispatchVariant& variant, std::span<const ShaderRecompiler::BufferBaseWord> bufferBaseWords, bool enabled);

struct DispatchEntry {
    std::vector<std::shared_ptr<DispatchVariant>> variants;

    std::uint64_t touched = 0;

    std::list<std::uint64_t>::iterator order;
};

inline bool UsesPatchedPushConstants(bool drawHit, bool stageReused, bool dataCandidate, const DispatchVariant& variant) {
    return (drawHit || stageReused || dataCandidate) && !variant.patchedPushConstants.empty();
}

inline bool ValueWordChangeAllowed(std::uint64_t valueHalfWords, std::uint32_t index, std::uint32_t from, std::uint32_t to) {
    return ((valueHalfWords >> index) & 1u) == 0u || ((from ^ to) & 0xffff0000u) == 0u;
}

inline std::uint32_t PatchedValueWord(std::uint64_t valueHalfWords, std::uint32_t index, std::uint32_t from, std::uint32_t to) {
    return ((valueHalfWords >> index) & 1u) != 0u ? ((from & 0xffff0000u) | (to & 0xffffu)) : to;
}

struct EntryCounters {
    std::uint64_t lookups = 0, absent = 0, equal = 0, differing = 0, queuedStores = 0, inaccessible = 0, queuedLabel = 0, flushingImage = 0, publishMoved = 0, pendingMoved = 0, forgetMoved = 0, imagesFlushed = 0, runsSynced = 0, forgetSinceInsert = 0, replaced = 0, inserts = 0, unstable = 0, touches = 0;

    std::uint64_t runsValidated = 0, runsInserted = 0, retriesEqual = 0, retriesMoved = 0;
    double validateUs = 0;

    std::uint64_t differingClassified = 0, differingAddress = 0, differingData = 0, differingWalk = 0, differingMixed = 0, differingRunsChanged = 0, differingMatchedPrior = 0, differingWords = 0;
    std::array<std::uint64_t, 4> differingWordBuckets{};

    std::array<std::uint64_t, MaxDispatchVariants> variantHitsByRank{};
    std::uint64_t variantsCompared = 0, variantsInserted = 0, variantsEvicted = 0;

    std::uint64_t dataHits = 0, dataWordsRefreshed = 0, dataVerified = 0, dataInserts = 0, dataPositionsInserted = 0, dataLeavesUnmapped = 0, dataLeavesMismatched = 0, dataLeavesAliased = 0;
    std::array<std::uint64_t, MaxDispatchVariants> dataHitsByRank{};
    std::set<std::size_t> differingPositions;
    std::size_t differingFirstPosition = std::numeric_limits<std::size_t>::max(), differingLastPosition = 0;
    std::map<std::uint64_t, std::uint64_t> differingByProgram;
    std::chrono::steady_clock::time_point lastReport = std::chrono::steady_clock::now();
};

struct DataMask {
    std::span<const std::uint32_t> positions;
    std::vector<std::pair<std::uint32_t, std::uint32_t>>* live;
};

enum class EntryOutcome { Equal, EqualData, Differing, QueuedStores, Inaccessible, QueuedLabel, FlushingImage, PublishMoved, PendingMoved, ForgetMoved, Count };

bool CacheableResult(const ShaderRecompiler::RecompileResult& compiled);

}

#endif
