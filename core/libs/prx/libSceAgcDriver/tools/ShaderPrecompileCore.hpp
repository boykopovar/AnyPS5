#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_TOOLS_SHADERPRECOMPILECORE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_TOOLS_SHADERPRECOMPILECORE_HPP

#include "ControlFlow/GraphBuilder.hpp"
#include "CompiledVariant.hpp"
#include "Optimization/ResourceProgram.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "SceShaders.hpp"
#include "ShaderCacheDirectory.hpp"
#include "ShaderDiskCache.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Execution/include/QueueState.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderInputState.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderRequestJournal.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Shaders.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include <spirv/unified1/spirv.hpp>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace AgcShaderPrecompile {

enum class StageFilter {
    All,
    Compute,
    Fragment,
    Geometry,
    Graphics,
};

struct DiscoveredShader {
    std::uint8_t type = 0;
    std::vector<std::byte> header;
    std::vector<std::uint32_t> code;
};

struct ScanTotals {
    std::uint64_t filesScanned = 0;
    std::uint64_t bytesScanned = 0;
    std::uint64_t candidatesSeen = 0;
    std::uint64_t duplicatesSkipped = 0;
    std::array<std::uint64_t, 16> byType{};
};

struct PrecompileOutcome {
    std::uint32_t variantsPrepared = 0;
    bool skipped = false;
    bool deferred = false;
    bool incompatibleLayout = false;
    std::string error;
};

inline bool MatchesStageFilter(std::uint8_t type, StageFilter filter) {
    switch (filter) {
    case StageFilter::All:
        return true;
    case StageFilter::Compute:
        return type == 0u;
    case StageFilter::Fragment:
        return type == 1u;
    case StageFilter::Geometry:
        return type != 0u && type != 1u;
    case StageFilter::Graphics:
        return type != 0u;
    }
    return false;
}

inline bool MatchesStageFilter(ShaderRecompiler::ShaderStage stage, StageFilter filter) {
    switch (filter) {
    case StageFilter::All:
        return true;
    case StageFilter::Compute:
        return stage == ShaderRecompiler::ShaderStage::Compute;
    case StageFilter::Fragment:
        return stage == ShaderRecompiler::ShaderStage::Fragment;
    case StageFilter::Geometry:
        return stage != ShaderRecompiler::ShaderStage::Compute && stage != ShaderRecompiler::ShaderStage::Fragment;
    case StageFilter::Graphics:
        return stage != ShaderRecompiler::ShaderStage::Compute;
    }
    return false;
}

inline bool IsShaderRequestJournal(const std::filesystem::path& path) {
    return AgcDriver::Graphics::IsShaderRequestJournalFile(path);
}

inline bool ValidateRelativeOffset(std::span<const std::byte> header, std::size_t fieldOffset, std::size_t elementSize, std::size_t elementCount, bool singleStruct, std::size_t* targetOut = nullptr) {
    if (fieldOffset + sizeof(std::uint64_t) > header.size()) return false;
    std::uint64_t relative = 0;
    std::memcpy(&relative, header.data() + fieldOffset, sizeof(relative));
    if (relative == 0) {
        if (targetOut != nullptr) *targetOut = 0;
        return elementCount == 0;
    }
    if (relative > header.size() - fieldOffset) return false;
    const auto target = fieldOffset + static_cast<std::size_t>(relative);
    if (target < sizeof(Shader) || target > header.size()) return false;
    const auto required = singleStruct ? 1u : elementCount;
    if (required > (header.size() - target) / elementSize) return false;
    if (targetOut != nullptr) *targetOut = target;
    return true;
}

inline constexpr std::size_t DefaultScanChunkBytes = 4u * 1024u * 1024u;

inline bool ValidateAgcHeaderFields(const Shader& header, std::uint64_t availableBytes) {
    if (header.file_header != 0x34333231u || header.version != 0x18u) return false;
    if (header.type > 8u) return false;
    if (header.header_size < sizeof(Shader) || header.header_size > 1024u * 1024u) return false;
    if (header.shader_size == 0 || (header.shader_size & 3u) != 0 || header.shader_size > 32u * 1024u * 1024u) return false;
    const auto totalBytes = static_cast<std::uint64_t>(header.header_size) + static_cast<std::uint64_t>(header.shader_size);
    return totalBytes <= availableBytes;
}

