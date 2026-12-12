#include "prx/libSceAgc/Shader/include/InterpolantMapping.hpp"

#include <cstdio>
#include <array>
#include <algorithm>
#include <shared_mutex>
#include <stdexcept>
#include <unordered_map>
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

struct InterpolantCacheEntry {
    std::array<ShaderRegister, 32> values;
    std::uint32_t count;
};

std::shared_mutex interpolantCacheMutex;
std::unordered_map<std::uint64_t, InterpolantCacheEntry> interpolantCache;

std::uint64_t HashInterpolantInputs(const Shader* gs, const Shader* ps, CreateInterpolantValueFn createValue, bool fillIdentityTail) {
    std::uint64_t h = 0xcbf29ce484222325ULL;
    auto feed = [&](std::uint64_t v) {
        for (unsigned i = 0; i < 8; ++i) {
            h ^= static_cast<std::uint8_t>(v >> (i * 8));
            h *= 0x100000001b3ULL;
        }
    };
    feed(reinterpret_cast<std::uintptr_t>(createValue));
    feed(fillIdentityTail ? 1u : 0u);
    feed(ps->num_input_semantics);
    for (std::uint32_t i = 0; i < ps->num_input_semantics; ++i)
        feed(ShaderSemanticWord(ps->input_semantics[i]));
    feed(gs->num_output_semantics);
    if (gs->output_semantics != nullptr) {
        for (std::uint16_t i = 0; i < gs->num_output_semantics; ++i)
            feed(ShaderSemanticWord(gs->output_semantics[i]));
    }
    return h;
}

int CreateInterpolantMapping(const char* fn, ShaderRegister* regs, const Shader* gs, const Shader* ps, CreateInterpolantValueFn createValue, bool fillIdentityTail) {
    if (regs == nullptr) {
        throw std::runtime_error(std::string(fn) + ": regs is null");
    }
    if (ps == nullptr && !fillIdentityTail) {
        throw std::runtime_error(std::string(fn) + ": ps is null");
    }
    if (ps != nullptr && ps->num_input_semantics > 32) {
        throw std::runtime_error(std::string(fn) + ": input semantic count exceeds 32");
    }

    std::uint64_t cacheKey = 0;
    bool cacheable = ps != nullptr && ps->num_input_semantics != 0 && ps->input_semantics != nullptr &&
                     gs != nullptr && (gs->num_output_semantics == 0 || gs->output_semantics != nullptr);
    if (cacheable) {
        cacheKey = HashInterpolantInputs(gs, ps, createValue, fillIdentityTail);
        std::shared_lock lock(interpolantCacheMutex);
        auto it = interpolantCache.find(cacheKey);
        if (it != interpolantCache.end()) {
            std::copy_n(it->second.values.begin(), it->second.count, regs);
            return 0;
        }
    }

    AgcDriver::ShaderPreparationScope transaction({ps != nullptr ? gs : nullptr, ps});
    std::array<ShaderRegister, 32> values{};
    auto* output = regs;
    regs = values.data();
    if (ps == nullptr || ps->num_input_semantics == 0) {
        const std::uint32_t count = fillIdentityTail ? InterpolantRegisterCount : 0;
        if (fillIdentityTail) FillIdentityInterpolants(regs, 0);
        if (ps != nullptr) {
            AgcDriverResolveShaderAbi_nid_postfix(ps, {regs, count}, {});
            if (gs != nullptr) AgcDriverResolveGraphicsAbi_nid_postfix(gs, ps, 0);
        }
        transaction.Commit();
        std::copy_n(values.begin(), count, output);
        return 0;
    }

    if (ps->num_input_semantics != 0 && ps->input_semantics == nullptr) {
        throw std::runtime_error(std::string(fn) + ": ps->input_semantics is null but num_input_semantics != 0");
    }

    if (ps->num_input_semantics > InterpolantRegisterCount) {
        throw std::runtime_error(std::string(fn) + ": ps->num_input_semantics exceeds the interpolant register count");
    }

    if (gs == nullptr) {
        throw std::runtime_error(std::string(fn) + ": gs is null");
    }

    if (gs->num_output_semantics != 0 && gs->output_semantics == nullptr) {
        throw std::runtime_error(std::string(fn) + ": gs->output_semantics is null but num_output_semantics != 0");
    }

    for (std::uint32_t i = 0; i < ps->num_input_semantics; ++i) {
        const ShaderSemantic& psSemantic = ps->input_semantics[i];
        const ShaderSemantic* gsSemantic = FindOutputSemantic(gs, psSemantic.semantic);
        SetInterpolantRegister(regs, i, createValue(ShaderSemanticWord(psSemantic), gsSemantic));
    }

    const std::uint32_t count = fillIdentityTail ? InterpolantRegisterCount : ps->num_input_semantics;
    if (fillIdentityTail) FillIdentityInterpolants(regs, ps->num_input_semantics);
    AgcDriverResolveShaderAbi_nid_postfix(ps, {regs, count}, {});
    AgcDriverResolveGraphicsAbi_nid_postfix(gs, ps, 0);
    transaction.Commit();
    if (cacheable) {
        std::unique_lock lock(interpolantCacheMutex);
        interpolantCache.try_emplace(cacheKey, InterpolantCacheEntry{values, count});
    }
    std::copy_n(values.begin(), count, output);
    return 0;
}

}

