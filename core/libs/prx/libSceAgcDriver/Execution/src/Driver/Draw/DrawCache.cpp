#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawCache.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineInputs.hpp"
#include <algorithm>
#include <bit>
#include <cassert>
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/DeferredLabels.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Memory/WriteEvidence.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include <cstdlib>
#include <mutex>
#include <new>

namespace AgcDriver::DriverDetail {

bool DrawRecipeRecord::Matches(const std::vector<std::shared_ptr<DispatchVariant>>& variants) const {
    if (stages.size() != variants.size()) return false;
    for (std::size_t i = 0; i < stages.size(); ++i) {
        if (stages[i].owner_before(variants[i]) || variants[i].owner_before(stages[i])) return false;
    }
    return true;
}

bool DrawRecipeRecord::Expired() const {
    return std::any_of(stages.begin(), stages.end(), [](const std::weak_ptr<const DispatchVariant>& stage) { return stage.expired(); });
}

bool Driver::drawEntries() {
    static const bool entries = std::getenv("APS5_NO_DRAW_SRT_ENTRIES") == nullptr && !stampValidate();
    return entries;
}

bool Driver::drawDataHits() {
    static const bool hits = std::getenv("APS5_NO_DRAW_DATA_HITS") == nullptr;
    return hits;
}

bool Driver::drawStageDataHits() {
    static const bool hits = std::getenv("APS5_NO_DRAW_STAGE_DATA_HITS") == nullptr && !stampValidate();
    return hits;
}

bool Driver::verifyDrawDataHits() {
    static const bool verify = std::getenv("APS5_VERIFY_DRAW_DATA_HITS") != nullptr;
    return verify;
}

bool Driver::verifyDrawEntries() {
    static const bool verify = std::getenv("APS5_VERIFY_DRAW_ENTRIES") != nullptr;
    return verify;
}

bool Driver::registerKeyEnabled() {
    static const bool registerKey = std::getenv("APS5_NO_DRAW_KEY") == nullptr;
    return registerKey;
}

bool Driver::verifyDrawRecipe() {
    static const bool verify = std::getenv("APS5_VERIFY_DRAW_RECIPE") != nullptr;
    return verify;
}

std::size_t Driver::DrawCacheEntries() {
    static const std::size_t entries = [] {
        const char* text = std::getenv("APS5_DRAW_CACHE_ENTRIES");
        const auto parsed = text != nullptr ? std::strtoull(text, nullptr, 10) : 0ull;
        return parsed != 0 ? static_cast<std::size_t>(parsed) : std::size_t{262144};
    }();
    return entries;
}

std::size_t Driver::DrawKeySightingKeys() {
    return std::min<std::size_t>(DrawCacheEntries(), 65536) * DrawKeySightings::Ways;
}

std::uint64_t Driver::DrawCacheBytes() {
    static const std::uint64_t bytes = [] {
        const char* text = std::getenv("APS5_DRAW_CACHE_BYTES");
        const auto parsed = text != nullptr ? std::strtoull(text, nullptr, 10) : 0ull;
        return parsed != 0 ? static_cast<std::uint64_t>(parsed) : std::uint64_t{256} << 20u;
    }();
    return bytes;
}

bool Driver::DrawCacheSharedPages() {
    static const bool shared = std::getenv("APS5_NO_DRAW_CACHE_SHARED_PAGES") == nullptr;
    return shared;
}

CapturedChunkFootprint Driver::DrawCacheChunks() {
    std::lock_guard lock(drawCacheMutex);
    return drawCacheChunks.Footprint();
}

bool Driver::drawCacheIndirect() {
    static const bool indirect = std::getenv("APS5_DRAW_CACHE_INDIRECT") != nullptr;
    return indirect;
}

std::uint64_t Driver::DrawCacheEntryLimit(std::uint64_t budget, const char* configured) {
    if (configured != nullptr && *configured != '\0') return std::strtoull(configured, nullptr, 10);
    static_cast<void>(budget);
    return 0;
}

std::uint64_t Driver::DrawCacheEntryBytes() {
    static const std::uint64_t bytes = DrawCacheEntryLimit(DrawCacheBytes(), std::getenv("APS5_DRAW_CACHE_ENTRY_BYTES"));
    return bytes;
}

bool Driver::drawCachePushWord() {
    static const bool pushWord = std::getenv("APS5_DRAW_CACHE_PUSH_WORD") != nullptr;
    return pushWord;
}

bool Driver::verifyDrawPushWord() {
    static const bool verify = std::getenv("APS5_VERIFY_DRAW_PUSH_WORD") != nullptr;
    return verify;
}

static std::uint64_t drawRecipeBytes(const DrawEntry& entry) {
    const auto held = [](const auto& values) { return static_cast<std::uint64_t>(values.capacity()) * sizeof(values[0]); };
    std::uint64_t bytes = 0;
    if (const auto recipes = entry.recipes.load()) {
        bytes += sizeof(*recipes) + held(*recipes);
        for (const auto& record : *recipes) {
            bytes += held(record.stages);
            if (record.recipe) {
                const auto& recipe = *record.recipe;
                bytes += sizeof(recipe) + held(recipe.key) + held(recipe.targets) + held(recipe.multisampleAttachments) + held(recipe.targetViews);
                bytes += held(recipe.vertexInput.bindings) + held(recipe.vertexInput.attributes) + held(recipe.vertexInput.zeroLayoutLocations);
                if (recipe.masked) {
                    bytes += held(recipe.masked->colors) + held(recipe.masked->blends) + held(recipe.masked->extraViewports) + held(recipe.masked->viewportScissors);
                }
            }
        }
    }
    return bytes;
}

void Driver::chargeDrawEntry(DrawEntry& entry) {
    dischargeDrawEntry(entry);
    entry.chargedRecipeBytes = drawRecipeBytes(entry);
    drawCacheVariantBytes += *entry.chargedRecipeBytes;
}

void Driver::dischargeDrawEntry(DrawEntry& entry) {
    const auto bytes = entry.chargedRecipeBytes.value_or(0);
    assert(drawCacheVariantBytes >= bytes);
    drawCacheVariantBytes -= bytes;
    entry.chargedRecipeBytes.reset();
}

void Driver::replaceDrawEntry(std::shared_ptr<DrawEntry>& entry, std::shared_ptr<DrawEntry> replacement) {
    dischargeDrawEntry(*entry);
    chargeDrawEntry(*replacement);
    entry = std::move(replacement);
}

void Driver::promoteDrawEntry(std::shared_ptr<DrawEntry>& entry, std::span<const std::size_t> ranks, std::span<const std::shared_ptr<DispatchVariant>> matched) {
    auto promoted = std::make_shared<DrawEntry>();
    promoted->decode = entry->decode;
    promoted->stages = entry->stages;
    promoted->shape = entry->shape;
    promoted->recipes.store(entry->recipes.load());
    for (std::size_t i = 0; i < ranks.size(); ++i) {
        if (ranks[i] == 0) continue;
        auto& variants = promoted->stages[i];
        variants.erase(variants.begin() + static_cast<std::ptrdiff_t>(ranks[i]));
        variants.insert(variants.begin(), matched[i]);
    }
    promoted->touched = entry->touched;
    promoted->order = entry->order;
    replaceDrawEntry(entry, std::move(promoted));
}

void Driver::accountDrawVariant(const DispatchVariant& variant, bool added) {
    auto bytes = variantBytes(variant) + drawCacheChunks.Account(variant, added);
    if (const auto* result = variant.compiled.get(); result != nullptr) {
        if (added) {
            if (drawCacheResultReferences[result]++ == 0) bytes += ShaderRecompiler::MetadataBytes(*result) + Graphics::GraphicsPipelineStageInputBytes(*result);
        } else {
            const auto found = drawCacheResultReferences.find(result);
            assert(found != drawCacheResultReferences.end());
            if (--found->second == 0) {
                bytes += ShaderRecompiler::MetadataBytes(*result) + Graphics::GraphicsPipelineStageInputBytes(*result);
                drawCacheResultReferences.erase(found);
            }
        }
    }
    if (added) {
        ++drawCacheVariants;
        drawCacheVariantBytes += bytes;
    } else {
        --drawCacheVariants;
        drawCacheVariantBytes -= bytes;
    }
}

DrawKeySightings::DrawKeySightings(std::size_t keyCount) {
    Graphics::Require(keyCount >= Ways, "draw key sightings need at least one bucket");
    const auto buckets = std::bit_ceil(keyCount / Ways);
    keys.assign(buckets * Ways, 0);
    filled.assign(buckets, 0);
    next.assign(buckets, 0);
    bucketMask = buckets - 1;
}

bool DrawKeySightings::SeenBefore(std::uint64_t key) {
    auto mixed = key;
    mixed = (mixed ^ (mixed >> 30u)) * 0xbf58476d1ce4e5b9ull;
    mixed = (mixed ^ (mixed >> 27u)) * 0x94d049bb133111ebull;
    mixed ^= mixed >> 31u;
    const auto bucket = static_cast<std::size_t>(mixed) & bucketMask;
    auto* ways = keys.data() + bucket * Ways;
    if (std::find(ways, ways + filled[bucket], key) != ways + filled[bucket]) return true;
    ways[next[bucket]] = key;
    next[bucket] = static_cast<std::uint8_t>((next[bucket] + 1u) % Ways);
    if (filled[bucket] < Ways) ++filled[bucket];
    return false;
}

std::atomic<std::uint64_t>& Driver::drawCacheUseful() {
    static std::atomic<std::uint64_t> useful{0};
    return useful;
}

namespace {

struct EntryBackoff {
    static constexpr std::uint64_t Window = 4096;
    static constexpr std::uint64_t ProbeEvery = 16;
    static constexpr std::uint64_t UsefulShare = 32;
    std::uint64_t draws = 0;
    std::uint64_t windowStart = 0;
    std::uint64_t probes = 0;
    std::uint64_t usefulAtWindow = 0;
    bool backingOff = false;