inline bool ValidateAgcHeader(std::span<const std::byte> file, std::size_t offset, Shader& outHeader) {
    if (offset + sizeof(Shader) > file.size()) return false;
    std::memcpy(&outHeader, file.data() + offset, sizeof(Shader));
    if (!ValidateAgcHeaderFields(outHeader, file.size() - offset)) return false;
    const auto header = file.subspan(offset, outHeader.header_size);
    std::size_t userDataTarget = 0;
    if (!ValidateRelativeOffset(header, offsetof(Shader, user_data), sizeof(ShaderUserData), 0, true, &userDataTarget)) return false;
    if (!ValidateRelativeOffset(header, offsetof(Shader, cx_registers), sizeof(ShaderRegister), outHeader.num_cx_registers, false)) return false;
    if (!ValidateRelativeOffset(header, offsetof(Shader, sh_registers), sizeof(ShaderRegister), outHeader.num_sh_registers, false)) return false;
    if (!ValidateRelativeOffset(header, offsetof(Shader, specials), sizeof(ShaderSpecialRegs), 0, true)) return false;
    if (!ValidateRelativeOffset(header, offsetof(Shader, input_semantics), sizeof(ShaderSemantic), outHeader.num_input_semantics, false)) return false;
    if (!ValidateRelativeOffset(header, offsetof(Shader, output_semantics), sizeof(ShaderSemantic), outHeader.num_output_semantics, false)) return false;
    if (userDataTarget != 0) {
        ShaderUserData userData{};
        std::memcpy(&userData, header.data() + userDataTarget, sizeof(userData));
        if (!ValidateRelativeOffset(header, userDataTarget + offsetof(ShaderUserData, direct_resource_offset), sizeof(std::uint16_t), userData.direct_resource_count, false)) return false;
        for (std::size_t slot = 0; slot < 4; ++slot) {
            if (!ValidateRelativeOffset(header, userDataTarget + offsetof(ShaderUserData, sharp_resource_offset) + slot * sizeof(ShaderSharp*), sizeof(ShaderSharp), userData.sharp_resource_count[slot], false)) return false;
        }
    }
    return true;
}

inline std::array<std::uint64_t, 2> ShaderFingerprint(std::uint8_t type, std::span<const std::byte> header, std::span<const std::byte> code) {
    const auto h1 = ShaderRecompiler::HashBytes(header, 0x5eed0001ull ^ type);
    const auto h2 = ShaderRecompiler::HashBytes(code, 0x5eed0002ull ^ h1);
    const auto h3 = ShaderRecompiler::HashBytes(header, 0x5eed0003ull ^ h2);
    return {h2, h3 ^ (static_cast<std::uint64_t>(header.size()) << 32u) ^ static_cast<std::uint64_t>(code.size())};
}

inline bool RecordValidatedShader(
    const Shader& header,
    std::span<const std::byte> headerSpan,
    std::span<const std::byte> codeSpan,
    StageFilter filter,
    std::set<std::array<std::uint64_t, 2>>& seen,
    std::vector<DiscoveredShader>& discovered,
    ScanTotals& totals,
    std::size_t maxDiscovered) {
    ++totals.candidatesSeen;
    if (header.type < totals.byType.size()) ++totals.byType[header.type];
    if (MatchesStageFilter(header.type, filter)) {
        const auto fp = ShaderFingerprint(header.type, headerSpan, codeSpan);
        if (seen.insert(fp).second) {
            DiscoveredShader entry;
            entry.type = header.type;
            entry.header.assign(headerSpan.begin(), headerSpan.end());
            entry.code.resize(header.shader_size / sizeof(std::uint32_t));
            std::memcpy(entry.code.data(), codeSpan.data(), header.shader_size);
            discovered.push_back(std::move(entry));
            if (maxDiscovered != 0 && discovered.size() >= maxDiscovered) return true;
        } else {
            ++totals.duplicatesSkipped;
        }
    }
    return false;
}

inline void ScanBuffer(
    std::span<const std::byte> bytes,
    StageFilter filter,
    std::set<std::array<std::uint64_t, 2>>& seen,
    std::vector<DiscoveredShader>& discovered,
    ScanTotals& totals,
    std::size_t maxDiscovered = 0) {
    if (maxDiscovered != 0 && discovered.size() >= maxDiscovered) return;
    static constexpr std::array<std::byte, 8> Magic{
        std::byte{'1'}, std::byte{'2'}, std::byte{'3'}, std::byte{'4'},
        std::byte{0x18}, std::byte{0x00}, std::byte{0x00}, std::byte{0x00},
    };
    const auto* begin = bytes.data();
    const auto* end = begin + bytes.size();
    const auto* cursor = begin;
    while (cursor < end) {
        const auto* match = std::search(cursor, end, Magic.begin(), Magic.end());
        if (match == end) break;
        const auto offset = static_cast<std::size_t>(match - begin);
        Shader header{};
        if (!ValidateAgcHeader(bytes, offset, header)) {
            cursor = match + 4;
            continue;
        }
        const auto headerSpan = bytes.subspan(offset, header.header_size);
        const auto codeSpan = bytes.subspan(offset + header.header_size, header.shader_size);
        if (RecordValidatedShader(header, headerSpan, codeSpan, filter, seen, discovered, totals, maxDiscovered)) break;
        cursor = match + header.header_size + header.shader_size;
    }
}

