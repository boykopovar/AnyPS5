#include "prx/libSceAgc/Shader/include/LinkShaders.hpp"
#include "SceShaders.hpp"
#include "prx/libSceAgc/Shader/include/PrimState.hpp"
#include "prx/libSceAgc/Shader/include/InterpolantMapping.hpp"
#include "prx/libSceAgc/Shader/include/ShaderConstants.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <iostream>

namespace {
std::array<ShaderRegister, 2> preparedContext;
std::array<ShaderRegister, 3> preparedPrimitive;
std::size_t stageCount = 0;
std::array<const Shader*, 2> linkedStages{};
std::size_t linkedStageCount = 0;
std::size_t linkedContextCount = 0;
unsigned preparations = 0;
unsigned mappings = 0;
unsigned links = 0;
bool rejectLink = false;
const Shader* mappedPixel = nullptr;

void Require(bool condition) {
    if (!condition) throw std::runtime_error("shader helper preparation mismatch");
}

void OptionalGeometryOutputRegister(ShaderSpecialRegs& special, const Shader& vertex, const Shader& hull) {
    using namespace ShaderRegs;
    special.vgt_gs_out_prim_type = {};
    std::array<ShaderRegister, 2> noGeometryContext{};
    Require(sceAgcCreatePrimState(noGeometryContext.data(), nullptr, nullptr, &vertex, 7) == 0);
    Require(noGeometryContext[0].offset == VGT_SHADER_STAGES_EN && noGeometryContext[1].offset == VGT_GS_OUT_PRIM_TYPE && noGeometryContext[1].value == static_cast<std::uint32_t>(GsOutputPrimitiveType::Rectangle2D));
    bool rejectedMissingHullOutput = false;
    try { static_cast<void>(sceAgcCreatePrimState(noGeometryContext.data(), nullptr, &hull, &vertex, 7)); }
    catch (const std::runtime_error&) { rejectedMissingHullOutput = true; }
    Require(rejectedMissingHullOutput);
    special.vgt_shader_stages_en.value = VGT_SHADER_STAGES_GS_BIT;
    bool rejectedMissingGeometryOutput = false;
    try { static_cast<void>(sceAgcCreatePrimState(noGeometryContext.data(), nullptr, nullptr, &vertex, 7)); }
    catch (const std::runtime_error&) { rejectedMissingGeometryOutput = true; }
    Require(rejectedMissingGeometryOutput);
    special.vgt_shader_stages_en.value = 0;
    special.vgt_gs_out_prim_type = {VGT_GS_OUT_PRIM_TYPE, 2};
}

void HandBuiltUserVgprRegister() {
    using namespace ShaderRegs;
    ShaderSpecialRegs handBuilt{};
    handBuilt.ge_cntl = {GE_CNTL, 0x100u};
    handBuilt.vgt_shader_stages_en = {VGT_SHADER_STAGES_EN, 0x2412010u};
    handBuilt.vgt_gs_out_prim_type = {0x2ceu, 2};
    handBuilt.ge_user_vgpr_en = {GE_USER_VGPR1, 0};
    Shader preRaster{};
    preRaster.type = static_cast<std::uint8_t>(ShaderBinaryType::Gs);
    preRaster.specials = &handBuilt;
    std::array<ShaderRegister, 2> context{};
    std::array<ShaderRegister, 3> primitive{};
    preparations = 0;
    Require(sceAgcCreatePrimState(context.data(), primitive.data(), nullptr, &preRaster, 4) == 0);
    Require(context[0].offset == VGT_SHADER_STAGES_EN && context[0].value == 0x2412010u && context[1].offset == VGT_GS_OUT_PRIM_TYPE && context[1].value == static_cast<std::uint32_t>(GsOutputPrimitiveType::Triangles));
    Require(primitive[0].offset == GE_CNTL && primitive[0].value == 0x100u && primitive[1].offset == GE_USER_VGPR1 && primitive[1].value == 0 && primitive[2].offset == VGT_PRIMITIVE_TYPE && primitive[2].value == 4);
    Require(preparations == 1 && stageCount == 1 && preparedPrimitive[1].offset == GE_USER_VGPR1 && preparedPrimitive[1].value == 0);
    handBuilt.ge_cntl.offset = 0x25cu;
    std::string message;
    try { static_cast<void>(sceAgcCreatePrimState(context.data(), primitive.data(), nullptr, &preRaster, 4)); }
    catch (const std::runtime_error& error) { message = error.what(); }
    Require(message.find("GE_CNTL") != std::string::npos && message.find("0x25c") != std::string::npos);
}

void UpdatedPrimitiveType() {
    using namespace ShaderRegs;
    std::array<ShaderRegister, 2> context{ShaderRegister{VGT_SHADER_STAGES_EN, 0x2412010u}, ShaderRegister{VGT_GS_OUT_PRIM_TYPE, 0xa5a5a5a0u}};
    std::array<ShaderRegister, 3> primitive{ShaderRegister{GE_CNTL, 0x100u}, ShaderRegister{GE_USER_VGPR1, 0}, ShaderRegister{VGT_PRIMITIVE_TYPE, 0x5a5a5a40u}};
    Require(sceAgcUpdatePrimState(context.data(), primitive.data(), static_cast<std::uint32_t>(PrimitiveType::LineStrip)) == 0);
    Require(context[1].value == (0xa5a5a5a0u | static_cast<std::uint32_t>(GsOutputPrimitiveType::Lines)) && primitive[2].value == (0x5a5a5a40u | 3u));
    Require(context[0].offset == VGT_SHADER_STAGES_EN && context[0].value == 0x2412010u && context[1].offset == VGT_GS_OUT_PRIM_TYPE);
    Require(primitive[0].value == 0x100u && primitive[1].value == 0 && primitive[2].offset == VGT_PRIMITIVE_TYPE);
    Require(sceAgcUpdatePrimState(context.data(), nullptr, static_cast<std::uint32_t>(PrimitiveType::RectList)) == 0);
    Require(context[1].value == (0xa5a5a5a0u | static_cast<std::uint32_t>(GsOutputPrimitiveType::Rectangle2D)) && primitive[2].value == (0x5a5a5a40u | 3u));
    Require(sceAgcUpdatePrimState(nullptr, primitive.data(), static_cast<std::uint32_t>(PrimitiveType::TriStrip)) == 0);
    Require(context[1].value == (0xa5a5a5a0u | static_cast<std::uint32_t>(GsOutputPrimitiveType::Rectangle2D)) && primitive[2].value == (0x5a5a5a40u | 6u));
    for (const auto stage : {VGT_SHADER_STAGES_GS_BIT, VGT_SHADER_STAGES_HS_BIT}) {
        context[0].value = 0x2412010u | stage;
        const auto kept = context[1].value;
        Require(sceAgcUpdatePrimState(context.data(), primitive.data(), static_cast<std::uint32_t>(PrimitiveType::PointList)) == 0);
        Require(context[1].value == kept && primitive[2].value == (0x5a5a5a40u | 1u));
    }
}

template <typename TAction>
void RequireRejected(TAction action) {
    bool rejected = false;
    try { action(); }
    catch (const std::runtime_error&) { rejected = true; }
    Require(rejected);
}

template <typename TAction>
void RequireFault(TAction action) {
    bool faulted = false;
    try { action(); }
    catch (const GuestFaultError&) { faulted = true; }
    Require(faulted);
}

void UnmappedPrimStatePointers(const Shader& vertex) {
    using namespace ShaderRegs;
    auto* unmappedShader = reinterpret_cast<const Shader*>(std::uintptr_t{0x10});
    auto* unmappedRegs = reinterpret_cast<ShaderRegister*>(std::uintptr_t{0x10});
    std::array<ShaderRegister, 2> context{ShaderRegister{0xdeadbeef, 0xdeadbeef}, ShaderRegister{0xdeadbeef, 0xdeadbeef}};
    std::array<ShaderRegister, 3> primitive{ShaderRegister{0xdeadbeef, 0xdeadbeef}, ShaderRegister{0xdeadbeef, 0xdeadbeef}, ShaderRegister{0xdeadbeef, 0xdeadbeef}};
    preparations = 0;
    for (const Shader* gs : {static_cast<const Shader*>(nullptr), unmappedShader}) {
        RequireFault([&] { sceAgcCreatePrimState(context.data(), primitive.data(), nullptr, gs, 7); });
        RequireFault([&] { sceAgcCreatePrimState(context.data(), nullptr, nullptr, gs, 7); });
        RequireFault([&] { sceAgcCreatePrimState(nullptr, primitive.data(), nullptr, gs, 7); });
    }
    RequireRejected([&] { sceAgcCreatePrimState(context.data(), primitive.data(), unmappedShader, &vertex, 7); });
    Shader unreadableSpecials = vertex;
    unreadableSpecials.specials = reinterpret_cast<ShaderSpecialRegs*>(std::uintptr_t{0x10});
    RequireRejected([&] { sceAgcCreatePrimState(context.data(), primitive.data(), nullptr, &unreadableSpecials, 7); });
    Require(preparations == 0);
    for (const auto value : context) Require(value.value == 0xdeadbeef);
    for (const auto value : primitive) Require(value.value == 0xdeadbeef);
    static const std::array<ShaderRegister, 2> readOnlyContext{ShaderRegister{VGT_SHADER_STAGES_EN, 0}, ShaderRegister{VGT_GS_OUT_PRIM_TYPE, 0}};
    static const std::array<ShaderRegister, 3> readOnlyPrimitive{ShaderRegister{GE_CNTL, 0}, ShaderRegister{GE_USER_VGPR_EN, 0}, ShaderRegister{VGT_PRIMITIVE_TYPE, 0}};
    auto* readOnlyContextRegs = const_cast<ShaderRegister*>(readOnlyContext.data());
    auto* readOnlyPrimitiveRegs = const_cast<ShaderRegister*>(readOnlyPrimitive.data());
    RequireRejected([&] { sceAgcCreatePrimState(unmappedRegs, nullptr, nullptr, &vertex, 7); });
    RequireRejected([&] { sceAgcCreatePrimState(nullptr, unmappedRegs, nullptr, &vertex, 7); });
    RequireRejected([&] { sceAgcCreatePrimState(readOnlyContextRegs, nullptr, nullptr, &vertex, 7); });
    RequireRejected([&] { sceAgcCreatePrimState(nullptr, readOnlyPrimitiveRegs, nullptr, &vertex, 7); });
    RequireRejected([&] { sceAgcUpdatePrimState(unmappedRegs, nullptr, static_cast<std::uint32_t>(PrimitiveType::LineStrip)); });
    RequireRejected([&] { sceAgcUpdatePrimState(nullptr, unmappedRegs, static_cast<std::uint32_t>(PrimitiveType::LineStrip)); });
    RequireRejected([&] { sceAgcUpdatePrimState(readOnlyContextRegs, nullptr, static_cast<std::uint32_t>(PrimitiveType::LineStrip)); });
    RequireRejected([&] { sceAgcUpdatePrimState(nullptr, readOnlyPrimitiveRegs, static_cast<std::uint32_t>(PrimitiveType::LineStrip)); });
    Require(readOnlyContext[1].value == 0 && readOnlyPrimitive[2].value == 0);
    preparations = 0;
    RequireRejected([&] { sceAgcCreatePrimState(context.data(), readOnlyPrimitiveRegs, nullptr, &vertex, 7); });
    RequireRejected([&] { sceAgcCreatePrimState(context.data(), unmappedRegs, nullptr, &vertex, 7); });
    RequireRejected([&] { sceAgcCreatePrimState(readOnlyContextRegs, primitive.data(), nullptr, &vertex, 7); });
    RequireRejected([&] { sceAgcCreatePrimState(unmappedRegs, primitive.data(), nullptr, &vertex, 7); });
    Require(preparations == 0);
    for (const auto value : context) Require(value.value == 0xdeadbeef);
    for (const auto value : primitive) Require(value.value == 0xdeadbeef);
    Require(readOnlyContext[1].value == 0 && readOnlyPrimitive[2].value == 0);
}
}

