#include "prx/libSceAgc/Misc/include/ShaderFusion.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <map>
#include <mutex>
#include <stdexcept>
#include <span>
#include <string>
#include <cstdint>
#include <cstddef>
#include <utility>
#include <vector>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceAgc/Shader/include/ShaderConstants.hpp"
#include "prx/libSceAgc/Shader/include/ShaderUtils.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"

namespace {

using namespace ShaderRegs;

constexpr int GRAPHICS5_ERROR_INVALID_SHADER_HALVES = static_cast<int>(0x8a6c0008u);
constexpr std::uint32_t SPI_SHADER_PGM_RSRC1_GS = 0x08Au;
constexpr std::uint32_t SPI_SHADER_PGM_RSRC2_GS = 0x08Bu;
constexpr std::uint32_t SPI_SHADER_PGM_CHKSUM_HS = 0x100u;
constexpr std::uint32_t SPI_SHADER_PGM_RSRC1_HS = 0x10Au;
constexpr std::uint32_t SPI_SHADER_PGM_RSRC2_HS = 0x10Bu;
constexpr std::uint32_t SCodeEnd = 0xbf9f0000u;
constexpr std::uint32_t SNop = 0xbf800000u;
constexpr std::uint32_t SGetpcMask = 0xff80ff00u;
constexpr std::uint32_t SGetpc = 0xbe801f00u;
constexpr std::uint32_t SSetpcS6 = 0xbe802006u;
constexpr std::uint32_t SSwappcNullS6 = 0xbefd2106u;
constexpr std::size_t FusedCodeAlignment = 256;
constexpr char TrailerMagic[8] = {'b', 'a', 'r', 'e', 'f', 'o', 'o', 't'};
constexpr std::size_t TrailerCodeBytesOffset = sizeof(TrailerMagic) + 3 * sizeof(std::uint32_t);
constexpr std::uint32_t Rsrc1VgprMask = 0x3fu;
constexpr std::uint32_t Rsrc2OffchipLdsEnable = 1u << 18u;
constexpr std::uint32_t Rsrc2UserSgprMask = (0x1fu << 1u) | (1u << 27u);

bool ValidHalves(const Shader* front, const Shader* back) {
    const auto frontType = static_cast<ShaderBinaryType>(front->type);
    const auto backType = static_cast<ShaderBinaryType>(back->type);
    return (frontType == ShaderBinaryType::GsFront && backType == ShaderBinaryType::GsBack) ||
           (frontType == ShaderBinaryType::HsFront && backType == ShaderBinaryType::HsBack);
}

bool CopyHalfHeaders(const Shader* front, const Shader* back, Shader& frontHeader, Shader& backHeader) {
    return GuestCopyIn_nid_no_patch(&frontHeader, front, sizeof(Shader)) && GuestCopyIn_nid_no_patch(&backHeader, back, sizeof(Shader));
}

bool GeometryHalves(const Shader* front) {
    return static_cast<ShaderBinaryType>(front->type) == ShaderBinaryType::GsFront;
}

ShaderRegister& FindRegister(ShaderRegister* regs, std::uint32_t count, std::uint32_t offset, std::uint32_t occurrence = 0) {
    for (std::uint32_t i = 0; regs != nullptr && i < count; ++i) {
        if (regs[i].offset == offset && occurrence-- == 0) return regs[i];
    }
    throw std::runtime_error("sceAgcFuseShaderHalves_0200: shader half lacks register " + std::to_string(offset));
}

void MergeMax(ShaderRegister& dst, const ShaderRegister& src, std::uint32_t shift, std::uint32_t mask) {
    const auto field = std::max((dst.value >> shift) & mask, (src.value >> shift) & mask);
    dst.value = (dst.value & ~(mask << shift)) | (field << shift);
}

struct GeometryLayout {
    std::uint32_t frontBytes;
    std::size_t constantsOffset;
    std::size_t constantsBytes;
    std::size_t constantsSource;
    std::vector<std::pair<std::size_t, std::uint32_t>> literals;
    std::size_t backOffset;
    std::size_t codeBytes;
    std::vector<ShaderRegister> sh;
    std::vector<ShaderRegister> cx;
    std::size_t headerOffset;
    std::size_t shOffset;
    std::size_t cxOffset;
    std::size_t specialsOffset;
    std::size_t inputsOffset;
    std::size_t outputsOffset;
    std::size_t userDataOffset;
    std::size_t directOffset;
    std::array<std::size_t, 4> sharpOffsets;
    std::size_t totalBytes;
};

[[noreturn]] void Fail(const char* function, const std::string& message) {
    throw std::runtime_error(std::string(function) + ": " + message);
}

std::size_t AlignUp(std::size_t value, std::size_t alignment) {
    return (value + alignment - 1) & ~(alignment - 1);
}

void ValidateGeometryHalf(const char* function, const Shader* shader) {
    if (shader->file_header != SHADER_FILE_HEADER_MAGIC || shader->version != SHADER_VERSION) Fail(function, "invalid shader header or version");
    if (shader->code == nullptr || shader->shader_size == 0 || (shader->shader_size & 3u) != 0) Fail(function, "invalid shader half code");
    if ((shader->num_sh_registers != 0 && shader->sh_registers == nullptr) || (shader->num_cx_registers != 0 && shader->cx_registers == nullptr)) Fail(function, "shader half registers missing");
}

struct FrontProgram {
    std::uint32_t programBytes;
    std::uint32_t codeBytes;
    std::size_t trailer;
};

FrontProgram FrontProgramBytes(const char* function, const Shader* front) {
    const auto* bytes = static_cast<const std::uint8_t*>(const_cast<const void*>(front->code));
    const std::size_t size = front->shader_size;
    if (size < TrailerCodeBytesOffset + sizeof(std::uint32_t)) Fail(function, "front half has no program trailer");
    std::size_t trailer = size;
    for (std::size_t offset = size - TrailerCodeBytesOffset - sizeof(std::uint32_t) + 1; offset-- > 0;) {
        if (std::memcmp(bytes + offset, TrailerMagic, sizeof(TrailerMagic)) == 0) {
            trailer = offset;
            break;
        }
    }
    if (trailer == size) Fail(function, "front half has no program trailer");
    std::uint32_t codeBytes = 0;
    std::memcpy(&codeBytes, bytes + trailer + TrailerCodeBytesOffset, sizeof(codeBytes));
    if (codeBytes == 0 || (codeBytes & 3u) != 0 || codeBytes > trailer) Fail(function, "front half trailer has an invalid code size");
    std::size_t end = codeBytes / 4;
    const auto word = [&](std::size_t index) {
        std::uint32_t value = 0;
        std::memcpy(&value, bytes + index * 4, sizeof(value));
        return value;
    };
    while (end > 0 && word(end - 1) == SCodeEnd) --end;
    if (end == 0 || (word(end - 1) != SSetpcS6 && word(end - 1) != SSwappcNullS6)) Fail(function, "front half does not end with s_setpc_b64 s[6:7] or s_swappc_b64 null, s[6:7]");
    return {static_cast<std::uint32_t>((end - 1) * 4), codeBytes, trailer};
}

std::vector<std::pair<std::size_t, std::uint32_t>> ConstantLiterals(const char* function, const Shader* front, std::uint32_t programBytes, std::size_t constants, std::size_t constantsBytes, std::size_t moved) {
    const auto* bytes = static_cast<const std::uint8_t*>(const_cast<const void*>(front->code));
    const auto word = [&](std::size_t index) {
        std::uint32_t value = 0;
        std::memcpy(&value, bytes + index * 4, sizeof(value));
        return value;
    };
    std::vector<std::pair<std::size_t, std::uint32_t>> literals;
    const std::size_t words = programBytes / 4;
    const std::span<const std::uint32_t> code(reinterpret_cast<const std::uint32_t*>(bytes), words);
    const auto length = [&](std::size_t index) -> std::size_t {
        const auto count = AgcDriverInstructionWords_nid_postfix(code, static_cast<std::uint32_t>(index));
        if (count == 0) Fail(function, "front half with an embedded constant buffer holds an instruction that cannot be decoded at word " + std::to_string(index));
        return count;
    };
    for (std::size_t i = 0; i < words; i += length(i)) {
        if ((word(i) & SGetpcMask) != SGetpc) continue;
        const auto reg = (word(i) >> 16u) & 0x7fu;
        if (i + 3 >= words || word(i + 1) != (0x80000000u | (reg << 16u) | (reg << 8u) | 0xffu) || word(i + 3) != (0x82000000u | ((reg + 1u) << 16u) | ((reg + 1u) << 8u) | 0x80u)) {
            Fail(function, "front half reads its embedded constant buffer through an s_getpc_b64 not followed by s_add_u32 with a literal and s_addc_u32 0");
        }
        const auto target = (i + 1) * 4 + std::size_t{word(i + 2)};
        if (target < programBytes) continue;
        if (target < constants || target >= constants + constantsBytes) Fail(function, "front half's s_getpc_b64 offset points outside its program and embedded constant buffer");
        literals.emplace_back((i + 2) * 4, static_cast<std::uint32_t>(word(i + 2) + (moved - constants)));
    }
    return literals;
}

std::array<std::uint32_t, 2> mergeGeometryResources(std::uint32_t frontRsrc1, std::uint32_t frontRsrc2, std::uint32_t backRsrc1, std::uint32_t backRsrc2) {
    const auto frontVgprs = ((frontRsrc1 & Rsrc1VgprMask) + 1u) * 4u;
    const auto backVgprs = ((backRsrc1 & Rsrc1VgprMask) + 1u) * 4u;
    const auto frontTotal = frontVgprs + (frontRsrc2 >> 28u) * 8u;
    const auto backTotal = backVgprs + (backRsrc2 >> 28u) * 8u;
    const auto maxTotal = std::max(frontTotal, backTotal);
    const auto shared = std::max(frontVgprs, backVgprs) >= maxTotal ? 0u : (maxTotal - std::min(frontTotal, backTotal) + 7u) / 64u;
    const auto vgprs = std::max(frontRsrc1 & Rsrc1VgprMask, backRsrc1 & Rsrc1VgprMask);
    const auto rsrc1Field = std::max((frontRsrc1 >> 29u) & 3u, (backRsrc1 >> 29u) & 3u);
    const auto rsrc2Field = std::max((frontRsrc2 >> 16u) & 3u, (backRsrc2 >> 16u) & 3u);
    const auto rsrc1 = (backRsrc1 & ~(Rsrc1VgprMask | (3u << 29u))) | vgprs | (rsrc1Field << 29u);
    const auto rsrc2 = (backRsrc2 & ~(0xf0000000u | (3u << 16u) | Rsrc2UserSgprMask | Rsrc2OffchipLdsEnable)) | ((shared & 15u) << 28u) | (rsrc2Field << 16u) | (frontRsrc2 & (Rsrc2UserSgprMask | Rsrc2OffchipLdsEnable));
    return {rsrc1, rsrc2};
}

const ShaderRegister* FindHalfRegister(const Shader* shader, std::uint32_t offset) {
    for (std::uint32_t i = 0; i < shader->num_sh_registers; ++i) {
        if (shader->sh_registers[i].offset == offset) return &shader->sh_registers[i];
    }
    return nullptr;
}

GeometryLayout ComputeGeometryLayout(const char* function, const Shader* front, const Shader* back) {
    ValidateGeometryHalf(function, back);
    ValidateGeometryHalf(function, front);
    GeometryLayout layout{};
    const auto program = FrontProgramBytes(function, front);
    layout.frontBytes = program.programBytes;
    layout.backOffset = AlignUp(layout.frontBytes, FusedCodeAlignment);
    layout.codeBytes = layout.backOffset + back->shader_size;
    layout.constantsBytes = std::size_t{front->embedded_constant_buffer_size_dqw} * 16u;
    if (layout.constantsBytes != 0) {
        layout.constantsSource = program.codeBytes;
        if (layout.constantsSource + layout.constantsBytes > program.trailer) Fail(function, "front half's embedded constant buffer runs into its program trailer");
        layout.constantsOffset = AlignUp(layout.codeBytes, 16);
        layout.literals = ConstantLiterals(function, front, layout.frontBytes, layout.constantsSource, layout.constantsBytes, layout.constantsOffset);
        layout.codeBytes = layout.constantsOffset + layout.constantsBytes;
    }
    const auto* frontRsrc1 = FindHalfRegister(front, SPI_SHADER_PGM_RSRC1_GS);
    const auto* frontRsrc2 = FindHalfRegister(front, SPI_SHADER_PGM_RSRC2_GS);
    if (frontRsrc1 == nullptr || frontRsrc2 == nullptr) Fail(function, "front half has no GS resource registers");
    const auto* backRsrc1 = FindHalfRegister(back, SPI_SHADER_PGM_RSRC1_GS);
    const auto* backRsrc2 = FindHalfRegister(back, SPI_SHADER_PGM_RSRC2_GS);
    if (backRsrc1 == nullptr || backRsrc2 == nullptr) Fail(function, "back half has no GS resource registers");
    const auto resources = mergeGeometryResources(frontRsrc1->value, frontRsrc2->value, backRsrc1->value, backRsrc2->value);
    layout.sh.assign(back->sh_registers, back->sh_registers + back->num_sh_registers);
    for (auto& reg : layout.sh) {
        if (reg.offset == SPI_SHADER_PGM_RSRC1_GS) reg.value = resources[0];
        else if (reg.offset == SPI_SHADER_PGM_RSRC2_GS) reg.value = resources[1];
    }
    layout.cx.assign(back->cx_registers, back->cx_registers + back->num_cx_registers);
    if (layout.sh.size() > 0xff || layout.cx.size() > 0xff) Fail(function, "fused register count exceeds the shader header");
    layout.headerOffset = AlignUp(layout.codeBytes, alignof(Shader));
    layout.shOffset = AlignUp(layout.headerOffset + sizeof(Shader), alignof(ShaderRegister));
    layout.cxOffset = layout.shOffset + layout.sh.size() * sizeof(ShaderRegister);
    layout.specialsOffset = AlignUp(layout.cxOffset + layout.cx.size() * sizeof(ShaderRegister), alignof(ShaderSpecialRegs));
    layout.inputsOffset = AlignUp(layout.specialsOffset + back->special_sizes_bytes, alignof(ShaderSemantic));
    layout.outputsOffset = layout.inputsOffset + front->num_input_semantics * sizeof(ShaderSemantic);
    layout.userDataOffset = AlignUp(layout.outputsOffset + back->num_output_semantics * sizeof(ShaderSemantic), alignof(ShaderUserData));
    auto end = layout.userDataOffset + (back->user_data != nullptr ? sizeof(ShaderUserData) : 0);
    layout.directOffset = AlignUp(end, alignof(std::uint16_t));
    if (back->user_data != nullptr) end = layout.directOffset + back->user_data->direct_resource_count * sizeof(std::uint16_t);
    for (std::size_t i = 0; i < layout.sharpOffsets.size(); ++i) {
        layout.sharpOffsets[i] = AlignUp(end, alignof(ShaderSharp));
        if (back->user_data != nullptr) end = layout.sharpOffsets[i] + back->user_data->sharp_resource_count[i] * sizeof(ShaderSharp);
    }
    layout.totalBytes = end;
    return layout;
}

void SetProgramAddress(std::vector<ShaderRegister>& regs, std::uint32_t loOffset, std::uint64_t address) {
    for (std::size_t i = 0; i + 1 < regs.size(); ++i) {
        if (regs[i].offset != loOffset || regs[i + 1].offset != loOffset + 1u) continue;
        regs[i].value = static_cast<std::uint32_t>(address >> 8u);
        regs[i + 1].value = (regs[i + 1].value & 0xFFFFFF00u) | static_cast<std::uint32_t>((address >> 40u) & 0xFFu);
        return;
    }
    throw std::runtime_error("sceAgcFuseShaderHalves_0200: back half has no program address register pair");
}

struct FusedProgram {
    std::vector<std::uint8_t> storage;
    Shader* header;
};

std::mutex FusedProgramsMutex;
std::map<std::vector<std::uint8_t>, FusedProgram> FusedPrograms;

void AppendBytes(std::vector<std::uint8_t>& bytes, const void* data, std::size_t size) {
    if (size == 0) return;
    const auto* begin = static_cast<const std::uint8_t*>(data);
    bytes.insert(bytes.end(), begin, begin + size);
}

std::vector<std::uint8_t> FusionKey(const Shader* front, const Shader* back, const GeometryLayout& layout) {
    std::vector<std::uint8_t> key;
    constexpr auto headerBytes = offsetof(Shader, num_sh_registers) + sizeof(Shader::num_sh_registers);
    AppendBytes(key, front, headerBytes);
    AppendBytes(key, back, headerBytes);
    AppendBytes(key, const_cast<const void*>(front->code), layout.frontBytes);
    AppendBytes(key, const_cast<const void*>(back->code), back->shader_size);
    if (layout.constantsBytes != 0) AppendBytes(key, static_cast<const std::uint8_t*>(const_cast<const void*>(front->code)) + layout.constantsSource, layout.constantsBytes);
    AppendBytes(key, layout.sh.data(), layout.sh.size() * sizeof(ShaderRegister));
    AppendBytes(key, layout.cx.data(), layout.cx.size() * sizeof(ShaderRegister));
    AppendBytes(key, back->specials, back->special_sizes_bytes);
    AppendBytes(key, front->input_semantics, front->num_input_semantics * sizeof(ShaderSemantic));
    AppendBytes(key, back->output_semantics, back->num_output_semantics * sizeof(ShaderSemantic));
    if (back->user_data == nullptr) return key;
    AppendBytes(key, back->user_data, offsetof(ShaderUserData, sharp_resource_count) + sizeof(ShaderUserData::sharp_resource_count));
    AppendBytes(key, back->user_data->direct_resource_offset, back->user_data->direct_resource_count * sizeof(std::uint16_t));
    for (std::size_t i = 0; i < layout.sharpOffsets.size(); ++i) AppendBytes(key, back->user_data->sharp_resource_offset[i], back->user_data->sharp_resource_count[i] * sizeof(ShaderSharp));
    return key;
}

FusedProgram BuildFusedProgram(const char* fn, const Shader* front, const Shader* back, GeometryLayout& layout) {
    FusedProgram program{std::vector<std::uint8_t>(layout.totalBytes + FusedCodeAlignment - 1), nullptr};
    const auto storage = reinterpret_cast<std::uintptr_t>(program.storage.data());
    const auto base = AlignUp(storage, FusedCodeAlignment);
    if ((base & SHADER_BASE_ALIGN_MASK) != 0) Fail(fn, "fused shader memory is not a valid program address");
    auto* memory = program.storage.data() + (base - storage);
    std::memcpy(memory, const_cast<const void*>(front->code), layout.frontBytes);
    for (std::size_t offset = layout.frontBytes; offset < layout.backOffset; offset += sizeof(SNop)) std::memcpy(memory + offset, &SNop, sizeof(SNop));
    std::memcpy(memory + layout.backOffset, const_cast<const void*>(back->code), back->shader_size);
    if (layout.constantsBytes != 0) {
        for (std::size_t offset = layout.backOffset + back->shader_size; offset < layout.constantsOffset; ++offset) memory[offset] = 0;
        std::memcpy(memory + layout.constantsOffset, static_cast<const std::uint8_t*>(const_cast<const void*>(front->code)) + layout.constantsSource, layout.constantsBytes);
        for (const auto& [offset, literal] : layout.literals) std::memcpy(memory + offset, &literal, sizeof(literal));
    }
    SetProgramAddress(layout.sh, SPI_SHADER_PGM_LO_GS, base + layout.backOffset);
    if (PatchProgramAddressRegister(layout.sh.data(), static_cast<std::uint32_t>(layout.sh.size()), static_cast<std::uint8_t>(ShaderBinaryType::Gs), base) != 0) Fail(fn, "fused program address patch failed");
    auto* sh = reinterpret_cast<ShaderRegister*>(memory + layout.shOffset);
    auto* cx = reinterpret_cast<ShaderRegister*>(memory + layout.cxOffset);
    auto* specials = reinterpret_cast<ShaderSpecialRegs*>(memory + layout.specialsOffset);
    auto* inputs = reinterpret_cast<ShaderSemantic*>(memory + layout.inputsOffset);
    auto* outputs = reinterpret_cast<ShaderSemantic*>(memory + layout.outputsOffset);
    std::memcpy(sh, layout.sh.data(), layout.sh.size() * sizeof(ShaderRegister));
    std::memcpy(cx, layout.cx.data(), layout.cx.size() * sizeof(ShaderRegister));
    if (back->special_sizes_bytes != 0) std::memcpy(specials, back->specials, back->special_sizes_bytes);
    if (front->num_input_semantics != 0) std::memcpy(inputs, front->input_semantics, front->num_input_semantics * sizeof(ShaderSemantic));
    if (back->num_output_semantics != 0) std::memcpy(outputs, back->output_semantics, back->num_output_semantics * sizeof(ShaderSemantic));
    Shader fused = *back;
    if (back->user_data != nullptr) {
        auto* userData = reinterpret_cast<ShaderUserData*>(memory + layout.userDataOffset);
        *userData = *back->user_data;
        auto* direct = reinterpret_cast<std::uint16_t*>(memory + layout.directOffset);
        if (userData->direct_resource_count != 0) std::memcpy(direct, back->user_data->direct_resource_offset, userData->direct_resource_count * sizeof(std::uint16_t));
        userData->direct_resource_offset = userData->direct_resource_count != 0 ? direct : nullptr;
        for (std::size_t i = 0; i < layout.sharpOffsets.size(); ++i) {
            auto* sharps = reinterpret_cast<ShaderSharp*>(memory + layout.sharpOffsets[i]);
            if (userData->sharp_resource_count[i] != 0) std::memcpy(sharps, back->user_data->sharp_resource_offset[i], userData->sharp_resource_count[i] * sizeof(ShaderSharp));
            userData->sharp_resource_offset[i] = userData->sharp_resource_count[i] != 0 ? sharps : nullptr;
        }
        fused.user_data = userData;
    }
    fused.header_size = static_cast<std::uint32_t>(layout.totalBytes - layout.headerOffset);
    fused.code = memory;
    fused.sh_registers = sh;
    fused.cx_registers = layout.cx.empty() ? nullptr : cx;
    fused.specials = back->special_sizes_bytes != 0 ? specials : nullptr;
    fused.input_semantics = front->num_input_semantics != 0 ? inputs : nullptr;
    fused.output_semantics = back->num_output_semantics != 0 ? outputs : nullptr;
    fused.shader_size = static_cast<std::uint32_t>(layout.codeBytes);
    fused.num_input_semantics = front->num_input_semantics;
    fused.scratch_size_dw_per_thread = std::max(front->scratch_size_dw_per_thread, back->scratch_size_dw_per_thread);
    fused.type = static_cast<std::uint8_t>(ShaderBinaryType::Gs);
    fused.num_sh_registers = static_cast<std::uint8_t>(layout.sh.size());
    fused.num_cx_registers = static_cast<std::uint8_t>(layout.cx.size());
    program.header = reinterpret_cast<Shader*>(memory + layout.headerOffset);
    *program.header = fused;
    AgcDriverRegisterShader_nid_postfix(program.header);
    return program;
}

void StoreFusedShader(const char* fn, Shader* fused_result, void* scratch_mem, const Shader& fused, const ShaderRegister* registers, std::size_t registerCount) {
    const std::size_t registerBytes = registerCount * sizeof(ShaderRegister);
    const GuestArena::HostWrite registerGuard(scratch_mem, registerBytes);
    const GuestArena::HostWrite outputGuard(fused_result, sizeof(Shader));
    if (!registerGuard.Open() || !outputGuard.Open() || !GuestWritable_nid_no_patch(scratch_mem, registerBytes) ||
        !GuestWritable_nid_no_patch(fused_result, sizeof(Shader))) {
        throw std::invalid_argument(std::string(fn) + ": invalid argument");
    }
    std::memcpy(scratch_mem, registers, registerBytes);
    std::memcpy(fused_result, &fused, sizeof(Shader));
}

struct HullInPlace {
    std::vector<ShaderRegister> original;
    std::vector<ShaderRegister> fused;
};

std::mutex HullTablesMutex;
std::map<std::vector<std::uint8_t>, std::vector<ShaderRegister>> HullTables;
std::map<const Shader*, HullInPlace> HullFusedInPlace;

std::vector<ShaderRegister> HullBackInputs(const Shader* back, const Shader& backHeader) {
    std::vector<ShaderRegister> current(backHeader.sh_registers, backHeader.sh_registers + backHeader.num_sh_registers);
    std::lock_guard lock(HullTablesMutex);
    const auto found = HullFusedInPlace.find(back);
    if (found != HullFusedInPlace.end() && found->second.fused.size() == current.size() &&
        std::memcmp(found->second.fused.data(), current.data(), current.size() * sizeof(ShaderRegister)) == 0) {
        return found->second.original;
    }
    return current;
}

std::vector<std::uint8_t> HullKey(const Shader* front, const Shader* back, const Shader& frontHeader, const std::vector<ShaderRegister>& backInputs) {
    std::vector<std::uint8_t> key;
    const auto frontAddress = reinterpret_cast<std::uintptr_t>(front);
    const auto backAddress = reinterpret_cast<std::uintptr_t>(back);
    const auto frontCode = reinterpret_cast<std::uintptr_t>(frontHeader.code);
    const std::uint32_t frontCount = frontHeader.num_sh_registers;
    const auto backCount = static_cast<std::uint32_t>(backInputs.size());
    AppendBytes(key, &frontAddress, sizeof(frontAddress));
    AppendBytes(key, &backAddress, sizeof(backAddress));
    AppendBytes(key, &frontCode, sizeof(frontCode));
    AppendBytes(key, &frontCount, sizeof(frontCount));
    AppendBytes(key, &backCount, sizeof(backCount));
    AppendBytes(key, frontHeader.sh_registers, std::size_t{frontCount} * sizeof(ShaderRegister));
    AppendBytes(key, backInputs.data(), backInputs.size() * sizeof(ShaderRegister));
    return key;
}

int StoreHullWithoutScratch(Shader* fused_result, const Shader* front, const Shader* back, const Shader& frontHeader, Shader fusedHeader,
                            const std::vector<ShaderRegister>& backInputs, std::vector<ShaderRegister> registers) {
    constexpr auto fn = "sceAgcFuseShaderHalves_0200";
    auto* target = const_cast<ShaderRegister*>(fusedHeader.sh_registers);
    const std::size_t bytes = std::size_t{fusedHeader.num_sh_registers} * sizeof(ShaderRegister);
    const GuestArena::HostWrite outputGuard(fused_result, sizeof(Shader));
    if (!outputGuard.Open() || !GuestWritable_nid_no_patch(fused_result, sizeof(Shader))) throw std::invalid_argument(std::string(fn) + ": invalid argument");
    std::lock_guard lock(HullTablesMutex);
    auto& table = HullTables.try_emplace(HullKey(front, back, frontHeader, backInputs)).first->second;
    if (table.empty()) table = std::move(registers);
    const GuestArena::HostWrite guard(target, bytes);
    if (guard.Open() && GuestWritable_nid_no_patch(target, bytes)) {
        std::memcpy(target, table.data(), bytes);
        HullFusedInPlace[back] = HullInPlace{backInputs, table};
    } else {
        fusedHeader.sh_registers = table.data();
    }
    std::memcpy(fused_result, &fusedHeader, sizeof(Shader));
    return 0;
}

int FuseGeometryHalves(Shader* fused_result, const Shader* front, const Shader* back, void* scratch_mem) {
    constexpr auto fn = "sceAgcFuseShaderHalves_0200";
    if (scratch_mem == nullptr) Fail(fn, "geometry halves need fused shader memory");
    auto layout = ComputeGeometryLayout(fn, front, back);
    auto key = FusionKey(front, back, layout);
    std::lock_guard lock(FusedProgramsMutex);
    auto found = FusedPrograms.find(key);
    if (found == FusedPrograms.end()) found = FusedPrograms.emplace(std::move(key), BuildFusedProgram(fn, front, back, layout)).first;
    Shader fused = *found->second.header;
    const ShaderRegister* const cachedRegisters = fused.sh_registers;
    fused.sh_registers = static_cast<ShaderRegister*>(scratch_mem);
    StoreFusedShader(fn, fused_result, scratch_mem, fused, cachedRegisters, fused.num_sh_registers);
    return 0;
}

}