inline void ScanFile(
    const std::filesystem::path& path,
    StageFilter filter,
    std::set<std::array<std::uint64_t, 2>>& seen,
    std::vector<DiscoveredShader>& discovered,
    ScanTotals& totals,
    std::size_t maxDiscovered = 0,
    std::size_t chunkBytes = DefaultScanChunkBytes) {
    if (maxDiscovered != 0 && discovered.size() >= maxDiscovered) return;
    std::error_code error;
    const auto fileSize = std::filesystem::file_size(path, error);
    if (error || fileSize < sizeof(Shader)) return;
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("cannot open input file: " + path.string());

    static constexpr std::array<std::byte, 8> Magic{
        std::byte{'1'}, std::byte{'2'}, std::byte{'3'}, std::byte{'4'},
        std::byte{0x18}, std::byte{0x00}, std::byte{0x00}, std::byte{0x00},
    };
    const std::size_t stepBytes = std::max<std::size_t>(chunkBytes, Magic.size());
    std::vector<std::byte> chunk;
    std::vector<std::byte> candidate;
    std::uint64_t streamPos = 0u;
    std::uint64_t furthestRead = 0u;
    const auto readExact = [&](std::uint64_t offset, std::byte* dst, std::size_t count) {
        if (count == 0u) return;
        if (streamPos != offset) {
            file.clear();
            file.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
            if (!file) throw std::runtime_error("cannot read input file: " + path.string());
            streamPos = offset;
        }
        file.read(reinterpret_cast<char*>(dst), static_cast<std::streamsize>(count));
        if (file.gcount() != static_cast<std::streamsize>(count)) {
            throw std::runtime_error("cannot read input file: " + path.string());
        }
        streamPos += count;
        if (streamPos > furthestRead) furthestRead = streamPos;
    };

    ++totals.filesScanned;
    std::uint64_t filePos = 0u;
    bool limitReached = false;
    while (filePos < fileSize && !limitReached) {
        const auto take = static_cast<std::size_t>(std::min<std::uint64_t>(fileSize - filePos, stepBytes));
        chunk.resize(take);
        readExact(filePos, chunk.data(), take);

        std::size_t localCursor = 0u;
        bool jumped = false;
        while (localCursor < take) {
            const auto* begin = chunk.data();
            const auto* end = begin + take;
            const auto* match = std::search(begin + localCursor, end, Magic.begin(), Magic.end());
            if (match == end) break;
            const auto localOffset = static_cast<std::size_t>(match - begin);
            const std::uint64_t matchFileOffset = filePos + localOffset;
            if (fileSize - matchFileOffset < sizeof(Shader)) {
                filePos = fileSize;
                jumped = true;
                break;
            }
            Shader header{};
            if (localOffset + sizeof(Shader) <= take) {
                std::memcpy(&header, chunk.data() + localOffset, sizeof(Shader));
            } else {
                readExact(matchFileOffset, reinterpret_cast<std::byte*>(&header), sizeof(Shader));
            }
            if (!ValidateAgcHeaderFields(header, fileSize - matchFileOffset)) {
                localCursor = localOffset + 4u;
                continue;
            }
            const auto totalBytes = static_cast<std::uint64_t>(header.header_size) + static_cast<std::uint64_t>(header.shader_size);
            std::span<const std::byte> recordSpan;
            if (localOffset + totalBytes <= take) {
                recordSpan = std::span<const std::byte>(chunk.data() + localOffset, static_cast<std::size_t>(totalBytes));
            } else {
                candidate.resize(static_cast<std::size_t>(totalBytes));
                const std::size_t avail = take - localOffset;
                std::memcpy(candidate.data(), chunk.data() + localOffset, avail);
                readExact(matchFileOffset + avail, candidate.data() + avail, static_cast<std::size_t>(totalBytes - avail));
                recordSpan = candidate;
            }
            Shader validated{};
            if (!ValidateAgcHeader(recordSpan, 0u, validated)) {
                localCursor = localOffset + 4u;
                continue;
            }
            const auto headerSpan = recordSpan.subspan(0u, validated.header_size);
            const auto codeSpan = recordSpan.subspan(validated.header_size, validated.shader_size);
            if (RecordValidatedShader(validated, headerSpan, codeSpan, filter, seen, discovered, totals, maxDiscovered)) {
                limitReached = true;
                break;
            }
            if (localOffset + totalBytes <= take) {
                localCursor = static_cast<std::size_t>(localOffset + totalBytes);
            } else {
                filePos = matchFileOffset + totalBytes;
                jumped = true;
                break;
            }
        }
        if (limitReached || jumped) continue;
        if (filePos + take >= fileSize) break;
        const std::uint64_t overlapBase = filePos + take - std::min<std::size_t>(take, Magic.size() - 1u);
        filePos = std::max<std::uint64_t>(filePos + localCursor, overlapBase);
    }
    totals.bytesScanned += limitReached ? furthestRead : fileSize;
}

