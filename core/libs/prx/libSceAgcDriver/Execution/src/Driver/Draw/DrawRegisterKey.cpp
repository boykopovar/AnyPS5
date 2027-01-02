#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawRegisterKey.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <unordered_map>

namespace AgcDriver::DriverDetail {

namespace {

bool runtimeRegister(std::uint32_t offset) {
    return offset - 0x00cu < 32u || offset - 0x04cu < 16u || offset - 0x08cu < 32u || offset - 0x10cu < 32u || offset == 0x082u || offset == 0x083u || offset == 0x102u || offset == 0x103u;
}

const auto& registerMasks() {
    static const auto masks = [] {
        std::array<std::vector<std::uint64_t>, 3> bits;
        for (const auto& range : Graphics::DrawKeyRegisters) {
            auto& bank = bits[static_cast<std::size_t>(range.bank)];
            bank.resize(std::max(bank.size(), (static_cast<std::size_t>(range.first) + range.count + 63) / 64));
            for (auto offset = range.first; offset < range.first + range.count; ++offset) {
                if (range.bank == Graphics::RegisterBank::Shader && runtimeRegister(offset)) continue;
                bank[offset / 64] |= std::uint64_t{1} << (offset % 64);
            }
        }
        std::array<std::shared_ptr<const Registers::Mask>, 3> result;
        for (std::size_t i = 0; i < bits.size(); ++i) result[i] = std::make_shared<const Registers::Mask>(std::move(bits[i]));
        return result;
    }();
    return masks;
}

template <typename TVisit>
void forEachKeyedUserWord(const QueueState& queue, bool allUserWords, TVisit&& visit) {
    const auto words = [&](std::uint32_t base, std::uint32_t count) {
        for (auto it = queue.shader.lower_bound(base); it != queue.shader.end() && it->first < base + count; ++it) visit(it->first, it->second);
    };
    for (const auto base : {0x00cu, 0x08cu, 0x10cu}) {
        const auto resources = queue.shader.find(base - 1);
        const auto count = resources == queue.shader.end() ? 0u : ((resources->second >> 1u) & 0x1fu) | (((resources->second >> 27u) & 1u) << 5u);
        words(base, allUserWords ? 32u : std::min(count, 32u));
    }
    words(0x082u, 2);
    words(0x102u, 2);
}

}

RegisterFingerprints DrawKeyFingerprints(const QueueState& queue) {
    const auto& masks = registerMasks();
    return {
        queue.context.Fingerprint(masks[static_cast<std::size_t>(Graphics::RegisterBank::Context)]),
        queue.shader.Fingerprint(masks[static_cast<std::size_t>(Graphics::RegisterBank::Shader)]),
        queue.userConfig.Fingerprint(masks[static_cast<std::size_t>(Graphics::RegisterBank::UserConfig)]),
    };
}

std::uint64_t RegisterStateKey(const QueueState& queue, bool allUserWords, bool incremental, std::uint64_t* shapeKey, RegisterStateKeyParts* parts) {
    const auto& masks = registerMasks();
    const auto fingerprint = [&](const Registers& registers, Graphics::RegisterBank bank) {
        const auto& mask = masks[static_cast<std::size_t>(bank)];
        return incremental ? registers.Fingerprint(mask) : registers.RecomputeFingerprint(*mask);
    };
    auto shape = (0xcbf29ce484222325ull ^ fingerprint(queue.context, Graphics::RegisterBank::Context)) * 0x100000001b3ull;
    shape = (shape ^ fingerprint(queue.shader, Graphics::RegisterBank::Shader)) * 0x100000001b3ull;
    shape = (shape ^ fingerprint(queue.userConfig, Graphics::RegisterBank::UserConfig)) * 0x100000001b3ull;
    if (shapeKey != nullptr) *shapeKey = shape;
    auto exact = shape;
    std::uint64_t userData = 0xcbf29ce484222325ull;
    std::uint64_t auxiliary = 0xcbf29ce484222325ull;
    const auto mixPart = [](std::uint64_t& part, std::uint64_t value) { part = (part ^ value) * 0x100000001b3ull; };
    const auto words = [&](std::uint32_t base, std::uint32_t count, std::uint64_t& part) {
        for (auto it = queue.shader.lower_bound(base); it != queue.shader.end() && it->first < base + count; ++it) {
            exact = (exact ^ it->first) * 0x100000001b3ull;
            exact = (exact ^ it->second) * 0x100000001b3ull;
            mixPart(part, it->first);
            mixPart(part, it->second);
        }
    };
    for (const auto base : {0x00cu, 0x04cu, 0x08cu, 0x10cu}) {
        const auto limit = base == 0x04cu ? 16u : 32u;
        const auto resources = queue.shader.find(base - 1);
        const auto count = resources == queue.shader.end() ? 0u : ((resources->second >> 1u) & 0x1fu) | (((resources->second >> 27u) & 1u) << 5u);
        words(base, allUserWords ? limit : std::min(count, limit), userData);
    }
    words(0x082u, 2, auxiliary);
    words(0x102u, 2, auxiliary);
    if (parts != nullptr) *parts = {shape, userData, auxiliary};
    return exact;
}


std::uint64_t DrawShaderSetKey(const QueueState& queue, const ShaderRegistry& registry) {
    std::uint64_t key = 0xcbf29ce484222325ull;
    const auto mix = [&](std::uint64_t value) { key = (key ^ value) * 0x100000001b3ull; };
    for (const auto base : {0x008u, 0x048u, 0x088u, 0x0c8u, 0x108u, 0x148u}) {
        const auto low = queue.shader.find(base);
        const auto high = queue.shader.find(base + 1);
        if (low == queue.shader.end() || high == queue.shader.end()) { mix(0); continue; }
        const auto address = (static_cast<std::uint64_t>(low->second) << 8u) | (static_cast<std::uint64_t>(high->second & 0xffu) << 40u);
        auto it = registry.upper_bound(address);
        if (it == registry.begin()) { mix(1); continue; }
        --it;
        for (const auto& snapshot : it->second) mix(reinterpret_cast<std::uintptr_t>(snapshot.get()));
        mix(address - it->first);
    }
    return key;
}

std::uint64_t Driver::drawIdentityKey(const QueueState& queue, const ShaderRegistry& registry) {
    std::uint64_t key = 0x84222325cbf29ce4ull;
    const auto mix = [&](std::uint64_t value) {
        key ^= value;
        key *= 0x100000001b3ull;
    };
    for (const auto base : {0x008u, 0x088u, 0x0c8u, 0x108u, 0x148u}) {
        const auto low = queue.shader.find(base);
        const auto high = queue.shader.find(base + 1);
        if (low == queue.shader.end() || high == queue.shader.end()) {
            mix(0);
            continue;
        }
        mix(low->second);
        mix(high->second);
        const auto resources = queue.shader.find(base + 3);
        mix(resources != queue.shader.end() ? resources->second : 0);
        const auto address = (static_cast<std::uint64_t>(low->second) << 8u) | (static_cast<std::uint64_t>(high->second & 0xffu) << 40u);
        auto it = registry.upper_bound(address);
        if (it == registry.begin()) {
            mix(1);
            continue;
        }
        --it;
        for (const auto& snapshot : it->second) mix(reinterpret_cast<std::uintptr_t>(snapshot.get()));
        mix(address - it->first);
    }
    return key == 0 ? 1 : key;
}

std::uint64_t Driver::drawRegisterKey(const QueueState& queue, const ShaderRegistry& registry, std::uint64_t deviceSerial, std::uint64_t* shape, std::array<std::uint64_t, 5>* components, const DrawRelocation* relocation, std::uint64_t* alias) {
    const bool aliased = alias != nullptr && relocation != nullptr && !relocation->words.empty();
    bool readable = true;
    std::uint64_t other = 0x6c62272e07bb0142ull;
    const auto mixOther = [&](std::uint64_t value) {
        other ^= value;
        other *= 0x100000001b3ull;
    };
    static const bool allUserWords = std::getenv("APS5_DRAW_KEY_ALL_USER_WORDS") != nullptr;
    static const bool verify = std::getenv("APS5_VERIFY_REGISTER_KEYS") != nullptr;
    std::uint64_t shapeKey = 0;
    RegisterStateKeyParts parts;
    auto key = RegisterStateKey(queue, allUserWords, true, &shapeKey, components != nullptr ? &parts : nullptr);
    if (verify && key != RegisterStateKey(queue, allUserWords, false)) throw std::runtime_error("incremental register fingerprint disagrees with full state");
    if (aliased) {
        mixOther(shapeKey);
        forEachKeyedUserWord(queue, allUserWords, [&](std::uint32_t offset, std::uint32_t value) {
            mixOther(offset);
            const auto word = std::find_if(relocation->words.begin(), relocation->words.end(), [&](const RelocatableUserWord& candidate) { return candidate.reg == offset; });
            if (word != relocation->words.end()) {
                std::uint32_t high = word->high;
                if (word->highMask != 0) {
                    const auto next = queue.shader.find(word->reg + 1);
                    high = (next != queue.shader.end() ? next->second : 0u) & word->highMask;
                }
                mixOther(relocatedContentKey(*word, value, high, readable));
            } else {
                mixOther(value);
            }
        });
        mixOther(deviceSerial);
    }
    const auto mix = [&](std::uint64_t value) {
        key ^= value;
        key *= 0x100000001b3ull;
        shapeKey ^= value;
        shapeKey *= 0x100000001b3ull;
    };
    if (components != nullptr) {
        (*components)[0] = parts.stableRegisters;
        (*components)[1] = parts.userDataRegisters;
        (*components)[2] = parts.auxiliaryRegisters;
        (*components)[3] = deviceSerial;
        (*components)[4] = DrawShaderSetKey(queue, registry);
    }
    mix(deviceSerial);
    mix(queue.splitRenderExtent ? (static_cast<std::uint64_t>((*queue.splitRenderExtent)[0]) << 32u) | (*queue.splitRenderExtent)[1] : 0u);
    if (aliased) mixOther(queue.splitRenderExtent ? (static_cast<std::uint64_t>((*queue.splitRenderExtent)[0]) << 32u) | (*queue.splitRenderExtent)[1] : 0u);
    for (const auto base : {0x008u, 0x048u, 0x088u, 0x0c8u, 0x108u, 0x148u}) {
        const auto low = queue.shader.find(base);
        const auto high = queue.shader.find(base + 1);
        if (low == queue.shader.end() || high == queue.shader.end()) {
            mix(0);
            continue;
        }
        const auto address = (static_cast<std::uint64_t>(low->second) << 8u) | (static_cast<std::uint64_t>(high->second & 0xffu) << 40u);
        auto it = registry.upper_bound(address);
        if (it == registry.begin()) {
            mix(1);
            continue;
        }
        --it;
        for (const auto& snapshot : it->second) mix(reinterpret_cast<std::uintptr_t>(snapshot.get()));
        mix(address - it->first);
        if (aliased) {
            for (const auto& snapshot : it->second) mixOther(reinterpret_cast<std::uintptr_t>(snapshot.get()));
            mixOther(address - it->first);
        }
    }
    if (shape != nullptr) *shape = shapeKey;
    if (aliased && readable) *alias = other == 0 ? 1 : other;
    return key;
}

void Driver::traceDrawKeyLookup(const std::array<std::uint64_t, 5>& components, bool cacheMiss) {
    if (!traceDrawCache()) return;
    struct Previous { std::array<std::uint64_t, 4> parts{}; };
    struct PreviousStorage {};
    auto& previous = HostThreadLocal<std::unordered_map<std::uint64_t, Previous>, PreviousStorage>();
    const auto shaderSet = components[4];
    if (previous.size() >= 2048 && previous.find(shaderSet) == previous.end()) previous.clear();
    const auto [it, inserted] = previous.try_emplace(shaderSet);
    if (!cacheMiss) { it->second.parts = {components[0], components[1], components[2], components[3]}; return; }
    auto& counters = drawEntryCounters;
    if (inserted) ++counters.registerKeyMissChanges[4];
    else {
        bool changed = false;
        for (std::size_t i = 0; i < 4; ++i) if (it->second.parts[i] != components[i]) { ++counters.registerKeyMissChanges[i]; changed = true; }
        if (!changed) ++counters.registerKeyMissChanges[5];
    }
    it->second.parts = {components[0], components[1], components[2], components[3]};
}

bool Driver::sameVertexInfo(const ShaderRecompiler::ShaderVertexStageInfo& a, const ShaderRecompiler::ShaderVertexStageInfo& b) {
    if (a.resourcesNum != b.resourcesNum || a.fetchAttribReg != b.fetchAttribReg || a.fetchBufferReg != b.fetchBufferReg || a.fetchEmbedded != b.fetchEmbedded || a.paClVsOutCntl != b.paClVsOutCntl || a.pointList != b.pointList || a.pointSize != b.pointSize || a.pointSizeMin != b.pointSizeMin || a.pointSizeMax != b.pointSizeMax || a.instanceStepRate != b.instanceStepRate) return false;
    if (a.depthRemapMode != b.depthRemapMode) return false;
    for (std::uint32_t i = 0; i < a.resourcesNum && i < a.resources.size(); ++i) {
        if (a.resources[i].fields != b.resources[i].fields) return false;
        const auto& x = a.resourcesDst[i];
        const auto& y = b.resourcesDst[i];
        if (x.registerStart != y.registerStart || x.registersNum != y.registersNum || x.attrId != y.attrId || x.fetchIndex != y.fetchIndex) return false;
    }
    return true;
}

bool Driver::sameDecode(const DrawDecode& a, const DrawDecode& b) {
    const auto& s = a.state;
    const auto& t = b.state;
    const auto sameBlend = [](const VkPipelineColorBlendAttachmentState& x, const VkPipelineColorBlendAttachmentState& y) {
        return x.blendEnable == y.blendEnable && x.srcColorBlendFactor == y.srcColorBlendFactor && x.dstColorBlendFactor == y.dstColorBlendFactor && x.colorBlendOp == y.colorBlendOp && x.srcAlphaBlendFactor == y.srcAlphaBlendFactor && x.dstAlphaBlendFactor == y.dstAlphaBlendFactor && x.alphaBlendOp == y.alphaBlendOp && x.colorWriteMask == y.colorWriteMask;
    };
    const auto sameMesh = [](const std::optional<ShaderRecompiler::MeshConfiguration>& x, const std::optional<ShaderRecompiler::MeshConfiguration>& y) {
        if (x.has_value() != y.has_value()) return false;
        if (!x) return true;
        return x->inputPrimitive == y->inputPrimitive && x->primitivesPerGroup == y->primitivesPerGroup && x->verticesPerGroup == y->verticesPerGroup && x->maxVertices == y->maxVertices && x->maxPrimitives == y->maxPrimitives && x->threadsPerGroup == y->threadsPerGroup && x->ldsSizeDwords == y->ldsSizeDwords && x->provokingVertex == y->provokingVertex && x->esgsItemSize == y->esgsItemSize && x->outputPrimitiveSize == y->outputPrimitiveSize && x->verticesPerPrimitive == y->verticesPerPrimitive;
    };
    const auto sameTess = [](const std::optional<ShaderRecompiler::TessellationConfiguration>& x, const std::optional<ShaderRecompiler::TessellationConfiguration>& y) {
        if (x.has_value() != y.has_value()) return false;
        if (!x) return true;
        return x->inputControlPoints == y->inputControlPoints && x->outputControlPoints == y->outputControlPoints && x->domain == y->domain && x->partitioning == y->partitioning && x->outputTopology == y->outputTopology && x->patchesPerGroup == y->patchesPerGroup && x->primitiveGroupSize == y->primitiveGroupSize && x->breakAtInstance == y->breakAtInstance && x->mergedHull == y->mergedHull && x->onChip == y->onChip;
    };
    if (s.stages.path != t.stages.path || s.stages.registerValue != t.stages.registerValue || s.stages.vertexWaveSize != t.stages.vertexWaveSize || s.stages.fragmentWaveSize != t.stages.fragmentWaveSize || s.stages.hullWaveSize != t.stages.hullWaveSize || !sameMesh(s.stages.mesh, t.stages.mesh) || !sameMesh(s.stages.tessellationGeometry, t.stages.tessellationGeometry) || !sameTess(s.stages.tessellation, t.stages.tessellation)) return false;
    if (s.color != t.color || s.colors.size() != t.colors.size() || s.blends.size() != t.blends.size()) return false;
    for (std::size_t i = 0; i < s.colors.size(); ++i) {
        if (s.colors[i] != t.colors[i]) return false;
    }
    for (std::size_t i = 0; i < s.blends.size(); ++i) {
        if (!sameBlend(s.blends[i], t.blends[i])) return false;
    }
    if (s.colorRop != t.colorRop || s.hasColorTarget != t.hasColorTarget || s.rectList != t.rectList || s.rasterizerDiscard != t.rasterizerDiscard || s.renderExtent.width != t.renderExtent.width || s.renderExtent.height != t.renderExtent.height || s.topology != t.topology || s.negativeOneToOne != t.negativeOneToOne || s.depthClamp != t.depthClamp || s.conservativeRasterization != t.conservativeRasterization || s.perSampleShading != t.perSampleShading || s.cullMode != t.cullMode || s.polygonMode != t.polygonMode || s.lineWidth != t.lineWidth || s.frontFace != t.frontFace || !sameBlend(s.blend, t.blend) || s.blendConstants != t.blendConstants) return false;
    if (std::memcmp(&s.viewport, &t.viewport, sizeof(VkViewport)) != 0 || std::memcmp(&s.scissor, &t.scissor, sizeof(VkRect2D)) != 0) return false;
    if (s.viewportExports != t.viewportExports || s.stereoViewport != t.stereoViewport || s.extraViewports.size() != t.extraViewports.size() || s.viewportScissors.size() != t.viewportScissors.size()) return false;
    if (!s.extraViewports.empty() && std::memcmp(s.extraViewports.data(), t.extraViewports.data(), s.extraViewports.size() * sizeof(VkViewport)) != 0) return false;
    if (!s.viewportScissors.empty() && std::memcmp(s.viewportScissors.data(), t.viewportScissors.data(), s.viewportScissors.size() * sizeof(VkRect2D)) != 0) return false;
    const auto& p = a.pixel;
    const auto& q = b.pixel;
    if (p.interpolatorCount != q.interpolatorCount || p.interpolatorSettings != q.interpolatorSettings || p.wave32 != q.wave32 || p.inputAddr != q.inputAddr || p.hasPerspectiveCenterVgpr != q.hasPerspectiveCenterVgpr || p.perspectiveCentroid != q.perspectiveCentroid || p.posX != q.posX || p.posY != q.posY || p.posZ != q.posZ || p.posW != q.posW || p.frontFace != q.frontFace || p.frontFaceAllBits != q.frontFaceAllBits || p.ancillary != q.ancillary || p.sampleShading != q.sampleShading || p.noPerspective != q.noPerspective || p.linearCentroid != q.linearCentroid || p.pixelKillEnable != q.pixelKillEnable || p.depthExportEnable != q.depthExportEnable || p.depthExportMin != q.depthExportMin || p.depthExportMax != q.depthExportMax || p.sampleMaskExportEnable != q.sampleMaskExportEnable || p.earlyZ != q.earlyZ || p.executeOnNoop != q.executeOnNoop || p.conservativeZExport != q.conservativeZExport || p.orderedPixelShader != q.orderedPixelShader || p.stencilRefExportEnable != q.stencilRefExportEnable || p.stencilOperationValueExport != q.stencilOperationValueExport || p.targetOutputMode != q.targetOutputMode || p.targetExportMapping != q.targetExportMapping) return false;
    if (a.roles != b.roles || a.programs.size() != b.programs.size()) return false;
    for (std::size_t i = 0; i < a.programs.size(); ++i) {
        const auto& x = a.programs[i];
        const auto& y = b.programs[i];
        if (x.binary.stage != y.binary.stage || x.binary.codeAddress != y.binary.codeAddress || x.userDataBase != y.userDataBase || x.firstUserSgpr != y.firstUserSgpr || x.userData != y.userData || x.snapshot != y.snapshot || x.codeOffset != y.codeOffset || x.tailContinuation != y.tailContinuation) return false;
    }
    if (p.targetExportPacking != q.targetExportPacking || p.dualSourceBlend != q.dualSourceBlend || p.reversedBlend != q.reversedBlend || p.targetMerges != q.targetMerges || p.alphaToCoverage != q.alphaToCoverage || p.rasterPrimitive != q.rasterPrimitive || p.ditheredAlphaToCoverage != q.ditheredAlphaToCoverage || p.ditheredAlphaSamples != q.ditheredAlphaSamples || p.singleSampleDither != q.singleSampleDither || p.quadPixelMask != q.quadPixelMask || p.quadSampleMask != q.quadSampleMask || p.iteratesSamples != q.iteratesSamples || p.positionLocation != q.positionLocation || p.sampleLocations != q.sampleLocations || p.sampleOrder != q.sampleOrder) return false;
    if (s.depth != t.depth || s.depthTest != t.depthTest || s.depthWrite != t.depthWrite || s.depthCopySource != t.depthCopySource || s.depthCompare != t.depthCompare || s.depthBoundsTest != t.depthBoundsTest || s.minDepthBounds != t.minDepthBounds || s.maxDepthBounds != t.maxDepthBounds || s.depthBias != t.depthBias || s.depthBiasUnits != t.depthBiasUnits || s.depthBiasConstant != t.depthBiasConstant || s.depthBiasSlope != t.depthBiasSlope || s.depthBiasClamp != t.depthBiasClamp || s.depthBiasPerFace != t.depthBiasPerFace || s.backDepthBiasConstant != t.backDepthBiasConstant || s.backDepthBiasSlope != t.backDepthBiasSlope || s.stencilTest != t.stencilTest || s.stencilReplayReference != t.stencilReplayReference || s.depthScale != t.depthScale || s.depthOffset != t.depthOffset || s.depthClampMin != t.depthClampMin || s.depthClampMax != t.depthClampMax || s.depthRemap != t.depthRemap) return false;
    if (std::memcmp(&s.stencilFront, &t.stencilFront, sizeof(VkStencilOpState)) != 0 || std::memcmp(&s.stencilBack, &t.stencilBack, sizeof(VkStencilOpState)) != 0) return false;
    if (s.quadList != t.quadList || s.dualSourceBlend != t.dualSourceBlend || s.reversedBlend != t.reversedBlend || s.renderLayers != t.renderLayers || s.meshLayerBase != t.meshLayerBase || s.meshLayerCount != t.meshLayerCount || s.layerExports != t.layerExports || s.primitiveRestart != t.primitiveRestart || s.alphaToCoverage != t.alphaToCoverage || s.ditheredAlphaToCoverage != t.ditheredAlphaToCoverage || s.ditheredAlphaSamples != t.ditheredAlphaSamples || s.singleSampleDither != t.singleSampleDither || s.leadingSamples != t.leadingSamples || s.provokingVertexMode != t.provokingVertexMode || s.sampleLocations != t.sampleLocations || s.customSampleLocations != t.customSampleLocations || s.sampleLocationGrid != t.sampleLocationGrid || s.paClVsOutCntl != t.paClVsOutCntl || s.vertexPoints != t.vertexPoints || s.pointSize != t.pointSize || s.pointSizeMin != t.pointSizeMin || s.pointSizeMax != t.pointSizeMax) return false;
    if (s.stages.minTessellationLevel != t.stages.minTessellationLevel || s.stages.maxTessellationLevel != t.stages.maxTessellationLevel || s.stages.legacyVertex != t.stages.legacyVertex || p.layerExported != q.layerExported) return false;
    if (s.samples != t.samples || s.mergedCoverage != t.mergedCoverage || s.truncatedCoverage != t.truncatedCoverage || s.depthAnchorSamples != t.depthAnchorSamples || s.depthAnchorMap != t.depthAnchorMap || s.quadSampleMask != t.quadSampleMask || s.pixelEarlyZ != t.pixelEarlyZ || s.pixelKill != t.pixelKill) return false;
    return true;
}

}
