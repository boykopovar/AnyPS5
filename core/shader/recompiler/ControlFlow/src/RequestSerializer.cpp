#include "ControlFlow/RequestSerializer.hpp"
#include "PipelineSpecialization.hpp"
#include <array>
#include <bit>
#include <stdexcept>

namespace ShaderRecompiler {

namespace {

constexpr std::uint32_t TargetMergeFlagShift = 16u;
constexpr std::uint32_t TargetBlendFlag = 1u;
constexpr std::uint32_t FurtherMergeShift = 1u;
constexpr std::uint32_t FurtherMergeMask = 7u << FurtherMergeShift;

constexpr char kBase64Alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string base64Encode(std::string_view data) {
    std::string result;
    result.reserve(((data.size() + 2u) / 3u) * 4u);
    std::uint64_t i = 0u;
    const std::uint64_t size = data.size();
    while (i + 3u <= size) {
        const std::uint8_t b0 = static_cast<std::uint8_t>(data[i]);
        const std::uint8_t b1 = static_cast<std::uint8_t>(data[i + 1u]);
        const std::uint8_t b2 = static_cast<std::uint8_t>(data[i + 2u]);
        const std::uint32_t chunk = (static_cast<std::uint32_t>(b0) << 16u) | (static_cast<std::uint32_t>(b1) << 8u) | static_cast<std::uint32_t>(b2);
        result.push_back(kBase64Alphabet[(chunk >> 18u) & 0x3Fu]);
        result.push_back(kBase64Alphabet[(chunk >> 12u) & 0x3Fu]);
        result.push_back(kBase64Alphabet[(chunk >> 6u) & 0x3Fu]);
        result.push_back(kBase64Alphabet[chunk & 0x3Fu]);
        i += 3u;
    }
    const std::uint64_t remaining = size - i;
    if (remaining == 1u) {
        const std::uint8_t b0 = static_cast<std::uint8_t>(data[i]);
        const std::uint32_t chunk = static_cast<std::uint32_t>(b0) << 16u;
        result.push_back(kBase64Alphabet[(chunk >> 18u) & 0x3Fu]);
        result.push_back(kBase64Alphabet[(chunk >> 12u) & 0x3Fu]);
        result.push_back('=');
        result.push_back('=');
    } else if (remaining == 2u) {
        const std::uint8_t b0 = static_cast<std::uint8_t>(data[i]);
        const std::uint8_t b1 = static_cast<std::uint8_t>(data[i + 1u]);
        const std::uint32_t chunk = (static_cast<std::uint32_t>(b0) << 16u) | (static_cast<std::uint32_t>(b1) << 8u);
        result.push_back(kBase64Alphabet[(chunk >> 18u) & 0x3Fu]);
        result.push_back(kBase64Alphabet[(chunk >> 12u) & 0x3Fu]);
        result.push_back(kBase64Alphabet[(chunk >> 6u) & 0x3Fu]);
        result.push_back('=');
    }
    return result;
}

std::uint8_t base64DecodeChar(char value) {
    if (value >= 'A' && value <= 'Z') {
        return static_cast<std::uint8_t>(value - 'A');
    }
    if (value >= 'a' && value <= 'z') {
        return static_cast<std::uint8_t>(value - 'a' + 26);
    }
    if (value >= '0' && value <= '9') {
        return static_cast<std::uint8_t>(value - '0' + 52);
    }
    if (value == '+') {
        return 62u;
    }
    if (value == '/') {
        return 63u;
    }
    throw std::runtime_error("RequestSerializer: invalid base64 character");
}

std::string base64Decode(std::string_view text) {
    if (text.size() % 4u != 0u) {
        throw std::runtime_error("RequestSerializer: invalid base64 length");
    }
    std::string result;
    result.reserve((text.size() / 4u) * 3u);
    for (std::uint64_t i = 0u; i < text.size(); i += 4u) {
        const char c0 = text[i];
        const char c1 = text[i + 1u];
        const char c2 = text[i + 2u];
        const char c3 = text[i + 3u];
        if (c0 == '=' || c1 == '=') {
            throw std::runtime_error("RequestSerializer: invalid base64 padding");
        }
        if (c2 == '=' && c3 != '=') {
            throw std::runtime_error("RequestSerializer: invalid base64 padding");
        }
        if ((c2 == '=' || c3 == '=') && i + 4u != text.size()) {
            throw std::runtime_error("RequestSerializer: invalid base64 padding position");
        }
        const std::uint8_t v0 = base64DecodeChar(c0);
        const std::uint8_t v1 = base64DecodeChar(c1);
        const std::uint8_t v2 = c2 == '=' ? 0u : base64DecodeChar(c2);
        const std::uint8_t v3 = c3 == '=' ? 0u : base64DecodeChar(c3);
        const std::uint32_t chunk = (static_cast<std::uint32_t>(v0) << 18u) | (static_cast<std::uint32_t>(v1) << 12u) | (static_cast<std::uint32_t>(v2) << 6u) | static_cast<std::uint32_t>(v3);
        result.push_back(static_cast<char>((chunk >> 16u) & 0xFFu));
        if (c2 != '=') {
            result.push_back(static_cast<char>((chunk >> 8u) & 0xFFu));
        }
        if (c3 != '=') {
            result.push_back(static_cast<char>(chunk & 0xFFu));
        }
    }
    return result;
}

class Writer {
public:
    explicit Writer(std::string& buffer) : m_buffer(buffer) {}

    void WriteU8(std::uint8_t value) { m_buffer.push_back(static_cast<char>(value)); }
    void WriteBool(bool value) { WriteU8(value ? 1u : 0u); }

    void WriteU32(std::uint32_t value) {
        for (std::uint32_t i = 0; i < 4u; i++) {
            WriteU8(static_cast<std::uint8_t>(value >> (i * 8u)));
        }
    }

    void WriteI32(std::int32_t value) { WriteU32(static_cast<std::uint32_t>(value)); }

    void WriteU64(std::uint64_t value) {
        for (std::uint32_t i = 0; i < 8u; i++) {
            WriteU8(static_cast<std::uint8_t>(value >> (i * 8u)));
        }
    }

    void WriteBytes(std::span<const std::byte> bytes) {
        WriteU64(bytes.size());
        for (const std::byte b : bytes) {
            WriteU8(static_cast<std::uint8_t>(b));
        }
    }

    void WriteU32Span(std::span<const std::uint32_t> values) {
        WriteU64(values.size());
        for (const std::uint32_t value : values) {
            WriteU32(value);
        }
    }

    void WriteString(std::string_view text) {
        WriteU64(text.size());
        m_buffer.append(text);
    }

private:
    std::string& m_buffer;
};

class Reader {
public:
    explicit Reader(std::string_view data) : m_data(data) {}

    std::uint8_t ReadU8() {
        Require(1u);
        return static_cast<std::uint8_t>(m_data[m_offset++]);
    }

    bool ReadBool() { return ReadU8() != 0u; }

    std::uint64_t Remaining() const { return m_data.size() - m_offset; }

    std::uint32_t ReadU32() {
        std::uint32_t value = 0u;
        for (std::uint32_t i = 0; i < 4u; i++) {
            value |= static_cast<std::uint32_t>(ReadU8()) << (i * 8u);
        }
        return value;
    }

    std::int32_t ReadI32() { return static_cast<std::int32_t>(ReadU32()); }

    std::uint64_t ReadU64() {
        std::uint64_t value = 0u;
        for (std::uint32_t i = 0; i < 8u; i++) {
            value |= static_cast<std::uint64_t>(ReadU8()) << (i * 8u);
        }
        return value;
    }

    std::vector<std::byte> ReadBytes() {
        const auto count = ReadU64();
        Require(count);
        std::vector<std::byte> result(count);
        for (std::uint64_t i = 0; i < count; i++) {
            result[i] = static_cast<std::byte>(ReadU8());
        }
        return result;
    }

    std::vector<std::uint32_t> ReadU32Vector() {
        const auto count = ReadU64();
        Require(count, 4u);
        std::vector<std::uint32_t> result;
        result.reserve(count);
        for (std::uint64_t i = 0; i < count; i++) {
            result.push_back(ReadU32());
        }
        return result;
    }

    std::string ReadString() {
        const auto count = ReadU64();
        Require(count);
        std::string result(m_data.substr(m_offset, count));
        m_offset += count;
        return result;
    }