namespace Detail {

template<typename TValue>
bool ResolveHeaderPointer(std::byte* base, std::size_t size, std::size_t fieldOffset, std::size_t count, bool singleStruct, std::size_t* resolvedOffset = nullptr) {
    if (fieldOffset + sizeof(std::uint64_t) > size) return false;
    std::uint64_t relative = 0;
    std::memcpy(&relative, base + fieldOffset, sizeof(relative));
    if (relative == 0) {
        if (resolvedOffset != nullptr) *resolvedOffset = 0;
        return count == 0;
    }
    if (relative > size - fieldOffset) return false;
    const auto targetOffset = fieldOffset + static_cast<std::size_t>(relative);
    if (targetOffset < sizeof(Shader) || targetOffset > size) return false;
    const auto required = singleStruct ? 1u : count;
    if (required > (size - targetOffset) / sizeof(TValue)) return false;
    const auto absolute = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(base) + targetOffset);
    std::memcpy(base + fieldOffset, &absolute, sizeof(absolute));
    if (resolvedOffset != nullptr) *resolvedOffset = targetOffset;
    return true;
}

inline bool ProgramRegisterOffset(std::uint8_t type, std::uint32_t& loOffset) {
    switch (type) {
    case 0: loOffset = 0x20cu; return true;
    case 1: loOffset = 0x008u; return true;
    case 2: loOffset = 0x0c8u; return true;
    case 3: loOffset = 0x148u; return true;
    case 6: loOffset = 0x088u; return true;
    case 7: loOffset = 0x108u; return true;
    default: return false;
    }
}

template<typename TValue>
std::vector<TValue> ReadHeaderArray(const AgcDriver::DriverDetail::ShaderSnapshot& snapshot, const TValue* pointer, std::size_t count) {
    if (count == 0) return {};
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    if (address < snapshot.headerAddress || address - snapshot.headerAddress > snapshot.header.size()) throw std::runtime_error("shader metadata is outside registered header");
    const auto offset = static_cast<std::size_t>(address - snapshot.headerAddress);
    if (count > (snapshot.header.size() - offset) / sizeof(TValue)) throw std::runtime_error("truncated shader metadata");
    std::vector<TValue> result(count);
    std::memcpy(result.data(), snapshot.header.data() + offset, count * sizeof(TValue));
    return result;
}

inline AgcDriver::DriverDetail::DecodedShaderState DecodeState(const AgcDriver::DriverDetail::ShaderSnapshot& snapshot) {
    AgcDriver::DriverDetail::DecodedShaderState state{{}, AgcDriver::InitialContextRegisters(), {{0x24au, 0u}, {0x24bu, 0u}}};
    Shader header{};
    std::memcpy(&header, snapshot.header.data(), sizeof(header));
    for (const auto reg : ReadHeaderArray(snapshot, header.sh_registers, header.num_sh_registers)) state.shader.insert_or_assign(reg.offset, reg.value);
    for (const auto reg : ReadHeaderArray(snapshot, header.cx_registers, header.num_cx_registers)) state.context.insert_or_assign(reg.offset, reg.value);
    if (header.specials != nullptr) {
        const auto special = ReadHeaderArray(snapshot, header.specials, 1).front();
        state.context[special.vgt_shader_stages_en.offset] = special.vgt_shader_stages_en.value;
        if (special.vgt_gs_out_prim_type.offset != 0) state.context[special.vgt_gs_out_prim_type.offset] = special.vgt_gs_out_prim_type.value;
        state.userConfig[special.ge_cntl.offset] = special.ge_cntl.value;
        state.userConfig[special.ge_user_vgpr_en.offset] = special.ge_user_vgpr_en.value;
    }
    return state;
}