extern "C" void AgcDriverResolveGraphicsStagesAbi_nid_postfix(std::span<const Shader* const> stages, std::span<const ShaderRegister> context, std::span<const ShaderRegister> primitive) {
    Require((context.size() == 2 || context.size() == 34) && primitive.size() == 3);
    if (context.size() == 2) {
        std::copy(context.begin(), context.end(), preparedContext.begin());
        std::copy(primitive.begin(), primitive.end(), preparedPrimitive.begin());
        stageCount = stages.size();
    } else {
        Require(stages.size() == 2);
        std::copy(stages.begin(), stages.end(), linkedStages.begin());
        linkedStageCount = stages.size();
        linkedContextCount = context.size();
    }
    ++preparations;
}

extern "C" void AgcDriverResolveShaderAbi_nid_postfix(const Shader* shader, std::span<const ShaderRegister> context, std::span<const ShaderRegister> primitive) {
    Require(context.size() == 32 && primitive.empty());
    mappedPixel = shader;
    ++mappings;
}

extern "C" void AgcDriverResolveGraphicsAbi_nid_postfix(const Shader* vertex, const Shader* pixel, std::uint32_t primitiveType) {
    if (rejectLink) throw std::runtime_error("injected link failure");
    Require(vertex != nullptr && pixel == mappedPixel && (primitiveType == 0 || primitiveType == 7));
    ++links;
}