    bool use(std::uint64_t useful) {
        ++draws;
        if (draws - windowStart >= Window) {
            const auto measured = backingOff ? probes : draws - windowStart;
            backingOff = (useful - usefulAtWindow) * UsefulShare < measured;
            usefulAtWindow = useful;
            windowStart = draws;
            probes = 0;
        }
        if (backingOff && draws % ProbeEvery != 0) return false;
        ++probes;
        return true;
    }
};

}

bool Driver::drawEntriesThisDraw() {
    static std::mutex mutex;
    static EntryBackoff backoff;
    std::lock_guard lock(mutex);
    return backoff.use(drawCacheUseful().load(std::memory_order_relaxed));
}

bool Driver::admitDrawKey(std::uint64_t key, std::uint64_t shape) {
    std::lock_guard cacheLock(drawCacheMutex);
    if (drawCache.contains(key)) return true;
    if (!drawKeySightings) drawKeySightings.emplace(DrawKeySightingKeys());
    bool seen = drawKeySightings->SeenBefore(key);
    const auto pendingOf = drawRelocationsPending.find(key);
    if (pendingOf != drawRelocationsPending.end() && pendingOf->second.identity != 0) {
        const auto& pending = pendingOf->second;
        if (pending.alias != 0) {
            const auto trial = drawRelocationTrials.find(pending.identity);
            if (drawKeySightings->SeenBefore(pending.alias ^ 0x9e3779b97f4a7c15ull) && trial != drawRelocationTrials.end()) {
                auto& state = trial->second;
                if (state.productive || state.hits != 0 || state.admissions < DrawRelocationTrial::ProbationAdmissions) {
                    if (!state.productive && state.hits == 0) ++state.admissions;
                    seen = true;
                }
            }
        } else if (!drawRelocations.contains(pending.identity)) {
            if (drawKeySightings->SeenBefore(pending.identity ^ 0xc2b2ae3d27d4eb4full)) seen = true;
        }
    }
    if (seen || shape == 0 || drawShapes.contains(shape)) return seen;
    if (!drawShapeSightings) drawShapeSightings.emplace(DrawKeySightingKeys());
    return drawShapeSightings->SeenBefore(shape);
}

std::uint64_t Driver::decodeBytes(const DrawDecode& decode) {
    const auto held = [](const auto& values) { return static_cast<std::uint64_t>(values.capacity() * sizeof(values[0])); };
    std::uint64_t bytes = sizeof(DrawDecode) + held(decode.programs) + held(decode.roles);
    for (const auto& program : decode.programs) bytes += held(program.userData);
    bytes += held(decode.state.colors) + held(decode.state.blends) + held(decode.state.extraViewports) + held(decode.state.viewportScissors);
    bytes += held(decode.pixel.targetMerges);
    return bytes;
}

std::uint64_t Driver::DecodeBytesForTest(const DrawDecode& decode) {
    return decodeBytes(decode);
}

void Driver::acquireDecode(const std::shared_ptr<const DrawDecode>& decode) {
    if (decode == nullptr) return;
    if (drawCacheDecodeReferences[decode.get()]++ == 0) drawCacheVariantBytes += decodeBytes(*decode);
}

void Driver::releaseDecode(const std::shared_ptr<const DrawDecode>& decode) {
    if (decode == nullptr) return;
    const auto found = drawCacheDecodeReferences.find(decode.get());
    if (found == drawCacheDecodeReferences.end()) return;
    if (--found->second == 0) {
        drawCacheVariantBytes -= decodeBytes(*decode);
        drawCacheDecodeReferences.erase(found);
    }
}

bool Driver::insertDrawEntry(std::uint64_t key, std::vector<std::shared_ptr<DispatchVariant>>& fresh, std::shared_ptr<const DrawDecode> decode, std::uint64_t shape, bool replaceShape) {
    std::lock_guard cacheLock(drawCacheMutex);
    if (const auto limit = DrawCacheEntryBytes(); limit != 0) {
        std::uint64_t bytes = 0;
        for (const auto& variant : fresh) {
            if (variant != nullptr) bytes += variantBytes(*variant);
        }
        if (bytes > limit) {
            ++drawEntryCounters.oversized;
            drawEntryCounters.oversizedBytes += bytes;
            return false;
        }
    }
    struct CacheUpdate {
        Driver& driver;
        bool committed = false;
        ~CacheUpdate() {
            if (committed) return;
            for (auto& item : driver.drawCache) item.second->chargedRecipeBytes.reset();
            driver.drawCacheResultReferences.clear();
            driver.drawCacheDecodeReferences.clear();
            driver.drawCacheChunks.Clear();
            driver.drawCache.clear();
            driver.drawShapes.clear();
            driver.drawOrder.clear();
            driver.drawCacheVariants = 0;
            driver.drawCacheVariantBytes = 0;
        }
    } update{*this};
    auto& counters = drawEntryCounters;
    if (replaceShape && shape != 0) {
        ++counters.shapeUpdates;
        if (const auto shapeOf = drawShapes.find(shape); shapeOf != drawShapes.end() && shapeOf->second != key) {
            if (const auto previous = drawCache.find(shapeOf->second); previous != drawCache.end()) {
                for (const auto& variants : previous->second->stages) {
                    for (const auto& variant : variants) accountDrawVariant(*variant, false);
                }
                releaseDecode(previous->second->decode);
                drawOrder.erase(previous->second->order);
                dischargeDrawEntry(*previous->second);
                drawCache.erase(previous);
            }
            drawShapes.erase(shapeOf);
        }
    } else {
        ++counters.inserts;
    }
    const auto found = drawCache.find(key);
    auto replacement = std::make_shared<DrawEntry>();
    replacement->stages.resize(fresh.size());
    replacement->decode = std::move(decode);
    replacement->shape = shape;
    if (found != drawCache.end()) {
        if (found->second->stages.size() == fresh.size()) replacement->stages = found->second->stages;
        if (found->second->decode != nullptr) replacement->decode = found->second->decode;
        replacement->recipes.store(found->second->recipes.load());
    }
    for (std::size_t i = 0; i < fresh.size(); ++i) {
        if (fresh[i] == nullptr) continue;
        if (!fresh[i]->chunks.empty()) static_cast<void>(drawCacheChunks.Intern(*fresh[i]));
        auto& variants = replacement->stages[i];
        const auto present = std::find_if(variants.begin(), variants.end(), [&](const std::shared_ptr<DispatchVariant>& kept) { return kept->pushOffset == fresh[i]->pushOffset && kept->specializedSelectors == fresh[i]->specializedSelectors && kept->meshIndexDescriptor == fresh[i]->meshIndexDescriptor && kept->runs == fresh[i]->runs && SameVariantWords(*kept, *fresh[i]); });
        if (present != variants.end()) {
            ++counters.present;
            fresh[i] = *present;
            continue;
        }
        accountDrawVariant(*fresh[i], true);
        ++counters.variantsInserted;
        variants.insert(variants.begin(), fresh[i]);
        while (variants.size() > dispatchVariants()) {
            accountDrawVariant(*variants.back(), false);
            variants.pop_back();
            ++counters.variantsEvicted;
        }
    }
    replacement->touched = drawCacheHits;
    if (replacement->decode != nullptr && shape != 0) drawShapes[shape] = key;
    {
        const std::shared_ptr<const DrawDecode> oldDecode = found != drawCache.end() ? found->second->decode : nullptr;
        if (oldDecode.get() != replacement->decode.get()) {
            acquireDecode(replacement->decode);
            releaseDecode(oldDecode);
        }
    }
    if (found == drawCache.end()) {
        drawOrder.push_front(key);
        replacement->order = drawOrder.begin();
        chargeDrawEntry(*replacement);
        drawCache.emplace(key, std::move(replacement));
    } else {
        if (found->second->stages.size() != replacement->stages.size()) {
            for (const auto& variants : found->second->stages) {
                for (const auto& variant : variants) accountDrawVariant(*variant, false);
            }
        }
        replacement->order = found->second->order;
        drawOrder.splice(drawOrder.begin(), drawOrder, replacement->order);
        replaceDrawEntry(found->second, std::move(replacement));
    }
    learnPendingRelocation(key);
    trimDrawCache();
    update.committed = true;
    return true;
}

void Driver::trimDrawCache() {
    while (drawCache.size() > DrawCacheEntries() || (drawCache.size() > 1 && drawCacheVariantBytes > DrawCacheBytes())) {
        const bool overBytes = drawCache.size() <= DrawCacheEntries();
        const auto last = drawCache.find(drawOrder.back());
        if (traceDrawCache()) {
            try {
                traceInsert(traceKeysEvicted, last->first);
            } catch (const std::bad_alloc&) {
            }
        }
        eraseDrawEntry(last->first, last->second);
        ++drawCacheEvictions;
        ++drawEntryCounters.evictions;
        if (overBytes) {
            ++drawCacheByteEvictions;
            ++drawEntryCounters.byteEvictions;
        }
    }
}

void Driver::eraseDrawEntry(std::uint64_t key, const std::shared_ptr<DrawEntry>& expected) {
    const auto found = drawCache.find(key);
    if (found == drawCache.end() || found->second != expected) return;
    for (const auto& variants : found->second->stages) {
        for (const auto& variant : variants) accountDrawVariant(*variant, false);
    }
    if (const auto shapeOf = drawShapes.find(found->second->shape); shapeOf != drawShapes.end() && shapeOf->second == key) drawShapes.erase(shapeOf);
    releaseDecode(found->second->decode);
    drawOrder.erase(found->second->order);
    dischargeDrawEntry(*found->second);
    drawCache.erase(found);
}

bool DecodeProgramsCurrent(const DrawDecode& decode, const ShaderRegistry&) {
    return std::all_of(decode.programs.begin(), decode.programs.end(), [&](const DrawProgram& program) {
        if (!program.snapshot->header.empty()) return true;
        return ReadRawShader(program.snapshot->codeAddress + program.codeOffset * sizeof(std::uint32_t), program.snapshot) == program.snapshot &&
            (program.tailContinuation == nullptr || ReadRawShader(program.tailContinuation->codeAddress, program.tailContinuation) == program.tailContinuation);
    });
}

std::shared_ptr<const DrawRecipe> Driver::findDrawRecipe(std::uint64_t key, const std::vector<std::shared_ptr<DispatchVariant>>& stages, const std::shared_ptr<DrawEntry>& donor) {
    std::shared_ptr<const std::vector<DrawRecipeRecord>> records;
    if (donor != nullptr) {
        records = donor->recipes.load();
    } else {
        std::lock_guard cacheLock(drawCacheMutex);
        const auto found = drawCache.find(key);
        if (found == drawCache.end()) return nullptr;
        records = found->second->recipes.load();
    }
    if (records == nullptr) return nullptr;
    for (const auto& record : *records) {
        if (record.Matches(stages)) return record.recipe;
    }
    return nullptr;
}

void Driver::attachDrawRecipe(std::uint64_t key, const std::vector<std::shared_ptr<DispatchVariant>>& stages, std::shared_ptr<const DrawRecipe> recipe, const std::shared_ptr<DrawEntry>& donor) {
    std::shared_ptr<DrawEntry> entry = donor;
    if (entry == nullptr) {
        std::lock_guard cacheLock(drawCacheMutex);
        const auto found = drawCache.find(key);
        if (found == drawCache.end()) return;
        entry = found->second;
    }
    const DrawRecipeRecord attached{std::vector<std::weak_ptr<const DispatchVariant>>(stages.begin(), stages.end()), std::move(recipe)};
    auto old = entry->recipes.load();
    for (;;) {
        auto next = std::make_shared<std::vector<DrawRecipeRecord>>();
        next->push_back(attached);
        if (old != nullptr) {
            for (const auto& record : *old) {
                if (record.Matches(stages) || record.Expired() || next->size() >= dispatchVariants()) continue;
                next->push_back(record);
            }
        }
        const std::shared_ptr<const std::vector<DrawRecipeRecord>> records = std::move(next);
        std::lock_guard cacheLock(drawCacheMutex);
        if (!entry->recipes.compare_exchange_strong(old, records)) continue;
        if (entry->chargedRecipeBytes) {
            chargeDrawEntry(*entry);
            trimDrawCache();
        }
        break;
    }
    VulkanDevice::NoteRecipe(VulkanDevice::RecipeEvent::Attach, VulkanDevice::RecipeKind::Draw);
}

}