extern "C" {

int APS5_VABI sceAgcCreateInterpolantMapping_0100(ShaderRegister* regs, const Shader* gs, const Shader* ps) {
    return CreateInterpolantMapping(__func__, regs, gs, ps, CreateInterpolantValue, true);
}

int APS5_VABI sceAgcUpdateInterpolantMapping_0100(ShaderRegister* regs, const Shader* vs, const Shader* ps) {
    if (regs == nullptr) {
        throw std::runtime_error(std::string(__func__) + ": regs is null");
    }
    if (ps == nullptr) {
        throw std::runtime_error(std::string(__func__) + ": ps is null");
    }
    Shader pixel{};
    if (!GuestCopyIn_nid_no_patch(&pixel, ps, sizeof(pixel))) {
        throw std::runtime_error(std::string(__func__) + ": ps is not readable");
    }
    if (pixel.num_input_semantics > InterpolantRegisterCount) {
        throw std::runtime_error(std::string(__func__) + ": input semantic count exceeds 32");
    }
    if (pixel.num_input_semantics == 0) {
        return 0;
    }
    if (pixel.input_semantics == nullptr) {
        throw std::runtime_error(std::string(__func__) + ": ps->input_semantics is null but num_input_semantics != 0");
    }
    if (vs == nullptr) {
        throw std::runtime_error(std::string(__func__) + ": vs is null");
    }
    Shader vertex{};
    if (!GuestCopyIn_nid_no_patch(&vertex, vs, sizeof(vertex))) {
        throw std::runtime_error(std::string(__func__) + ": vs is not readable");
    }
    if (vertex.num_output_semantics != 0 && vertex.output_semantics == nullptr) {
        throw std::runtime_error(std::string(__func__) + ": vs->output_semantics is null but num_output_semantics != 0");
    }
    std::array<ShaderSemantic, InterpolantRegisterCount> inputs{};
    std::vector<ShaderSemantic> outputs(vertex.output_semantics != nullptr ? vertex.num_output_semantics : 0u);
    if (!GuestCopyIn_nid_no_patch(inputs.data(), pixel.input_semantics, pixel.num_input_semantics * sizeof(ShaderSemantic)) || !GuestCopyIn_nid_no_patch(outputs.data(), vertex.output_semantics, outputs.size() * sizeof(ShaderSemantic))) {
        throw std::runtime_error(std::string(__func__) + ": shader semantics are not readable");
    }
    vertex.output_semantics = outputs.data();
    std::array<ShaderRegister, InterpolantRegisterCount> values{};
    for (std::uint32_t i = 0; i < pixel.num_input_semantics; ++i) {
        const ShaderSemantic& psSemantic = inputs[i];
        const std::uint32_t psWord = ShaderSemanticWord(psSemantic);
        const ShaderSemantic* vsSemantic = FindOutputSemantic(&vertex, psSemantic.semantic);
        SetInterpolantRegister(values.data(), i, ApplyInterpolantDefaultValue0100(CreateInterpolantValue(psWord, vsSemantic), psWord));
    }
    if (!GuestCopyOut_nid_no_patch(regs, values.data(), pixel.num_input_semantics * sizeof(ShaderRegister))) {
        throw std::runtime_error(std::string(__func__) + ": regs is not writable");
    }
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
