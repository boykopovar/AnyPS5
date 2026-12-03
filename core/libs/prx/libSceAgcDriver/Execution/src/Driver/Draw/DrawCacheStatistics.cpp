#include "prx/libSceAgcDriver/Execution/include/PerformanceTimer.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceOverlay.hpp"
#include <cstdlib>

namespace AgcDriver::DriverDetail {

bool Driver::traceDrawCache() {
    static const bool trace = std::getenv("APS5_TRACE_DRAW_CACHE") != nullptr;
    return trace;
}

void Driver::traceInsert(std::unordered_set<std::uint64_t>& set, std::uint64_t key) {
    if (set.size() >= (1u << 16u)) set.clear();
    set.insert(key);
}

void Driver::maybeReportDrawCache(bool profile) {
    auto& counters = drawEntryCounters;
    if (!profile && !traceDrawCache()) return;
    const auto now = PerformanceTimer::ProfileNow();
    if (now - counters.lastReport < std::chrono::seconds(10)) return;
    reportDrawCache(counters, profile);
    counters.lastReport = now;
}

void Driver::reportDrawCache(DrawEntryCounters& counters, bool profile) {
    const auto count = [](std::uint64_t value) { return static_cast<unsigned long long>(value); };
    const auto miss = [&](DrawMiss reason) { return count(counters.misses[static_cast<std::size_t>(reason)]); };
    std::string text;
    if (traceDrawCache()) {
        char line[1536];
        std::uint64_t misses = 0;
        for (const auto value : counters.misses) misses += value;
        std::snprintf(line, sizeof(line), "[draw-cache] 10 s: %llu lookups, %llu hits (%.1f%%), %llu stage misses, %llu without an entry, %llu data-only hits (stages: %llu reused, %llu compiled; %llu verified); no entry: new registers %llu, user words/pointers only %llu, evicted %llu, seen but never inserted %llu; stage misses: front differing %llu, fragment differing %llu, other differing %llu, recaptured over queued stores %llu, layout %llu, gate %llu, stage count %llu; differing captures: same runs %llu (%.1f words changed each), other runs %llu; %zu entries, %llu evicted (%llu over the byte budget)\n", count(counters.lookups), count(counters.hits), counters.lookups != 0 ? 100.0 * static_cast<double>(counters.hits) / static_cast<double>(counters.lookups) : 0.0, count(misses), count(counters.absent), count(counters.dataHits), count(counters.dataStagesReused), count(counters.dataStagesCompiled), count(counters.dataVerified), count(counters.absentNewRegisters), count(counters.absentUserWords), count(counters.absentEvicted), count(counters.absentNeverInserted), miss(DrawMiss::FrontDiffering), miss(DrawMiss::FragmentDiffering), miss(DrawMiss::OtherDiffering), miss(DrawMiss::QueuedStores), miss(DrawMiss::Layout), miss(DrawMiss::Gate), miss(DrawMiss::Stages), count(counters.differingSameRuns), counters.differingSameRuns != 0 ? static_cast<double>(counters.differingWords) / static_cast<double>(counters.differingSameRuns) : 0.0, count(counters.differingRunsChanged), drawCache.size(), count(counters.evictions), count(counters.byteEvictions));
        text += line;
        std::snprintf(line, sizeof(line), "[draw-cache] register-key miss component changes (10 s): stable registers %llu, user data %llu, auxiliary registers %llu, device %llu, first shader set %llu, unchanged components %llu\n", count(counters.registerKeyMissChanges[0]), count(counters.registerKeyMissChanges[1]), count(counters.registerKeyMissChanges[2]), count(counters.registerKeyMissChanges[3]), count(counters.registerKeyMissChanges[4]), count(counters.registerKeyMissChanges[5]));
        text += line;
    }
    if (traceDrawCache() && (counters.stageReplayHits != 0 ||
        std::ranges::any_of(counters.stageReplayMisses, [](auto value) { return value != 0; }))) {
        const auto fallback = [&](DrawReplayMiss reason) { return count(counters.stageReplayMisses[static_cast<std::size_t>(reason)]); };
        auto planRefusals = fallback(DrawReplayMiss::Plan);
        for (std::size_t reason = static_cast<std::size_t>(DrawReplayMiss::PlanGcn); reason <= static_cast<std::size_t>(DrawReplayMiss::PlanOperand); ++reason) {
            planRefusals += count(counters.stageReplayMisses[reason]);
        }
        char line[1024];
        std::snprintf(line, sizeof(line), "[draw-cache] stage replay (10 s): %llu/%llu reused, %llu verified, %llu recordings inserted, %llu alternate hits; full capture: no recording %llu, draw ineligible %llu, stage ineligible %llu, unsupported plan %llu, unsupported snapshot %llu, unsupported binding patch %llu, recording too large %llu, interface %llu, fragment %llu, vertex %llu, branch %llu, read %llu, image/sampler %llu, buffer %llu, image views %llu\n",
            count(counters.stageReplayHits), count(counters.stageReplayAttempts), count(counters.stageReplayVerified), count(counters.stageReplayInserts), count(counters.stageReplayAlternateHits),
            fallback(DrawReplayMiss::NoRecording), fallback(DrawReplayMiss::DrawIneligible), fallback(DrawReplayMiss::StageIneligible), planRefusals,
            fallback(DrawReplayMiss::Snapshot), fallback(DrawReplayMiss::BindingPatch), fallback(DrawReplayMiss::RecordingSize), fallback(DrawReplayMiss::Interface),
            fallback(DrawReplayMiss::Fragment), fallback(DrawReplayMiss::Vertex), fallback(DrawReplayMiss::Branch), fallback(DrawReplayMiss::Read),
            fallback(DrawReplayMiss::ImageDescriptor) + fallback(DrawReplayMiss::SamplerDescriptor), fallback(DrawReplayMiss::Buffer), fallback(DrawReplayMiss::ImageViews));
        text += line;
    }
    for (std::size_t i = 0; i < counters.replayByStage.size(); ++i) {
        const auto& stage = counters.replayByStage[i];
        if (stage.full + stage.hits == 0) continue;
        text += "[draw-stage] stage=" + std::to_string(i) + " full=" + std::to_string(stage.full) +
            " replay_hit=" + std::to_string(stage.hits) + " replay_guarded_hit=" + std::to_string(stage.guardedHits) +
            " replay_verified=" + std::to_string(stage.verified) +
            " replay_attempts=" + std::to_string(stage.attempts) +
            " replay_images_patched=" + std::to_string(stage.imagesPatched);
        for (std::size_t reason = 1; reason < DrawReplayMissNames.size(); ++reason) {
            if (stage.misses[reason] != 0) {
                text += " replay_" + std::string(DrawReplayMissNames[reason]) + "=" + std::to_string(stage.misses[reason]);
            }
            if (stage.recordRefusals[reason] != 0) {
                text += " record_" + std::string(DrawReplayMissNames[reason]) + "=" + std::to_string(stage.recordRefusals[reason]);
            }
        }
        text += '\n';
    }
    if (profile) text += profileDrawCacheLines(counters);
    AgcDriver::ProfilePrint_nid_no_patch("%s", text.c_str());
    counters = DrawEntryCounters{};
}

DrawEntryCounters Driver::DrawCacheCounters() {
    std::lock_guard cacheLock(drawCacheMutex);
    return drawEntryCounters;
}

Driver::DispatchCacheFootprint Driver::DrawCacheSize() {
    std::lock_guard cacheLock(drawCacheMutex);
    return {drawCache.size(), drawCacheVariantBytes};
}

OverlayDriverCounters Driver::OverlayCounters() {
    OverlayDriverCounters counters{flipsCounted.load(std::memory_order_relaxed), std::nullopt};
    std::unique_lock cacheLock(drawCacheMutex, std::try_to_lock);
    if (cacheLock.owns_lock()) counters.drawCache = OverlayHits{drawEntryCounters.lookups, drawEntryCounters.hits};
    return counters;
}

std::string Driver::profileDrawCacheLines(const DrawEntryCounters& counters) {
    std::string text;
    const auto append = [&](const char* format, auto... values) {
        char line[2048];
        std::snprintf(line, sizeof(line), format, values...);
        text += line;
    };
    const auto count = [](std::uint64_t value) { return static_cast<unsigned long long>(value); };
    const auto validated = counters.lookups > counters.absent ? counters.lookups - counters.absent : 0;
    const auto miss = [&](DrawMiss reason) { return count(counters.misses[static_cast<std::size_t>(reason)]); };
    std::string ranks;
    for (std::size_t rank = 0; rank < dispatchVariants(); ++rank) {
        char item[32];
        std::snprintf(item, sizeof(item), "%s%llu", rank == 0 ? "" : " / ", count(counters.variantHitsByRank[rank]));
        ranks += item;
    }
    append("[draw-cache] %llu lookups (10 s): %llu no entry, %llu validated in %.1f us each (key, lookup and every stage): %llu hits (every stage equal; stage hits by variant rank 1..k %s), misses by reason: front stage differing %llu, fragment differing %llu, other stage differing %llu, recaptured over queued stores %llu, layout (push offset) %llu, gate %llu, stage count %llu; %llu stage validations (%llu equal, %.2f variants compared each); %llu inserts (%llu shape updates, %llu variants inserted, %llu evicted beyond k, %llu already present, %llu unstable), %zu entries (%llu variants, ~%.1f MiB of a %.1f MiB budget), %llu evictions in total (%llu over the byte budget), %llu LRU moves; verify: %llu hits captured again, %llu stages differed\n", count(counters.lookups), count(counters.absent), count(validated), validated != 0 ? counters.validateUs / static_cast<double>(validated) : 0.0, count(counters.hits), ranks.c_str(), miss(DrawMiss::FrontDiffering), miss(DrawMiss::FragmentDiffering), miss(DrawMiss::OtherDiffering), miss(DrawMiss::QueuedStores), miss(DrawMiss::Layout), miss(DrawMiss::Gate), miss(DrawMiss::Stages), count(counters.stageValidations), count(counters.stageEqual), counters.stageValidations != 0 ? static_cast<double>(counters.variantsCompared) / static_cast<double>(counters.stageValidations) : 0.0, count(counters.inserts), count(counters.shapeUpdates), count(counters.variantsInserted), count(counters.variantsEvicted), count(counters.present), count(counters.unstable), drawCache.size(), count(drawCacheVariants), static_cast<double>(drawCacheVariantBytes) / (1024.0 * 1024.0), static_cast<double>(DrawCacheBytes()) / (1024.0 * 1024.0), count(drawCacheEvictions), count(drawCacheByteEvictions), count(counters.touches), count(counters.verifyHits), count(counters.verifyMismatches));
    append("[draw-cache] register key (10 s): %llu lookups, %llu hits, key build %.1f us each; decode skipped %llu, partial (state/pixel/programs from the entry) %llu; facade log != table %llu; verify: %llu decodes compared, %llu differed\n", count(counters.registerKeyLookups), count(counters.registerKeyHits), counters.registerKeyLookups != 0 ? counters.keyUs / static_cast<double>(counters.registerKeyLookups) : 0.0, count(counters.decodeSkipped), count(counters.decodePartial), count(counters.facadeMismatches), count(counters.verifyDecodes), count(counters.verifyDecodeMismatches));
    append("[draw-cache] stage data hits (10 s): %llu stages (%llu words refreshed), verified %llu; stage inserts with data positions %llu (%.1f positions each)\n", count(counters.stageDataHits), count(counters.stageDataWords), count(counters.stageDataVerified), count(counters.stageDataInserts), counters.stageDataInserts != 0 ? static_cast<double>(counters.stageDataPositions) / static_cast<double>(counters.stageDataInserts) : 0.0);
    append("[draw-cache] indirect records (10 s): %llu patched words forwarded as push data, %llu stages re-materialized, %llu words refused (walked, not forwarded, or vertex info changed), verified %llu\n", count(counters.recordWordsForwarded), count(counters.recordStagesRecompiled), count(counters.recordWordsRefused), count(counters.recordWordsVerified));
    return text;
}

}