int main() {
    try {
        using namespace ShaderRegs;
        ShaderSpecialRegs special{};
        special.vgt_shader_stages_en = {VGT_SHADER_STAGES_EN, 0};
        special.vgt_gs_out_prim_type = {VGT_GS_OUT_PRIM_TYPE, 2};
        special.ge_cntl = {GE_CNTL, 0x123};
        special.ge_user_vgpr_en = {GE_USER_VGPR_EN, 7};
        Shader vertex{};
        vertex.type = static_cast<std::uint8_t>(ShaderBinaryType::Gs);
        vertex.specials = &special;
        Shader hull{};
        hull.type = static_cast<std::uint8_t>(ShaderBinaryType::Hs);
        hull.specials = &special;
        Shader pixel{};
        pixel.type = static_cast<std::uint8_t>(ShaderBinaryType::Ps);
        ShaderSemantic input{};
        input.semantic = 9;
        pixel.input_semantics = &input;
        std::array<ShaderRegister, 32> interpolants{};
        for (const auto count : {0u, 1u}) {
            pixel.num_input_semantics = count;
            for (const bool primitiveFirst : {false, true}) {
                for (unsigned outputs = 1; outputs <= 3; ++outputs) {
                    for (const auto* hs : {static_cast<const Shader*>(nullptr), static_cast<const Shader*>(&hull)}) {
                        preparations = mappings = links = 0;
                        std::array<ShaderRegister, 3> context{};
                        std::array<ShaderRegister, 4> primitive{};
                        context.back().value = primitive.back().value = 0xdeadbeef;
                        const auto prepare = [&] { Require(sceAgcCreatePrimState(outputs & 1 ? context.data() : nullptr, outputs & 2 ? primitive.data() : nullptr, hs, &vertex, 7) == 0); };
                        if (primitiveFirst) prepare();
                        Require(sceAgcCreateInterpolantMapping_0100(interpolants.data(), &vertex, &pixel) == 0);
                        if (!primitiveFirst) prepare();
                        Require(preparations == 1 && mappings == 1 && links == 1 && stageCount == (hs ? 2u : 1u));
                        Require(preparedContext[0].offset == VGT_SHADER_STAGES_EN && preparedContext[1].offset == VGT_GS_OUT_PRIM_TYPE);
                        Require(preparedPrimitive[0].value == 0x123 && preparedPrimitive[1].value == 7 && preparedPrimitive[2].value == 7);
                        Require(context.back().value == 0xdeadbeef && primitive.back().value == 0xdeadbeef);
                        for (unsigned i = 0; i < 2; ++i) Require(context[i].value == (outputs & 1 ? preparedContext[i].value : 0));
                        for (unsigned i = 0; i < 3; ++i) Require(primitive[i].value == (outputs & 2 ? preparedPrimitive[i].value : 0));
                    }
                }
            }
        }
        preparations = 0;
        std::array<ShaderRegister, 2> patchContext{};
        std::array<ShaderRegister, 3> patchPrimitive{};
        Require(sceAgcCreatePrimState(patchContext.data(), patchPrimitive.data(), nullptr, &vertex, 9) == 0);
        Require(preparations == 0 && patchContext[0].offset == VGT_SHADER_STAGES_EN && patchContext[0].value == 0 && patchPrimitive[2].offset == VGT_PRIMITIVE_TYPE && patchPrimitive[2].value == 9);
        ShaderSpecialRegs hullSpecial = special;
        hullSpecial.vgt_shader_stages_en.value = VGT_SHADER_STAGES_HS_BIT;
        hull.specials = &hullSpecial;
        Require(sceAgcCreatePrimState(patchContext.data(), patchPrimitive.data(), &hull, &vertex, 4) == 0);
        Require(preparations == 0 && patchContext[0].value == VGT_SHADER_STAGES_HS_BIT && patchPrimitive[2].value == 4);
        Require(sceAgcCreatePrimState(patchContext.data(), patchPrimitive.data(), &hull, &vertex, 9) == 0);
        Require(preparations == 1 && stageCount == 2 && preparedContext[0].value == VGT_SHADER_STAGES_HS_BIT && preparedPrimitive[2].value == 9 && patchPrimitive[2].value == 9);
        hull.specials = &special;
        std::array<ShaderRegister, 34> linkedContext{};
        std::array<ShaderRegister, 3> linkedPrimitive{};
        for (auto& value : linkedContext) value.value = 0xdeadbeef;
        for (auto& value : linkedPrimitive) value.value = 0xdeadbeef;
        for (auto& value : interpolants) value.value = 0xdeadbeef;
        rejectLink = true;
        bool rejected = false;
        try { sceAgcLinkShaders(linkedContext.data(), linkedPrimitive.data(), nullptr, &vertex, &pixel, 7); }
        catch (const std::runtime_error&) { rejected = true; }
        Require(rejected);
        for (const auto value : linkedContext) Require(value.value == 0xdeadbeef);
        for (const auto value : linkedPrimitive) Require(value.value == 0xdeadbeef);
        rejected = false;
        try { sceAgcCreateInterpolantMapping_0100(interpolants.data(), &vertex, &pixel); }
        catch (const std::runtime_error&) { rejected = true; }
        Require(rejected);
        for (const auto value : interpolants) Require(value.value == 0xdeadbeef);
        rejectLink = false;
        pixel.num_input_semantics = 33;
        rejected = false;
        try { sceAgcCreateInterpolantMapping_0100(interpolants.data(), &vertex, &pixel); }
        catch (const std::runtime_error&) { rejected = true; }
        Require(rejected);
        for (const auto value : interpolants) Require(value.value == 0xdeadbeef);
        pixel.num_input_semantics = 1;
        preparations = mappings = links = 0;
        linkedStageCount = linkedContextCount = 0;
        Require(sceAgcLinkShaders(linkedContext.data(), linkedPrimitive.data(), nullptr, &vertex, &pixel, 7) == 0);
        Require(preparations == 2 && linkedStageCount == 2 && linkedContextCount == linkedContext.size());
        Require(linkedStages[0] == &vertex && linkedStages[1] == &pixel);
        preparations = mappings = links = 0;
        Require(sceAgcCreatePrimState(nullptr, nullptr, nullptr, nullptr, 7) == 0);
        Require(sceAgcCreateInterpolantMapping_0100(interpolants.data(), &vertex, nullptr) == 0);
        Require(preparations == 0 && mappings == 0 && links == 0);
        OptionalGeometryOutputRegister(special, vertex, hull);
        HandBuiltUserVgprRegister();
        UpdatedPrimitiveType();
        UnmappedPrimStatePointers(vertex);
        LibcRunShutdown_nid_postfix();
        std::cout << "shader helper preparation tests passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        try { LibcRunShutdown_nid_postfix(); } catch (...) {}
        return 1;
    }
}