extern "C" {

int APS5_VABI sceAgcFuseShaderHalves_0200(Shader* fused_result, const Shader* front, const Shader* back, void* scratch_mem) {
    if (fused_result == nullptr || front == nullptr || back == nullptr) APS5_INVALID_ARG_EX;
    Shader frontHeader;
    Shader backHeader;
    if (!CopyHalfHeaders(front, back, frontHeader, backHeader)) APS5_INVALID_ARG_EX;
    if (!ValidHalves(&frontHeader, &backHeader)) return GRAPHICS5_ERROR_INVALID_SHADER_HALVES;
    if (frontHeader.specials == nullptr || backHeader.specials == nullptr) Fail("sceAgcFuseShaderHalves_0200", "shader half has no special registers");
    const bool isGs = GeometryHalves(&frontHeader);
    const std::uint32_t stageBit = isGs ? (1u << 22u) : (1u << 21u);
    if (((frontHeader.specials->vgt_shader_stages_en.value ^ backHeader.specials->vgt_shader_stages_en.value) & stageBit) != 0) {
        return GRAPHICS5_ERROR_INVALID_SHADER_HALVES;
    }
    if (isGs) return FuseGeometryHalves(fused_result, &frontHeader, &backHeader, scratch_mem);
    Shader fusedHeader = backHeader;
    fusedHeader.type = static_cast<std::uint8_t>(ShaderBinaryType::Hs);
    const std::vector<ShaderRegister> backInputs = HullBackInputs(back, backHeader);
    std::vector<ShaderRegister> registers = backInputs;
    ShaderRegister* fused = registers.data();
    const std::uint32_t fusedCount = fusedHeader.num_sh_registers;
    const std::uint32_t frontCount = frontHeader.num_sh_registers;
    for (std::uint32_t occurrence = 0; occurrence < 2; ++occurrence) {
        FindRegister(fused, fusedCount, SPI_SHADER_PGM_CHKSUM_HS, occurrence).value = FindRegister(frontHeader.sh_registers, frontCount, SPI_SHADER_PGM_CHKSUM_HS, occurrence).value;
    }
    const auto& frontRsrc1 = FindRegister(frontHeader.sh_registers, frontCount, SPI_SHADER_PGM_RSRC1_HS);
    const auto& frontRsrc2 = FindRegister(frontHeader.sh_registers, frontCount, SPI_SHADER_PGM_RSRC2_HS);
    auto& fusedRsrc1 = FindRegister(fused, fusedCount, SPI_SHADER_PGM_RSRC1_HS);
    auto& fusedRsrc2 = FindRegister(fused, fusedCount, SPI_SHADER_PGM_RSRC2_HS);
    const std::uint32_t frontVgprs = ((frontRsrc1.value & 0x3fu) + 1u) * 4u;
    const std::uint32_t backVgprs = ((fusedRsrc1.value & 0x3fu) + 1u) * 4u;
    const std::uint32_t frontTotal = frontVgprs + (frontRsrc2.value >> 28u) * 8u;
    const std::uint32_t backTotal = backVgprs + (fusedRsrc2.value >> 28u) * 8u;
    const std::uint32_t maxTotal = std::max(frontTotal, backTotal);
    const std::uint32_t shared = std::max(frontVgprs, backVgprs) >= maxTotal ? 0u : (maxTotal - std::min(frontTotal, backTotal) + 7u) / 64u;
    fusedRsrc2.value = (fusedRsrc2.value & 0x0fffffffu) | ((shared & 0xfu) << 28u);
    MergeMax(fusedRsrc1, frontRsrc1, 0, 0x3fu);
    MergeMax(fusedRsrc1, frontRsrc1, 28, 0x3u);
    fusedRsrc2.value = (fusedRsrc2.value & 0xf7ffffc1u) | (frontRsrc2.value & 0x0800003eu);
    auto& loRegister = FindRegister(fused, fusedCount, SPI_SHADER_PGM_LO_LS);
    auto& hiRegister = FindRegister(fused, fusedCount, SPI_SHADER_PGM_LO_LS + 1u);
    const auto address = reinterpret_cast<std::uint64_t>(frontHeader.code);
    loRegister.value = static_cast<std::uint32_t>(address >> 8u);
    hiRegister.value = (hiRegister.value & 0xffffff00u) | static_cast<std::uint32_t>((address >> 40u) & 0xffu);
    fusedHeader.user_data = nullptr;
    if (scratch_mem == nullptr) return StoreHullWithoutScratch(fused_result, front, back, frontHeader, fusedHeader, backInputs, std::move(registers));
    fusedHeader.sh_registers = static_cast<ShaderRegister*>(scratch_mem);
    StoreFusedShader("sceAgcFuseShaderHalves_0200", fused_result, scratch_mem, fusedHeader, registers.data(), registers.size());
    return 0;
}

int APS5_VABI sceAgcFuseShaderHalves_nid_postfix(Shader* fused_result, const Shader* front, const Shader* back, void* scratch_mem) {
    return sceAgcFuseShaderHalves_0200(fused_result, front, back, scratch_mem);
}

int APS5_VABI sceAgcGetFusedShaderSize_0080(SizeAlign* dst, const Shader* front, const Shader* back) {
    if (dst == nullptr || front == nullptr || back == nullptr) APS5_INVALID_ARG_EX;
    Shader frontHeader;
    Shader backHeader;
    if (!CopyHalfHeaders(front, back, frontHeader, backHeader)) APS5_INVALID_ARG_EX;
    if (!ValidHalves(&frontHeader, &backHeader)) return GRAPHICS5_ERROR_INVALID_SHADER_HALVES;
    if (GeometryHalves(&frontHeader)) ComputeGeometryLayout("sceAgcGetFusedShaderSize_0080", &frontHeader, &backHeader);
    const SizeAlign answer{std::uint64_t{backHeader.num_sh_registers} * sizeof(ShaderRegister), 4};
    const GuestArena::HostWrite guard(dst, sizeof(answer));
    if (!guard.Open() || !GuestWritable_nid_no_patch(dst, sizeof(answer))) APS5_INVALID_ARG_EX;
    if (!GuestCopyOut_nid_no_patch(dst, &answer, sizeof(answer))) APS5_INVALID_ARG_EX;
    return 0;
}

int APS5_VABI sceAgcGetFusedShaderSize(SizeAlign* dst, const Shader* front, const Shader* back) {
    if (front == nullptr || back == nullptr) GuestFault_nid_no_patch(__func__);
    Shader frontHeader;
    Shader backHeader;
    if (!CopyHalfHeaders(front, back, frontHeader, backHeader)) APS5_INVALID_ARG_EX;
    if (!ValidHalves(&frontHeader, &backHeader)) return GRAPHICS5_ERROR_INVALID_SHADER_HALVES;
    if (dst == nullptr) GuestFault_nid_no_patch(__func__);
    const std::uint64_t size = std::uint64_t{backHeader.num_sh_registers} * sizeof(ShaderRegister);
    const std::uint32_t align = 4;
    const GuestArena::HostWrite guard(dst, offsetof(SizeAlign, m_align) + sizeof(align));
    if (!guard.Open() || !GuestWritable_nid_no_patch(dst, offsetof(SizeAlign, m_align) + sizeof(align))) APS5_INVALID_ARG_EX;
    std::array<unsigned char, offsetof(SizeAlign, m_align) + sizeof(align)> staged{};
    std::memcpy(staged.data() + offsetof(SizeAlign, m_size), &size, sizeof(size));
    std::memcpy(staged.data() + offsetof(SizeAlign, m_align), &align, sizeof(align));
    if (!GuestCopyOut_nid_no_patch(dst, staged.data(), staged.size())) APS5_INVALID_ARG_EX;
    return 0;
}

}