inline std::uint32_t RegValue(const AgcDriver::Registers& registers, std::uint32_t offset) {
    const auto found = registers.find(offset);
    if (found == registers.end()) throw std::runtime_error("missing static shader ABI register " + std::to_string(offset));
    return found->second;
}


}

inline PrecompileOutcome PrecompileRegisteredShader(
    std::span<const std::byte> rawHeader,
    std::span<const std::uint32_t> codeWords,
    AgcDriver::VulkanDevice& device) {
    using Stage = ShaderRecompiler::ShaderStage;
    PrecompileOutcome outcome;
    if (rawHeader.size() < sizeof(Shader) || codeWords.empty()) {
        outcome.error = "invalid shader header or empty code";
        return outcome;
    }
    Shader fields{};
    std::memcpy(&fields, rawHeader.data(), sizeof(fields));
    if (fields.file_header != 0x34333231u || fields.version != 0x18u || fields.header_size < sizeof(Shader) || fields.header_size > rawHeader.size() || fields.shader_size == 0 || (fields.shader_size & 3u) != 0 || fields.shader_size > codeWords.size() * sizeof(std::uint32_t)) {
        outcome.error = "invalid shader header fields";
        return outcome;
    }
    std::vector<std::byte> headerBytes(rawHeader.begin(), rawHeader.begin() + fields.header_size);
    auto* base = headerBytes.data();
    const auto headerSize = headerBytes.size();
    std::size_t userDataOffset = 0;
    std::size_t shOffset = 0;
    if (!Detail::ResolveHeaderPointer<ShaderUserData>(base, headerSize, offsetof(Shader, user_data), 0, true, &userDataOffset) ||
        !Detail::ResolveHeaderPointer<ShaderRegister>(base, headerSize, offsetof(Shader, cx_registers), fields.num_cx_registers, false) ||
        !Detail::ResolveHeaderPointer<ShaderRegister>(base, headerSize, offsetof(Shader, sh_registers), fields.num_sh_registers, false, &shOffset) ||
        !Detail::ResolveHeaderPointer<ShaderSpecialRegs>(base, headerSize, offsetof(Shader, specials), 0, true) ||
        !Detail::ResolveHeaderPointer<ShaderSemantic>(base, headerSize, offsetof(Shader, input_semantics), fields.num_input_semantics, false) ||
        !Detail::ResolveHeaderPointer<ShaderSemantic>(base, headerSize, offsetof(Shader, output_semantics), fields.num_output_semantics, false)) {
        outcome.error = "invalid relative header pointer";
        return outcome;
    }
    if (userDataOffset != 0) {
        ShaderUserData userData{};
        std::memcpy(&userData, base + userDataOffset, sizeof(userData));
        if (!Detail::ResolveHeaderPointer<std::uint16_t>(base, headerSize, userDataOffset + offsetof(ShaderUserData, direct_resource_offset), userData.direct_resource_count, false)) {
            outcome.error = "invalid user data direct resource pointer";
            return outcome;
        }
        for (std::size_t slot = 0; slot < 4; ++slot) {
            if (!Detail::ResolveHeaderPointer<ShaderSharp>(base, headerSize, userDataOffset + offsetof(ShaderUserData, sharp_resource_offset) + slot * sizeof(ShaderSharp*), userData.sharp_resource_count[slot], false)) {
                outcome.error = "invalid user data sharp resource pointer";
                return outcome;
            }
        }
    }
    constexpr std::uint64_t SyntheticCodeAddress = 0x100000000ull;
    const auto codePtrValue = SyntheticCodeAddress;
    std::memcpy(base + offsetof(Shader, code), &codePtrValue, sizeof(codePtrValue));
    std::uint32_t loOffset = 0;
    if (Detail::ProgramRegisterOffset(fields.type, loOffset)) {
        if (shOffset == 0 || fields.num_sh_registers == 0) {
            outcome.error = "missing shader registers for program address patch";
            return outcome;
        }
        bool patched = false;
        for (std::uint32_t i = 0; i + 1u < fields.num_sh_registers; ++i) {
            ShaderRegister lo{};
            ShaderRegister hi{};
            const auto loPos = shOffset + static_cast<std::size_t>(i) * sizeof(ShaderRegister);
            const auto hiPos = shOffset + static_cast<std::size_t>(i + 1u) * sizeof(ShaderRegister);
            std::memcpy(&lo, base + loPos, sizeof(lo));
            std::memcpy(&hi, base + hiPos, sizeof(hi));
            if (lo.offset != loOffset || hi.offset != loOffset + 1u) continue;
            const auto entryOffset = (static_cast<std::uint64_t>(lo.value) << 8u) | ((static_cast<std::uint64_t>(hi.value) & 0xffu) << 40u);
            const auto addr = SyntheticCodeAddress + entryOffset;
            lo.value = static_cast<std::uint32_t>((addr >> 8u) & 0xffffffffu);
            hi.value = (hi.value & 0xffffff00u) | static_cast<std::uint32_t>((addr >> 40u) & 0xffu);
            std::memcpy(base + loPos, &lo, sizeof(lo));
            std::memcpy(base + hiPos, &hi, sizeof(hi));
            patched = true;
            break;
        }
        if (!patched) {
            outcome.error = "program address register pair missing";
            return outcome;
        }
    }
    try {
        const auto headerAddress = reinterpret_cast<std::uintptr_t>(headerBytes.data());
        const auto codeSlice = codeWords.subspan(0, fields.shader_size / sizeof(std::uint32_t));
        AgcDriver::DriverDetail::ShaderSnapshot snapshot{
            SyntheticCodeAddress,
            headerAddress,
            fields.type,
            AgcDriver::DriverDetail::SharedCode(codeSlice.begin(), codeSlice.end()),
            std::move(headerBytes)};
        const auto decodedState = Detail::DecodeState(snapshot);
        snapshot.registeredState = std::make_shared<const AgcDriver::DriverDetail::RegisteredShaderState>(decodedState);
        AgcDriver::QueueState state{};
        state.shader = decodedState.shader;
        state.context = decodedState.context;
        state.userConfig = decodedState.userConfig;

        std::uint32_t programRegister = 0;
        std::uint32_t resourceRegister = 0;
        std::uint32_t firstUser = 0;
        Stage stage = Stage::Compute;
        switch (snapshot.type) {
        case 0: stage = Stage::Compute; programRegister = 0x20cu; resourceRegister = 0x213u; break;
        case 1: stage = Stage::Fragment; programRegister = 0x008u; resourceRegister = 0x00bu; break;
        case 2: stage = Stage::Vertex; programRegister = 0x0c8u; resourceRegister = 0x08bu; firstUser = 8u; break;
        case 4: stage = Stage::Mesh; programRegister = 0x0c8u; resourceRegister = 0x08bu; break;
        case 3: case 5: case 8:
            outcome.skipped = true;
            return outcome;
        case 6: stage = Stage::Mesh; programRegister = 0x088u; resourceRegister = 0x08bu; break;
        case 7: stage = Stage::TessellationControl; programRegister = 0x108u; resourceRegister = 0x10bu; break;
        default:
            outcome.skipped = true;
            return outcome;
        }
        if (!state.shader.contains(programRegister) || !state.shader.contains(programRegister + 1u)) {
            outcome.skipped = true;
            outcome.deferred = true;
            return outcome;
        }
        const auto high = Detail::RegValue(state.shader, programRegister + 1u);
        if ((high & ~0xffu) != 0) throw std::runtime_error("invalid registered program address");
        const auto address = (static_cast<std::uint64_t>(Detail::RegValue(state.shader, programRegister)) << 8u) | (static_cast<std::uint64_t>(high) << 40u);
        if (address < snapshot.codeAddress || address - snapshot.codeAddress >= snapshot.code.size() * 4u) throw std::runtime_error("registered entry point is outside shader code");
        const auto codeOffset = static_cast<std::size_t>((address - snapshot.codeAddress) / 4u);
        const auto code = std::span(snapshot.code.Words()).subspan(codeOffset);

        ShaderRecompiler::RdnaProgram decoded;
        try {
            decoded = ShaderRecompiler::RdnaInstructionDecoder{}.Decode(code);
        } catch (const ShaderRecompiler::UnsupportedInstructionError&) {
            outcome.skipped = true;
            outcome.deferred = true;
            return outcome;
        }

        Shader resolvedHeader{};
        std::memcpy(&resolvedHeader, snapshot.header.data(), sizeof(resolvedHeader));
        std::optional<ShaderRecompiler::ShaderComputeStageInfo> compute;
        std::optional<ShaderRecompiler::ShaderPixelStageInfo> pixel;
        std::optional<ShaderRecompiler::ShaderVertexStageInfo> vertex;
        std::optional<ShaderRecompiler::GraphicsCompileContext> graphics;
        std::uint32_t wave = 64u;
        const auto resources = Detail::RegValue(state.shader, resourceRegister);
        auto userCount = (resources >> 1u) & 0x1fu;
        if (stage != Stage::Compute) userCount |= ((resources >> 27u) & 1u) << 5u;
        if (userCount > 32u) throw std::runtime_error("static user SGPR count exceeds register bank");

        if (stage == Stage::Compute) {
            compute = AgcDriver::Graphics::DecodeComputeStageInfo(state.shader, snapshot.header);
            if (resolvedHeader.specials == nullptr) {
                outcome.skipped = true;
                outcome.deferred = true;
                return outcome;
            }
            const auto special = Detail::ReadHeaderArray(snapshot, resolvedHeader.specials, 1).front();
            wave = (special.dispatch_modifier & 0x8000u) != 0 ? 32u : 64u;
        } else if (stage == Stage::Fragment) {
            const auto count = Detail::RegValue(state.context, 0x1b6u) & 0x3fu;
            if (count != 0) {
                outcome.skipped = true;
                return outcome;
            }
            pixel = AgcDriver::Graphics::DecodePixelStageInfo(state.context, {});
            const auto& capabilities = device.Target().supportedCapabilities;
            if (pixel->stencilRefExportEnable && std::ranges::find(capabilities, static_cast<std::uint32_t>(spv::CapabilityStencilExportEXT)) == capabilities.end()) {
                outcome.skipped = true;
                return outcome;
            }
            wave = pixel->wave32 ? 32u : 64u;
        } else {
            const auto routing = Detail::RegValue(state.context, 0x2d5u);
            wave = (routing & (stage == Stage::TessellationControl ? 0x00200000u : 0x00400000u)) != 0 ? 32u : 64u;
            const bool unroutedBarrier = routing == 0 && std::ranges::any_of(decoded.instructions, [](const auto& instruction) {
                return instruction.op == ShaderRecompiler::RdnaOpcode::SBarrier;
            });
            if (stage == Stage::Vertex && (((routing & 0x02002024u) == 0x2000u && AgcDriver::DriverDetail::ProgramUsesWorkgroup(snapshot, codeOffset)) || unroutedBarrier)) {
                outcome.skipped = true;
                outcome.deferred = unroutedBarrier;
                return outcome;
            }
            if ((routing & 0x20u) != 0 || stage == Stage::Mesh || (routing & 4u) != 0 || ((routing >> 3u) & 3u) == 1u) {
                outcome.skipped = true;
                return outcome;
            }
            if (firstUser == 0) userCount += 8u;
        }

        std::vector<std::uint32_t> userData(userCount, 0u);
        if (stage != Stage::Compute && stage != Stage::Fragment && snapshot.type != 6u) {
            vertex = AgcDriver::Graphics::DecodeVertexStageInfo(snapshot.header, snapshot.headerAddress, userData, nullptr, true, 8u - firstUser);
            const auto outputs = state.context.find(0x207u);
            if (vertex && outputs != state.context.end()) {
                vertex->paClVsOutCntl = AgcDriver::DriverDetail::PositionExportLayout(&snapshot, codeOffset, code, outputs->second);
            }
        }
        const ShaderRecompiler::SwappcInfo swappc{vertex.has_value(), firstUser, userCount};
        if (ShaderRecompiler::UnresolvableSwappcTarget(decoded, &swappc).has_value()) {
            outcome.skipped = true;
            outcome.deferred = true;
            return outcome;
        }
        std::array<ShaderRecompiler::MemoryRegion, 2> memory{{
            {snapshot.codeAddress, std::as_bytes(std::span(snapshot.code.Words()))},
            {snapshot.headerAddress, snapshot.header},
        }};
        ShaderRecompiler::RecompileRequest request{
            {stage, address, code, snapshot.headerAddress, snapshot.header},
            {wave, firstUser, userData, compute, pixel, vertex, memory, AgcDriver::DriverDetail::RegisteredFloatMode(snapshot)},
            stage == Stage::Compute ? device.ComputeTarget(wave) : device.Target(),
            {0u, 0u, 0u, 128u},
            graphics};
        if (pixel && device.GraphicsPipelineLibraries()) request.layout.pushConstantOffsetBytes = AgcDriver::Graphics::FixedPushOffset(Stage::Fragment);

        ShaderRecompiler::ShaderPreparationContext preparation;
        const auto runVariant = [&]() {
            const auto handle = AgcDriver::DriverDetail::PrepareShaderWithDiagnostics(request, &preparation);
            ++outcome.variantsPrepared;
            if (handle != nullptr) ShaderRecompiler::ReleaseUndrawnResourcePlan(*handle);
        };
        runVariant();
        if (request.context.compute) {
            request.context.compute->partialThreads = {1u, 1u, 1u};
            runVariant();
        } else if (request.context.pixel) {
            request.layout.pushConstantSizeBytes = 0u;
            runVariant();
        }
    } catch (const std::exception& error) {
        outcome.error = error.what();
    }
    return outcome;
}

