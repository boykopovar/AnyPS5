#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "Optimization/ResourceProgram.hpp"
#include <cstdlib>

namespace AgcDriver::DriverDetail {

void Driver::lookupDispatch(std::uint64_t address, const Submission& submission, std::uint64_t key, bool noDispatchCache, bool traceCache, bool profile, std::span<const ShaderRecompiler::MemoryRegion> memory, DispatchPhaseTiming& phaseTiming, std::array<double, DriverPhaseCount>& phaseMs, std::shared_ptr<const ShaderRecompiler::RecompileResult>& compiledResult, std::shared_ptr<DispatchVariant>& keepVariant, std::vector<ShaderRecompiler::MemoryRegion>& captured, std::vector<std::uint32_t>& liveWords, bool& dataHit, bool& cached, bool& validated, std::shared_ptr<DispatchEntry>& missedEntry, bool& missedDiffering, std::uint64_t shapeKey, std::span<const std::uint32_t> userData) {
    if (!noDispatchCache) {

        static const bool validateUnlocked = std::getenv("APS5_NO_UNLOCKED_VALIDATE") == nullptr;
        std::unique_lock cacheLock(dispatchCacheMutex);
        ++entryCounters.lookups;
        const auto found = dispatchCache.find(key);
        std::shared_ptr<DispatchEntry> entry = found != dispatchCache.end() ? found->second : nullptr;
        std::shared_ptr<DispatchEntry> shapeEntry;
        if (entry == nullptr) {
            ++entryCounters.absent;
            if (shapeKey != 0 && !userData.empty() && !stampValidate() && drawRelocationEnabled()) {
                if (const auto byShape = dispatchByShape.find(shapeKey); byShape != dispatchByShape.end()) shapeEntry = byShape->second;
            }
        }
        if (validateUnlocked) cacheLock.unlock();
        phaseTiming.Phase(PhaseLookup);
        if (entry == nullptr && shapeEntry != nullptr) {
            std::uint64_t imagesFlushed = 0, runsSynced = 0;
            std::vector<ShaderRecompiler::MemoryRegion> regions;
            std::vector<std::pair<std::uint32_t, std::uint32_t>> liveData;
            const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::DispatchCache);
            std::optional<SampledReadScope> sampling;
            for (const auto& variant : shapeEntry->variants) {
                if (variant == nullptr || variant->compiled == nullptr || variant->linking != nullptr || variant->dispatchUserData.size() != userData.size()) continue;
                if (variant->registeredViews != nullptr && !CaptureRegisteredViewsCurrent(*variant->registeredViews)) continue;
                const auto& was = variant->dispatchUserData;
                bool canRelocate = true;
                for (std::size_t w = 0; w < userData.size(); ++w) {
                    if (userData[w] == was[w]) continue;
                    if (w >= 64u) {
                        canRelocate = false;
                        break;
                    }
                    if (((variant->userDataMask >> w) & 1u) == 0) continue;
                    const bool allowed = was[w] != 0 && userData[w] != 0 && ((((variant->relocatableWords >> w) & 1u) != 0 && ((was[w] ^ userData[w]) & 3u) == 0) || ((variant->valueWords >> w) & 1u) != 0);
                    if (!allowed) {
                        canRelocate = false;
                        break;
                    }
                }
                if (!canRelocate) continue;
                auto copy = std::make_shared<DispatchVariant>();
                copy->runs = variant->runs;
                copy->runBases = variant->runBases;
                copy->relocatableWords = variant->relocatableWords;
                copy->userWordsWalked = variant->userWordsWalked;
                copy->valueWords = variant->valueWords;
                copy->valueSlots = variant->valueSlots;
                copy->words = variant->words;
                copy->shared = variant->shared;
                copy->forgetSerial = variant->forgetSerial;
                copy->compiled = variant->compiled;
                copy->shader = variant->shader;
                copy->dataPositions = variant->dataPositions;
                copy->dataSlots = variant->dataSlots;
                copy->flatBinding = variant->flatBinding;
                copy->registeredViews = variant->registeredViews;
                copy->userDataMask = variant->userDataMask;
                copy->dispatchUserData.assign(userData.begin(), userData.end());
                const auto& forwarded = variant->compiled->shaderDataUserWords;
                for (std::uint32_t w = 0; w < userData.size() && w < 64u; ++w) {
                    if (userData[w] == was[w]) continue;
                    if (((variant->relocatableWords >> w) & 1u) != 0) {
                        const auto delta = (static_cast<std::uint64_t>(userData[w]) & ~std::uint64_t{3}) - (static_cast<std::uint64_t>(was[w]) & ~std::uint64_t{3});
                        for (std::size_t run = 0; run < copy->runs.size() && run < copy->runBases.size(); ++run) {
                            if (copy->runBases[run] != static_cast<std::int8_t>(w)) continue;
                            copy->runs[run].first += delta;
                            copy->runs[run].second += delta;
                        }
                    }
                    for (std::uint32_t slot = 0; slot < forwarded.size(); ++slot) {
                        if (forwarded[slot] == w) copy->shaderDataPatches.emplace_back(slot, userData[w]);
                    }
                    for (const auto& [index, binding, word] : variant->valueSlots) {
                        if (index == w) copy->descriptorPatches.push_back({binding, word, userData[w]});
                    }
                }
                regions.clear();
                appendEntryRegions(*copy, regions);
                liveData.clear();
                auto result = validateVariant(address, submission.queue, *copy, regions, imagesFlushed, runsSynced, sampling, &liveData);
                if (gateRetry() && (result == EntryOutcome::PublishMoved || result == EntryOutcome::PendingMoved)) result = validateVariant(address, submission.queue, *copy, regions, imagesFlushed, runsSynced, sampling, &liveData);
                if (result != EntryOutcome::Equal && result != EntryOutcome::EqualData) continue;
                applyShaderDataPatches(*copy);
                compiledResult = copy->compiled;
                if (result == EntryOutcome::EqualData) {
                    dataHit = true;
                    liveWords = copy->words;
                    for (const auto& [position, value] : liveData) liveWords[position] = value;
                    regions.clear();
                    appendEntryRegions(*copy, regions, &liveWords);
                    compiledResult = patchDataWords(*copy, liveWords);
                }
                captured.reserve(memory.size() + regions.size());
                captured.assign(memory.begin(), memory.end());
                captured.insert(captured.end(), regions.begin(), regions.end());
                keepVariant = std::move(copy);
                cached = true;
                validated = true;
                if (!cacheLock.owns_lock()) cacheLock.lock();
                ++dispatchCacheHits;
                ++entryCounters.equal;
                break;
            }
            phaseTiming.Phase(PhaseValidate);
        } else if (entry != nullptr) {
            validated = true;
            const auto& variants = entry->variants;

            std::shared_ptr<DispatchVariant> variant;
            std::size_t rank = 0;
            const auto generation = variants.front()->generation.load(std::memory_order_acquire);
            bool current = false;
            std::uint64_t restamped = 0;

            auto outcome = EntryOutcome::Differing;
            std::uint64_t imagesFlushed = 0, runsSynced = 0, retriesEqual = 0, retriesMoved = 0, compared = 0;
            std::vector<ShaderRecompiler::MemoryRegion> regions;

            std::vector<std::pair<std::uint32_t, std::uint32_t>> liveData;
            const auto waitedBeforeValidate = profile ? Graphics::Recorder::ThreadWaitedMs() : 0.0;
            if (!stampValidate() || variants.front()->linking != nullptr) {
                const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::DispatchCache);

                std::optional<SampledReadScope> sampling;

                for (std::size_t i = 0; i < variants.size(); ++i) {
                    if (variants[i]->registeredViews != nullptr && !CaptureRegisteredViewsCurrent(*variants[i]->registeredViews)) continue;
                    regions.clear();
                    appendEntryRegions(*variants[i], regions);
                    ++compared;
                    auto result = validateVariant(address, submission.queue, *variants[i], regions, imagesFlushed, runsSynced, sampling, &liveData);

                    if (gateRetry() && (result == EntryOutcome::PublishMoved || result == EntryOutcome::PendingMoved)) {
                        result = validateVariant(address, submission.queue, *variants[i], regions, imagesFlushed, runsSynced, sampling, &liveData);
                        ++(result == EntryOutcome::Equal || result == EntryOutcome::EqualData ? retriesEqual : retriesMoved);
                    }
                    if (i == 0) outcome = result;
                    if (result == EntryOutcome::Equal || result == EntryOutcome::EqualData) {
                        outcome = result;
                        variant = variants[i];
                        rank = i;
                        dataHit = result == EntryOutcome::EqualData;
                        break;
                    }
                }
                current = variant != nullptr;
            } else {
                variant = variants.front();
                current = variant->registeredViews == nullptr || CaptureRegisteredViewsCurrent(*variant->registeredViews);
                if (!current) variant.reset();
                if (variant != nullptr) {
                    compared = 1;
                    current = true;
                    for (const auto& [begin, bytes] : variant->spans) {
                        GuestMemory::CollectWrites(begin, bytes);
                        if (!GuestMemory::UnchangedSince(begin, bytes, generation)) {
                            current = false;
                            break;
                        }
                    }
                }
                if (!current && variant != nullptr) {

                    std::uint64_t collected = 0;
                    for (const auto& [begin, bytes] : variant->spans) collected = std::max(collected, GuestMemory::CollectWrites(begin, bytes));
                    bool same = collected != 0;
                    if (same) {
                        const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::DispatchCache);
                        PendingView pending;
                        pending.Load();
                        same = validateCaptured(address, submission.queue, variant->captured, *variant->compiled, false, pending);
                    }
                    if (same) {
                        restamped = collected;
                        current = true;
                    }
                }
                if (current) outcome = EntryOutcome::Equal;
            }
            phaseTiming.Phase(PhaseValidate);
            if (profile) {
                const auto waited = std::min(Graphics::Recorder::ThreadWaitedMs() - waitedBeforeValidate, phaseMs[PhaseValidate]);
                phaseMs[PhaseValidate] -= waited;
                phaseMs[PhaseValidateWait] += waited;
            }
            if (!cacheLock.owns_lock()) cacheLock.lock();

