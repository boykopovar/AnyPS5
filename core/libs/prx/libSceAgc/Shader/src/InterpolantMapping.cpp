#include "prx/libSceAgc/Shader/include/InterpolantMapping.hpp"

#include <cstdio>
#include <array>
#include <stdexcept>
#include <string>
#include <vector>
#include <prx/libc/include/General.hpp>

#include "SceShaders.hpp"
#include "prx/libSceAgcDriver/Execution/include/ShaderPreparationScope.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgc/Shader/include/ShaderUtils.hpp"
#include "prx/libSceAgc/Shader/include/ShaderConstants.hpp"

namespace {

constexpr std::uint32_t InterpolantRegisterCount = 32;
constexpr std::uint32_t InterpolantF16HiOnly = 2;

using CreateInterpolantValueFn = std::uint32_t (*)(std::uint32_t psWord, const ShaderSemantic* gsSemantic);

std::uint32_t CreateInterpolantValue(std::uint32_t psWord, const ShaderSemantic* gsSemantic) {
    const std::uint32_t value = ((psWord & 0x00300000u) != 0)
        ? CreateInterpolantF16Value(psWord, gsSemantic)
        : CreateInterpolantNonF16Value(psWord, gsSemantic);

    return (gsSemantic == nullptr)
        ? CreateInterpolantDefaultValue(value, psWord)
        : CreateInterpolantMappingValue(value, psWord, ShaderSemanticWord(*gsSemantic));
}

std::uint32_t CreateInterpolantF16HiValue(std::uint32_t psWord, const ShaderSemantic* gsSemantic) {
    std::uint32_t value = ((psWord << 4u) & 0x03000000u) | 0x00080000u;
    if (gsSemantic == nullptr || (psWord & ShaderSemanticWord(*gsSemantic) & 0x00200000u) == 0) {
        value |= 0x00000020u;
    }
    value = ApplyInterpolantDefaultValueHi(value, psWord);
    value |= ((psWord >> 30u) & 0x3u) << 8u;
    if (gsSemantic == nullptr) {
        return value;
    }

    value |= (ShaderSemanticWord(*gsSemantic) >> 8u) & 0x1Fu;
    if ((psWord & 0x01400000u) != 0) {
        value |= 0x00000400u;
    }
    return value;
}

std::uint32_t CreateInterpolantValueSplitF16(std::uint32_t psWord, const ShaderSemantic* gsSemantic) {
    return (((psWord >> 20u) & 0x3u) == InterpolantF16HiOnly)
        ? CreateInterpolantF16HiValue(psWord, gsSemantic)
        : CreateInterpolantValue(psWord, gsSemantic);
}

std::uint32_t CreateInterpolantValueFlatDefault(std::uint32_t psWord, const ShaderSemantic* gsSemantic) {
    const std::uint32_t value = CreateInterpolantValue(psWord, gsSemantic);
    return ((psWord & 0x00700000u) == 0x00400000u) ? (value | 0x00000020u) : value;
}

std::uint32_t ApplyInterpolantDefaultValue0100(std::uint32_t value, std::uint32_t psWord) {
    value &= ~0x00000300u;
    value |= ((psWord >> 28u) & 0x3u) << 8u;
    return value;
}

Shader ReadShader(const Shader* shader, const char* fn) {
    Shader copy{};
    if (!GuestCopyIn_nid_no_patch(&copy, shader, sizeof(copy))) GuestFault_nid_no_patch(fn);
    return copy;
}

std::vector<ShaderSemantic> ReadSemantics(const ShaderSemantic* semantics, std::uint32_t count, const char* fn) {
    std::vector<ShaderSemantic> copy(count);
    if (count != 0 && !GuestCopyIn_nid_no_patch(copy.data(), semantics, copy.size() * sizeof(ShaderSemantic))) GuestFault_nid_no_patch(fn);
    return copy;
}

int CreateInterpolantMapping(const char* fn, ShaderRegister* regs, const Shader* gs, const Shader* ps, CreateInterpolantValueFn createValue, bool fillIdentityTail) {
    if (ps == nullptr && !fillIdentityTail) GuestFault_nid_no_patch(fn);
    const Shader pixel = ps != nullptr ? ReadShader(ps, fn) : Shader{};
    const std::uint32_t inputCount = pixel.num_input_semantics;
    if (inputCount > InterpolantRegisterCount) {
        throw std::runtime_error(std::string(fn) + ": input semantic count exceeds 32");
    }
    std::array<ShaderRegister, InterpolantRegisterCount> values{};
    const std::uint32_t count = fillIdentityTail ? InterpolantRegisterCount : inputCount;
    if (inputCount != 0) {
        Shader geometry = ReadShader(gs, fn);
        const auto inputs = ReadSemantics(pixel.input_semantics, inputCount, fn);
        const auto outputs = ReadSemantics(geometry.output_semantics, geometry.num_output_semantics, fn);
        geometry.output_semantics = const_cast<ShaderSemantic*>(outputs.data());
        for (std::uint32_t i = 0; i < inputCount; ++i) {
            const ShaderSemantic* gsSemantic = FindOutputSemantic(&geometry, inputs[i].semantic);
            SetInterpolantRegister(values.data(), i, createValue(ShaderSemanticWord(inputs[i]), gsSemantic));
        }
    } else if (Shader unused{}; ps == nullptr || !GuestCopyIn_nid_no_patch(&unused, gs, sizeof(unused))) {
        gs = nullptr;
    }
    if (fillIdentityTail) FillIdentityInterpolants(values.data(), inputCount);

    {
        AgcDriver::ShaderPreparationScope transaction({gs, ps});
        if (ps != nullptr) {
            AgcDriverResolveShaderAbi_nid_postfix(ps, {values.data(), count}, {});
            if (gs != nullptr) AgcDriverResolveGraphicsAbi_nid_postfix(gs, ps, 0);
        }
        transaction.Commit();
    }
    if (count != 0 && !GuestCopyOut_nid_no_patch(regs, values.data(), count * sizeof(ShaderRegister))) GuestFault_nid_no_patch(fn);
    return 0;
}

}

