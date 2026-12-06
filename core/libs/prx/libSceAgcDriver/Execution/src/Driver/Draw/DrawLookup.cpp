#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Diagnostics.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "Optimization/ResourceProgram.hpp"
#include <algorithm>
#include <bit>

namespace AgcDriver::DriverDetail {

void Driver::lookupDraw(const Submission& submission, const std::shared_ptr<VulkanDevice>& localDevice, const Graphics::State& graphics, const ShaderRecompiler::ShaderPixelStageInfo& pixel, const std::vector<DrawProgram>& programs, const std::vector<ShaderRecompiler::ProgramRole>& roles, const std::vector<std::optional<ShaderRecompiler::ShaderVertexStageInfo>>& vertexInfos, bool useDrawEntries, bool registerKey, bool profile, std::uint64_t& drawKey, std::shared_ptr<DrawEntry>& entry, std::vector<std::shared_ptr<DispatchVariant>>& matched, std::vector<std::vector<ShaderRecompiler::MemoryRegion>>& matchedRegions, bool& drawHit, bool& verifyHit, DrawPhaseTiming& phaseTiming, std::array<double, DrawDriverPhaseCount>& phaseMs, const std::shared_ptr<DrawEntry>& dataEntry, DrawDataCandidates& dataCandidates, std::vector<StageDataHit>& stageData) {
    using Role = ShaderRecompiler::ProgramRole;
    const bool fixedSlots = localDevice->GraphicsPipelineLibraries();
    const bool hasFragment = std::ranges::any_of(programs, [](const DrawProgram& program) { return program.binary.stage == ShaderRecompiler::ShaderStage::Fragment; });
    if (useDrawEntries) {
        if (!registerKey) {
            drawKey = 0xcbf29ce484222325ull;
            const auto mix = [&](std::uint64_t value) {
                drawKey ^= value;
                drawKey *= 0x100000001b3ull;
            };
            mix(localDevice->Serial());
            mix(static_cast<std::uint64_t>(graphics.stages.path));
            mix(graphics.stages.registerValue);
            mix(graphics.stages.vertexWaveSize);
            mix(graphics.stages.fragmentWaveSize);
            mix(graphics.stages.mesh.has_value());
            if (graphics.stages.mesh) {
                const auto& mesh = *graphics.stages.mesh;
                for (const auto value : {mesh.inputPrimitive, mesh.primitivesPerGroup, mesh.verticesPerGroup, mesh.maxVertices, mesh.maxPrimitives, mesh.threadsPerGroup, mesh.ldsSizeDwords, mesh.provokingVertex, mesh.esgsItemSize, mesh.outputPrimitiveSize, mesh.verticesPerPrimitive}) mix(value);
            }
            mix(graphics.stages.tessellation.has_value());
            if (graphics.stages.tessellation) {
                const auto& tess = *graphics.stages.tessellation;
                for (const auto value : {tess.inputControlPoints, tess.outputControlPoints, tess.domain, tess.partitioning, tess.outputTopology, tess.patchesPerGroup, tess.primitiveGroupSize, static_cast<std::uint32_t>(tess.breakAtInstance)}) mix(value);
                mix(tess.mergedHull);
            }
            mix(graphics.rectList);
            mix(graphics.rasterizerDiscard);
            mix(programs.size());
            for (std::size_t i = 0; i < programs.size(); ++i) {
                const auto& program = programs[i];
                mix(reinterpret_cast<std::uintptr_t>(program.snapshot.get()));
                mix(program.codeOffset);
                mix(static_cast<std::uint64_t>(roles[i]));
                mix(static_cast<std::uint64_t>(program.binary.stage));
                mix(program.userDataBase);
                mix(program.firstUserSgpr);
                mix(program.userData.size());
                for (const auto word : program.userData) mix(word);
                mix(vertexInfos[i].has_value());
                if (!vertexInfos[i]) continue;
                const auto& vertex = *vertexInfos[i];
                require(vertex.resourcesNum <= vertex.resources.size(), "vertex stage info resource count exceeds its table");
                mix(vertex.resourcesNum);
                mix(vertex.fetchAttribReg);
                mix(vertex.fetchBufferReg);
                mix(vertex.fetchEmbedded);
                mix(vertex.paClVsOutCntl);
                mix(vertex.pointList);
                mix(std::bit_cast<std::uint32_t>(vertex.pointSize));
                mix(std::bit_cast<std::uint32_t>(vertex.pointSizeMin));
                mix(std::bit_cast<std::uint32_t>(vertex.pointSizeMax));
                for (std::uint32_t r = 0; r < vertex.resourcesNum; ++r) {
                    for (const auto field : vertex.resources[r].fields) mix(field);
                    const auto& destination = vertex.resourcesDst[r];
                    mix(static_cast<std::uint32_t>(destination.registerStart));
                    mix(static_cast<std::uint32_t>(destination.registersNum));
                    mix(static_cast<std::uint32_t>(destination.attrId));
                    mix(destination.fetchIndex);
                }
            }
            require(pixel.interpolatorCount <= pixel.interpolatorSettings.size(), "pixel stage info interpolator count exceeds its table");
            mix(pixel.interpolatorCount);
            for (std::uint32_t i = 0; i < pixel.interpolatorCount; ++i) mix(pixel.interpolatorSettings[i]);
            mix(pixel.inputAddr);
            for (const bool flag : {pixel.wave32, pixel.hasPerspectiveCenterVgpr, pixel.perspectiveCentroid, pixel.posX, pixel.posY, pixel.posZ, pixel.posW, pixel.frontFace, pixel.frontFaceAllBits, pixel.ancillary, pixel.sampleShading, pixel.noPerspective, pixel.linearCentroid, pixel.pixelKillEnable, pixel.depthExportEnable, pixel.sampleMaskExportEnable, pixel.earlyZ, pixel.executeOnNoop}) mix(flag);
            mix(static_cast<std::uint64_t>(pixel.conservativeZExport));
            mix(pixel.orderedPixelShader);
            mix(pixel.stencilRefExportEnable);
            mix(pixel.stencilOperationValueExport);
            mix(std::bit_cast<std::uint32_t>(pixel.depthExportMin));
            mix(std::bit_cast<std::uint32_t>(pixel.depthExportMax));
            for (const auto value : pixel.targetOutputMode) mix(value);
            for (const auto value : pixel.targetExportMapping) mix(value);
            for (const auto value : pixel.targetExportPacking) mix(static_cast<std::uint64_t>(value));
            mix(pixel.dualSourceBlend);
            mix(pixel.reversedBlend);
            mix(pixel.targetMerges.size());
            for (const auto& merge : pixel.targetMerges) {
                mix(merge.target);
                mix(merge.mask);
                mix(merge.samples);
                mix(static_cast<std::uint64_t>(merge.packing));
                mix(merge.blendControl);
                mix(merge.layered);
                mix(merge.firstSlice);
                mix(merge.lastSlice);
                for (const auto word : merge.descriptor) mix(word);
                mix(merge.depthStencilWrites);
                mix(merge.depthStencilTests);
                if (!merge.blend.enabled) continue;
                const auto& blend = merge.blend;
                mix(blend.snorm);
                mix(blend.colorSource);
                mix(blend.colorDestination);
                mix(blend.colorOperation);
                mix(blend.alphaSource);
                mix(blend.alphaDestination);
                mix(blend.alphaOperation);
                mix(blend.writeMask);
                for (const auto word : blend.constants) mix(word);
            }
            mix(pixel.alphaToCoverage);
            mix(static_cast<std::uint64_t>(pixel.rasterPrimitive));
            mix(pixel.ditheredAlphaToCoverage);
            mix(pixel.ditheredAlphaSamples);
            mix(static_cast<std::uint64_t>(pixel.singleSampleDither));
            mix(pixel.quadPixelMask);
            for (const auto mask : pixel.quadSampleMask) mix(mask);
            mix(pixel.iteratesSamples);
            mix(static_cast<std::uint64_t>(pixel.positionLocation));
            for (const auto location : pixel.sampleLocations) mix(location);
            for (const auto order : pixel.sampleOrder) mix(order);
            std::lock_guard cacheLock(drawCacheMutex);
            ++drawEntryCounters.lookups;
            const auto found = drawCache.find(drawKey);
            if (found != drawCache.end()) entry = found->second;
            else ++drawEntryCounters.absent;
            maybeReportDrawCache(profile);
        }
        if (entry != nullptr) {
            const auto waitedBeforeValidate = profile ? Graphics::Recorder::ThreadWaitedMs() : 0.0;
            std::optional<DrawMiss> miss;
            auto validationMiss = EntryOutcome::Differing;
            std::vector<std::size_t> ranks(programs.size(), 0);
            std::uint64_t stageValidations = 0, stageEqual = 0, compared = 0, imagesFlushed = 0, runsSynced = 0, dataStages = 0, dataWords = 0;
            std::vector<std::pair<std::uint32_t, std::uint32_t>> liveData;
            auto* live = drawStageDataHits() ? &liveData : nullptr;
            if (entry->stages.size() != programs.size()) miss = DrawMiss::Stages;

            std::uint32_t cursor = 0;
            {
                const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::DrawCache);

                std::optional<SampledReadScope> sampling;
                for (std::size_t i = 0; !miss && i < programs.size(); ++i) {
                    if (roles[i] == Role::GeometryBack) continue;
                    ++stageValidations;
                    cursor = Graphics::StagePushOffset(cursor, programs[i].binary.stage, fixedSlots);
                    if (cursor > Graphics::PushBlockBytes(fixedSlots)) { miss = DrawMiss::Layout; break; }
                    const auto pushBudget = Graphics::StagePushBudget(Graphics::StagePushLimit(graphics.stages, cursor, graphics.depthRemap.mode != 0u), cursor, programs[i].binary.stage, fixedSlots, hasFragment);
                    const auto& variants = entry->stages[i];
                    auto outcome = EntryOutcome::Differing;
                    bool anyLayout = false;
                    for (std::size_t rank = 0; rank < variants.size(); ++rank) {
                        const auto& variant = variants[rank];
                        if (variant->registeredViews != nullptr && !CaptureRegisteredViewsCurrent(*variant->registeredViews)) continue;
                        if (variant->pushOffset != cursor || variant->compiled->pushConstants.size() > pushBudget) continue;
                        if (programs[i].binary.stage == ShaderRecompiler::ShaderStage::Mesh && !std::equal(variant->meshIndexDescriptor.begin(), variant->meshIndexDescriptor.end(), programs[i].userData.begin() + ShaderRecompiler::MeshIndexBufferUserWord)) {
                            if (!anyLayout) outcome = EntryOutcome::Differing;
                            anyLayout = true;
                            continue;
                        }
                        auto& regions = matchedRegions[i];
                        regions.clear();
                        appendEntryRegions(*variant, regions);
                        ++compared;
                        auto result = validateVariant(programs[i].binary.codeAddress, submission.queue, *variant, regions, imagesFlushed, runsSynced, sampling, live);
                        if (gateRetry() && (result == EntryOutcome::PublishMoved || result == EntryOutcome::PendingMoved)) result = validateVariant(programs[i].binary.codeAddress, submission.queue, *variant, regions, imagesFlushed, runsSynced, sampling, live);
                        if (!anyLayout) outcome = result;
                        anyLayout = true;
                        if (result != EntryOutcome::Equal && result != EntryOutcome::EqualData) continue;
                        if (result == EntryOutcome::EqualData) {
                            auto& hit = stageData[i];
                            hit.words = variant->words;
                            for (const auto& [position, value] : liveData) hit.words[position] = value;
                            regions.clear();
                            appendEntryRegions(*variant, regions, &hit.words);
                            hit.compiled = patchDataWords(*variant, hit.words);
                            ++dataStages;
                            dataWords += liveData.size();
                        }
                        matched[i] = variant;
                        ranks[i] = rank;
                        ++stageEqual;
                        cursor += static_cast<std::uint32_t>(variant->compiled->pushConstants.size());
                        break;
                    }
                    if (matched[i] != nullptr) continue;
                    if (!anyLayout) miss = DrawMiss::Layout;
                    else if (outcome == EntryOutcome::QueuedStores) miss = DrawMiss::QueuedStores;
                    else if (outcome != EntryOutcome::Differing) {
                        miss = DrawMiss::Gate;
                        validationMiss = outcome;
                    }
                    else miss = roles[i] == Role::Fragment ? DrawMiss::FragmentDiffering : i == 0 ? DrawMiss::FrontDiffering : DrawMiss::OtherDiffering;
                }
            }
            drawHit = !miss;
            bool needRotate = false;
            if (drawHit) {
                for (std::size_t i = 0; i < programs.size(); ++i) {
                    if (matched[i] != nullptr && ranks[i] != 0) {
                        needRotate = true;
                        break;
                    }
                }
            }
            const auto hitsNow = drawHit ? drawCacheHitsAtomic.fetch_add(1, std::memory_order_relaxed) + 1 : 0;
            if (drawHit && !needRotate && dataStages == 0 && !profile && !verifyDrawEntries() && hitsNow - entry->touched <= DrawCacheEntries() / 8) {
                drawCacheFastHits.fetch_add(1, std::memory_order_relaxed);
                if (registerKey) drawCacheFastRegisterKeyHits.fetch_add(1, std::memory_order_relaxed);
                drawCacheUseful().fetch_add(1, std::memory_order_relaxed);
                return;
            }
            std::lock_guard cacheLock(drawCacheMutex);
            auto& counters = drawEntryCounters;
            counters.stageValidations += stageValidations;
            counters.stageEqual += stageEqual;
            counters.variantsCompared += compared;
            if (drawHit) {
                ++counters.hits;
                counters.stageDataHits += dataStages;
                counters.stageDataWords += dataWords;
                if (registerKey) ++counters.registerKeyHits;
                drawCacheHits = hitsNow;
                drawCacheUseful().fetch_add(1, std::memory_order_relaxed);
                bool rotate = needRotate;
                for (std::size_t i = 0; i < programs.size(); ++i) {
                    if (matched[i] == nullptr) continue;
                    ++counters.variantHitsByRank[ranks[i]];
                }

                const auto again = drawCache.find(drawKey);
                if (again != drawCache.end() && again->second == entry) {
                    if (rotate) promoteDrawEntry(again->second, ranks, matched);
                    if (drawCacheHits - again->second->touched > DrawCacheEntries() / 8) {
                        drawOrder.splice(drawOrder.begin(), drawOrder, again->second->order);
                        again->second->touched = drawCacheHits;
                        ++counters.touches;
                    }
                }
                if (verifyDrawEntries()) {
                    ++counters.verifyHits;
                    verifyHit = true;
                    drawHit = false;
                }
                if (dataStages != 0 && verifyDrawDataHits()) drawHit = false;
            } else {
                ++counters.misses[static_cast<std::size_t>(*miss)];
                if (*miss == DrawMiss::Gate) ++counters.validationMisses[static_cast<std::size_t>(validationMiss)];
                if (registerKey && entry->decode != nullptr) ++counters.decodePartial;
            }
            if (profile) {

                phaseTiming.Phase(DrawRowKeyLookupValidate);
                const auto waited = std::min(Graphics::Recorder::ThreadWaitedMs() - waitedBeforeValidate, phaseMs[DrawRowKeyLookupValidate]);
                phaseMs[DrawRowKeyLookupValidate] -= waited;
                phaseMs[DrawRowValidateWait] += waited;
                counters.validateUs += phaseMs[DrawRowKeyLookupValidate] * 1000;
            }
        } else if (dataEntry != nullptr && graphics.stages.path == Graphics::ShaderPath::Vertex && dataEntry->stages.size() == programs.size() && dataEntry->decode->programs.size() == programs.size()) {
            std::uint64_t imagesFlushed = 0, runsSynced = 0;
            const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::DrawCache);
            std::optional<SampledReadScope> sampling;
            std::vector<std::pair<std::uint32_t, std::uint32_t>> liveData;
            auto* live = drawStageDataHits() && !verifyDrawDataHits() ? &liveData : nullptr;
            for (std::size_t i = 0; i < programs.size(); ++i) {
                if (roles[i] == Role::GeometryBack || programs[i].userData.size() != dataEntry->decode->programs[i].userData.size()) continue;
                const auto& now = programs[i].userData;
                const auto& was = dataEntry->decode->programs[i].userData;
                auto& candidates = dataCandidates[i];
                for (const auto& variant : dataEntry->stages[i]) {
                    if (variant->registeredViews != nullptr && !CaptureRegisteredViewsCurrent(*variant->registeredViews)) continue;
                    bool usedEqual = true;
                    bool canRelocate = drawRelocationEnabled() && !verifyDrawDataHits() && variant->compiled != nullptr;
                    for (std::size_t w = 0; w < now.size(); ++w) {
                        if (now[w] == was[w]) continue;
                        if (w >= 64u || ((variant->userDataMask >> w) & 1u) != 0) usedEqual = false;
                        if (!canRelocate) continue;
                        const bool allowed = w >= programs[i].hiddenUserWords && w < 64u && (((variant->vertexTableWords >> w & 1u) != 0) || (was[w] != 0 && now[w] != 0 && ((((variant->relocatableWords | variant->calleeWords) >> w & 1u) != 0 && ((was[w] ^ now[w]) & 3u) == 0) || (variant->valueWords >> w & 1u) != 0)));
                        if (!allowed && (w >= 64u || ((variant->userDataMask >> w) & 1u) != 0)) canRelocate = false;
                    }
                    if (!usedEqual && !canRelocate) continue;
                    if ((i == 0 && variant->pushOffset != 0) || std::any_of(candidates.begin(), candidates.end(), [&](const auto& candidate) { return candidate.first->pushOffset == variant->pushOffset; })) continue;
                    const auto cloneVariant = [&] {
                        auto copy = std::make_shared<DispatchVariant>();
                        copy->runs = variant->runs;
                        copy->runBases = variant->runBases;
                        copy->relocatableWords = variant->relocatableWords;
                        copy->userWordsWalked = variant->userWordsWalked;
                        copy->valueWords = variant->valueWords;
                        copy->vertexTableWords = variant->vertexTableWords;
                        copy->valueSlots = variant->valueSlots;
                        copy->calleeWords = variant->calleeWords;
                        copy->calleeReads = variant->calleeReads;
                        copy->words = variant->words;
                        copy->forgetSerial = variant->forgetSerial;
                        copy->compiled = variant->compiled;
                        copy->meshIndexDescriptor = variant->meshIndexDescriptor;
                        copy->shader = variant->shader;
                        copy->dataPositions = variant->dataPositions;
                        copy->dataSlots = variant->dataSlots;
                        copy->flatBinding = variant->flatBinding;
                        copy->pushOffset = variant->pushOffset;
                        copy->vertexInfo = variant->vertexInfo;
                        copy->registeredViews = variant->registeredViews;
                        return copy;
                    };
                    std::shared_ptr<DispatchVariant> candidateVariant = variant;
                    if (!usedEqual) {
                        auto copy = cloneVariant();
                        const auto& forwarded = variant->compiled->shaderDataUserWords;
                        for (std::uint32_t w = programs[i].hiddenUserWords; w < now.size() && w < 64u; ++w) {
                            if (now[w] == was[w]) continue;
                            const auto delta = (static_cast<std::uint64_t>(now[w]) & ~std::uint64_t{3}) - (static_cast<std::uint64_t>(was[w]) & ~std::uint64_t{3});
                            for (std::size_t run = 0; run < copy->runs.size() && run < copy->runBases.size(); ++run) {
                                if (copy->runBases[run] != static_cast<std::int8_t>(w)) continue;
                                copy->runs[run].first += delta;
                                copy->runs[run].second += delta;
                            }
                            for (std::uint32_t slot = 0; slot < forwarded.size(); ++slot) {
                                if (forwarded[slot] == w) copy->shaderDataPatches.emplace_back(slot, now[w]);
                            }
                            for (const auto& [index, binding, word] : variant->valueSlots) {
                                if (index == w) copy->descriptorPatches.push_back({binding, word, now[w]});
                            }
                        }
                        candidateVariant = std::move(copy);
                    }
                    std::vector<ShaderRecompiler::MemoryRegion> regions;
                    appendEntryRegions(*candidateVariant, regions);
                    liveData.clear();
                    auto result = validateVariant(programs[i].binary.codeAddress, submission.queue, *candidateVariant, regions, imagesFlushed, runsSynced, sampling, live);
                    if (gateRetry() && (result == EntryOutcome::PublishMoved || result == EntryOutcome::PendingMoved)) {
                        liveData.clear();
                        result = validateVariant(programs[i].binary.codeAddress, submission.queue, *candidateVariant, regions, imagesFlushed, runsSynced, sampling, live);
                    }
                    if (result == EntryOutcome::Equal || result == EntryOutcome::EqualData) {
                        if (result == EntryOutcome::EqualData) {
                            if (usedEqual) candidateVariant = cloneVariant();
                            if (!usedEqual) applyShaderDataPatches(*candidateVariant);
                            for (const auto& [position, value] : liveData) candidateVariant->words[position] = value;
                            regions.clear();
                            appendEntryRegions(*candidateVariant, regions, &candidateVariant->words);
                            candidateVariant->compiled = patchDataWords(*candidateVariant, candidateVariant->words);
                        } else if (!usedEqual) {
                            applyShaderDataPatches(*candidateVariant);
                        }
                        candidates.emplace_back(std::move(candidateVariant), std::move(regions));
                    }
                }
            }
        }
        phaseTiming.Phase(DrawRowKeyLookupValidate);
    }
}

}