    void Require(std::uint64_t count, std::uint64_t elementSize = 1u) const {
        if (count > (m_data.size() - m_offset) / elementSize) {
            throw std::runtime_error("RequestSerializer: truncated data");
        }
    }

private:
    std::string_view m_data;
    std::uint64_t m_offset = 0u;
};

ShaderStage readShaderStage(Reader& reader) {
    const auto value = reader.ReadU8();
    if (value > static_cast<std::uint8_t>(ShaderStage::Mesh)) {
        throw std::runtime_error("RequestSerializer: invalid ShaderStage value");
    }
    return static_cast<ShaderStage>(value);
}

ProgramRole readProgramRole(Reader& reader) {
    const auto value = reader.ReadU8();
    if (value > static_cast<std::uint8_t>(ProgramRole::Copy)) {
        throw std::runtime_error("RequestSerializer: invalid ProgramRole value");
    }
    return static_cast<ProgramRole>(value);
}

ConservativeZExport readConservativeZExport(Reader& reader) {
    const auto value = reader.ReadU8();
    if (value > static_cast<std::uint8_t>(ConservativeZExport::GreaterThanZ)) {
        throw std::runtime_error("RequestSerializer: invalid ConservativeZExport value");
    }
    return static_cast<ConservativeZExport>(value);
}

ColorExportPacking readColorExportPacking(Reader& reader) {
    const auto value = reader.ReadU8();
    if (value > static_cast<std::uint8_t>(LastColorExportPacking)) {
        throw std::runtime_error("RequestSerializer: invalid ColorExportPacking value");
    }
    return static_cast<ColorExportPacking>(value);
}

RasterPrimitive readRasterPrimitive(Reader& reader) {
    const auto value = reader.ReadU8();
    if (value > static_cast<std::uint8_t>(RasterPrimitive::Rectangle)) {
        throw std::runtime_error("RequestSerializer: invalid RasterPrimitive value");
    }
    return static_cast<RasterPrimitive>(value);
}

PixelPositionLocation readPixelPositionLocation(Reader& reader) {
    const auto value = reader.ReadU8();
    if (value > static_cast<std::uint8_t>(PixelPositionLocation::UpperLeft)) {
        throw std::runtime_error("RequestSerializer: invalid PixelPositionLocation value");
    }
    return static_cast<PixelPositionLocation>(value);
}

void writeShaderBinary(Writer& writer, const ShaderBinary& binary) {
    writer.WriteU8(static_cast<std::uint8_t>(binary.stage));
    writer.WriteU64(binary.codeAddress);
    writer.WriteU32Span(binary.code);
    writer.WriteU64(binary.headerAddress);
    writer.WriteBytes(binary.header);
}

ShaderBinary readShaderBinary(Reader& reader, std::vector<std::uint32_t>& codeStorage, std::vector<std::byte>& headerStorage) {
    ShaderBinary binary{};
    binary.stage = readShaderStage(reader);
    binary.codeAddress = reader.ReadU64();
    codeStorage = reader.ReadU32Vector();
    binary.code = codeStorage;
    binary.headerAddress = reader.ReadU64();
    headerStorage = reader.ReadBytes();
    binary.header = headerStorage;
    return binary;
}

void writeComputeInfo(Writer& writer, const ShaderComputeStageInfo& info) {
    for (const std::uint32_t value : info.numThreads) {
        writer.WriteU32(value);
    }
    writer.WriteU32(info.ldsSizeDwords);
    for (const bool value : info.groupIdEnable) {
        writer.WriteBool(value);
    }
    writer.WriteBool(info.tgSizeEnable);
    writer.WriteU32(info.threadIdComponentCount);
}

ShaderComputeStageInfo readComputeInfo(Reader& reader) {
    ShaderComputeStageInfo info{};
    for (std::uint32_t& value : info.numThreads) {
        value = reader.ReadU32();
    }
    info.ldsSizeDwords = reader.ReadU32();
    for (auto value : {0u, 1u, 2u}) {
        info.groupIdEnable[value] = reader.ReadBool();
    }
    info.tgSizeEnable = reader.ReadBool();
    info.threadIdComponentCount = reader.ReadU32();
    return info;
}

void writePixelInfo(Writer& writer, const ShaderPixelStageInfo& info) {
    writer.WriteU32(info.interpolatorCount);
    for (const std::uint32_t value : info.interpolatorSettings) {
        writer.WriteU32(value);
    }
    writer.WriteBool(info.wave32);
    writer.WriteU32(info.inputAddr);
    writer.WriteBool(info.hasPerspectiveCenterVgpr);
    writer.WriteBool(info.perspectiveCentroid);
    writer.WriteBool(info.posX);
    writer.WriteBool(info.posY);
    writer.WriteBool(info.posZ);
    writer.WriteBool(info.posW);
    writer.WriteBool(info.frontFace);
    writer.WriteBool(info.ancillary);
    writer.WriteBool(info.sampleShading);
    writer.WriteBool(info.noPerspective);
    writer.WriteBool(info.linearCentroid);
    writer.WriteBool(info.pixelKillEnable);
    writer.WriteBool(info.depthExportEnable);
    writer.WriteBool(info.sampleMaskExportEnable);
    writer.WriteBool(info.earlyZ);
    writer.WriteBool(info.executeOnNoop);
    writer.WriteU8(static_cast<std::uint8_t>(info.conservativeZExport));
    writer.WriteBool(info.orderedPixelShader);
    for (const std::uint8_t value : info.targetOutputMode) {
        writer.WriteU8(value);
    }
    for (const std::uint8_t value : info.targetExportMapping) {
        writer.WriteU8(value);
    }
    for (const ColorExportPacking value : info.targetExportPacking) {
        writer.WriteU8(static_cast<std::uint8_t>(value));
    }
    writer.WriteBool(info.dualSourceBlend);
    writer.WriteBool(info.alphaToCoverage);
    writer.WriteBool(info.stencilRefExportEnable);
    writer.WriteU8(static_cast<std::uint8_t>(info.rasterPrimitive));
    writer.WriteBool(info.layerExported);
    std::uint8_t dither = info.ditheredAlphaToCoverage ? (info.ditheredAlphaSamples == 2u ? 2u : 1u) : 0u;
    if (info.singleSampleDither != SingleSampleDither::None) {
        if (!info.alphaToCoverage || !info.ditheredAlphaToCoverage || info.ditheredAlphaSamples != 1u) throw std::runtime_error("RequestSerializer: invalid single-sample alpha-to-coverage");
        if (info.singleSampleDither == SingleSampleDither::E701) dither = 3u;
        else if (info.singleSampleDither == SingleSampleDither::Rounded18701) dither = 4u;
        else throw std::runtime_error("RequestSerializer: invalid single-sample dither mode");
    } else if (info.ditheredAlphaToCoverage && info.ditheredAlphaSamples != 2u && info.ditheredAlphaSamples != 8u) {
        throw std::runtime_error("RequestSerializer: invalid dithered alpha-to-coverage sample count");
    }
    writer.WriteU8(dither);
    writer.WriteBool(info.frontFaceAllBits);
    writer.WriteU8(info.quadPixelMask);
    for (const std::uint16_t mask : info.quadSampleMask) writer.WriteU32(mask);
    writer.WriteU32(info.reversedBlend);
    writer.WriteBool(info.iteratesSamples);
    writer.WriteU8(static_cast<std::uint8_t>(info.positionLocation));
    for (const std::uint8_t location : info.sampleLocations) writer.WriteU8(location);
    writer.WriteBool(info.stencilOperationValueExport);
    for (const std::uint32_t order : info.sampleOrder) writer.WriteU32(order);
    if (info.targetMerges.size() > 8u) throw std::runtime_error("a recompile request merges into more than eight color targets");
    const auto further = static_cast<std::uint32_t>(std::max<std::size_t>(info.targetMerges.size(), 1u) - 1u);
    for (std::uint32_t index = 0; index <= further; ++index) {
        const auto& merge = info.targetMerges.empty() ? TargetMerge{} : info.targetMerges[index];
        writer.WriteU8(merge.target);
        writer.WriteU32(merge.mask);
        writer.WriteU8(merge.samples);
        for (const std::uint32_t word : merge.descriptor) writer.WriteU32(word);
        writer.WriteBool(merge.depthStencilWrites);
        writer.WriteBool(merge.depthStencilTests);
        writer.WriteU8(static_cast<std::uint8_t>((merge.blend.enabled ? TargetBlendFlag : 0u) | (index == 0u ? further << FurtherMergeShift : 0u)));
        if (merge.blend.enabled) {
            const auto& blend = merge.blend;
            writer.WriteBool(blend.snorm);
            writer.WriteU8(blend.colorSource);
            writer.WriteU8(blend.colorDestination);
            writer.WriteU8(blend.colorOperation);
            writer.WriteU8(blend.alphaSource);
            writer.WriteU8(blend.alphaDestination);
            writer.WriteU8(blend.alphaOperation);
            writer.WriteU8(blend.writeMask);
            for (const std::uint32_t word : blend.constants) writer.WriteU32(word);
        }
        writer.WriteU8(static_cast<std::uint8_t>(merge.packing));
        writer.WriteU32(merge.blendControl);
        writer.WriteBool(merge.layered);
        writer.WriteU32(merge.firstSlice);
        writer.WriteU32(merge.lastSlice);
    }
    if (info.depthExportEnable) {
        writer.WriteU32(std::bit_cast<std::uint32_t>(info.depthExportMin));
        writer.WriteU32(std::bit_cast<std::uint32_t>(info.depthExportMax));
    }
}

ShaderPixelStageInfo readPixelInfo(Reader& reader, std::uint32_t version) {
    ShaderPixelStageInfo info{};
    info.interpolatorCount = reader.ReadU32();
    for (std::uint32_t& value : info.interpolatorSettings) {
        value = reader.ReadU32();
    }
    info.wave32 = reader.ReadBool();
    const auto inputAddrOrCenterVgpr = reader.ReadU32();
    info.hasPerspectiveCenterVgpr = reader.ReadBool();
    if (version >= 5u) {
        info.inputAddr = inputAddrOrCenterVgpr;
        info.perspectiveCentroid = reader.ReadBool();
    }
    info.posX = reader.ReadBool();
    info.posY = reader.ReadBool();
    info.posZ = reader.ReadBool();
    info.posW = reader.ReadBool();
    info.frontFace = reader.ReadBool();
    info.ancillary = reader.ReadBool();
    info.sampleShading = reader.ReadBool();
    info.noPerspective = reader.ReadBool();
    if (version >= 5u) info.linearCentroid = reader.ReadBool();
    info.pixelKillEnable = reader.ReadBool();
    info.depthExportEnable = reader.ReadBool();
    info.sampleMaskExportEnable = reader.ReadBool();
    info.earlyZ = reader.ReadBool();
    info.executeOnNoop = reader.ReadBool();
    if (version >= 7u) info.conservativeZExport = readConservativeZExport(reader);
    if (version >= 11u) info.orderedPixelShader = reader.ReadBool();
    for (std::uint8_t& value : info.targetOutputMode) {
        value = reader.ReadU8();
    }
    if (version >= 8u) {
        for (std::uint8_t& value : info.targetExportMapping) {
            value = reader.ReadU8();
        }
    } else {
        info.targetExportMapping.fill(0u);
    }
    if (version >= 14u) {
        for (ColorExportPacking& value : info.targetExportPacking) {
            value = readColorExportPacking(reader);
        }
    }
    if (version >= 15u) info.dualSourceBlend = reader.ReadBool();
    if (version >= 16u) info.alphaToCoverage = reader.ReadBool();
    if (version >= 17u) info.stencilRefExportEnable = reader.ReadBool();
    if (version >= 19u) info.rasterPrimitive = readRasterPrimitive(reader);
    if (version >= 23u) info.layerExported = reader.ReadBool();
    if (version >= 25u) {
        const auto dither = reader.ReadU8();
        if (dither > (version >= 63u ? 4u : version >= 47u ? 2u : 1u)) throw std::runtime_error("RequestSerializer: invalid alpha-to-coverage dither value");
        info.ditheredAlphaToCoverage = dither != 0u;
        info.ditheredAlphaSamples = dither >= 3u ? 1u : dither == 2u ? 2u : 8u;
        info.singleSampleDither = dither == 3u ? SingleSampleDither::E701 : dither == 4u ? SingleSampleDither::Rounded18701 : SingleSampleDither::None;
    }
    if (version >= 27u) info.frontFaceAllBits = reader.ReadBool();
    if (version >= 28u) info.quadPixelMask = reader.ReadU8();
    if (version >= 29u) {
        for (std::uint16_t& mask : info.quadSampleMask) {
            const auto value = reader.ReadU32();
            if (value > 0xffffu) throw std::runtime_error("invalid recompile request quad sample mask");
            mask = static_cast<std::uint16_t>(value);
        }
    }
    if (version >= 30u) info.reversedBlend = reader.ReadU32();
    if (version >= 34u) {
        info.iteratesSamples = reader.ReadBool();
        info.positionLocation = readPixelPositionLocation(reader);
        for (std::uint8_t& location : info.sampleLocations) location = reader.ReadU8();
    }
    if (version >= 37u) info.stencilOperationValueExport = reader.ReadBool();
    if (version >= 42u) {
        for (std::uint32_t& order : info.sampleOrder) order = reader.ReadU32();
    }
    for (std::uint32_t index = 0, count = version >= 46u ? 1u : 0u; index < count; ++index) {
        TargetMerge merge;
        merge.target = reader.ReadU8();
        const auto word = reader.ReadU32();
        merge.mask = version < 55u ? word & 0xffffu : word;
        merge.samples = reader.ReadU8();
        for (std::uint32_t& descriptor : merge.descriptor) descriptor = reader.ReadU32();
        merge.depthStencilWrites = reader.ReadBool();
        merge.depthStencilTests = reader.ReadBool();
        const std::uint32_t flags = version < 55u ? word >> TargetMergeFlagShift : reader.ReadU8();
        if ((flags & ~(TargetBlendFlag | (index == 0u ? FurtherMergeMask : 0u))) != 0u) throw std::runtime_error("invalid recompile request target merge mask");
        count += (flags & FurtherMergeMask) >> FurtherMergeShift;
        if ((flags & TargetBlendFlag) != 0u) {
            auto& blend = merge.blend;
            blend.enabled = true;
            blend.snorm = reader.ReadBool();
            blend.colorSource = reader.ReadU8();
            blend.colorDestination = reader.ReadU8();
            blend.colorOperation = reader.ReadU8();
            blend.alphaSource = reader.ReadU8();
            blend.alphaDestination = reader.ReadU8();
            blend.alphaOperation = reader.ReadU8();
            blend.writeMask = reader.ReadU8();
            for (std::uint32_t& constant : blend.constants) constant = reader.ReadU32();
        }
        if (version >= 55u) {
            merge.packing = readColorExportPacking(reader);
            merge.blendControl = reader.ReadU32();
            merge.layered = reader.ReadBool();
            merge.firstSlice = reader.ReadU32();
            merge.lastSlice = reader.ReadU32();
        } else if (merge.mask != 0u && !merge.blend.enabled) {
            merge.packing = ColorExportPacking::Unorm4_4_4_4;
        }
        if (merge.mask != 0u) info.targetMerges.push_back(merge);
        else if (index != 0u || count != 1u) throw std::runtime_error("invalid recompile request target merge mask");
    }
    if (version >= 49u && info.depthExportEnable) {
        info.depthExportMin = std::bit_cast<float>(reader.ReadU32());
        info.depthExportMax = std::bit_cast<float>(reader.ReadU32());
    }
    if (version < 5u) {
        const auto input = [](PixelInput value, bool present) { return present ? PixelInputBit(value) : 0u; };
        info.inputAddr = input(PixelInput::PerspectiveSample, info.hasPerspectiveCenterVgpr && inputAddrOrCenterVgpr == 2u) | input(PixelInput::PerspectiveCenter, info.hasPerspectiveCenterVgpr) |
            input(PixelInput::LinearSample, info.sampleShading) | input(PixelInput::LinearCenter, info.noPerspective) |
            input(PixelInput::PositionX, info.posX) | input(PixelInput::PositionY, info.posY) | input(PixelInput::PositionZ, info.posZ) | input(PixelInput::PositionW, info.posW) |
            input(PixelInput::FrontFace, info.frontFace) | input(PixelInput::Ancillary, info.ancillary);
        if (info.sampleShading) info.inputAddr |= PixelInputBit(PixelInput::PerspectiveSample);
    }
    return info;
}

void writeVertexInfo(Writer& writer, const ShaderVertexStageInfo& info) {
    for (const auto& resource : info.resources) {
        for (const std::uint32_t value : resource.fields) {
            writer.WriteU32(value);
        }
    }
    for (const auto& destination : info.resourcesDst) {
        writer.WriteI32(destination.registerStart);
        writer.WriteI32(destination.registersNum);
        writer.WriteI32(destination.attrId);
        writer.WriteU32(destination.fetchIndex);
    }
    writer.WriteU32(info.resourcesNum);
    writer.WriteU32(info.fetchAttribReg);
    writer.WriteU32(info.fetchBufferReg);
    writer.WriteBool(info.fetchEmbedded);
    writer.WriteU32(info.paClVsOutCntl);
}

ShaderVertexStageInfo readVertexInfo(Reader& reader, std::uint32_t version) {
    ShaderVertexStageInfo info{};
    for (auto& resource : info.resources) {
        for (std::uint32_t& value : resource.fields) {
            value = reader.ReadU32();
        }
    }
    for (auto& destination : info.resourcesDst) {
        destination.registerStart = reader.ReadI32();
        destination.registersNum = reader.ReadI32();
        destination.attrId = reader.ReadI32();
        destination.fetchIndex = reader.ReadU32();
    }
    info.resourcesNum = reader.ReadU32();
    info.fetchAttribReg = reader.ReadU32();
    info.fetchBufferReg = reader.ReadU32();
    info.fetchEmbedded = reader.ReadBool();
    if (version >= 20u) info.paClVsOutCntl = reader.ReadU32();
    return info;
}

void writeMeshTargetLimits(Writer& writer, const MeshTargetLimits& limits) {
    for (const std::uint32_t value : limits.maxWorkgroupSize) {
        writer.WriteU32(value);
    }
    writer.WriteU32(limits.maxWorkgroupInvocations);
    writer.WriteU32(limits.maxSharedMemoryBytes);
    writer.WriteU32(limits.maxOutputVertices);
    writer.WriteU32(limits.maxOutputPrimitives);
    writer.WriteU32(limits.maxOutputComponents);
    writer.WriteU32(limits.maxOutputMemoryBytes);
    writer.WriteU32(limits.outputPerVertexGranularity);
    writer.WriteU32(limits.outputPerPrimitiveGranularity);
}

MeshTargetLimits readMeshTargetLimits(Reader& reader) {
    MeshTargetLimits limits{};
    for (std::uint32_t& value : limits.maxWorkgroupSize) {
        value = reader.ReadU32();
    }
    limits.maxWorkgroupInvocations = reader.ReadU32();
    limits.maxSharedMemoryBytes = reader.ReadU32();
    limits.maxOutputVertices = reader.ReadU32();
    limits.maxOutputPrimitives = reader.ReadU32();
    limits.maxOutputComponents = reader.ReadU32();
    limits.maxOutputMemoryBytes = reader.ReadU32();
    limits.outputPerVertexGranularity = reader.ReadU32();
    limits.outputPerPrimitiveGranularity = reader.ReadU32();
    return limits;
}

std::array<std::uint32_t*, 24> descriptorLimitFields(DescriptorTargetLimits& limits) {
    return {&limits.stageResources, &limits.stageStorageBuffers, &limits.stageSampledImages, &limits.stageStorageImages, &limits.stageSamplers, &limits.setStorageBuffers, &limits.setSampledImages, &limits.setStorageImages, &limits.setSamplers, &limits.imageTable, &limits.storageTable, &limits.samplerTable,
            &limits.heapSamplers, &limits.heapSampledImages, &limits.heapStorageImages, &limits.afterBindStageResources, &limits.afterBindStageStorageBuffers, &limits.afterBindStageSampledImages, &limits.afterBindStageStorageImages, &limits.afterBindStageSamplers, &limits.afterBindSetStorageBuffers, &limits.afterBindSetSampledImages, &limits.afterBindSetStorageImages, &limits.afterBindSetSamplers};
}

void writeTessellationTargetLimits(Writer& writer, const TessellationTargetLimits& limits) {
    writer.WriteU32(limits.maxPatchSize);
    writer.WriteU32(limits.maxControlPerVertexInputComponents);
    writer.WriteU32(limits.maxControlPerVertexOutputComponents);
    writer.WriteU32(limits.maxControlPerPatchOutputComponents);
    writer.WriteU32(limits.maxControlTotalOutputComponents);
    writer.WriteU32(limits.maxEvaluationInputComponents);
    writer.WriteU32(limits.maxEvaluationOutputComponents);
}

TessellationTargetLimits readTessellationTargetLimits(Reader& reader) {
    TessellationTargetLimits limits{};
    limits.maxPatchSize = reader.ReadU32();
    limits.maxControlPerVertexInputComponents = reader.ReadU32();
    limits.maxControlPerVertexOutputComponents = reader.ReadU32();
    limits.maxControlPerPatchOutputComponents = reader.ReadU32();
    limits.maxControlTotalOutputComponents = reader.ReadU32();
    limits.maxEvaluationInputComponents = reader.ReadU32();
    limits.maxEvaluationOutputComponents = reader.ReadU32();
    return limits;
}

void writeMeshConfiguration(Writer& writer, const MeshConfiguration& configuration) {
    writer.WriteU32(configuration.inputPrimitive);
    writer.WriteU32(configuration.primitivesPerGroup);
    writer.WriteU32(configuration.verticesPerGroup);
    writer.WriteU32(configuration.maxVertices);
    writer.WriteU32(configuration.maxPrimitives);
    writer.WriteU32(configuration.threadsPerGroup);
    writer.WriteU32(configuration.ldsSizeDwords);
    writer.WriteU32(configuration.provokingVertex);
    writer.WriteU32(configuration.esgsItemSize);
    writer.WriteU32(configuration.outputPrimitiveSize);
    writer.WriteU32(configuration.verticesPerPrimitive);
}

MeshConfiguration readMeshConfiguration(Reader& reader, std::uint32_t version) {
    MeshConfiguration configuration{};
    configuration.inputPrimitive = reader.ReadU32();
    configuration.primitivesPerGroup = reader.ReadU32();
    configuration.verticesPerGroup = reader.ReadU32();
    configuration.maxVertices = reader.ReadU32();
    configuration.maxPrimitives = reader.ReadU32();
    configuration.threadsPerGroup = reader.ReadU32();
    configuration.ldsSizeDwords = reader.ReadU32();
    configuration.provokingVertex = reader.ReadU32();
    configuration.esgsItemSize = version >= 4u ? reader.ReadU32() : 4u;
    if (version >= 31u) configuration.outputPrimitiveSize = reader.ReadU32();
    if (version >= 67u) configuration.verticesPerPrimitive = reader.ReadU32();
    return configuration;
}

void writeTessellationConfiguration(Writer& writer, const TessellationConfiguration& configuration) {
    writer.WriteU32(configuration.inputControlPoints);
    writer.WriteU32(configuration.outputControlPoints);
    writer.WriteU32(configuration.domain);
    writer.WriteU32(configuration.partitioning);
    writer.WriteU32(configuration.outputTopology);
    writer.WriteU32(configuration.patchesPerGroup);
    writer.WriteU32(configuration.primitiveGroupSize);
    writer.WriteBool(configuration.breakAtInstance);
    writer.WriteBool(configuration.mergedHull);
}

TessellationConfiguration readTessellationConfiguration(Reader& reader, std::uint32_t version) {
    TessellationConfiguration configuration{};
    configuration.inputControlPoints = reader.ReadU32();
    configuration.outputControlPoints = reader.ReadU32();
    configuration.domain = reader.ReadU32();
    configuration.partitioning = reader.ReadU32();
    configuration.outputTopology = reader.ReadU32();
    if (version >= 22u) configuration.patchesPerGroup = reader.ReadU32();
    if (version >= 24u) {
        configuration.primitiveGroupSize = reader.ReadU32();
        configuration.breakAtInstance = reader.ReadBool();
    }
    if (version >= 39u) configuration.mergedHull = reader.ReadBool();
    return configuration;
}

void writeGuestContext(Writer& writer, const GuestContext& context) {
    writer.WriteU32(context.waveSize);
    writer.WriteU32(context.userDataBaseRegister);
    writer.WriteU32Span(context.userData);
    writer.WriteBool(context.compute.has_value());
    if (context.compute.has_value()) {
        writeComputeInfo(writer, *context.compute);
    }
    writer.WriteBool(context.pixel.has_value());
    if (context.pixel.has_value()) {
        writePixelInfo(writer, *context.pixel);
    }
    writer.WriteBool(context.vertex.has_value());
    if (context.vertex.has_value()) {
        writeVertexInfo(writer, *context.vertex);
    }
    writer.WriteU64(context.memory.size());
    for (const auto& region : context.memory) {
        writer.WriteU64(region.guestAddress);
        writer.WriteBytes(region.bytes);
    }
    writer.WriteBool(context.floatMode.has_value());
    if (context.floatMode.has_value()) {
        writer.WriteU32(context.floatMode->floatMode);
        writer.WriteBool(context.floatMode->dx10Clamp);
        writer.WriteBool(context.floatMode->ieeeMode);
        writer.WriteBool(context.floatMode->fp16Overflow);
    }
}

GuestContext readGuestContext(Reader& reader, DeserializedRequest& result, std::uint32_t version) {
    GuestContext context{};
    context.waveSize = reader.ReadU32();
    context.userDataBaseRegister = reader.ReadU32();
    result.userData = reader.ReadU32Vector();
    context.userData = result.userData;
    if (reader.ReadBool()) {
        result.compute = readComputeInfo(reader);
        context.compute = result.compute;
    }
    if (reader.ReadBool()) {
        result.pixel = readPixelInfo(reader, version);
        context.pixel = result.pixel;
    }
    if (reader.ReadBool()) {
        result.vertex = readVertexInfo(reader, version);
        context.vertex = result.vertex;
    }
    const auto regionCount = reader.ReadU64();
    reader.Require(regionCount, 16u);
    result.memoryBytesStorage.reserve(regionCount);
    result.memory.reserve(regionCount);
    for (std::uint64_t i = 0; i < regionCount; i++) {
        MemoryRegion region{};
        region.guestAddress = reader.ReadU64();
        result.memoryBytesStorage.push_back(reader.ReadBytes());
        region.bytes = result.memoryBytesStorage.back();
        result.memory.push_back(region);
    }
    context.memory = result.memory;
    if (version >= 13u && reader.ReadBool()) {
        ShaderFloatMode mode;
        mode.floatMode = reader.ReadU32();
        mode.dx10Clamp = reader.ReadBool();
        mode.ieeeMode = reader.ReadBool();
        mode.fp16Overflow = reader.ReadBool();
        context.floatMode = mode;
    }
    return context;
}

void writeSpirvTarget(Writer& writer, const SpirvTarget& target) {
    writer.WriteU32(target.vulkanVersion);
    writer.WriteU32(target.spirvVersion);
    writer.WriteU32(target.subgroupSize);
    writer.WriteU32(target.bdaAbiVersion);
    writer.WriteU32Span(target.supportedCapabilities);
    writer.WriteU64(target.supportedExtensions.size());
    for (const std::string_view extension : target.supportedExtensions) {
        writer.WriteString(extension);
    }
    writer.WriteBool(target.fragmentShaderBarycentricEnabled);
    for (const std::uint32_t value : target.maxWorkgroupSize) {
        writer.WriteU32(value);
    }
    writer.WriteU32(target.maxWorkgroupInvocations);
    writer.WriteU32(target.maxWorkgroupSharedMemoryBytes);
    writer.WriteBool(target.mesh.has_value());
    if (target.mesh.has_value()) {
        writeMeshTargetLimits(writer, *target.mesh);
    }
    writer.WriteBool(target.tessellation.has_value());
    if (target.tessellation.has_value()) {
        writeTessellationTargetLimits(writer, *target.tessellation);
    }
}

SpirvTarget readSpirvTarget(Reader& reader, DeserializedRequest& result) {
    SpirvTarget target{};
    target.vulkanVersion = reader.ReadU32();
    target.spirvVersion = reader.ReadU32();
    target.subgroupSize = reader.ReadU32();
    target.bdaAbiVersion = reader.ReadU32();
    result.supportedCapabilities = reader.ReadU32Vector();
    target.supportedCapabilities = result.supportedCapabilities;
    const auto extensionCount = reader.ReadU64();
    reader.Require(extensionCount, 8u);
    result.supportedExtensionStorage.reserve(extensionCount);
    result.supportedExtensions.reserve(extensionCount);
    for (std::uint64_t i = 0; i < extensionCount; i++) {
        result.supportedExtensionStorage.push_back(reader.ReadString());
        result.supportedExtensions.push_back(result.supportedExtensionStorage.back());
    }
    target.supportedExtensions = result.supportedExtensions;
    target.fragmentShaderBarycentricEnabled = reader.ReadBool();
    for (std::uint32_t& value : target.maxWorkgroupSize) {
        value = reader.ReadU32();
    }
    target.maxWorkgroupInvocations = reader.ReadU32();
    target.maxWorkgroupSharedMemoryBytes = reader.ReadU32();
    if (reader.ReadBool()) {
        result.mesh = readMeshTargetLimits(reader);
        target.mesh = result.mesh;
    }
    if (reader.ReadBool()) {
        result.tessellation = readTessellationTargetLimits(reader);
        target.tessellation = result.tessellation;
    }
    return target;
}

void writeBindingLayout(Writer& writer, const BindingLayout& layout) {
    writer.WriteU32(layout.descriptorSet);
    writer.WriteU32(layout.firstBinding);
    writer.WriteU32(layout.pushConstantOffsetBytes);
    writer.WriteU32(layout.pushConstantSizeBytes);
}

BindingLayout readBindingLayout(Reader& reader) {
    BindingLayout layout{};
    layout.descriptorSet = reader.ReadU32();
    layout.firstBinding = reader.ReadU32();
    layout.pushConstantOffsetBytes = reader.ReadU32();
    layout.pushConstantSizeBytes = reader.ReadU32();
    return layout;
}

void writeGeometryConfiguration(Writer& writer, const GeometryConfiguration& geometry) {
    for (const auto value : {geometry.inputVertices, geometry.outputTopology, geometry.maxVertices, geometry.instances, geometry.esgsItemDwords, geometry.vertexDwords}) writer.WriteU32(value);
    writer.WriteU64(geometry.exports.size());
    for (const auto& copy : geometry.exports) {
        writer.WriteU32(copy.target);
        writer.WriteU32(copy.enable);
        writer.WriteU32(copy.constants);
        for (const auto value : copy.values) writer.WriteU32(value);
        writer.WriteBool(copy.done);
    }
}

GeometryConfiguration readGeometryConfiguration(Reader& reader) {
    GeometryConfiguration geometry;
    for (auto* value : {&geometry.inputVertices, &geometry.outputTopology, &geometry.maxVertices, &geometry.instances, &geometry.esgsItemDwords, &geometry.vertexDwords}) *value = reader.ReadU32();
    const auto count = reader.ReadU64();
    reader.Require(count, 29u);
    for (std::uint64_t i = 0; i < count; i++) {
        GeometryCopyExport copy;
        copy.target = reader.ReadU32();
        copy.enable = reader.ReadU32();
        copy.constants = reader.ReadU32();
        for (auto& value : copy.values) value = reader.ReadU32();
        copy.done = reader.ReadBool();
        geometry.exports.push_back(copy);
    }
    return geometry;
}

void writeGraphicsCompileContext(Writer& writer, const GraphicsCompileContext& graphics) {
    writer.WriteU32(graphics.firstUserSgpr);
    writer.WriteU64(graphics.linkedPrograms.size());
    for (const auto& program : graphics.linkedPrograms) {
        writer.WriteU8(static_cast<std::uint8_t>(program.role));
        writeShaderBinary(writer, program.binary);
        writer.WriteU32(program.userDataBaseRegister);
        writer.WriteU32(program.firstUserSgpr);
        writer.WriteU32Span(program.userData);
    }
    writer.WriteBool(graphics.mesh.has_value());
    if (graphics.mesh.has_value()) {
        writeMeshConfiguration(writer, *graphics.mesh);
    }
    writer.WriteBool(graphics.tessellation.has_value());
    if (graphics.tessellation.has_value()) {
        writeTessellationConfiguration(writer, *graphics.tessellation);
    }
    writer.WriteU64(graphics.draw.indexAddress);
    writer.WriteU32(graphics.draw.indexCount);
    writer.WriteU32(graphics.draw.indexElementBytes);
    writer.WriteU32(graphics.draw.instanceCount);
    writer.WriteBool(graphics.meshBarycentrics.has_value());
    if (graphics.meshBarycentrics.has_value()) {
        const auto& barycentrics = *graphics.meshBarycentrics;
        writer.WriteBool(barycentrics.emulation.active);
        writer.WriteBool(barycentrics.emulation.smooth);
        writer.WriteBool(barycentrics.emulation.linear);
        writer.WriteU64(barycentrics.parameters.size());
        for (const auto& parameter : barycentrics.parameters) {
            writer.WriteU32(parameter.location);
            writer.WriteU32(parameter.sourceLocation);
            writer.WriteBool(parameter.perVertex);
        }
    }
}

GraphicsCompileContext readGraphicsCompileContext(Reader& reader, DeserializedGraphicsCompileContext& storage, std::uint32_t version) {
    GraphicsCompileContext graphics{};
    graphics.firstUserSgpr = reader.ReadU32();
    const auto programCount = reader.ReadU64();
    reader.Require(programCount, 50u);
    storage.linkedProgramStorage.reserve(programCount);
    storage.linkedPrograms.reserve(programCount);
    for (std::uint64_t i = 0; i < programCount; i++) {
        LinkedProgram program{};
        program.role = readProgramRole(reader);
        DeserializedLinkedProgram programStorage{};
        program.binary = readShaderBinary(reader, programStorage.code, programStorage.header);
        program.userDataBaseRegister = reader.ReadU32();
        program.firstUserSgpr = reader.ReadU32();
        programStorage.userData = reader.ReadU32Vector();
        storage.linkedProgramStorage.push_back(std::move(programStorage));
        const auto& storedProgram = storage.linkedProgramStorage.back();
        program.binary.code = storedProgram.code;
        program.binary.header = storedProgram.header;
        program.userData = storedProgram.userData;
        storage.linkedPrograms.push_back(program);
    }
    graphics.linkedPrograms = storage.linkedPrograms;
    if (reader.ReadBool()) {
        storage.mesh = readMeshConfiguration(reader, version);
        graphics.mesh = storage.mesh;
    }
    if (reader.ReadBool()) {
        storage.tessellation = readTessellationConfiguration(reader, version);
        graphics.tessellation = storage.tessellation;
    }
    storage.draw.indexAddress = reader.ReadU64();
    storage.draw.indexCount = reader.ReadU32();
    storage.draw.indexElementBytes = reader.ReadU32();
    storage.draw.instanceCount = reader.ReadU32();
    graphics.draw = storage.draw;
    if (version >= 38u && reader.ReadBool()) {
        MeshBarycentricLayout barycentrics;
        barycentrics.emulation.active = reader.ReadBool();
        barycentrics.emulation.smooth = reader.ReadBool();
        barycentrics.emulation.linear = reader.ReadBool();
        const auto count = reader.ReadU64();
        reader.Require(count, 9u);
        for (std::uint64_t i = 0; i < count; i++) {
            FragmentParameter parameter{};
            parameter.location = reader.ReadU32();
            parameter.sourceLocation = reader.ReadU32();
            parameter.perVertex = reader.ReadBool();
            barycentrics.parameters.push_back(parameter);
        }
        graphics.meshBarycentrics = std::move(barycentrics);
    }
    return graphics;
}

void readGraphicsFields(Reader& reader, DeserializedRequest& result) {
    auto& request = result.request;
    const auto gcnGuestShaders = reader.ReadU8();
    if (gcnGuestShaders > 2u) throw std::runtime_error("RequestSerializer: invalid gcnGuestShaders value");
    if (gcnGuestShaders != 0u) request.gcnGuestShaders = gcnGuestShaders == 2u;
    request.target.bindlessImages = reader.ReadBool();
    request.target.bindlessFragmentSubgroups = reader.ReadBool();
    if (reader.ReadBool()) {
        auto& limits = request.target.descriptorLimits.emplace();
        for (auto* field : descriptorLimitFields(limits)) *field = reader.ReadU32();
        limits.missingPlaceholderHeaps = reader.ReadU64();
    }
    auto fields = reader.ReadU32();
    for (const auto& flag : GraphicsFieldsTargetFlags) {
        request.target.*flag.member = (fields & flag.bit) != 0u;
        fields &= ~flag.bit;
    }
    const bool lifted = (fields & GraphicsFieldsLiftedOffsets) != 0u;
    fields &= ~GraphicsFieldsLiftedOffsets;
    if (fields > RuntimeGraphicsFieldsStride) throw std::runtime_error("RequestSerializer: invalid run-time graphics fields mode");
    result.runtimeGraphicsFields = fields;
    result.runtimeDescriptorFields = reader.ReadBool();
    if (reader.ReadBool()) {
        if (!request.graphics.has_value()) throw std::runtime_error("RequestSerializer: specialized image selectors without a graphics context");
        request.graphics->specializedImageSelectors = true;
    }
    if (lifted) {
        result.liftedOffsets = reader.ReadU32Vector();
        request.context.liftedOffsets = result.liftedOffsets;
    }
}

constexpr std::uint32_t GraphicsFieldsBaseVersion = 68u;

std::uint32_t graphicsFieldsMode() {
    return !PipelineSpecialization::RuntimeGraphicsFields(false) ? RuntimeGraphicsFieldsOff : PipelineSpecialization::RuntimeGraphicsFormats(false) ? RuntimeGraphicsFieldsAll : RuntimeGraphicsFieldsStride;
}

bool specializesImageSelectors(const RecompileRequest& request) {
    return request.graphics.has_value() && request.graphics->specializedImageSelectors;
}

bool usesGraphicsFields(const RecompileRequest& request) {
    return graphicsFieldsMode() != RuntimeGraphicsFieldsOff || specializesImageSelectors(request);
}

bool isTessellated(const RecompileRequest& request) {
    return request.graphics.has_value() && request.graphics->tessellation.has_value();
}

bool hasGuestGeometry(const RecompileRequest& request) {
    return request.graphics.has_value() && request.graphics->geometry.has_value();
}

void writeGraphicsFieldsState(Writer& writer, const RecompileRequest& request) {
    writer.WriteU32(graphicsFieldsMode());
    writer.WriteBool(PipelineSpecialization::RuntimeDescriptorFields(true));
    writer.WriteBool(specializesImageSelectors(request));
}

void readGraphicsFieldsState(Reader& reader, DeserializedRequest& result) {
    const auto mode = reader.ReadU32();
    if (mode > RuntimeGraphicsFieldsStride) throw std::runtime_error("RequestSerializer: invalid run-time graphics fields mode");
    result.runtimeGraphicsFields = mode;
    result.runtimeDescriptorFields = reader.ReadBool();
    result.request.graphics->specializedImageSelectors = reader.ReadBool();
}

std::string serializeNumbered(const RecompileRequest& request, bool graphicsFieldsBase = false) {
    std::string buffer;
    Writer writer(buffer);
    const bool tessellated = isTessellated(request);
    const bool geometry = hasGuestGeometry(request);
    const bool descriptorLimits = request.target.descriptorLimits.has_value() && (PipelineSpecialization::RuntimeDescriptorFields(true) || ((tessellated || geometry) && usesGraphicsFields(request)));
    writer.WriteU32(0x41505335u);
    const bool extended = !graphicsFieldsBase && !request.context.splitState.empty();
    const bool heapOptions = request.target.bindlessImages || !request.target.bindlessFragmentSubgroups;
    const bool gcnOption = request.gcnGuestShaders.has_value();
    const bool sharedInt64Atomics = request.target.sharedInt64Atomics;
    const bool coupledDenorms = request.target.coupledF16F64Denorms;
    const bool lifted = !graphicsFieldsBase && !request.context.liftedOffsets.empty();
    const bool numberedForm = tessellated || geometry || extended || lifted || sharedInt64Atomics || coupledDenorms;
    writer.WriteU32(geometry ? GeometryRequestVersion : tessellated ? TessellationConstantsRequestVersion : lifted ? LiftedOffsetsRequestVersion : extended ? 95u : coupledDenorms ? CoupledDenormsRequestVersion : sharedInt64Atomics ? SharedInt64AtomicsRequestVersion : descriptorLimits ? DescriptorLimitsRequestVersion : heapOptions ? (gcnOption ? 82u : 74u) : (gcnOption ? 69u : 68u));
    writeShaderBinary(writer, request.shader);
    writeGuestContext(writer, request.context);
    writeSpirvTarget(writer, request.target);
    writeBindingLayout(writer, request.layout);
    writer.WriteBool(request.graphics.has_value());
    if (request.graphics.has_value()) {
        writeGraphicsCompileContext(writer, *request.graphics);
    }
    writer.WriteBool(request.useCache);
    if (request.context.compute.has_value()) {
        for (const std::uint32_t value : request.context.compute->partialThreads) {
            writer.WriteU32(value);
        }
    }
    writer.WriteBool(request.target.nonConstantImageOffsets);
    writer.WriteU32(request.target.srgbDecodeFormats);
    if (request.context.compute.has_value()) writer.WriteU32(request.context.compute->scratchDwords);
    writer.WriteBool(request.target.narrowSubgroupClock);
    writer.WriteBool(request.target.float64DenormPreserve);
    writer.WriteBool(request.target.registrationModules);
    writer.WriteU32(request.target.registrationWordLimit);
    writer.WriteBool(request.target.vertexSubgroups);
    writer.WriteBool(request.target.float16DenormPreserve);
    writer.WriteU32Span(request.context.linkedCallFallbacks);
    writer.WriteBool(request.target.spannedWaves);
    writer.WriteBool(request.target.depthRangeRemap);
    if (request.context.vertex.has_value()) {
        writer.WriteU32(request.context.vertex->depthRemapMode);
    }
    writer.WriteBool(request.target.float32FlushToZero);
    writer.WriteBool(request.target.float32DenormPreserve);
    if (request.context.vertex.has_value()) {
        writer.WriteBool(request.context.vertex->pointList);
        writer.WriteU32(std::bit_cast<std::uint32_t>(request.context.vertex->pointSize));
        writer.WriteU32(std::bit_cast<std::uint32_t>(request.context.vertex->pointSizeMin));
        writer.WriteU32(std::bit_cast<std::uint32_t>(request.context.vertex->pointSizeMax));
    }
    writer.WriteBool(request.target.fusedExactArithmetic);
    writer.WriteBool(request.target.largePixelFunctionLdsBuffer);
    writer.WriteU32(request.target.pixelFunctionStorageDwords);
    writer.WriteBool(request.target.fragmentBarycentricBuiltins);
    writer.WriteBool(request.target.tessellationEvaluationSubgroups);
    writer.WriteBool(request.target.hostInterpolationFirst);
    writer.WriteBool(request.target.shaderImageMinLod);
    writer.WriteBool(request.target.float16WidenNans);
    writer.WriteBool(request.target.float16NarrowNans);
    if (request.context.compute.has_value()) {
        writer.WriteU32(request.context.compute->granulatedVgprCount);
        writer.WriteU32(request.context.compute->sharedVgprBlocks);
    }
    writer.WriteU32(request.target.maxImageArrayLayers);
    writer.WriteBool(request.target.fixedPushSlots);
    writer.WriteBool(request.target.spannedAnySubgroup);
    writer.WriteU32Span(request.context.splitState);
    writer.WriteBool(request.target.windowSelects);
    writer.WriteBool(request.context.convertedSamples);
    writer.WriteBool(request.context.layerRowSamples);
    writer.WriteBool(request.target.robustBufferAccess2);
    writer.WriteBool(request.target.exactRobustLoads);
    writer.WriteBool(request.target.waveLdsMemoryBarriers);
    writer.WriteBool(request.target.deviceScopeLdsMemoryBarriers);
    writer.WriteBool(request.target.ldsLockFences);
    writer.WriteBool(request.target.deviceAtomicWorkgroupMemoryBarriers);
    writer.WriteBool(request.target.meshWindowBuffer);
    writer.WriteBool(request.target.float16HostNans);
    writer.WriteBool(request.target.meshInlineFunctions);
    writer.WriteBool(request.target.splitWaveGroups);
    if (numberedForm || descriptorLimits || gcnOption) writer.WriteU8(!gcnOption ? 0u : *request.gcnGuestShaders ? 2u : 1u);
    if (numberedForm || descriptorLimits || heapOptions) {
        writer.WriteBool(request.target.bindlessImages);
        writer.WriteBool(request.target.bindlessFragmentSubgroups);
    }
    if (numberedForm) writer.WriteBool(descriptorLimits);
    if (descriptorLimits) {
        auto limits = *request.target.descriptorLimits;
        for (const auto* field : descriptorLimitFields(limits)) writer.WriteU32(*field);
        writer.WriteU64(limits.missingPlaceholderHeaps);
    }
    if (numberedForm) writer.WriteBool(sharedInt64Atomics);
    if (tessellated || geometry || extended || lifted || coupledDenorms) writer.WriteBool(coupledDenorms);
    if (tessellated || geometry || lifted) writer.WriteU32Span(request.context.liftedOffsets);
    if (tessellated || geometry) writeGraphicsFieldsState(writer, request);
    if (tessellated) {
        writer.WriteBool(request.graphics->tessellation->onChip);
        const auto& constants = request.graphics->tessellationConstants;
        writer.WriteBool(constants.has_value());
        if (constants) {
            for (const auto word : *constants) writer.WriteU32(word);
        }
    }
    if (geometry) writeGeometryConfiguration(writer, *request.graphics->geometry);
    if (request.graphics.has_value() && request.graphics->emulateBarycentrics) writer.WriteBool(true);
    return buffer;
}

std::string serializeGraphicsFields(const RecompileRequest& request, std::uint32_t mode, bool selectors) {
    auto base = request;
    base.gcnGuestShaders.reset();
    base.target.descriptorLimits.reset();
    base.target.bindlessImages = false;
    base.target.bindlessFragmentSubgroups = true;
    for (const auto& flag : GraphicsFieldsTargetFlags) base.target.*flag.member = false;
    if (base.graphics.has_value()) base.graphics->emulateBarycentrics = false;
    std::string buffer = serializeNumbered(base, true);
    Reader header(buffer);
    const auto signature = header.ReadU32();
    if (header.ReadU32() != GraphicsFieldsBaseVersion) throw std::runtime_error("RequestSerializer: a request option has no place among the run-time graphics fields");
    std::string replaced;
    Writer version(replaced);
    version.WriteU32(signature);
    version.WriteU32(GraphicsFieldsRequestVersion);
    buffer.replace(0u, replaced.size(), replaced);
    Writer writer(buffer);
    writer.WriteU8(!request.gcnGuestShaders.has_value() ? 0u : *request.gcnGuestShaders ? 2u : 1u);
    writer.WriteBool(request.target.bindlessImages);
    writer.WriteBool(request.target.bindlessFragmentSubgroups);
    writer.WriteBool(request.target.descriptorLimits.has_value());
    if (request.target.descriptorLimits.has_value()) {
        auto limits = *request.target.descriptorLimits;
        for (const auto* field : descriptorLimitFields(limits)) writer.WriteU32(*field);
        writer.WriteU64(limits.missingPlaceholderHeaps);
    }
    auto fields = mode;
    for (const auto& flag : GraphicsFieldsTargetFlags) {
        if (request.target.*flag.member) fields |= flag.bit;
    }
    if (!request.context.liftedOffsets.empty()) fields |= GraphicsFieldsLiftedOffsets;
    writer.WriteU32(fields);
    writer.WriteBool(PipelineSpecialization::RuntimeDescriptorFields(true));
    writer.WriteBool(selectors);
    if (!request.context.liftedOffsets.empty()) writer.WriteU32Span(request.context.liftedOffsets);
    if (request.graphics.has_value() && request.graphics->emulateBarycentrics) writer.WriteBool(true);
    return buffer;
}

}

std::string RequestSerializer::Serialize(const RecompileRequest& request) const {
    return base64Encode(usesGraphicsFields(request) && !isTessellated(request) && !hasGuestGeometry(request) ? serializeGraphicsFields(request, graphicsFieldsMode(), specializesImageSelectors(request)) : serializeNumbered(request));
}

std::uint32_t RequestSerializer::Version(std::string_view text) {
    constexpr std::size_t HeaderCharacters = 12u;
    if (text.size() < HeaderCharacters) throw std::runtime_error("RequestSerializer: truncated data");
    const std::string decoded = base64Decode(text.substr(0, HeaderCharacters));
    Reader reader(decoded);
    if (reader.ReadU32() != 0x41505335u) throw std::runtime_error("invalid recompile request signature");
    return reader.ReadU32();
}

DeserializedRequest RequestSerializer::Deserialize(std::string_view text) const {
    const std::string decoded = base64Decode(text);
    Reader reader(decoded);
    if (reader.ReadU32() != 0x41505335u) throw std::runtime_error("invalid recompile request signature");
    const auto stored = reader.ReadU32();
    const bool graphicsFields = stored == GraphicsFieldsRequestVersion;
    const auto version = graphicsFields ? GraphicsFieldsBaseVersion : stored;
    const bool tessellatedForm = version == OnChipTessellationRequestVersion || version == TessellationConstantsRequestVersion;
    const bool geometryForm = version == GeometryRequestVersion;
    const bool numberedForm = tessellatedForm || geometryForm || version == SharedInt64AtomicsRequestVersion || version == CoupledDenormsRequestVersion || version == 95u || version == LiftedOffsetsRequestVersion;
    if (version < 1u || (version > 69u && version != 74u && version != 82u && version != DescriptorLimitsRequestVersion && !numberedForm) || version == 50u || (version >= 58u && version <= 61u)) throw std::runtime_error("unsupported recompile request serialization version");
    DeserializedRequest result{};
    result.request.shader = readShaderBinary(reader, result.shaderCode, result.shaderHeader);
    result.request.context = readGuestContext(reader, result, version);
    result.request.target = readSpirvTarget(reader, result);
    result.request.layout = readBindingLayout(reader);
    if (reader.ReadBool()) {
        result.graphicsStorage = std::make_unique<DeserializedGraphicsCompileContext>();
        result.request.graphics = readGraphicsCompileContext(reader, *result.graphicsStorage, version);
    }
    if (version >= 2u) result.request.useCache = reader.ReadBool();
    if (version >= 3u && result.request.context.compute.has_value()) {
        for (std::uint32_t& value : result.request.context.compute->partialThreads) {
            value = reader.ReadU32();
        }
    }
    if (version >= 6u) result.request.target.nonConstantImageOffsets = reader.ReadBool();
    if (version >= 9u) result.request.target.srgbDecodeFormats = reader.ReadU32();
    if (version >= 10u && result.request.context.compute.has_value()) result.request.context.compute->scratchDwords = reader.ReadU32();
    if (version >= 12u) result.request.target.narrowSubgroupClock = reader.ReadBool();
    if (version >= 16u) result.request.target.float64DenormPreserve = reader.ReadBool();
    if (version >= 17u) result.request.target.registrationModules = reader.ReadBool();
    if (version >= 17u) result.request.target.registrationWordLimit = reader.ReadU32();
    if (version >= 18u) result.request.target.vertexSubgroups = reader.ReadBool();
    if (version >= 21u) {
        if (version >= 22u) reader.Require(1u);
        if (reader.Remaining() != 0u) {
            const auto float16DenormPreserve = reader.ReadU8();
            if (float16DenormPreserve > 1u) throw std::runtime_error("RequestSerializer: invalid float16DenormPreserve value");
            result.request.target.float16DenormPreserve = float16DenormPreserve != 0u;
        }
    }
    if (version >= 26u) {
        result.linkedCallFallbacks = reader.ReadU32Vector();
        result.request.context.linkedCallFallbacks = result.linkedCallFallbacks;
    }
    if (version >= 32u) result.request.target.spannedWaves = reader.ReadBool();
    if (version >= 35u) {
        result.request.target.depthRangeRemap = reader.ReadBool();
        if (result.vertex.has_value()) {
            result.vertex->depthRemapMode = reader.ReadU32();
            result.request.context.vertex = result.vertex;
        }
    }
    if (version >= 36u) result.request.target.float32FlushToZero = reader.ReadBool();
    if (version >= 41u) result.request.target.float32DenormPreserve = reader.ReadBool();
    if (version >= 43u && result.request.context.vertex.has_value()) {
        auto& vertex = *result.request.context.vertex;
        vertex.pointList = reader.ReadBool();
        vertex.pointSize = std::bit_cast<float>(reader.ReadU32());
        vertex.pointSizeMin = std::bit_cast<float>(reader.ReadU32());
        vertex.pointSizeMax = std::bit_cast<float>(reader.ReadU32());
        result.vertex = vertex;
    }
    if (version >= 44u) result.request.target.fusedExactArithmetic = reader.ReadBool();
    if (version >= 45u) {
        result.request.target.largePixelFunctionLdsBuffer = reader.ReadBool();
        result.request.target.pixelFunctionStorageDwords = reader.ReadU32();
    }
    if (version >= 48u) result.request.target.fragmentBarycentricBuiltins = reader.ReadBool();
    if (version >= 51u) result.request.target.tessellationEvaluationSubgroups = reader.ReadBool();
    if (version >= 52u) result.request.target.hostInterpolationFirst = reader.ReadBool();
    if (version >= 53u) result.request.target.shaderImageMinLod = reader.ReadBool();
    if (version >= 54u) {
        result.request.target.float16WidenNans = reader.ReadBool();
        result.request.target.float16NarrowNans = reader.ReadBool();
    }
    if (version >= 56u && result.request.context.compute.has_value()) {
        result.request.context.compute->granulatedVgprCount = reader.ReadU32();
        result.request.context.compute->sharedVgprBlocks = reader.ReadU32();
    }
    if (version >= 57u) {
        result.request.target.maxImageArrayLayers = reader.ReadU32();
        result.request.target.fixedPushSlots = reader.ReadBool();
    }
    if (version >= 62u) result.request.target.spannedAnySubgroup = reader.ReadBool();
    if (version >= 64u) {
        result.splitState = reader.ReadU32Vector();
        if (!tessellatedForm && !geometryForm && version != 95u && version != LiftedOffsetsRequestVersion && !graphicsFields && result.splitState.size() >= 4u) result.splitState.insert(result.splitState.begin() + 4, 2u, 0u);
        result.request.context.splitState = result.splitState;
    }
    if (version >= 65u) result.request.target.windowSelects = reader.ReadBool();
    if (version >= 66u) {
        result.request.context.convertedSamples = reader.ReadBool();
        result.request.context.layerRowSamples = reader.ReadBool();
        result.request.target.robustBufferAccess2 = reader.ReadBool();
        result.request.target.exactRobustLoads = reader.ReadBool();
        result.request.target.waveLdsMemoryBarriers = reader.ReadBool();
        result.request.target.deviceScopeLdsMemoryBarriers = reader.ReadBool();
        result.request.target.ldsLockFences = reader.ReadBool();
        result.request.target.deviceAtomicWorkgroupMemoryBarriers = reader.ReadBool();
        result.request.target.meshWindowBuffer = reader.ReadBool();
        result.request.target.float16HostNans = reader.ReadBool();
        result.request.target.meshInlineFunctions = reader.ReadBool();
    }
    if (version >= 68u) result.request.target.splitWaveGroups = reader.ReadBool();
    if (graphicsFields) readGraphicsFields(reader, result);
    if (version == 69u || version == 82u || version == DescriptorLimitsRequestVersion || numberedForm) {
        const auto gcnGuestShaders = reader.ReadU8();
        if (gcnGuestShaders > 2u) throw std::runtime_error("RequestSerializer: invalid gcnGuestShaders value");
        if (gcnGuestShaders != 0u) result.request.gcnGuestShaders = gcnGuestShaders == 2u;
    }
    if (version == 74u || version == 82u || version == DescriptorLimitsRequestVersion || numberedForm) {
        result.request.target.bindlessImages = reader.ReadBool();
        result.request.target.bindlessFragmentSubgroups = reader.ReadBool();
    }
    if (version == DescriptorLimitsRequestVersion || (numberedForm && reader.ReadBool())) {
        DescriptorTargetLimits limits;
        for (auto* field : descriptorLimitFields(limits)) *field = reader.ReadU32();
        limits.missingPlaceholderHeaps = reader.ReadU64();
        result.request.target.descriptorLimits = limits;
    }
    if (numberedForm) result.request.target.sharedInt64Atomics = reader.ReadBool();
    if (tessellatedForm || geometryForm || version == 95u || version == LiftedOffsetsRequestVersion) result.request.target.coupledF16F64Denorms = reader.ReadBool();
    if (version == CoupledDenormsRequestVersion) {
        if (!reader.ReadBool()) throw std::runtime_error("RequestSerializer: a written coupled denormals flag is clear");
        result.request.target.coupledF16F64Denorms = true;
    }
    if (tessellatedForm || geometryForm || version == LiftedOffsetsRequestVersion) {
        result.liftedOffsets = reader.ReadU32Vector();
        result.request.context.liftedOffsets = result.liftedOffsets;
    }
    const bool tessellated = result.request.graphics.has_value() && result.request.graphics->tessellation.has_value();
    if (tessellatedForm && !tessellated) throw std::runtime_error("RequestSerializer: a tessellated request has no tessellation configuration");
    if (geometryForm && !result.request.graphics.has_value()) throw std::runtime_error("RequestSerializer: a geometry request has no graphics context");
    if (tessellatedForm || geometryForm) readGraphicsFieldsState(reader, result);
    if (tessellatedForm || (geometryForm && tessellated)) {
        result.request.graphics->tessellation->onChip = reader.ReadBool();
        if (version != OnChipTessellationRequestVersion && reader.ReadBool()) {
            auto& constants = result.request.graphics->tessellationConstants.emplace();
            for (auto& word : constants) word = reader.ReadU32();
        }
    }
    if (geometryForm) {
        result.graphicsStorage->geometry = readGeometryConfiguration(reader);
        result.request.graphics->geometry = result.graphicsStorage->geometry;
    }
    if (version >= 63u && reader.Remaining() != 0u) {
        if (!reader.ReadBool()) throw std::runtime_error("RequestSerializer: a written emulated barycentrics flag is clear");
        if (!result.request.graphics.has_value()) throw std::runtime_error("RequestSerializer: emulated barycentrics without a graphics context");
        result.request.graphics->emulateBarycentrics = true;
    }
    if (version >= 21u && reader.Remaining() != 0u) throw std::runtime_error("RequestSerializer: unexpected trailing data");
    if (!graphicsFields && !tessellatedForm && !geometryForm && result.request.target.bindlessImages && result.request.shader.stage != ShaderStage::Compute) result.runtimeGraphicsFields = RuntimeGraphicsFieldsOff;
    return result;
}

}