extern "C" {

int APS5_VABI sceAgcCreateInterpolantMapping_0100(ShaderRegister* regs, const Shader* gs, const Shader* ps) {
    return CreateInterpolantMapping(__func__, regs, gs, ps, CreateInterpolantValue, true);
}

int APS5_VABI sceAgcUpdateInterpolantMapping_0100(ShaderRegister* regs, const Shader* vs, const Shader* ps) {
    const Shader pixel = ReadShader(ps, __func__);
    if (pixel.num_input_semantics > InterpolantRegisterCount) {
        throw std::runtime_error(std::string(__func__) + ": input semantic count exceeds 32");
    }
    if (pixel.num_input_semantics == 0) return 0;
    Shader vertex = ReadShader(vs, __func__);
    const auto inputs = ReadSemantics(pixel.input_semantics, pixel.num_input_semantics, __func__);
    const auto outputs = ReadSemantics(vertex.output_semantics, vertex.num_output_semantics, __func__);
    vertex.output_semantics = const_cast<ShaderSemantic*>(outputs.data());
    std::array<ShaderRegister, InterpolantRegisterCount> values{};
    for (std::uint32_t i = 0; i < pixel.num_input_semantics; ++i) {
        const ShaderSemantic& psSemantic = inputs[i];
        const std::uint32_t psWord = ShaderSemanticWord(psSemantic);
        const ShaderSemantic* vsSemantic = FindOutputSemantic(&vertex, psSemantic.semantic);
        SetInterpolantRegister(values.data(), i, ApplyInterpolantDefaultValue0100(CreateInterpolantValue(psWord, vsSemantic), psWord));
    }
    if (!GuestCopyOut_nid_no_patch(regs, values.data(), pixel.num_input_semantics * sizeof(ShaderRegister))) GuestFault_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceAgcCreateInterpolantMapping_10000(ShaderRegister* regs, const Shader* gs, const Shader* ps) {
    return CreateInterpolantMapping(__func__, regs, gs, ps, CreateInterpolantValueSplitF16, true);
}

int APS5_VABI sceAgcUpdateInterpolantMapping_10000(ShaderRegister* regs, const Shader* gs, const Shader* ps) {
    return CreateInterpolantMapping(__func__, regs, gs, ps, CreateInterpolantValueSplitF16, false);
}

int APS5_VABI sceAgcCreateInterpolantMapping_nid_postfix(ShaderRegister* regs, const Shader* gs, const Shader* ps) {
    return CreateInterpolantMapping(__func__, regs, gs, ps, CreateInterpolantValueFlatDefault, true);
}

int APS5_VABI sceAgcUpdateInterpolantMapping_nid_postfix(ShaderRegister* regs, const Shader* gs, const Shader* ps) {
    return CreateInterpolantMapping(__func__, regs, gs, ps, CreateInterpolantValueFlatDefault, false);
}

}