            const auto again = dispatchCache.find(key);
            const bool untouched = again != dispatchCache.end() && again->second == entry && variants.front()->generation.load(std::memory_order_acquire) == generation;
            auto& counters = entryCounters;
            counters.validateUs += phaseMs[PhaseValidate] * 1000;
            counters.imagesFlushed += imagesFlushed;
            counters.runsSynced += runsSynced;
            for (std::size_t i = 0; i < compared && i < variants.size(); ++i) counters.runsValidated += variants[i]->runs.size();
            counters.retriesEqual += retriesEqual;
            counters.retriesMoved += retriesMoved;
            counters.variantsCompared += compared;
            switch (outcome) {
                case EntryOutcome::Equal: ++counters.equal; break;
                case EntryOutcome::EqualData: ++counters.equal; break;
                case EntryOutcome::Differing: ++counters.differing; break;
                case EntryOutcome::QueuedStores: ++counters.queuedStores; break;
                case EntryOutcome::Inaccessible: ++counters.inaccessible; break;
                case EntryOutcome::QueuedLabel: ++counters.queuedLabel; break;
                case EntryOutcome::FlushingImage: ++counters.flushingImage; break;
                case EntryOutcome::PublishMoved: ++counters.publishMoved; break;
                case EntryOutcome::PendingMoved: ++counters.pendingMoved; break;
                case EntryOutcome::ForgetMoved: ++counters.forgetMoved; break;
            }
            if (current) {
                ++counters.variantHitsByRank[rank];
                compiledResult = variant->compiled;
                if (dataHit) {

                    liveWords = variant->words;
                    for (const auto& [position, value] : liveData) liveWords[position] = value;
                    regions.clear();
                    appendEntryRegions(*variant, regions, &liveWords);
                    compiledResult = patchDataWords(*variant, liveWords);
                    ++counters.dataHits;
                    counters.dataWordsRefreshed += liveData.size();
                    ++counters.dataHitsByRank[rank];
                }
                if (stampValidate() && variant->linking == nullptr) {
                    captured = variant->captured;
                } else {

                    captured.reserve(memory.size() + regions.size());
                    captured.assign(memory.begin(), memory.end());
                    captured.insert(captured.end(), regions.begin(), regions.end());
                    if (variant->forgetSerial != GuestMemory::ForgetSerial()) ++counters.forgetSinceInsert;
                }
                keepVariant = variant;
                cached = true;
                ++dispatchCacheHits;
                if (untouched) {
                    if (restamped != 0) variant->generation.store(restamped, std::memory_order_release);

                    if (rank != 0) {
                        auto rotated = std::make_shared<DispatchEntry>();
                        rotated->variants.reserve(variants.size());
                        rotated->variants.push_back(variant);
                        for (std::size_t i = 0; i < variants.size(); ++i) {
                            if (i != rank) rotated->variants.push_back(variants[i]);
                        }
                        rotated->touched = entry->touched;
                        rotated->order = entry->order;
                        again->second = std::move(rotated);
                    }

                    if (dispatchCacheHits - again->second->touched > dispatchCacheEntries() / 8) {
                        dispatchOrder.splice(dispatchOrder.begin(), dispatchOrder, again->second->order);
                        again->second->touched = dispatchCacheHits;
                        ++counters.touches;
                    }
                }
            } else {
                if (traceCache) std::fprintf(stderr, "[dispatch-cache] 0x%llx %s\n", static_cast<unsigned long long>(address), outcome == EntryOutcome::QueuedStores ? "queued stores over the captured memory" : "captured memory changed");

                missedEntry = entry;
                missedDiffering = outcome == EntryOutcome::Differing;
                if (!untouched) ++counters.replaced;
            }
            if (profile && std::chrono::steady_clock::now() - counters.lastReport > std::chrono::seconds(10)) {
                counters.lastReport = std::chrono::steady_clock::now();
                reportDispatchCache(counters);
            }
            phaseTiming.Phase(PhaseRelock);
        }
    }
}

}