inline PrecompileOutcome PrecompileJournaledRequest(
    const AgcDriver::Graphics::JournaledShaderRequest& entry,
    AgcDriver::VulkanDevice& device) {
    using Stage = ShaderRecompiler::ShaderStage;
    PrecompileOutcome outcome;
    if (entry.code == nullptr || entry.code->empty()) {
        outcome.error = "journaled shader request has empty code";
        return outcome;
    }
    if (entry.stage == Stage::Fragment) {
        const bool usesFixedOffset = entry.layout.pushConstantOffsetBytes == AgcDriver::Graphics::FixedPushOffset(Stage::Fragment);
        if (usesFixedOffset != device.GraphicsPipelineLibraries()) {
            outcome.skipped = true;
            outcome.incompatibleLayout = true;
            return outcome;
        }
    }
    if (entry.stage == Stage::Fragment && entry.pixel && entry.pixel->stencilRefExportEnable) {
        const auto& capabilities = device.Target().supportedCapabilities;
        if (std::ranges::find(capabilities, static_cast<std::uint32_t>(spv::CapabilityStencilExportEXT)) == capabilities.end()) {
            outcome.skipped = true;
            return outcome;
        }
    }
    try {
        std::vector<std::uint32_t> userData(entry.userDataCount, 0u);
        std::optional<ShaderRecompiler::GraphicsCompileContext> graphics;
        if (entry.graphics) {
            ShaderRecompiler::GraphicsCompileContext context{};
            context.firstUserSgpr = entry.graphics->firstUserSgpr;
            context.mesh = entry.graphics->mesh;
            context.tessellation = entry.graphics->tessellation;
            context.draw.indexCount = entry.graphics->drawIndexCount;
            context.draw.instanceCount = entry.graphics->drawInstanceCount;
            context.meshBarycentrics = entry.graphics->meshBarycentrics;
            context.emulateBarycentrics = entry.graphics->emulateBarycentrics;
            context.meshLayerLocation = entry.graphics->meshLayerLocation;
            context.specializedImageSelectors = entry.graphics->specializedImageSelectors;
            context.tessellationConstants = entry.graphics->tessellationConstants;
            context.geometry = entry.graphics->geometry;
            graphics = std::move(context);
        }
        ShaderRecompiler::RecompileRequest request{};
        request.shader.stage = entry.stage;
        request.shader.codeAddress = entry.codeAddress;
        request.shader.code = *entry.code;
        request.context.waveSize = entry.waveSize;
        request.context.userDataBaseRegister = entry.userDataBaseRegister;
        request.context.userData = userData;
        request.context.compute = entry.compute;
        request.context.pixel = entry.pixel;
        request.context.vertex = entry.vertex;
        request.context.floatMode = entry.floatMode;
        request.context.linkedCallFallbacks = entry.linkedCallFallbacks;
        request.context.splitState = entry.splitState;
        request.context.liftedOffsets = entry.liftedOffsets;
        request.context.convertedSamples = entry.convertedSamples;
        request.context.layerRowSamples = entry.layerRowSamples;
        request.target = entry.stage == Stage::Compute ? device.ComputeTarget(entry.waveSize) : device.Target();
        request.layout = entry.layout;
        request.graphics = std::move(graphics);
        request.useCache = true;
        request.gcnGuestShaders = entry.gcnGuestShaders;

        ShaderRecompiler::ShaderPreparationContext preparation;
        const auto handle = AgcDriver::DriverDetail::PrepareShaderWithDiagnostics(request, &preparation);
        ++outcome.variantsPrepared;
        if (handle != nullptr) ShaderRecompiler::ReleaseUndrawnResourcePlan(*handle);
    } catch (const std::exception& error) {
        outcome.error = error.what();
    }
    return outcome;
}

}

#endif
