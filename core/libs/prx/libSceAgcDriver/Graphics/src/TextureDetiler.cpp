#include "prx/libSceAgcDriver/Graphics/include/TextureDetiler.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureSwizzleEquations.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libSceAgcDriver/Graphics/shaders/TextureDetile_spv.h"
#include "prx/libSceAgcDriver/Graphics/shaders/CmaskClear_spv.h"
#include "prx/libSceAgcDriver/Graphics/shaders/TextureDetileImage_spv.h"
#include "prx/libSceAgcDriver/Graphics/shaders/TextureRepack_spv.h"
#include "prx/libSceAgcDriver/Graphics/shaders/DepthConvert_spv.h"
#include "prx/libSceAgcDriver/Graphics/shaders/TextureDetileImageWords_spv.h"
#include "prx/libSceAgcDriver/Graphics/shaders/TextureDetileWords_spv.h"
#include "prx/libSceAgcDriver/Graphics/shaders/Bc1Decode_spv.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <new>
#include <stdexcept>
#include <string>

namespace AgcDriver::Graphics {

namespace {

struct Push {
    std::uint32_t srcBase;
    std::uint32_t dstBase;
    std::uint32_t width;
    std::uint32_t height;
    std::uint32_t pitchBytes;
    std::uint32_t blocksPerRow;
    std::uint32_t tail;
    std::uint32_t tailX;
    std::uint32_t tailY;
    std::uint32_t elementBytes;
    std::uint32_t slice;
    std::uint32_t rangeBegin;
    std::uint32_t rangeEnd;
    std::uint32_t tiledBase;
    std::uint32_t linearBase;
    std::uint32_t columnBegin;
    std::uint32_t rowBegin;
    std::uint32_t pipeBankXor;
    std::uint32_t splitStride;
};

bool UsesEquation(TextureTileMode tileMode, bool thick) {
    return thick || IsGcnTiled(tileMode) || EquationSwizzleMode(tileMode) != 0;
}

std::uint32_t BlockBytesFor(TextureTileMode tileMode) {
    switch (tileMode) {
        case TextureTileMode::kLinear: return 0u;
        case TextureTileMode::kStandard256B:
        case TextureTileMode::kD256B: return 256u;
        case TextureTileMode::kStandard4KB:
        case TextureTileMode::kD4KB:
        case TextureTileMode::kS4KBX:
        case TextureTileMode::kD4KBX: return 4096u;
        case TextureTileMode::kStandard64KB:
        case TextureTileMode::kD64KB:
        case TextureTileMode::kS64KBT:
        case TextureTileMode::kD64KBT:
        case TextureTileMode::kZ64KBX:
        case TextureTileMode::kS64KBX:
        case TextureTileMode::kD64KBX:
        case TextureTileMode::kR64KBX: return 65536u;
    }
    throw std::runtime_error("AGC graphics: TextureDetiler encountered an unknown tile mode");
}

std::uint32_t PipelineKey(TextureTileMode tileMode, std::uint32_t elementBytes, bool retile, bool thick, bool image, bool singleBlocks) {
    return (singleBlocks ? 1u << 19 : 0u) | (image ? 1u << 18 : 0u) | (thick ? 1u << 17 : 0u) | (retile ? 1u << 16 : 0u) | (static_cast<std::uint32_t>(tileMode) << 8) | elementBytes;
}

std::vector<DetileWindow> OversizedBands(const Context& context, TextureTileMode tileMode, std::uint32_t elementBytes, const TileMipLayout& layout, bool thick, bool linearBuffer, const DetileWindow& window) {
    const bool whole = window.rangeBegin == 0 && window.rangeEnd == 0xffffffffu && window.tiledBase == 0 && window.linearBase == 0 && window.linearBytes == 0 && window.columnBegin == 0 && window.columnEnd == 0 && window.rowBegin == 0 && window.rowEnd == 0;
    if (!whole || layout.tail || thick || layout.gcnMicroTiled || layout.gcnSplitStride != 0 || IsGcnTiled(tileMode) || layout.height == 0 || layout.tiledSize > UINT32_MAX || (linearBuffer && layout.linearSize > UINT32_MAX)) return {};
    const auto alignment = std::max<VkDeviceSize>(context.limits.minStorageBufferOffsetAlignment, 4);
    const std::uint64_t limit = context.limits.maxStorageBufferRange;
    if (limit <= alignment + 4u) return {};
    const auto budget = limit - alignment - 4u;
    const bool linear = tileMode == TextureTileMode::kLinear;
    const auto block = linear ? std::array<std::uint32_t, 3>{0u, 0u, 1u} : ThinBlockLayout(tileMode, elementBytes);
    const std::uint64_t rowHeight = block[2];
    const std::uint64_t tiledPerRow = linear ? layout.pitchBytes : static_cast<std::uint64_t>(layout.blocksPerRow) * block[0];
    const std::uint64_t linearPerRow = rowHeight * layout.pitchBytes;
    if (rowHeight == 0 || tiledPerRow == 0) return {};
    const auto rowsPerBand = budget / std::max(tiledPerRow, linearBuffer ? linearPerRow : std::uint64_t{0});
    if (rowsPerBand == 0) return {};
    std::vector<DetileWindow> bands;
    const auto blockRows = (layout.height + rowHeight - 1u) / rowHeight;
    for (std::uint64_t row = 0; row < blockRows; row += rowsPerBand) {
        const auto rows = std::min(rowsPerBand, blockRows - row);
        DetileWindow band{};
        band.rangeBegin = static_cast<std::uint32_t>(row * tiledPerRow);
        band.rangeEnd = static_cast<std::uint32_t>(std::min<std::uint64_t>(layout.tiledSize, (row + rows) * tiledPerRow));
        band.tiledBase = band.rangeBegin;
        band.rowBegin = static_cast<std::uint32_t>(row * rowHeight);
        band.rowEnd = static_cast<std::uint32_t>(std::min<std::uint64_t>(layout.height, (row + rows) * rowHeight));
        band.linearBase = linearBuffer ? band.rowBegin * layout.pitchBytes : 0u;
        band.linearBytes = linearBuffer ? std::min<std::uint64_t>(layout.linearSize - band.linearBase, static_cast<std::uint64_t>(band.rowEnd - band.rowBegin) * layout.pitchBytes) : 0u;
        band.pipeBankXor = window.pipeBankXor;
        band.singleBlocks = window.singleBlocks;
        if (band.rangeBegin < band.rangeEnd) bands.push_back(band);
    }
    return bands;
}

}

bool TextureDetiler::FitsStorageRange(const Context& context, const TileMipLayout& layout) {
    const auto alignment = std::max<VkDeviceSize>(context.limits.minStorageBufferOffsetAlignment, 4);
    const std::uint64_t limit = context.limits.maxStorageBufferRange;
    return limit > alignment + 4u && layout.tiledSize <= limit - alignment - 4u;
}

bool TextureDetiler::MovesWholeMip(const Context& context, TextureTileMode tileMode, std::uint32_t elementBytes, const TileMipLayout& layout, bool thick) {
    return FitsStorageRange(context, layout) || !OversizedBands(context, tileMode, elementBytes, layout, thick, false, {}).empty();
}

TextureDetiler::TextureDetiler(const Context& context) : context(context) {
    try {
        std::array<VkDescriptorSetLayoutBinding, 2> bindings{};
        for (std::uint32_t index = 0; index < bindings.size(); ++index) {
            bindings[index].binding = index;
            bindings[index].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            bindings[index].descriptorCount = 1;
            bindings[index].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        }
        VkDescriptorSetLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        layoutInfo.bindingCount = static_cast<std::uint32_t>(bindings.size());
        layoutInfo.pBindings = bindings.data();
        Check(context.Function<PFN_vkCreateDescriptorSetLayout>("vkCreateDescriptorSetLayout")(context.device, &layoutInfo, nullptr, &descriptorLayout), "vkCreateDescriptorSetLayout");
        VkPushConstantRange pushRange{};
        pushRange.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        pushRange.offset = 0;
        pushRange.size = sizeof(Push);
        VkPipelineLayoutCreateInfo pipelineLayoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pipelineLayoutInfo.setLayoutCount = 1;
        pipelineLayoutInfo.pSetLayouts = &descriptorLayout;
        pipelineLayoutInfo.pushConstantRangeCount = 1;
        pipelineLayoutInfo.pPushConstantRanges = &pushRange;
        Check(context.Function<PFN_vkCreatePipelineLayout>("vkCreatePipelineLayout")(context.device, &pipelineLayoutInfo, nullptr, &pipelineLayout), "vkCreatePipelineLayout");
        module = CreateShaderModule(context, TEXTURE_DETILE_SPV, sizeof(TEXTURE_DETILE_SPV), "vkCreateShaderModule");
        std::array<VkDescriptorSetLayoutBinding, 4> depthBindings{};
        for (std::uint32_t index = 0; index < depthBindings.size(); ++index) {
            depthBindings[index].binding = index;
            depthBindings[index].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            depthBindings[index].descriptorCount = 1;
            depthBindings[index].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        }
        VkDescriptorSetLayoutCreateInfo depthLayoutInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        depthLayoutInfo.bindingCount = static_cast<std::uint32_t>(depthBindings.size());
        depthLayoutInfo.pBindings = depthBindings.data();
        Check(context.Function<PFN_vkCreateDescriptorSetLayout>("vkCreateDescriptorSetLayout")(context.device, &depthLayoutInfo, nullptr, &depthConvertDescriptorLayout), "vkCreateDescriptorSetLayout depth convert");
        pipelineLayoutInfo.pSetLayouts = &depthConvertDescriptorLayout;
        Check(context.Function<PFN_vkCreatePipelineLayout>("vkCreatePipelineLayout")(context.device, &pipelineLayoutInfo, nullptr, &depthConvertPipelineLayout), "vkCreatePipelineLayout depth convert");
        bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        Check(context.Function<PFN_vkCreateDescriptorSetLayout>("vkCreateDescriptorSetLayout")(context.device, &layoutInfo, nullptr, &imageDescriptorLayout), "vkCreateDescriptorSetLayout");
        pipelineLayoutInfo.pSetLayouts = &imageDescriptorLayout;
        Check(context.Function<PFN_vkCreatePipelineLayout>("vkCreatePipelineLayout")(context.device, &pipelineLayoutInfo, nullptr, &imagePipelineLayout), "vkCreatePipelineLayout");
    } catch (...) {
        release();
        throw;
    }
}

TextureDetiler::TextureDetiler(const Context& context, Retired) : context(context) {
}

TextureDetiler::~TextureDetiler() {
    if (!recorders.empty() && retireToRecorders()) return;
    release();
}

bool TextureDetiler::retireToRecorders() noexcept {
    try {
        std::lock_guard gpu(GuestMemory::GpuMutex());
        std::vector<Recorder*> busy;
        for (const auto& [recorder, id] : recorders) {
            if (Recorder::Alive(id) && !recorder->Idle()) busy.push_back(recorder);
        }
        if (busy.empty()) return false;
        std::shared_ptr<TextureDetiler> retired(new TextureDetiler(context, Retired{}));
        retired->adopt(*this);
        for (auto* recorder : busy) {
            if (!recorder->KeepWithOutstanding(retired)) {
                static_cast<void>(new (std::nothrow) std::shared_ptr<TextureDetiler>(retired));
                break;
            }
        }
        return true;
    } catch (...) {
        return true;
    }
}

void TextureDetiler::adopt(TextureDetiler& other) noexcept {
    descriptorLayout = std::exchange(other.descriptorLayout, VK_NULL_HANDLE);
    pipelineLayout = std::exchange(other.pipelineLayout, VK_NULL_HANDLE);
    module = std::exchange(other.module, VK_NULL_HANDLE);
    pipelines = std::exchange(other.pipelines, {});
    descriptorSets = std::exchange(other.descriptorSets, {});
    cmaskDescriptorLayout = std::exchange(other.cmaskDescriptorLayout, VK_NULL_HANDLE);
    cmaskPipelineLayout = std::exchange(other.cmaskPipelineLayout, VK_NULL_HANDLE);
    cmaskPipeline = std::exchange(other.cmaskPipeline, VK_NULL_HANDLE);
    cmaskDescriptorSets = std::exchange(other.cmaskDescriptorSets, {});
    cmaskErrors = std::move(other.cmaskErrors);
    imageDescriptorLayout = std::exchange(other.imageDescriptorLayout, VK_NULL_HANDLE);
    imagePipelineLayout = std::exchange(other.imagePipelineLayout, VK_NULL_HANDLE);
    imageModule = std::exchange(other.imageModule, VK_NULL_HANDLE);
    repackModule = std::exchange(other.repackModule, VK_NULL_HANDLE);
    repackPipeline = std::exchange(other.repackPipeline, VK_NULL_HANDLE);
    imageWordModule = std::exchange(other.imageWordModule, VK_NULL_HANDLE);
    wordModule = std::exchange(other.wordModule, VK_NULL_HANDLE);
    imageDescriptorSets = std::exchange(other.imageDescriptorSets, {});
    readbackDescriptorLayout = std::exchange(other.readbackDescriptorLayout, VK_NULL_HANDLE);
    readbackPipelineLayout = std::exchange(other.readbackPipelineLayout, VK_NULL_HANDLE);
    readbackModules = std::exchange(other.readbackModules, {});
    readbackPipelines = std::exchange(other.readbackPipelines, {});
    readbackDescriptorSets = std::exchange(other.readbackDescriptorSets, {});
    multisampleUploadModule = std::exchange(other.multisampleUploadModule, VK_NULL_HANDLE);
    depthConvertDescriptorLayout = std::exchange(other.depthConvertDescriptorLayout, VK_NULL_HANDLE);
    depthConvertPipelineLayout = std::exchange(other.depthConvertPipelineLayout, VK_NULL_HANDLE);
    depthConvertModule = std::exchange(other.depthConvertModule, VK_NULL_HANDLE);
    depthConvertPipeline = std::exchange(other.depthConvertPipeline, VK_NULL_HANDLE);
    depthConvertDescriptorSets = std::exchange(other.depthConvertDescriptorSets, {});
    d16S8D24Lookup = std::move(other.d16S8D24Lookup);
}

void TextureDetiler::release() noexcept {
    if (bc1DecodePipeline) context.Function<PFN_vkDestroyPipeline>("vkDestroyPipeline")(context.device, bc1DecodePipeline, nullptr);
    for (const auto pool : readbackDescriptorSets.pools) context.Function<PFN_vkDestroyDescriptorPool>("vkDestroyDescriptorPool")(context.device, pool, nullptr);
    for (const auto& entry : readbackPipelines) context.Function<PFN_vkDestroyPipeline>("vkDestroyPipeline")(context.device, entry.second, nullptr);
    for (const auto shader : readbackModules) if (shader) context.Function<PFN_vkDestroyShaderModule>("vkDestroyShaderModule")(context.device, shader, nullptr);
    if (multisampleUploadModule) context.Function<PFN_vkDestroyShaderModule>("vkDestroyShaderModule")(context.device, multisampleUploadModule, nullptr);
    for (const auto pool : depthConvertDescriptorSets.pools) context.Function<PFN_vkDestroyDescriptorPool>("vkDestroyDescriptorPool")(context.device, pool, nullptr);
    if (depthConvertPipeline) context.Function<PFN_vkDestroyPipeline>("vkDestroyPipeline")(context.device, depthConvertPipeline, nullptr);
    if (depthConvertModule) context.Function<PFN_vkDestroyShaderModule>("vkDestroyShaderModule")(context.device, depthConvertModule, nullptr);
    if (depthConvertPipelineLayout) context.Function<PFN_vkDestroyPipelineLayout>("vkDestroyPipelineLayout")(context.device, depthConvertPipelineLayout, nullptr);
    if (depthConvertDescriptorLayout) context.Function<PFN_vkDestroyDescriptorSetLayout>("vkDestroyDescriptorSetLayout")(context.device, depthConvertDescriptorLayout, nullptr);
    d16S8D24Lookup.reset();
    if (readbackPipelineLayout) context.Function<PFN_vkDestroyPipelineLayout>("vkDestroyPipelineLayout")(context.device, readbackPipelineLayout, nullptr);
    if (readbackDescriptorLayout) context.Function<PFN_vkDestroyDescriptorSetLayout>("vkDestroyDescriptorSetLayout")(context.device, readbackDescriptorLayout, nullptr);
    for (const auto pool : cmaskDescriptorSets.pools) context.Function<PFN_vkDestroyDescriptorPool>("vkDestroyDescriptorPool")(context.device, pool, nullptr);
    if (cmaskPipeline) context.Function<PFN_vkDestroyPipeline>("vkDestroyPipeline")(context.device, cmaskPipeline, nullptr);
    if (cmaskPipelineLayout) context.Function<PFN_vkDestroyPipelineLayout>("vkDestroyPipelineLayout")(context.device, cmaskPipelineLayout, nullptr);
    if (cmaskDescriptorLayout) context.Function<PFN_vkDestroyDescriptorSetLayout>("vkDestroyDescriptorSetLayout")(context.device, cmaskDescriptorLayout, nullptr);
    cmaskErrors.reset();
    for (const auto pool : descriptorSets.pools) context.Function<PFN_vkDestroyDescriptorPool>("vkDestroyDescriptorPool")(context.device, pool, nullptr);
    for (const auto pool : imageDescriptorSets.pools) context.Function<PFN_vkDestroyDescriptorPool>("vkDestroyDescriptorPool")(context.device, pool, nullptr);
    if (imageModule) context.Function<PFN_vkDestroyShaderModule>("vkDestroyShaderModule")(context.device, imageModule, nullptr);
    if (repackPipeline) context.Function<PFN_vkDestroyPipeline>("vkDestroyPipeline")(context.device, repackPipeline, nullptr);
    if (repackModule) context.Function<PFN_vkDestroyShaderModule>("vkDestroyShaderModule")(context.device, repackModule, nullptr);
    if (imageWordModule) context.Function<PFN_vkDestroyShaderModule>("vkDestroyShaderModule")(context.device, imageWordModule, nullptr);
    if (wordModule) context.Function<PFN_vkDestroyShaderModule>("vkDestroyShaderModule")(context.device, wordModule, nullptr);
    if (imagePipelineLayout) context.Function<PFN_vkDestroyPipelineLayout>("vkDestroyPipelineLayout")(context.device, imagePipelineLayout, nullptr);
    if (imageDescriptorLayout) context.Function<PFN_vkDestroyDescriptorSetLayout>("vkDestroyDescriptorSetLayout")(context.device, imageDescriptorLayout, nullptr);
    for (const auto& entry : pipelines) context.Function<PFN_vkDestroyPipeline>("vkDestroyPipeline")(context.device, entry.second, nullptr);
    if (module) context.Function<PFN_vkDestroyShaderModule>("vkDestroyShaderModule")(context.device, module, nullptr);
    if (pipelineLayout) context.Function<PFN_vkDestroyPipelineLayout>("vkDestroyPipelineLayout")(context.device, pipelineLayout, nullptr);
    if (descriptorLayout) context.Function<PFN_vkDestroyDescriptorSetLayout>("vkDestroyDescriptorSetLayout")(context.device, descriptorLayout, nullptr);
}

VkFormat TextureDetiler::ImageElementFormat(std::uint32_t elementBytes) {
    switch (elementBytes) {
        case 1: return VK_FORMAT_R8_UINT;
        case 2: return VK_FORMAT_R16_UINT;
        case 4: return VK_FORMAT_R32_UINT;
        case 8: return VK_FORMAT_R32G32_UINT;
        case 16: return VK_FORMAT_R32G32B32A32_UINT;
        default: return VK_FORMAT_UNDEFINED;
    }
}

bool TextureDetiler::MovesWholeWords(std::uint32_t elementBytes, bool equation, bool retile, bool image) {
    if (elementBytes >= 4u) return false;
    return image ? retile && !equation : !retile || !equation;
}

VkPipeline TextureDetiler::pipeline(TextureTileMode tileMode, std::uint32_t elementBytes, bool retile, bool thick, bool image, bool singleBlocks) {
    Require(std::has_single_bit(elementBytes) && elementBytes <= 16u, "unsupported element size for texture detiling");
    Require(!singleBlocks || !retile, "single-key blocks are only expanded by a detile");
    const auto key = PipelineKey(tileMode, elementBytes, retile, thick, image, singleBlocks);
    for (const auto& entry : pipelines) {
        if (entry.first == key) return entry.second;
    }
    // Constants 0-3 select element size, block size, addressing family and direction; 4-19 carry the
    // per-bit XOR equation for the equation family (2); 20-21 override the block extent in elements.
    const bool gcn = IsGcnTiled(tileMode);
    std::array<std::uint32_t, 27> values{elementBytes, gcn ? 0u : BlockBytesFor(tileMode), tileMode == TextureTileMode::kLinear ? 0u : 1u, retile ? 1u : 0u};
    values[26] = singleBlocks ? 1u : 0u;
    if (gcn) {
        Require(!thick || IsGcnThick(tileMode), "PS4 thin tiled surfaces are detiled thin");
        const auto geometry = GcnTiling(tileMode, elementBytes);
        values[1] = geometry.blockBytes;
        values[2] = 2u;
        std::copy(geometry.equation.begin(), geometry.equation.end(), values.begin() + 4);
        values[20] = geometry.blockWidth;
        values[21] = geometry.blockHeight;
        std::copy(geometry.splitMasks.begin(), geometry.splitMasks.end(), values.begin() + 22);
    } else if (thick) {
        const auto thickMode = tileMode == TextureTileMode::kStandard4KB ? 0x105u : tileMode == TextureTileMode::kS4KBX ? 0x115u : tileMode == TextureTileMode::kStandard64KB ? 0x109u : tileMode == TextureTileMode::kS64KBX ? 0x119u : tileMode == TextureTileMode::kD64KBX ? 0x11au : 0u;
        Require(thickMode != 0, "3D textures are only detiled thick from SW_4KB_S, SW_4KB_S_X, SW_64KB_S, SW_64KB_S_X or SW_64KB_D_X");
        const auto* equation = FindTextureSwizzleEquation(thickMode, elementBytes);
        Require(equation != nullptr, "no thick swizzle equation for the element size");
        values[2] = 2u;
        std::copy(equation->bits.begin(), equation->bits.end(), values.begin() + 4);
        const auto extent = ThickBlockExtent(tileMode, elementBytes);
        values[20] = extent[0];
        values[21] = extent[1];
    } else if (const auto mode = EquationSwizzleMode(tileMode); mode != 0) {
        const auto* equation = FindTextureSwizzleEquation(mode, elementBytes);
        if (equation == nullptr) Require(false, "no swizzle equation for tile mode " + std::to_string(mode) + " at " + std::to_string(elementBytes) + " bytes per element");
        values[2] = 2u;
        std::copy(equation->bits.begin(), equation->bits.end(), values.begin() + 4);
    }
    const bool words = MovesWholeWords(elementBytes, values[2] == 2u, retile, image);
    auto& shader = image ? (words ? imageWordModule : imageModule) : (words ? wordModule : module);
    if (shader == VK_NULL_HANDLE) {
        if (!image) shader = CreateShaderModule(context, TEXTURE_DETILE_WORDS_SPV, sizeof(TEXTURE_DETILE_WORDS_SPV), "vkCreateShaderModule detile words");
        else if (words) shader = CreateShaderModule(context, TEXTURE_DETILE_IMAGE_WORDS_SPV, sizeof(TEXTURE_DETILE_IMAGE_WORDS_SPV), "vkCreateShaderModule detile image words");
        else shader = CreateShaderModule(context, TEXTURE_DETILE_IMAGE_SPV, sizeof(TEXTURE_DETILE_IMAGE_SPV), "vkCreateShaderModule");
    }
    std::array<VkSpecializationMapEntry, 27> entries{};
    for (std::uint32_t index = 0; index < entries.size(); ++index) entries[index] = {index, index * 4u, 4};
    VkSpecializationInfo specialization{};
    specialization.mapEntryCount = static_cast<std::uint32_t>(entries.size());
    specialization.pMapEntries = entries.data();
    specialization.dataSize = sizeof(values);
    specialization.pData = values.data();
    VkPipelineShaderStageCreateInfo stage{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    stage.module = shader;
    stage.pName = "main";
    stage.pSpecializationInfo = &specialization;
    VkComputePipelineCreateInfo createInfo{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    createInfo.stage = stage;
    createInfo.layout = image ? imagePipelineLayout : pipelineLayout;
    pipelines.reserve(pipelines.size() + 1u);
    VkPipeline result = VK_NULL_HANDLE;
    {
        auto pipelineCacheLock = context.LockPipelineCacheForUse();
        Check(context.Function<PFN_vkCreateComputePipelines>("vkCreateComputePipelines")(context.device, context.pipelineCache, 1, &createInfo, nullptr, &result), "vkCreateComputePipelines");
    }
    pipelines.emplace_back(key, result);
    return result;
}

std::uint32_t TextureDetiler::surfaceXor(TextureTileMode tileMode, std::uint32_t elementBytes, const TileMipLayout& layout, std::uint32_t layer, std::uint32_t pipeBankXor) {
    if (!IsGcnTiled(tileMode)) return pipeBankXor;
    if (layout.gcnMicroTiled || !IsGcnMacroTiled(tileMode)) return 0u;
    const auto key = (static_cast<std::uint32_t>(tileMode) << 8u) | elementBytes;
    for (const auto& entry : gcnGeometries) {
        if (entry.first == key) return GcnLayerBankXor(entry.second, layer, pipeBankXor);
    }
    return GcnLayerBankXor(gcnGeometries.emplace_back(key, GcnTiling(tileMode, elementBytes)).second, layer, pipeBankXor);
}

void TextureDetiler::checkWindow(const TileMipLayout& layout, const DetileWindow& window, std::uint32_t& columnEnd, std::uint32_t& rowEnd) const {
    Require(layout.width != 0 && layout.height != 0, "texture detiling requires a non-empty mip layout");
    Require(layout.tiledSize != 0 && layout.linearSize != 0, "texture detiling requires a non-empty mip layout");
    columnEnd = window.columnEnd != 0 ? std::min(window.columnEnd, layout.width) : layout.width;
    rowEnd = window.rowEnd != 0 ? std::min(window.rowEnd, layout.height) : layout.height;
    if (!(window.columnBegin < columnEnd && window.rowBegin < rowEnd)) Require(false, "texture detiling window lies outside the mip: columns " + std::to_string(window.columnBegin) + ".." + std::to_string(columnEnd) + ", rows " + std::to_string(window.rowBegin) + ".." + std::to_string(rowEnd) + " of " + std::to_string(layout.width) + "x" + std::to_string(layout.height));
}

void TextureDetiler::Dispatch(VkCommandBuffer commands, TextureTileMode tileMode, std::uint32_t elementBytes, VkBuffer source, std::uint64_t sourceOffset, VkBuffer destination, std::uint64_t destinationOffset, const TileMipLayout& layout, bool retile, std::uint32_t slice, bool thick, const DetileWindow& window) {
    Require(commands != VK_NULL_HANDLE, "texture detiling requires an active command buffer");
    Require(window.rangeBegin < window.rangeEnd && window.tiledBase <= window.rangeBegin, "texture detiling window is empty");
    Require(source != VK_NULL_HANDLE && destination != VK_NULL_HANDLE, "texture detiling requires source and destination buffers");
    std::uint32_t columnEnd = 0, rowEnd = 0;
    checkWindow(layout, window, columnEnd, rowEnd);
    const auto mipMode = MipTileMode(tileMode, layout);
    const bool mipThick = thick && !(IsGcnThick(tileMode) && layout.gcnMicroTiled);
    const auto target = pipeline(mipMode, elementBytes, retile, mipThick, false, window.singleBlocks);
    const auto alignment = std::max<VkDeviceSize>(context.limits.minStorageBufferOffsetAlignment, 4);
    const auto sourceDescriptorOffset = sourceOffset - sourceOffset % alignment;
    const auto destinationDescriptorOffset = destinationOffset - destinationOffset % alignment;
    const auto sourceBase = sourceOffset - sourceDescriptorOffset;
    const auto destinationBase = destinationOffset - destinationDescriptorOffset;
    Require(sourceBase <= UINT32_MAX && destinationBase <= UINT32_MAX, "texture detiling buffer offset exceeds addressable range");
    // A window covers the mip's bytes from its base to the range's end (tiled) or the last row the
    // range can touch (linear).
    const std::uint64_t tiledBytes = window.rangeEnd == 0xffffffffu ? layout.tiledSize : std::min<std::uint64_t>(layout.tiledSize, window.rangeEnd) - window.tiledBase;
    const std::uint64_t linearBytes = window.linearBytes != 0 ? window.linearBytes : layout.linearSize - std::min<std::uint64_t>(window.linearBase, layout.linearSize);
    const auto sourceRange = (sourceBase + (retile ? linearBytes : tiledBytes) + 3) / 4 * 4;
    const auto destinationRange = (destinationBase + (retile ? tiledBytes : linearBytes) + 3) / 4 * 4;
    if (sourceRange > context.limits.maxStorageBufferRange || destinationRange > context.limits.maxStorageBufferRange) {
        const auto bands = OversizedBands(context, tileMode, elementBytes, layout, thick, true, window);
        for (const auto& band : bands) Dispatch(commands, tileMode, elementBytes, source, sourceOffset + (retile ? band.linearBase : band.tiledBase), destination, destinationOffset + (retile ? band.tiledBase : band.linearBase), layout, retile, slice, thick, band);
        if (!bands.empty()) return;
    }
    Require(sourceRange <= context.limits.maxStorageBufferRange && destinationRange <= context.limits.maxStorageBufferRange, "texture detiling buffer range exceeds device limits");
    const auto set = allocateSet();
    const VkDescriptorBufferInfo sourceInfo{source, sourceDescriptorOffset, sourceRange};
    const VkDescriptorBufferInfo destinationInfo{destination, destinationDescriptorOffset, destinationRange};
    std::array<VkWriteDescriptorSet, 2> writes{};
    writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].dstSet = set;
    writes[0].dstBinding = 0;
    writes[0].descriptorCount = 1;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[0].pBufferInfo = &sourceInfo;
    writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[1].dstSet = set;
    writes[1].dstBinding = 1;
    writes[1].descriptorCount = 1;
    writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[1].pBufferInfo = &destinationInfo;
    context.Resolved(&DeviceFunctions::updateDescriptorSets, "vkUpdateDescriptorSets")(context.device, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);
    context.BindComputePipeline(commands, target);
    context.Resolved(&DeviceFunctions::cmdBindDescriptorSets, "vkCmdBindDescriptorSets")(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelineLayout, 0, 1, &set, 0, nullptr);
    const bool words = MovesWholeWords(elementBytes, UsesEquation(mipMode, mipThick), retile, false);
    Push push{};
    push.srcBase = static_cast<std::uint32_t>(sourceBase);
    push.dstBase = static_cast<std::uint32_t>(destinationBase);
    push.width = !words ? layout.width : std::min(layout.width, window.columnBegin + (columnEnd - window.columnBegin + 7u) / 8u * 8u);
    push.height = layout.height;
    push.pitchBytes = layout.pitchBytes;
    push.blocksPerRow = layout.blocksPerRow;
    push.tail = layout.tail ? 1u : 0u;
    push.tailX = layout.tailX;
    push.tailY = layout.tailY;
    push.elementBytes = elementBytes;
    push.slice = slice;
    push.rangeBegin = window.rangeBegin;
    push.rangeEnd = window.rangeEnd;
    push.tiledBase = window.tiledBase;
    push.linearBase = window.linearBase;
    push.columnBegin = window.columnBegin;
    push.rowBegin = window.rowBegin;
    push.pipeBankXor = surfaceXor(tileMode, elementBytes, layout, slice, window.pipeBankXor);
    push.splitStride = layout.gcnSplitStride;
    context.Resolved(&DeviceFunctions::cmdPushConstants, "vkCmdPushConstants")(commands, pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(Push), &push);
    const auto groupColumns = words ? 8u * (4u / elementBytes) : 8u;
    const auto groupsX = (columnEnd - window.columnBegin + groupColumns - 1u) / groupColumns;
    const auto groupsY = (rowEnd - window.rowBegin + 7u) / 8u;
    context.Resolved(&DeviceFunctions::cmdDispatch, "vkCmdDispatch")(commands, groupsX, groupsY, 1);
}

void TextureDetiler::DispatchRepack(VkCommandBuffer commands, VkBuffer source, std::uint64_t sourceOffset, VkBuffer destination, std::uint64_t destinationOffset, std::uint64_t bytes, TextureRepack repack) {
    Require(commands != VK_NULL_HANDLE && source != VK_NULL_HANDLE && destination != VK_NULL_HANDLE, "a texel repack needs a command buffer and its buffers");
    const std::uint64_t texelBytes = RepackSourceBytes(repack);
    Require(bytes != 0 && bytes % texelBytes == 0 && sourceOffset % texelBytes == 0 && destinationOffset % 4u == sourceOffset % 4u, "a texel repack needs whole aligned texels");
    const auto alignment = std::max<VkDeviceSize>(context.limits.minStorageBufferOffsetAlignment, 4);
    const std::uint64_t destinationTexelBytes = RepackDestinationBytes(repack);
    const std::uint64_t limit = context.limits.maxStorageBufferRange;
    if (sourceOffset % alignment + bytes + 2u > limit || destinationOffset % alignment + bytes / texelBytes * destinationTexelBytes + 2u > limit) {
        const auto step = limit > alignment + 8u ? (limit - alignment - 8u) / std::max(texelBytes, destinationTexelBytes) * texelBytes / 8u * 8u : 0u;
        Require(step != 0u, "a texel repack does not fit the device's storage buffer range");
        if (bytes > step) {
            for (std::uint64_t done = 0; done < bytes; done += step) {
                DispatchRepack(commands, source, sourceOffset + done, destination, destinationOffset + done / texelBytes * destinationTexelBytes, std::min(step, bytes - done), repack);
            }
            return;
        }
    }
    const std::uint32_t skipLow = sourceOffset % 4u != 0u ? 1u : 0u;
    const std::uint32_t skipHigh = (sourceOffset + bytes) % 4u != 0u ? 1u : 0u;
    bytes += sourceOffset % 4u + 2u * skipHigh;
    sourceOffset -= sourceOffset % 4u;
    destinationOffset -= destinationOffset % 4u;
    if (repackPipeline == VK_NULL_HANDLE) {
        repackModule = CreateShaderModule(context, TEXTURE_REPACK_SPV, sizeof(TEXTURE_REPACK_SPV), "vkCreateShaderModule repack");
        VkPipelineShaderStageCreateInfo stage{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
        stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        stage.module = repackModule;
        stage.pName = "main";
        VkComputePipelineCreateInfo createInfo{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        createInfo.stage = stage;
        createInfo.layout = pipelineLayout;
        auto pipelineCacheLock = context.LockPipelineCacheForUse();
        Check(context.Function<PFN_vkCreateComputePipelines>("vkCreateComputePipelines")(context.device, context.pipelineCache, 1, &createInfo, nullptr, &repackPipeline), "vkCreateComputePipelines repack");
    }
    const auto sourceDescriptorOffset = sourceOffset - sourceOffset % alignment;
    const auto destinationDescriptorOffset = destinationOffset - destinationOffset % alignment;
    const auto sourceRange = sourceOffset - sourceDescriptorOffset + bytes;
    const auto destinationRange = destinationOffset - destinationDescriptorOffset + bytes / texelBytes * destinationTexelBytes;
    Require(sourceRange <= context.limits.maxStorageBufferRange && destinationRange <= context.limits.maxStorageBufferRange, "a texel repack exceeds the device's storage buffer range");
    const auto words = bytes / std::max<std::uint64_t>(texelBytes, 4u);
    if (skipLow != 0u || skipHigh != 0u) RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    constexpr std::uint64_t rowWords = 64u * 1024u;
    const auto rows = (words + rowWords - 1u) / rowWords;
    Require(words <= UINT32_MAX && rows <= context.limits.maxComputeWorkGroupCount[1], "a texel repack exceeds the device's dispatch limits");
    const auto set = allocateSet();
    const VkDescriptorBufferInfo sourceInfo{source, sourceDescriptorOffset, sourceRange};
    const VkDescriptorBufferInfo destinationInfo{destination, destinationDescriptorOffset, destinationRange};
    std::array<VkWriteDescriptorSet, 2> writes{};
    for (std::uint32_t index = 0; index < writes.size(); ++index) {
        writes[index].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[index].dstSet = set;
        writes[index].dstBinding = index;
        writes[index].descriptorCount = 1;
        writes[index].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[index].pBufferInfo = index == 0 ? &sourceInfo : &destinationInfo;
    }
    context.Resolved(&DeviceFunctions::updateDescriptorSets, "vkUpdateDescriptorSets")(context.device, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);
    context.BindComputePipeline(commands, repackPipeline);
    context.Resolved(&DeviceFunctions::cmdBindDescriptorSets, "vkCmdBindDescriptorSets")(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelineLayout, 0, 1, &set, 0, nullptr);
    const std::array<std::uint32_t, 7> push{static_cast<std::uint32_t>(sourceOffset - sourceDescriptorOffset), static_cast<std::uint32_t>(destinationOffset - destinationDescriptorOffset), static_cast<std::uint32_t>(words), static_cast<std::uint32_t>(std::min(words, rowWords)), static_cast<std::uint32_t>(repack), skipLow, skipHigh};
    context.Resolved(&DeviceFunctions::cmdPushConstants, "vkCmdPushConstants")(commands, pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), push.data());
    context.Resolved(&DeviceFunctions::cmdDispatch, "vkCmdDispatch")(commands, static_cast<std::uint32_t>((std::min(words, rowWords) + 63u) / 64u), static_cast<std::uint32_t>(rows), 1);
}

void TextureDetiler::DispatchDepthConvert(VkCommandBuffer commands, VkBuffer source, std::uint64_t sourceOffset, VkBuffer destination, std::uint64_t destinationOffset, std::uint32_t width, std::uint32_t rows, std::uint32_t sourceRowPitchBytes, std::uint32_t destinationRowPitchBytes, VkFormat depthFormat, bool toDepth, const std::function<void(std::function<void()>)>& registerValidation, bool useD16S8D24Lookup) {
    Require(static_cast<bool>(registerValidation), "a depth conversion needs a validation owner");
    Require(commands != VK_NULL_HANDLE && source != VK_NULL_HANDLE && destination != VK_NULL_HANDLE, "a depth conversion needs a command buffer and its buffers");
    Require(depthFormat == VK_FORMAT_D24_UNORM_S8_UINT || depthFormat == VK_FORMAT_D32_SFLOAT_S8_UINT, "a depth conversion needs D24_UNORM_S8_UINT or D32_SFLOAT_S8_UINT");
    Require(!useD16S8D24Lookup || (toDepth && depthFormat == VK_FORMAT_D24_UNORM_S8_UINT && d16S8D24Lookup != nullptr), "a D16S8-to-D24 lookup needs its prepared table and a forward D24 conversion");
    Require(width != 0 && rows != 0, "a depth conversion needs a non-empty rectangle");
    Require(sourceOffset % 4u == 0 && destinationOffset % 4u == 0, "a depth conversion needs word-aligned buffers");
    const std::uint32_t pairCount = (width + 1u) / 2u;
    const std::uint32_t sourceWordsInRow = toDepth ? pairCount : width;
    const std::uint32_t destinationWordsInRow = toDepth ? width : pairCount;
    Require(sourceRowPitchBytes % 4u == 0 && destinationRowPitchBytes % 4u == 0, "a depth conversion needs word-aligned rows");
    Require(sourceRowPitchBytes / 4u >= sourceWordsInRow && destinationRowPitchBytes / 4u >= destinationWordsInRow, "a depth conversion needs rows that hold their words");
    const std::uint32_t sourceWordsPerRow = sourceRowPitchBytes / 4u;
    const std::uint32_t destinationWordsPerRow = destinationRowPitchBytes / 4u;
    const std::uint32_t mode = (toDepth ? 0u : 2u) + (depthFormat == VK_FORMAT_D32_SFLOAT_S8_UINT ? 1u : 0u);
    if (depthConvertPipeline == VK_NULL_HANDLE) {
        if (depthConvertModule == VK_NULL_HANDLE) depthConvertModule = CreateShaderModule(context, DEPTH_CONVERT_SPV, sizeof(DEPTH_CONVERT_SPV), "vkCreateShaderModule depth convert");
        VkPipelineShaderStageCreateInfo stage{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
        stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        stage.module = depthConvertModule;
        stage.pName = "main";
        VkComputePipelineCreateInfo createInfo{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        createInfo.stage = stage;
        createInfo.layout = depthConvertPipelineLayout;
        auto pipelineCacheLock = context.LockPipelineCacheForUse();
        Check(context.Function<PFN_vkCreateComputePipelines>("vkCreateComputePipelines")(context.device, context.pipelineCache, 1, &createInfo, nullptr, &depthConvertPipeline), "vkCreateComputePipelines depth convert");
    }
    auto fault = std::make_shared<Buffer>(context, 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    std::memset(fault->Bytes().data(), 0, 4);
    const auto alignment = std::max<VkDeviceSize>(context.limits.minStorageBufferOffsetAlignment, 4);
    const auto sourceDescriptorOffset = sourceOffset - sourceOffset % alignment;
    const auto destinationDescriptorOffset = destinationOffset - destinationOffset % alignment;
    const auto sourceBase = (sourceOffset - sourceDescriptorOffset) / 4u;
    const auto destinationBase = (destinationOffset - destinationDescriptorOffset) / 4u;
    Require(sourceBase <= UINT32_MAX && destinationBase <= UINT32_MAX, "a depth conversion buffer offset exceeds the addressable range");
    const auto sourceRange = sourceBase * 4u + static_cast<std::uint64_t>(rows - 1u) * sourceRowPitchBytes + static_cast<std::uint64_t>(sourceWordsInRow) * 4u;
    const auto destinationRange = destinationBase * 4u + static_cast<std::uint64_t>(rows - 1u) * destinationRowPitchBytes + static_cast<std::uint64_t>(destinationWordsInRow) * 4u;
    Require(sourceRange <= context.limits.maxStorageBufferRange && destinationRange <= context.limits.maxStorageBufferRange, "a depth conversion exceeds the device's storage buffer range");
    const std::uint32_t groupsX = (pairCount + 7u) / 8u;
    const std::uint32_t groupsY = (rows + 7u) / 8u;
    Require(64u <= context.limits.maxComputeWorkGroupInvocations && groupsX <= context.limits.maxComputeWorkGroupCount[0] && groupsY <= context.limits.maxComputeWorkGroupCount[1], "a depth conversion exceeds the device's dispatch limits");
    const auto set = allocateFrom(depthConvertDescriptorSets, depthConvertDescriptorLayout, {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 64 * 4}}, "vkCreateDescriptorPool depth convert", "vkAllocateDescriptorSets depth convert", "vkResetDescriptorPool depth convert");
    const VkDescriptorBufferInfo sourceInfo{source, sourceDescriptorOffset, sourceRange};
    const VkDescriptorBufferInfo destinationInfo{destination, destinationDescriptorOffset, destinationRange};
    const VkDescriptorBufferInfo faultInfo{fault->Handle(), 0, 4};
    const VkDescriptorBufferInfo lookupInfo = useD16S8D24Lookup ? VkDescriptorBufferInfo{d16S8D24Lookup->Handle(), 0, d16S8D24Lookup->Size()} : sourceInfo;
    std::array<VkWriteDescriptorSet, 4> writes{};
    for (std::uint32_t index = 0; index < writes.size(); ++index) {
        writes[index].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[index].dstSet = set;
        writes[index].dstBinding = index;
        writes[index].descriptorCount = 1;
        writes[index].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[index].pBufferInfo = index == 0 ? &sourceInfo : index == 1 ? &destinationInfo : index == 2 ? &faultInfo : &lookupInfo;
    }
    context.Resolved(&DeviceFunctions::updateDescriptorSets, "vkUpdateDescriptorSets")(context.device, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);
    registerValidation([fault] {
        fault->Invalidate();
        std::uint32_t failed = 0;
        std::memcpy(&failed, fault->Bytes().data(), sizeof(failed));
        if (failed != 0) throw std::runtime_error("AGC graphics: a nonfinite D32 depth value cannot be converted to D16");
    });
    context.BindComputePipeline(commands, depthConvertPipeline);
    context.Resolved(&DeviceFunctions::cmdBindDescriptorSets, "vkCmdBindDescriptorSets")(commands, VK_PIPELINE_BIND_POINT_COMPUTE, depthConvertPipelineLayout, 0, 1, &set, 0, nullptr);
    const std::array<std::uint32_t, 8> push{static_cast<std::uint32_t>(sourceBase), static_cast<std::uint32_t>(destinationBase), pairCount, rows, sourceWordsPerRow, destinationWordsPerRow, width, useD16S8D24Lookup ? 4u : mode};
    context.Resolved(&DeviceFunctions::cmdPushConstants, "vkCmdPushConstants")(commands, depthConvertPipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), push.data());
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_HOST_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_HOST_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    context.Resolved(&DeviceFunctions::cmdDispatch, "vkCmdDispatch")(commands, groupsX, groupsY, 1);
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
}

std::uint32_t TextureDetiler::CmaskErrors() {
    if (cmaskErrors == nullptr) return 0;
    std::uint32_t codes = 0;
    std::memcpy(&codes, cmaskErrors->Bytes().data(), sizeof(codes));
    return codes;
}

void TextureDetiler::DispatchCmaskClear(VkCommandBuffer commands, VkBuffer cmask, std::uint64_t cmaskOffset, std::size_t cmaskBytes, VkImageView view, std::uint32_t width, std::uint32_t height, std::uint32_t elementBytes, const std::array<std::uint32_t, 2>& clearWords, bool write, std::uint32_t slice) {
    Require(commands != VK_NULL_HANDLE && cmask != VK_NULL_HANDLE && view != VK_NULL_HANDLE, "a CMASK clear needs a command buffer, the CMASK buffer and the target view");
    Require(elementBytes == 1 || elementBytes == 2 || elementBytes == 4 || elementBytes == 8, "a CMASK clear of this element size is not modeled");
    Require(cmaskOffset % 4 == 0 && cmaskBytes % 4 == 0 && cmaskBytes != 0, "a CMASK clear needs a word-aligned CMASK");
    if (cmaskPipeline == VK_NULL_HANDLE) {
        std::array<VkDescriptorSetLayoutBinding, 3> bindings{};
        for (std::uint32_t index = 0; index < bindings.size(); ++index) {
            bindings[index].binding = index;
            bindings[index].descriptorType = index == 2 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            bindings[index].descriptorCount = 1;
            bindings[index].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        }
        VkDescriptorSetLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        layoutInfo.bindingCount = static_cast<std::uint32_t>(bindings.size());
        layoutInfo.pBindings = bindings.data();
        Check(context.Function<PFN_vkCreateDescriptorSetLayout>("vkCreateDescriptorSetLayout")(context.device, &layoutInfo, nullptr, &cmaskDescriptorLayout), "vkCreateDescriptorSetLayout CMASK clear");
        const VkPushConstantRange pushRange{VK_SHADER_STAGE_COMPUTE_BIT, 0, 8 * sizeof(std::uint32_t)};
        VkPipelineLayoutCreateInfo pipelineLayoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pipelineLayoutInfo.setLayoutCount = 1;
        pipelineLayoutInfo.pSetLayouts = &cmaskDescriptorLayout;
        pipelineLayoutInfo.pushConstantRangeCount = 1;
        pipelineLayoutInfo.pPushConstantRanges = &pushRange;
        Check(context.Function<PFN_vkCreatePipelineLayout>("vkCreatePipelineLayout")(context.device, &pipelineLayoutInfo, nullptr, &cmaskPipelineLayout), "vkCreatePipelineLayout CMASK clear");
        VkShaderModule cmaskModule = CreateShaderModule(context, CMASK_CLEAR_SPV, sizeof(CMASK_CLEAR_SPV), "vkCreateShaderModule CMASK clear");
        VkComputePipelineCreateInfo pipelineInfo{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        pipelineInfo.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
        pipelineInfo.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        pipelineInfo.stage.module = cmaskModule;
        pipelineInfo.stage.pName = "main";
        pipelineInfo.layout = cmaskPipelineLayout;
        VkResult created;
        {
            auto pipelineCacheLock = context.LockPipelineCacheForUse();
            created = context.Function<PFN_vkCreateComputePipelines>("vkCreateComputePipelines")(context.device, context.pipelineCache, 1, &pipelineInfo, nullptr, &cmaskPipeline);
        }
        context.Function<PFN_vkDestroyShaderModule>("vkDestroyShaderModule")(context.device, cmaskModule, nullptr);
        Check(created, "vkCreateComputePipelines CMASK clear");
        cmaskErrors = std::make_unique<Buffer>(context, 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        std::memset(cmaskErrors->Bytes().data(), 0, 4);
    }
    const auto set = allocateFrom(cmaskDescriptorSets, cmaskDescriptorLayout, {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 64 * 2}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 64}}, "vkCreateDescriptorPool CMASK clear", "vkAllocateDescriptorSets CMASK clear", "vkResetDescriptorPool CMASK clear");
    const auto alignment = std::max<VkDeviceSize>(context.limits.minStorageBufferOffsetAlignment, 4);
    const auto descriptorOffset = cmaskOffset - cmaskOffset % alignment;
    const auto base = cmaskOffset - descriptorOffset;
    const VkDescriptorBufferInfo cmaskInfo{cmask, descriptorOffset, base + cmaskBytes};
    const VkDescriptorBufferInfo errorInfo{cmaskErrors->Handle(), 0, 4};
    const VkDescriptorImageInfo imageInfo{VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_GENERAL};
    std::array<VkWriteDescriptorSet, 3> writes{};
    for (std::uint32_t index = 0; index < writes.size(); ++index) {
        writes[index].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[index].dstSet = set;
        writes[index].dstBinding = index;
        writes[index].descriptorCount = 1;
        writes[index].descriptorType = index == 2 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    }
    writes[0].pBufferInfo = &cmaskInfo;
    writes[1].pBufferInfo = &errorInfo;
    writes[2].pImageInfo = &imageInfo;
    context.Resolved(&DeviceFunctions::updateDescriptorSets, "vkUpdateDescriptorSets")(context.device, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);
    const auto barrier = [&](VkPipelineStageFlags source, VkPipelineStageFlags destination, VkAccessFlags sourceAccess, VkAccessFlags destinationAccess) {
        VkMemoryBarrier memory{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        memory.srcAccessMask = sourceAccess;
        memory.dstAccessMask = destinationAccess;
        context.Resolved(&DeviceFunctions::cmdPipelineBarrier, "vkCmdPipelineBarrier")(commands, source, destination, 0, 1, &memory, 0, nullptr, 0, nullptr);
    };
    constexpr VkAccessFlags anyWrite = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT;
    constexpr VkAccessFlags anyAccess = anyWrite | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_HOST_READ_BIT | VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
    barrier(VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, anyWrite, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    context.BindComputePipeline(commands, cmaskPipeline);
    context.Resolved(&DeviceFunctions::cmdBindDescriptorSets, "vkCmdBindDescriptorSets")(commands, VK_PIPELINE_BIND_POINT_COMPUTE, cmaskPipelineLayout, 0, 1, &set, 0, nullptr);
    const std::uint32_t mask = elementBytes >= 4 ? 0xffffffffu : (1u << (elementBytes * 8u)) - 1u;
    const std::array<std::uint32_t, 8> push{static_cast<std::uint32_t>(base), width, height, (width + 1023u) / 1024u, clearWords[0] & mask, elementBytes == 8 ? clearWords[1] : 0u, write ? 1u : 0u, slice};
    context.Resolved(&DeviceFunctions::cmdPushConstants, "vkCmdPushConstants")(commands, cmaskPipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), push.data());
    context.Resolved(&DeviceFunctions::cmdDispatch, "vkCmdDispatch")(commands, (width + 7u) / 8u, (height + 7u) / 8u, 1);
    barrier(VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT, anyAccess);
    context.Resolved(&DeviceFunctions::cmdFillBuffer, "vkCmdFillBuffer")(commands, cmask, cmaskOffset, cmaskBytes, 0xffffffffu);
    barrier(VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, anyAccess);
}

void TextureDetiler::DispatchImage(VkCommandBuffer commands, TextureTileMode tileMode, std::uint32_t elementBytes, VkBuffer tiled, std::uint64_t tiledOffset, VkImageView view, const TileMipLayout& layout, bool retile, std::uint32_t slice, const DetileWindow& window) {
    Require(commands != VK_NULL_HANDLE, "texture detiling requires an active command buffer");
    Require(window.rangeBegin < window.rangeEnd && window.tiledBase <= window.rangeBegin, "texture detiling window is empty");
    Require(tiled != VK_NULL_HANDLE && view != VK_NULL_HANDLE, "texture detiling requires a tiled buffer and an image view");
    Require(ImageElementFormat(elementBytes) != VK_FORMAT_UNDEFINED, "unsupported element size for texture detiling through an image");
    std::uint32_t columnEnd = 0, rowEnd = 0;
    checkWindow(layout, window, columnEnd, rowEnd);
    const auto mipMode = MipTileMode(tileMode, layout);
    const auto target = pipeline(mipMode, elementBytes, retile, false, true, window.singleBlocks);
    const auto alignment = std::max<VkDeviceSize>(context.limits.minStorageBufferOffsetAlignment, 4);
    const auto descriptorOffset = tiledOffset - tiledOffset % alignment;
    const auto base = tiledOffset - descriptorOffset;
    Require(base <= UINT32_MAX, "texture detiling buffer offset exceeds addressable range");
    const std::uint64_t tiledBytes = window.rangeEnd == 0xffffffffu ? layout.tiledSize : std::min<std::uint64_t>(layout.tiledSize, window.rangeEnd) - window.tiledBase;
    const auto range = (base + tiledBytes + 3) / 4 * 4;
    if (range > context.limits.maxStorageBufferRange) {
        const auto bands = OversizedBands(context, tileMode, elementBytes, layout, false, false, window);
        for (const auto& band : bands) DispatchImage(commands, tileMode, elementBytes, tiled, tiledOffset + band.tiledBase, view, layout, retile, slice, band);
        if (!bands.empty()) return;
    }
    Require(range <= context.limits.maxStorageBufferRange, "texture detiling buffer range exceeds device limits");
    const auto set = allocateSet(true);
    const VkDescriptorBufferInfo bufferInfo{tiled, descriptorOffset, range};
    const VkDescriptorImageInfo imageInfo{VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_GENERAL};
    std::array<VkWriteDescriptorSet, 2> writes{};
    writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].dstSet = set;
    writes[0].dstBinding = 0;
    writes[0].descriptorCount = 1;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[0].pBufferInfo = &bufferInfo;
    writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[1].dstSet = set;
    writes[1].dstBinding = 1;
    writes[1].descriptorCount = 1;
    writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    writes[1].pImageInfo = &imageInfo;
    context.Resolved(&DeviceFunctions::updateDescriptorSets, "vkUpdateDescriptorSets")(context.device, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);
    context.BindComputePipeline(commands, target);
    context.Resolved(&DeviceFunctions::cmdBindDescriptorSets, "vkCmdBindDescriptorSets")(commands, VK_PIPELINE_BIND_POINT_COMPUTE, imagePipelineLayout, 0, 1, &set, 0, nullptr);
    const bool words = MovesWholeWords(elementBytes, UsesEquation(mipMode, false), retile, true);
    Push push{};
    push.srcBase = static_cast<std::uint32_t>(retile ? 0 : base);
    push.dstBase = static_cast<std::uint32_t>(retile ? base : 0);
    push.width = !words ? layout.width : std::min(layout.width, window.columnBegin + (columnEnd - window.columnBegin + 7u) / 8u * 8u);
    push.height = layout.height;
    push.pitchBytes = layout.pitchBytes;
    push.blocksPerRow = layout.blocksPerRow;
    push.tail = layout.tail ? 1u : 0u;
    push.tailX = layout.tailX;
    push.tailY = layout.tailY;
    push.elementBytes = elementBytes;
    push.slice = slice;
    push.rangeBegin = window.rangeBegin;
    push.rangeEnd = window.rangeEnd;
    push.tiledBase = window.tiledBase;
    push.linearBase = 0;
    push.columnBegin = window.columnBegin;
    push.rowBegin = window.rowBegin;
    push.pipeBankXor = surfaceXor(tileMode, elementBytes, layout, slice, window.pipeBankXor);
    push.splitStride = layout.gcnSplitStride;
    context.Resolved(&DeviceFunctions::cmdPushConstants, "vkCmdPushConstants")(commands, imagePipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(Push), &push);
    const auto groupColumns = words ? 8u * (4u / elementBytes) : 8u;
    const auto groupsX = (columnEnd - window.columnBegin + groupColumns - 1u) / groupColumns;
    const auto groupsY = (rowEnd - window.rowBegin + 7u) / 8u;
    context.Resolved(&DeviceFunctions::cmdDispatch, "vkCmdDispatch")(commands, groupsX, groupsY, 1);
}

void TextureDetiler::DispatchBc1Decode(VkCommandBuffer commands, VkBuffer source, std::uint64_t sourceOffset, VkBuffer destination, std::uint64_t destinationOffset, const TileMipLayout& layout) {
    Require(commands != VK_NULL_HANDLE && source != VK_NULL_HANDLE && destination != VK_NULL_HANDLE, "BC1 decode needs a command buffer and both buffers");
    Require(sourceOffset % 4u == 0u && destinationOffset % 4u == 0u, "BC1 decode needs word-aligned buffers");
    const auto pitch = static_cast<std::uint64_t>(layout.pitchBytes);
    const auto decodedPitch = pitch * 8u;
    const auto alignment = std::max<VkDeviceSize>(context.limits.minStorageBufferOffsetAlignment, 4);
    const auto range = context.limits.maxStorageBufferRange;
    Require(pitch % 8u == 0 && layout.width != 0 && layout.width <= pitch / 8u && layout.height != 0, "BC1 decode needs a valid block layout");
    Require(decodedPitch + alignment - 1u <= range, "a decoded BC1 block row exceeds the device's storage buffer range");
    const auto maxRows = static_cast<std::uint32_t>(std::min<VkDeviceSize>((range - alignment + 1u) / decodedPitch, context.limits.maxComputeWorkGroupCount[1]));

    if (bc1DecodePipeline == VK_NULL_HANDLE) {
        const auto create = context.Function<PFN_vkCreateComputePipelines>("vkCreateComputePipelines");
        const auto destroy = context.Function<PFN_vkDestroyShaderModule>("vkDestroyShaderModule");
        auto pipelineCacheLock = context.LockPipelineCacheForUse();
        const auto shader = CreateShaderModule(context, BC1_DECODE_SPV, sizeof(BC1_DECODE_SPV), "vkCreateShaderModule BC1 decode");
        VkComputePipelineCreateInfo info{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        info.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, shader, "main", nullptr};
        info.layout = pipelineLayout;
        const auto result = create(context.device, context.pipelineCache, 1, &info, nullptr, &bc1DecodePipeline);
        destroy(context.device, shader, nullptr);
        Check(result, "vkCreateComputePipelines BC1 decode");
    }

    context.BindComputePipeline(commands, bc1DecodePipeline);
    for (std::uint32_t row = 0; row < layout.height;) {
        const auto rows = std::min(layout.height - row, maxRows);
        const auto src = sourceOffset + row * pitch;
        const auto dst = destinationOffset + row * decodedPitch;
        const std::array<VkDescriptorBufferInfo, 2> buffers{{
            {source, src - src % alignment, src % alignment + rows * pitch},
            {destination, dst - dst % alignment, dst % alignment + rows * decodedPitch},
        }};
        const auto set = allocateSet();
        std::array<VkWriteDescriptorSet, 2> writes{};
        for (std::uint32_t index = 0; index < writes.size(); ++index) {
            writes[index] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, index, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &buffers[index], nullptr};
        }
        context.Resolved(&DeviceFunctions::updateDescriptorSets, "vkUpdateDescriptorSets")(context.device, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);
        context.Resolved(&DeviceFunctions::cmdBindDescriptorSets, "vkCmdBindDescriptorSets")(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelineLayout, 0, 1, &set, 0, nullptr);
        const std::array<std::uint32_t, 4> push{static_cast<std::uint32_t>(src % alignment), static_cast<std::uint32_t>(dst % alignment), layout.width, layout.pitchBytes / 8u};
        context.Resolved(&DeviceFunctions::cmdPushConstants, "vkCmdPushConstants")(commands, pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), push.data());
        context.Resolved(&DeviceFunctions::cmdDispatch, "vkCmdDispatch")(commands, (layout.width + 63u) / 64u, rows, 1);
        row += rows;
    }
}

}
