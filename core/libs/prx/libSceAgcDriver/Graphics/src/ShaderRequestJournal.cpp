#include "prx/libSceAgcDriver/Graphics/include/ShaderRequestJournal.hpp"
#include "prx/libc/include/HostThread.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "ShaderCacheDirectory.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cerrno>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>
#include <zstd.h>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace AgcDriver::Graphics {

namespace {

#if defined(__linux__) && defined(__x86_64__) && defined(__GLIBCXX__)
static_assert(sizeof(ShaderRecompiler::ShaderComputeStageInfo) == 48, "ShaderComputeStageInfo changed: update ShaderRequestJournal codec");
static_assert(sizeof(ShaderRecompiler::TargetBlend) == 28, "TargetBlend changed: update ShaderRequestJournal codec");
static_assert(sizeof(ShaderRecompiler::TargetMerge) == 92, "TargetMerge changed: update ShaderRequestJournal codec");
static_assert(sizeof(ShaderRecompiler::ShaderPixelStageInfo) == 296, "ShaderPixelStageInfo changed: update ShaderRequestJournal codec");
static_assert(sizeof(ShaderRecompiler::ShaderVertexBufferResource) == 16, "ShaderVertexBufferResource changed: update ShaderRequestJournal codec");
static_assert(sizeof(ShaderRecompiler::ShaderVertexResourceDestination) == 16, "ShaderVertexResourceDestination changed: update ShaderRequestJournal codec");
static_assert(sizeof(ShaderRecompiler::ShaderVertexStageInfo) == 1064, "ShaderVertexStageInfo changed: update ShaderRequestJournal codec");
static_assert(sizeof(ShaderRecompiler::ShaderFloatMode) == 8, "ShaderFloatMode changed: update ShaderRequestJournal codec");
static_assert(sizeof(ShaderRecompiler::BindingLayout) == 16, "BindingLayout changed: update ShaderRequestJournal codec");
static_assert(sizeof(ShaderRecompiler::MeshConfiguration) == 44, "MeshConfiguration changed: update ShaderRequestJournal codec");
static_assert(sizeof(ShaderRecompiler::TessellationConfiguration) == 40, "TessellationConfiguration changed: update ShaderRequestJournal codec");
static_assert(sizeof(ShaderRecompiler::FragmentParameter) == 16, "FragmentParameter changed: update ShaderRequestJournal codec");
static_assert(sizeof(ShaderRecompiler::BarycentricEmulation) == 4, "BarycentricEmulation changed: update ShaderRequestJournal codec");
static_assert(sizeof(ShaderRecompiler::MeshBarycentricLayout) == 32, "MeshBarycentricLayout changed: update ShaderRequestJournal codec");
static_assert(sizeof(ShaderRecompiler::GraphicsDrawParameters) == 24, "GraphicsDrawParameters changed: update ShaderRequestJournal codec");
#endif

struct AnyField {
    template<typename TField>
    operator TField() const;
};

template<typename TStruct, std::size_t... TIndex>
constexpr bool bracedWith(std::index_sequence<TIndex...>) {
    return requires { TStruct{(static_cast<void>(TIndex), AnyField{})...}; };
}

template<typename TStruct, std::size_t TCount = 0>
constexpr std::size_t fieldCount() {
    if constexpr (bracedWith<TStruct>(std::make_index_sequence<TCount + 1>{})) {
        return fieldCount<TStruct, TCount + 1>();
    } else {
        return TCount;
    }
}

static_assert(sizeof(ShaderRecompiler::ShaderVertexBufferResource) == 16, "ShaderVertexBufferResource changed: update ShaderRequestJournal codec");
static_assert(fieldCount<ShaderRecompiler::ShaderComputeStageInfo>() == 9, "ShaderComputeStageInfo changed: update ShaderRequestJournal codec");
static_assert(fieldCount<ShaderRecompiler::TargetBlend>() == 10, "TargetBlend changed: update ShaderRequestJournal codec");
static_assert(fieldCount<ShaderRecompiler::TargetMerge>() == 12, "TargetMerge changed: update ShaderRequestJournal codec");
static_assert(fieldCount<ShaderRecompiler::ShaderPixelStageInfo>() == 45, "ShaderPixelStageInfo changed: update ShaderRequestJournal codec");
static_assert(fieldCount<ShaderRecompiler::ShaderVertexResourceDestination>() == 4, "ShaderVertexResourceDestination changed: update ShaderRequestJournal codec");
static_assert(fieldCount<ShaderRecompiler::ShaderVertexStageInfo>() == 12, "ShaderVertexStageInfo changed: update ShaderRequestJournal codec");
static_assert(fieldCount<ShaderRecompiler::ShaderFloatMode>() == 4, "ShaderFloatMode changed: update ShaderRequestJournal codec");
static_assert(fieldCount<ShaderRecompiler::BindingLayout>() == 4, "BindingLayout changed: update ShaderRequestJournal codec");
static_assert(fieldCount<ShaderRecompiler::MeshConfiguration>() == 11, "MeshConfiguration changed: update ShaderRequestJournal codec");
static_assert(fieldCount<ShaderRecompiler::TessellationConfiguration>() == 11, "TessellationConfiguration changed: update ShaderRequestJournal codec");
static_assert(fieldCount<ShaderRecompiler::FragmentParameter>() == 8, "FragmentParameter changed: update ShaderRequestJournal codec");
static_assert(fieldCount<ShaderRecompiler::BarycentricEmulation>() == 4, "BarycentricEmulation changed: update ShaderRequestJournal codec");
static_assert(fieldCount<ShaderRecompiler::MeshBarycentricLayout>() == 2, "MeshBarycentricLayout changed: update ShaderRequestJournal codec");
static_assert(fieldCount<ShaderRecompiler::GraphicsDrawParameters>() == 4, "GraphicsDrawParameters changed: update ShaderRequestJournal codec");

using Hash128 = std::array<std::uint64_t, 2>;

constexpr std::uint32_t FileMagic = ShaderRequestJournalMagic;
constexpr std::uint32_t FileFormat = ShaderRequestJournalFormat;
constexpr std::uint32_t CodeRecordKind = 1u;
constexpr std::uint32_t RequestRecordKind = 2u;
constexpr std::uint32_t CodeEncodingRaw = 0u;
constexpr std::uint32_t CodeEncodingZstd = 1u;
constexpr std::uint64_t RecordAlignment = 8u;
constexpr std::size_t CodeRecordHeaderBytes = 24u;
constexpr std::size_t RequestRecordHeaderBytes = 16u;
constexpr std::uint32_t MaxCodeWords = 4u * 1024u * 1024u;
constexpr std::uint64_t MaxPayloadBytes = 64u * 1024u * 1024u;
constexpr std::uint32_t MaxUserDataCount = 128u;
constexpr std::uint32_t MaxUserDataBaseRegister = 128u;
constexpr std::uint32_t MaxFirstUserSgpr = 128u;
constexpr std::uint32_t MaxTargetMerges = 8u;
constexpr std::uint32_t MaxLinkedCallFallbacks = 4096u;
constexpr std::uint32_t MaxSplitStateWords = 4096u;
constexpr std::uint32_t MaxMeshBarycentricParameters = 64u;
constexpr std::uint64_t DefaultMaxMiB = 512u;

constexpr std::uint32_t FlagHasCompute = 1u << 0u;
constexpr std::uint32_t FlagHasPixel = 1u << 1u;
constexpr std::uint32_t FlagHasVertex = 1u << 2u;
constexpr std::uint32_t FlagHasFloatMode = 1u << 3u;
constexpr std::uint32_t FlagHasGraphics = 1u << 4u;
constexpr std::uint32_t FlagConvertedSamples = 1u << 5u;
constexpr std::uint32_t FlagLayerRowSamples = 1u << 6u;
constexpr std::uint32_t FlagEmulateBarycentrics = 1u << 7u;
constexpr std::uint32_t AllRequestFlags =
    FlagHasCompute | FlagHasPixel | FlagHasVertex | FlagHasFloatMode |
    FlagHasGraphics | FlagConvertedSamples | FlagLayerRowSamples | FlagEmulateBarycentrics;

constexpr std::array<std::uint64_t, 2> IdSeeds{0x5eed0001ull, 0x5eed0002ull};

struct FileHeader {
    std::uint32_t magic;
    std::uint32_t format;
    std::uint32_t flags;
    std::uint32_t reserved;
    std::uint64_t reserved64[2];
};
static_assert(sizeof(FileHeader) == 32 && std::is_trivially_copyable_v<FileHeader>);

struct RecordHeader {
    std::uint32_t kind;
    std::uint32_t reserved;
    std::uint64_t payloadBytes;
    std::uint64_t payloadHash;
};
static_assert(sizeof(RecordHeader) == 24 && std::is_trivially_copyable_v<RecordHeader>);

bool validFileHeader(const FileHeader& header) {
    return header.magic == FileMagic && header.format == FileFormat && header.flags == 0u &&
           header.reserved == 0u && header.reserved64[0] == 0u && header.reserved64[1] == 0u;
}

bool paddedChecked(std::uint64_t bytes, std::uint64_t& result) {
    if (bytes > std::numeric_limits<std::uint64_t>::max() - (RecordAlignment - 1u)) return false;
    result = (bytes + RecordAlignment - 1u) / RecordAlignment * RecordAlignment;
    return true;
}

std::uint64_t padded(std::uint64_t bytes) {
    return (bytes + RecordAlignment - 1u) / RecordAlignment * RecordAlignment;
}

std::uint64_t recordBytes(std::uint64_t payloadBytes) {
    return padded(sizeof(RecordHeader) + payloadBytes);
}

std::filesystem::path nativePath(const std::filesystem::path& path) {
#ifdef _WIN32
    if (path.empty()) return path;
    std::error_code error;
    const auto native = ShaderRecompiler::NativeCachePath_nid_no_patch(path, error);
    return error ? path : native;
#else
    return path;
#endif
}

std::uint64_t configured(const char* name, std::uint64_t fallback, std::uint64_t maximum = std::numeric_limits<std::uint64_t>::max()) {
    const char* text = std::getenv(name);
    if (text == nullptr || *text == '\0') return fallback;
    char* end = nullptr;
    errno = 0;
    const auto value = std::strtoull(text, &end, 10);
    if (end == text || *end != '\0') throw std::runtime_error(std::string("AGC graphics: ") + name + " must be a decimal integer");
    if (std::strchr(text, '-') != nullptr || errno == ERANGE || value > maximum) {
        throw std::runtime_error(std::string("AGC graphics: ") + name + " must be between 0 and " + std::to_string(maximum));
    }
    return value;
}

class FileLock {
public:
    enum class Mode {
        ExclusiveCreate,
        SharedExisting,
    };

    explicit FileLock(const std::filesystem::path& path, Mode mode = Mode::ExclusiveCreate) {
#ifdef _WIN32
        const DWORD access = mode == Mode::ExclusiveCreate ? (GENERIC_READ | GENERIC_WRITE) : GENERIC_READ;
        const DWORD creation = mode == Mode::ExclusiveCreate ? OPEN_ALWAYS : OPEN_EXISTING;
        const DWORD lockFlags = mode == Mode::ExclusiveCreate ? LOCKFILE_EXCLUSIVE_LOCK : 0u;
        handle = CreateFileW(path.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, creation, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE) return;
        OVERLAPPED overlapped{};
        if (!LockFileEx(handle, lockFlags, 0, 1, 0, &overlapped)) {
            CloseHandle(handle);
            handle = INVALID_HANDLE_VALUE;
        }
#else
        if (mode == Mode::ExclusiveCreate) {
            descriptor = ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
            if (descriptor >= 0 && ::flock(descriptor, LOCK_EX) != 0) {
                ::close(descriptor);
                descriptor = -1;
            }
        } else {
            descriptor = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
            if (descriptor >= 0 && ::flock(descriptor, LOCK_SH) != 0) {
                ::close(descriptor);
                descriptor = -1;
            }
        }
#endif
    }

    ~FileLock() {
#ifdef _WIN32
        if (handle == INVALID_HANDLE_VALUE) return;
        OVERLAPPED overlapped{};
        UnlockFileEx(handle, 0, 1, 0, &overlapped);
        CloseHandle(handle);
#else
        if (descriptor < 0) return;
        ::flock(descriptor, LOCK_UN);
        ::close(descriptor);
#endif
    }

    FileLock(const FileLock&) = delete;
    FileLock& operator=(const FileLock&) = delete;

#ifdef _WIN32
    [[nodiscard]] bool Held() const { return handle != INVALID_HANDLE_VALUE; }
#else
    [[nodiscard]] bool Held() const { return descriptor >= 0; }
#endif

private:
#ifdef _WIN32
    HANDLE handle = INVALID_HANDLE_VALUE;
#else
    int descriptor = -1;
#endif
};

class PayloadHash {
public:
    explicit PayloadHash(std::uint64_t bytes) : hash(bytes * Multiplier) {}

    void Update(std::span<const std::byte> bytes) {
        while (!bytes.empty()) {
            const auto take = std::min(bytes.size(), carry.size() - carryBytes);
            std::memcpy(carry.data() + carryBytes, bytes.data(), take);
            carryBytes += take;
            bytes = bytes.subspan(take);
            if (carryBytes == carry.size()) {
                std::uint64_t chunk = 0;
                std::memcpy(&chunk, carry.data(), sizeof(chunk));
                mix(chunk);
                carryBytes = 0;
            }
        }
    }

    [[nodiscard]] std::uint64_t Finish() {
        if (carryBytes != 0) {
            std::uint64_t chunk = 0;
            std::memcpy(&chunk, carry.data(), carryBytes);
            mix(chunk ^ 0x8000000000000000ull);
            carryBytes = 0;
        }
        hash ^= hash >> 33u;
        hash *= 0xff51afd7ed558ccdull;
        hash ^= hash >> 33u;
        hash *= 0xc4ceb9fe1a85ec53ull;
        hash ^= hash >> 33u;
        return hash;
    }

private:
    static constexpr std::uint64_t Multiplier = 0x9e3779b97f4a7c15ull;

    void mix(std::uint64_t chunk) {
        chunk *= 0xff51afd7ed558ccdull;
        chunk ^= chunk >> 32u;
        hash = (hash ^ chunk) * Multiplier;
        hash = (hash << 27u) | (hash >> 37u);
    }

    std::uint64_t hash;
    std::array<std::byte, 8> carry{};
    std::size_t carryBytes = 0;
};

class Writer {
public:
    explicit Writer(std::vector<std::byte>& out) : out(out) {}

    template<typename TValue>
    void Raw(const TValue& value) requires std::is_trivially_copyable_v<TValue> {
        const auto offset = out.size();
        out.resize(offset + sizeof(value));
        std::memcpy(out.data() + offset, &value, sizeof(value));
    }

    void Bool(bool value) { Raw<std::uint8_t>(value ? 1u : 0u); }
    void U8(std::uint8_t value) { Raw(value); }
    void U16(std::uint16_t value) { Raw(value); }
    void U32(std::uint32_t value) { Raw(value); }
    void I32(std::int32_t value) { Raw(value); }
    void U64(std::uint64_t value) { Raw(value); }
    void F32(float value) { U32(std::bit_cast<std::uint32_t>(value)); }

    void Hash(const Hash128& value) {
        U64(value[0]);
        U64(value[1]);
    }

private:
    std::vector<std::byte>& out;
};

class Reader {
public:
    explicit Reader(std::span<const std::byte> bytes) : bytes(bytes) {}

    [[nodiscard]] bool Ok() const { return ok; }
    [[nodiscard]] bool Done() const { return ok && position == bytes.size(); }
    void Fail() { ok = false; }

    template<typename TValue>
    [[nodiscard]] TValue Raw() requires std::is_trivially_copyable_v<TValue> {
        TValue value{};
        if (!ok || bytes.size() - position < sizeof(value)) {
            ok = false;
            return value;
        }
        std::memcpy(&value, bytes.data() + position, sizeof(value));
        position += sizeof(value);
        return value;
    }

    [[nodiscard]] bool Bool() {
        const auto value = Raw<std::uint8_t>();
        if (value > 1u) ok = false;
        return ok && value == 1u;
    }

    [[nodiscard]] std::uint8_t U8() { return Raw<std::uint8_t>(); }
    [[nodiscard]] std::uint16_t U16() { return Raw<std::uint16_t>(); }
    [[nodiscard]] std::uint32_t U32() { return Raw<std::uint32_t>(); }
    [[nodiscard]] std::int32_t I32() { return Raw<std::int32_t>(); }
    [[nodiscard]] std::uint64_t U64() { return Raw<std::uint64_t>(); }
    [[nodiscard]] float F32() { return std::bit_cast<float>(U32()); }

    [[nodiscard]] Hash128 Hash() {
        Hash128 value{};
        value[0] = U64();
        value[1] = U64();
        return value;
    }

    void U32List(std::vector<std::uint32_t>& values, std::uint32_t limit) {
        const auto count = U32();
        if (!ok || count > limit || count > (bytes.size() - position) / sizeof(std::uint32_t)) {
            ok = false;
            values.clear();
            return;
        }
        values.resize(count);
        for (auto& value : values) value = U32();
    }

private:
    std::span<const std::byte> bytes;
    std::size_t position = 0;
    bool ok = true;
};

Hash128 computeCodeId(std::span<const std::uint32_t> code) {
    return ShaderRecompiler::HashBytes<2>(std::as_bytes(code), IdSeeds);
}

bool validStage(std::uint8_t value) {
    return value <= static_cast<std::uint8_t>(ShaderRecompiler::ShaderStage::Mesh);
}

bool validConservativeZ(std::uint8_t value) {
    return value <= static_cast<std::uint8_t>(ShaderRecompiler::ConservativeZExport::GreaterThanZ);
}

bool validColorExportPacking(std::uint8_t value) {
    return value <= static_cast<std::uint8_t>(ShaderRecompiler::ColorExportPacking::UintMask10_10_10_2);
}

bool validRasterPrimitive(std::uint8_t value) {
    return value <= static_cast<std::uint8_t>(ShaderRecompiler::RasterPrimitive::Rectangle);
}

bool validSingleSampleDither(std::uint8_t value) {
    return value <= static_cast<std::uint8_t>(ShaderRecompiler::SingleSampleDither::Rounded18701);
}

bool validPixelPositionLocation(std::uint8_t value) {
    return value <= static_cast<std::uint8_t>(ShaderRecompiler::PixelPositionLocation::UpperLeft);
}

bool validWaveSize(std::uint32_t value) {
    return value == 32u || value == 64u;
}

void encodeCompute(Writer& writer, const ShaderRecompiler::ShaderComputeStageInfo& compute) {
    for (const auto value : compute.numThreads) writer.U32(value);
    writer.U32(compute.ldsSizeDwords);
    for (const auto flag : compute.groupIdEnable) writer.Bool(flag);
    writer.Bool(compute.tgSizeEnable);
    writer.U32(compute.threadIdComponentCount);
    for (const auto value : compute.partialThreads) writer.U32(value);
    writer.U32(compute.scratchDwords);
    writer.U32(compute.granulatedVgprCount);
    writer.U32(compute.sharedVgprBlocks);
}

void decodeCompute(Reader& reader, ShaderRecompiler::ShaderComputeStageInfo& compute) {
    compute = {};
    for (auto& value : compute.numThreads) value = reader.U32();
    compute.ldsSizeDwords = reader.U32();
    for (auto& flag : compute.groupIdEnable) flag = reader.Bool();
    compute.tgSizeEnable = reader.Bool();
    compute.threadIdComponentCount = reader.U32();
    for (auto& value : compute.partialThreads) value = reader.U32();
    compute.scratchDwords = reader.U32();
    compute.granulatedVgprCount = reader.U32();
    compute.sharedVgprBlocks = reader.U32();
}

void encodePixel(Writer& writer, const ShaderRecompiler::ShaderPixelStageInfo& pixel) {
    writer.U32(pixel.interpolatorCount);
    for (std::uint32_t i = 0; i < pixel.interpolatorCount; ++i) writer.U32(pixel.interpolatorSettings[i]);
    writer.Bool(pixel.wave32);
    writer.U32(pixel.inputAddr);
    writer.Bool(pixel.hasPerspectiveCenterVgpr);
    writer.Bool(pixel.perspectiveCentroid);
    writer.Bool(pixel.posX);
    writer.Bool(pixel.posY);
    writer.Bool(pixel.posZ);
    writer.Bool(pixel.posW);
    writer.Bool(pixel.frontFace);
    writer.Bool(pixel.frontFaceAllBits);
    writer.Bool(pixel.ancillary);
    writer.Bool(pixel.sampleShading);
    writer.Bool(pixel.noPerspective);
    writer.Bool(pixel.linearCentroid);
    writer.Bool(pixel.pixelKillEnable);
    writer.Bool(pixel.depthExportEnable);
    writer.F32(pixel.depthExportMin);
    writer.F32(pixel.depthExportMax);
    writer.Bool(pixel.sampleMaskExportEnable);
    writer.Bool(pixel.earlyZ);
    writer.Bool(pixel.executeOnNoop);
    writer.U8(static_cast<std::uint8_t>(pixel.conservativeZExport));
    writer.Bool(pixel.orderedPixelShader);
    for (const auto value : pixel.targetOutputMode) writer.U8(value);
    for (const auto value : pixel.targetExportMapping) writer.U8(value);
    for (const auto value : pixel.targetExportPacking) writer.U8(static_cast<std::uint8_t>(value));
    writer.Bool(pixel.dualSourceBlend);
    writer.Bool(pixel.alphaToCoverage);
    writer.Bool(pixel.stencilRefExportEnable);
    writer.Bool(pixel.stencilOperationValueExport);
    writer.U8(static_cast<std::uint8_t>(pixel.rasterPrimitive));
    writer.Bool(pixel.layerExported);
    writer.Bool(pixel.ditheredAlphaToCoverage);
    writer.U8(pixel.ditheredAlphaSamples);
    writer.U8(static_cast<std::uint8_t>(pixel.singleSampleDither));
    writer.U8(pixel.quadPixelMask);
    for (const auto value : pixel.quadSampleMask) writer.U16(value);
    writer.U32(pixel.reversedBlend);
    writer.Bool(pixel.iteratesSamples);
    writer.U8(static_cast<std::uint8_t>(pixel.positionLocation));
    for (const auto value : pixel.sampleLocations) writer.U8(value);
    writer.U32(static_cast<std::uint32_t>(pixel.targetMerges.size()));
    for (const auto& merge : pixel.targetMerges) {
        writer.U8(merge.target);
        writer.U32(merge.mask);
        writer.U8(merge.samples);
        writer.U8(static_cast<std::uint8_t>(merge.packing));
        writer.U32(merge.blendControl);
        writer.Bool(merge.layered);
        writer.U32(merge.firstSlice);
        writer.U32(merge.lastSlice);
        for (const auto value : merge.descriptor) writer.U32(value);
        writer.Bool(merge.depthStencilWrites);
        writer.Bool(merge.depthStencilTests);
        writer.Bool(merge.blend.enabled);
        writer.Bool(merge.blend.snorm);
        writer.U8(merge.blend.colorSource);
        writer.U8(merge.blend.colorDestination);
        writer.U8(merge.blend.colorOperation);
        writer.U8(merge.blend.alphaSource);
        writer.U8(merge.blend.alphaDestination);
        writer.U8(merge.blend.alphaOperation);
        writer.U8(merge.blend.writeMask);
        for (const auto value : merge.blend.constants) writer.U32(value);
    }
    for (const auto value : pixel.sampleOrder) writer.U32(value);
}

void decodePixel(Reader& reader, ShaderRecompiler::ShaderPixelStageInfo& pixel) {
    pixel = {};
    pixel.interpolatorCount = reader.U32();
    if (!reader.Ok() || pixel.interpolatorCount > pixel.interpolatorSettings.size()) {
        reader.Fail();
        return;
    }
    for (std::uint32_t i = 0; i < pixel.interpolatorCount; ++i) pixel.interpolatorSettings[i] = reader.U32();
    pixel.wave32 = reader.Bool();
    pixel.inputAddr = reader.U32();
    pixel.hasPerspectiveCenterVgpr = reader.Bool();
    pixel.perspectiveCentroid = reader.Bool();
    pixel.posX = reader.Bool();
    pixel.posY = reader.Bool();
    pixel.posZ = reader.Bool();
    pixel.posW = reader.Bool();
    pixel.frontFace = reader.Bool();
    pixel.frontFaceAllBits = reader.Bool();
    pixel.ancillary = reader.Bool();
    pixel.sampleShading = reader.Bool();
    pixel.noPerspective = reader.Bool();
    pixel.linearCentroid = reader.Bool();
    pixel.pixelKillEnable = reader.Bool();
    pixel.depthExportEnable = reader.Bool();
    pixel.depthExportMin = reader.F32();
    pixel.depthExportMax = reader.F32();
    pixel.sampleMaskExportEnable = reader.Bool();
    pixel.earlyZ = reader.Bool();
    pixel.executeOnNoop = reader.Bool();
    const auto conservativeZ = reader.U8();
    if (!validConservativeZ(conservativeZ)) {
        reader.Fail();
        return;
    }
    pixel.conservativeZExport = static_cast<ShaderRecompiler::ConservativeZExport>(conservativeZ);
    pixel.orderedPixelShader = reader.Bool();
    for (auto& value : pixel.targetOutputMode) value = reader.U8();
    for (auto& value : pixel.targetExportMapping) value = reader.U8();
    for (auto& value : pixel.targetExportPacking) {
        const auto raw = reader.U8();
        if (!validColorExportPacking(raw)) {
            reader.Fail();
            return;
        }
        value = static_cast<ShaderRecompiler::ColorExportPacking>(raw);
    }
    pixel.dualSourceBlend = reader.Bool();
    pixel.alphaToCoverage = reader.Bool();
    pixel.stencilRefExportEnable = reader.Bool();
    pixel.stencilOperationValueExport = reader.Bool();
    const auto rasterPrimitive = reader.U8();
    if (!validRasterPrimitive(rasterPrimitive)) {
        reader.Fail();
        return;
    }
    pixel.rasterPrimitive = static_cast<ShaderRecompiler::RasterPrimitive>(rasterPrimitive);
    pixel.layerExported = reader.Bool();
    pixel.ditheredAlphaToCoverage = reader.Bool();
    pixel.ditheredAlphaSamples = reader.U8();
    const auto dither = reader.U8();
    if (!validSingleSampleDither(dither)) {
        reader.Fail();
        return;
    }
    pixel.singleSampleDither = static_cast<ShaderRecompiler::SingleSampleDither>(dither);
    pixel.quadPixelMask = reader.U8();
    for (auto& value : pixel.quadSampleMask) value = reader.U16();
    pixel.reversedBlend = reader.U32();
    pixel.iteratesSamples = reader.Bool();
    const auto positionLocation = reader.U8();
    if (!validPixelPositionLocation(positionLocation)) {
        reader.Fail();
        return;
    }
    pixel.positionLocation = static_cast<ShaderRecompiler::PixelPositionLocation>(positionLocation);
    for (auto& value : pixel.sampleLocations) value = reader.U8();
    const auto mergeCount = reader.U32();
    if (!reader.Ok() || mergeCount > MaxTargetMerges) {
        reader.Fail();
        return;
    }
    pixel.targetMerges.reserve(mergeCount);
    for (std::uint32_t i = 0; i < mergeCount; ++i) {
        ShaderRecompiler::TargetMerge merge{};
        merge.target = reader.U8();
        merge.mask = reader.U32();
        merge.samples = reader.U8();
        const auto packing = reader.U8();
        if (!validColorExportPacking(packing)) {
            reader.Fail();
            return;
        }
        merge.packing = static_cast<ShaderRecompiler::ColorExportPacking>(packing);
        merge.blendControl = reader.U32();
        merge.layered = reader.Bool();
        merge.firstSlice = reader.U32();
        merge.lastSlice = reader.U32();
        for (auto& value : merge.descriptor) value = reader.U32();
        merge.depthStencilWrites = reader.Bool();
        merge.depthStencilTests = reader.Bool();
        merge.blend.enabled = reader.Bool();
        merge.blend.snorm = reader.Bool();
        merge.blend.colorSource = reader.U8();
        merge.blend.colorDestination = reader.U8();
        merge.blend.colorOperation = reader.U8();
        merge.blend.alphaSource = reader.U8();
        merge.blend.alphaDestination = reader.U8();
        merge.blend.alphaOperation = reader.U8();
        merge.blend.writeMask = reader.U8();
        for (auto& value : merge.blend.constants) value = reader.U32();
        if (!reader.Ok()) return;
        pixel.targetMerges.push_back(merge);
    }
    for (auto& value : pixel.sampleOrder) value = reader.U32();
}

void encodeVertex(Writer& writer, const ShaderRecompiler::ShaderVertexStageInfo& vertex) {
    writer.U32(vertex.resourcesNum);
    for (std::uint32_t i = 0; i < vertex.resourcesNum; ++i) {
        for (const auto field : vertex.resources[i].fields) writer.U32(field);
        writer.I32(vertex.resourcesDst[i].registerStart);
        writer.I32(vertex.resourcesDst[i].registersNum);
        writer.I32(vertex.resourcesDst[i].attrId);
        writer.U32(vertex.resourcesDst[i].fetchIndex);
    }
    writer.U32(vertex.fetchAttribReg);
    writer.U32(vertex.fetchBufferReg);
    writer.Bool(vertex.fetchEmbedded);
    writer.U32(vertex.paClVsOutCntl);
    writer.U32(vertex.depthRemapMode);
    writer.Bool(vertex.pointList);
    writer.F32(vertex.pointSize);
    writer.F32(vertex.pointSizeMin);
    writer.F32(vertex.pointSizeMax);
}

void decodeVertex(Reader& reader, ShaderRecompiler::ShaderVertexStageInfo& vertex) {
    vertex = {};
    vertex.resourcesNum = reader.U32();
    if (!reader.Ok() || vertex.resourcesNum > ShaderRecompiler::ShaderVertexStageInfo::MaxResources) {
        reader.Fail();
        return;
    }
    for (std::uint32_t i = 0; i < vertex.resourcesNum; ++i) {
        for (auto& field : vertex.resources[i].fields) field = reader.U32();
        vertex.resourcesDst[i].registerStart = reader.I32();
        vertex.resourcesDst[i].registersNum = reader.I32();
        vertex.resourcesDst[i].attrId = reader.I32();
        vertex.resourcesDst[i].fetchIndex = reader.U32();
    }
    vertex.fetchAttribReg = reader.U32();
    vertex.fetchBufferReg = reader.U32();
    vertex.fetchEmbedded = reader.Bool();
    vertex.paClVsOutCntl = reader.U32();
    vertex.depthRemapMode = reader.U32();
    vertex.pointList = reader.Bool();
    vertex.pointSize = reader.F32();
    vertex.pointSizeMin = reader.F32();
    vertex.pointSizeMax = reader.F32();
}

void encodeFloatMode(Writer& writer, const ShaderRecompiler::ShaderFloatMode& floatMode) {
    writer.U32(floatMode.floatMode);
    writer.Bool(floatMode.dx10Clamp);
    writer.Bool(floatMode.ieeeMode);
    writer.Bool(floatMode.fp16Overflow);
}

void decodeFloatMode(Reader& reader, ShaderRecompiler::ShaderFloatMode& floatMode) {
    floatMode = {};
    floatMode.floatMode = reader.U32();
    floatMode.dx10Clamp = reader.Bool();
    floatMode.ieeeMode = reader.Bool();
    floatMode.fp16Overflow = reader.Bool();
}

void encodeMesh(Writer& writer, const ShaderRecompiler::MeshConfiguration& mesh) {
    writer.U32(mesh.inputPrimitive);
    writer.U32(mesh.primitivesPerGroup);
    writer.U32(mesh.verticesPerGroup);
    writer.U32(mesh.maxVertices);
    writer.U32(mesh.maxPrimitives);
    writer.U32(mesh.threadsPerGroup);
    writer.U32(mesh.ldsSizeDwords);
    writer.U32(mesh.provokingVertex);
    writer.U32(mesh.esgsItemSize);
    writer.U32(mesh.outputPrimitiveSize);
    writer.U32(mesh.verticesPerPrimitive);
}

void decodeMesh(Reader& reader, ShaderRecompiler::MeshConfiguration& mesh) {
    mesh = {};
    mesh.inputPrimitive = reader.U32();
    mesh.primitivesPerGroup = reader.U32();
    mesh.verticesPerGroup = reader.U32();
    mesh.maxVertices = reader.U32();
    mesh.maxPrimitives = reader.U32();
    mesh.threadsPerGroup = reader.U32();
    mesh.ldsSizeDwords = reader.U32();
    mesh.provokingVertex = reader.U32();
    mesh.esgsItemSize = reader.U32();
    mesh.outputPrimitiveSize = reader.U32();
    mesh.verticesPerPrimitive = reader.U32();
}

void encodeTessellation(Writer& writer, const ShaderRecompiler::TessellationConfiguration& tessellation) {
    writer.U32(tessellation.inputControlPoints);
    writer.U32(tessellation.outputControlPoints);
    writer.U32(tessellation.domain);
    writer.U32(tessellation.partitioning);
    writer.U32(tessellation.outputTopology);
    writer.U32(tessellation.patchesPerGroup);
    writer.U32(tessellation.primitiveGroupSize);
    writer.Bool(tessellation.breakAtInstance);
    writer.U32(tessellation.instancePatches);
    writer.Bool(tessellation.drawParameters);
    writer.Bool(tessellation.mergedHull);
}

void decodeTessellation(Reader& reader, ShaderRecompiler::TessellationConfiguration& tessellation) {
    tessellation = {};
    tessellation.inputControlPoints = reader.U32();
    tessellation.outputControlPoints = reader.U32();
    tessellation.domain = reader.U32();
    tessellation.partitioning = reader.U32();
    tessellation.outputTopology = reader.U32();
    tessellation.patchesPerGroup = reader.U32();
    tessellation.primitiveGroupSize = reader.U32();
    tessellation.breakAtInstance = reader.Bool();
    tessellation.instancePatches = reader.U32();
    tessellation.drawParameters = reader.Bool();
    tessellation.mergedHull = reader.Bool();
}

void encodeMeshBarycentrics(Writer& writer, const ShaderRecompiler::MeshBarycentricLayout& layout) {
    writer.Bool(layout.emulation.active);
    writer.Bool(layout.emulation.smooth);
    writer.Bool(layout.emulation.linear);
    writer.Bool(layout.emulation.smoothOffset);
    writer.U32(static_cast<std::uint32_t>(layout.parameters.size()));
    for (const auto& parameter : layout.parameters) {
        writer.U32(parameter.location);
        writer.U32(parameter.sourceLocation);
        writer.Bool(parameter.flat);
        writer.Bool(parameter.perVertex);
        writer.Bool(parameter.custom);
        writer.Bool(parameter.flatP10);
        writer.Bool(parameter.vertexOrder);
        writer.Bool(parameter.flatP20);
    }
}

void decodeMeshBarycentrics(Reader& reader, ShaderRecompiler::MeshBarycentricLayout& layout) {
    layout = {};
    layout.emulation.active = reader.Bool();
    layout.emulation.smooth = reader.Bool();
    layout.emulation.linear = reader.Bool();
    layout.emulation.smoothOffset = reader.Bool();
    const auto count = reader.U32();
    if (!reader.Ok() || count > MaxMeshBarycentricParameters) {
        reader.Fail();
        return;
    }
    layout.parameters.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        ShaderRecompiler::FragmentParameter parameter{};
        parameter.location = reader.U32();
        parameter.sourceLocation = reader.U32();
        parameter.flat = reader.Bool();
        parameter.perVertex = reader.Bool();
        parameter.custom = reader.Bool();
        parameter.flatP10 = reader.Bool();
        parameter.vertexOrder = reader.Bool();
        parameter.flatP20 = reader.Bool();
        if (!reader.Ok()) return;
        layout.parameters.push_back(parameter);
    }
}

struct PreparedRecord {
    Hash128 codeId{};
    Hash128 requestId{};
    std::vector<std::byte> requestPayload;
};

bool prepareRequestRecord(const ShaderRecompiler::RecompileRequest& request, PreparedRecord& out) {
    if (request.shader.code.empty() || request.shader.code.size() > MaxCodeWords) return false;
    if (!validStage(static_cast<std::uint8_t>(request.shader.stage))) return false;
    if (!validWaveSize(request.context.waveSize)) return false;
    if (request.context.userDataBaseRegister > MaxUserDataBaseRegister) return false;
    if (request.context.userData.size() > MaxUserDataCount) return false;
    if (request.context.linkedCallFallbacks.size() > MaxLinkedCallFallbacks) return false;
    if (request.context.splitState.size() > MaxSplitStateWords) return false;
    if (request.context.pixel) {
        if (request.context.pixel->interpolatorCount > request.context.pixel->interpolatorSettings.size()) return false;
        if (request.context.pixel->targetMerges.size() > MaxTargetMerges) return false;
        if (!validConservativeZ(static_cast<std::uint8_t>(request.context.pixel->conservativeZExport))) return false;
        if (!validRasterPrimitive(static_cast<std::uint8_t>(request.context.pixel->rasterPrimitive))) return false;
        if (!validSingleSampleDither(static_cast<std::uint8_t>(request.context.pixel->singleSampleDither))) return false;
        if (!validPixelPositionLocation(static_cast<std::uint8_t>(request.context.pixel->positionLocation))) return false;
        for (const auto packing : request.context.pixel->targetExportPacking) {
            if (!validColorExportPacking(static_cast<std::uint8_t>(packing))) return false;
        }
        for (const auto& merge : request.context.pixel->targetMerges) {
            if (!validColorExportPacking(static_cast<std::uint8_t>(merge.packing))) return false;
        }
    }
    if (request.context.vertex && request.context.vertex->resourcesNum > ShaderRecompiler::ShaderVertexStageInfo::MaxResources) return false;
    if (request.graphics) {
        if (request.graphics->firstUserSgpr > MaxFirstUserSgpr) return false;
        if (request.graphics->meshBarycentrics && request.graphics->meshBarycentrics->parameters.size() > MaxMeshBarycentricParameters) return false;
    }

    out.codeId = computeCodeId(request.shader.code);

    std::vector<std::byte> canonical;
    canonical.reserve(384u);
    Writer writer(canonical);
    writer.Hash(out.codeId);
    writer.U64(request.shader.codeAddress);
    writer.Bool(ShaderRecompiler::GcnGuestShaders());
    writer.U8(static_cast<std::uint8_t>(request.shader.stage));
    writer.U32(request.context.waveSize);
    writer.U32(request.context.userDataBaseRegister);
    writer.U32(static_cast<std::uint32_t>(request.context.userData.size()));
    writer.U32(request.layout.descriptorSet);
    writer.U32(request.layout.firstBinding);
    writer.U32(request.layout.pushConstantOffsetBytes);
    writer.U32(request.layout.pushConstantSizeBytes);

    std::uint32_t flags = 0u;
    if (request.context.compute) flags |= FlagHasCompute;
    if (request.context.pixel) flags |= FlagHasPixel;
    if (request.context.vertex) flags |= FlagHasVertex;
    if (request.context.floatMode) flags |= FlagHasFloatMode;
    if (request.graphics) {
        flags |= FlagHasGraphics;
        if (request.graphics->emulateBarycentrics) flags |= FlagEmulateBarycentrics;
    }
    if (request.context.convertedSamples) flags |= FlagConvertedSamples;
    if (request.context.layerRowSamples) flags |= FlagLayerRowSamples;
    writer.U32(flags);

    if (request.context.compute) encodeCompute(writer, *request.context.compute);
    if (request.context.pixel) encodePixel(writer, *request.context.pixel);
    if (request.context.vertex) encodeVertex(writer, *request.context.vertex);
    if (request.context.floatMode) encodeFloatMode(writer, *request.context.floatMode);

    writer.U32(static_cast<std::uint32_t>(request.context.linkedCallFallbacks.size()));
    for (const auto value : request.context.linkedCallFallbacks) writer.U32(value);
    writer.U32(static_cast<std::uint32_t>(request.context.splitState.size()));
    for (const auto value : request.context.splitState) writer.U32(value);

    if (request.graphics) {
        writer.U32(request.graphics->firstUserSgpr);
        writer.U32(request.graphics->draw.indexCount);
        writer.U32(request.graphics->draw.instanceCount);
        writer.Bool(request.graphics->mesh.has_value());
        if (request.graphics->mesh) encodeMesh(writer, *request.graphics->mesh);
        writer.Bool(request.graphics->tessellation.has_value());
        if (request.graphics->tessellation) encodeTessellation(writer, *request.graphics->tessellation);
        writer.Bool(request.graphics->meshBarycentrics.has_value());
        if (request.graphics->meshBarycentrics) encodeMeshBarycentrics(writer, *request.graphics->meshBarycentrics);
    }

    out.requestId = ShaderRecompiler::HashBytes<2>(canonical, IdSeeds);
    out.requestPayload.clear();
    out.requestPayload.reserve(RequestRecordHeaderBytes + canonical.size());
    Writer payloadWriter(out.requestPayload);
    payloadWriter.Hash(out.requestId);
    out.requestPayload.insert(out.requestPayload.end(), canonical.begin(), canonical.end());
    return true;
}

std::vector<std::byte> encodeCodeRecordPayload(const Hash128& codeId, std::span<const std::uint32_t> code) {
    const auto rawBytes = std::as_bytes(code);
    std::vector<std::byte> compressed(ZSTD_compressBound(rawBytes.size()));
    const auto compressedSize = ZSTD_compress(compressed.data(), compressed.size(), rawBytes.data(), rawBytes.size(), 1);
    const bool useZstd = !ZSTD_isError(compressedSize) && compressedSize < rawBytes.size();
    std::vector<std::byte> payload;
    payload.reserve(CodeRecordHeaderBytes + (useZstd ? compressedSize : rawBytes.size()));
    Writer writer(payload);
    writer.Hash(codeId);
    writer.U32(static_cast<std::uint32_t>(code.size()));
    writer.U32(useZstd ? CodeEncodingZstd : CodeEncodingRaw);
    if (useZstd) {
        payload.insert(payload.end(), compressed.begin(), compressed.begin() + static_cast<std::ptrdiff_t>(compressedSize));
    } else {
        payload.insert(payload.end(), rawBytes.begin(), rawBytes.end());
    }
    return payload;
}

bool decodeCodeRecordPayload(std::span<const std::byte> payload, Hash128& codeId, std::vector<std::uint32_t>& words) {
    if (payload.size() < CodeRecordHeaderBytes) return false;
    Reader reader(payload.subspan(0, CodeRecordHeaderBytes));
    codeId = reader.Hash();
    const auto wordCount = reader.U32();
    const auto encoding = reader.U32();
    if (!reader.Done() || wordCount == 0u || wordCount > MaxCodeWords) return false;
    const auto rawBytes = static_cast<std::size_t>(wordCount) * sizeof(std::uint32_t);
    const auto body = payload.subspan(CodeRecordHeaderBytes);
    words.resize(wordCount);
    if (encoding == CodeEncodingRaw) {
        if (body.size() != rawBytes) return false;
        std::memcpy(words.data(), body.data(), rawBytes);
    } else if (encoding == CodeEncodingZstd) {
        const auto frameSize = ZSTD_getFrameContentSize(body.data(), body.size());
        if (frameSize != rawBytes) return false;
        const auto expanded = ZSTD_decompress(words.data(), rawBytes, body.data(), body.size());
        if (ZSTD_isError(expanded) || expanded != rawBytes) return false;
    } else {
        return false;
    }
    return computeCodeId(words) == codeId;
}

bool decodeRequestRecordPayload(std::span<const std::byte> payload, JournaledShaderRequest& out) {
    out = {};
    if (payload.size() < RequestRecordHeaderBytes) return false;
    Reader headerReader(payload.subspan(0, RequestRecordHeaderBytes));
    out.requestId = headerReader.Hash();
    if (!headerReader.Done()) return false;

    const auto canonical = payload.subspan(RequestRecordHeaderBytes);
    if (ShaderRecompiler::HashBytes<2>(canonical, IdSeeds) != out.requestId) return false;

    Reader reader(canonical);
    out.codeId = reader.Hash();
    out.codeAddress = reader.U64();
    out.gcnGuestShaders = reader.Bool();
    const auto stage = reader.U8();
    if (!validStage(stage)) return false;
    out.stage = static_cast<ShaderRecompiler::ShaderStage>(stage);
    out.waveSize = reader.U32();
    if (!validWaveSize(out.waveSize)) return false;
    out.userDataBaseRegister = reader.U32();
    if (out.userDataBaseRegister > MaxUserDataBaseRegister) return false;
    out.userDataCount = reader.U32();
    if (out.userDataCount > MaxUserDataCount) return false;
    out.layout.descriptorSet = reader.U32();
    out.layout.firstBinding = reader.U32();
    out.layout.pushConstantOffsetBytes = reader.U32();
    out.layout.pushConstantSizeBytes = reader.U32();
    const auto flags = reader.U32();
    if (!reader.Ok() || (flags & ~AllRequestFlags) != 0u) return false;
    if ((flags & FlagEmulateBarycentrics) != 0u && (flags & FlagHasGraphics) == 0u) return false;

    out.convertedSamples = (flags & FlagConvertedSamples) != 0u;
    out.layerRowSamples = (flags & FlagLayerRowSamples) != 0u;

    if ((flags & FlagHasCompute) != 0u) decodeCompute(reader, out.compute.emplace());
    if ((flags & FlagHasPixel) != 0u) decodePixel(reader, out.pixel.emplace());
    if ((flags & FlagHasVertex) != 0u) decodeVertex(reader, out.vertex.emplace());
    if ((flags & FlagHasFloatMode) != 0u) decodeFloatMode(reader, out.floatMode.emplace());

    reader.U32List(out.linkedCallFallbacks, MaxLinkedCallFallbacks);
    reader.U32List(out.splitState, MaxSplitStateWords);

    if ((flags & FlagHasGraphics) != 0u) {
        auto& graphics = out.graphics.emplace();
        graphics.firstUserSgpr = reader.U32();
        if (graphics.firstUserSgpr > MaxFirstUserSgpr) return false;
        graphics.drawIndexCount = reader.U32();
        graphics.drawInstanceCount = reader.U32();
        graphics.emulateBarycentrics = (flags & FlagEmulateBarycentrics) != 0u;
        if (reader.Bool()) decodeMesh(reader, graphics.mesh.emplace());
        if (reader.Bool()) decodeTessellation(reader, graphics.tessellation.emplace());
        if (reader.Bool()) decodeMeshBarycentrics(reader, graphics.meshBarycentrics.emplace());
    }

    return reader.Done();
}

bool streamRecordHashAndPrefix(std::ifstream& file, std::uint64_t payloadBytes, std::array<std::byte, 16>& prefix, std::uint64_t& hash) {
    PayloadHash hasher(payloadBytes);
    std::array<std::byte, 64u * 1024u> chunk{};
    std::size_t copied = 0;
    std::uint64_t left = payloadBytes;
    while (left != 0u) {
        const auto take = static_cast<std::size_t>(std::min<std::uint64_t>(left, chunk.size()));
        file.read(reinterpret_cast<char*>(chunk.data()), static_cast<std::streamsize>(take));
        if (file.gcount() != static_cast<std::streamsize>(take)) return false;
        const auto span = std::span<const std::byte>(chunk.data(), take);
        hasher.Update(span);
        if (copied < prefix.size()) {
            const auto copy = std::min(take, prefix.size() - copied);
            std::memcpy(prefix.data() + copied, span.data(), copy);
            copied += copy;
        }
        left -= take;
    }
    hash = hasher.Finish();
    return true;
}

struct IndexScan {
    bool headerValid = false;
    std::uint64_t validBytes = 0u;
    std::set<Hash128> codes;
    std::set<Hash128> requests;
};

bool scanIndexRange(std::ifstream& file, std::uint64_t from, std::uint64_t fileSize, IndexScan& out) {
    std::uint64_t cursor = from;
    std::uint64_t valid = from;
    while (cursor + sizeof(RecordHeader) <= fileSize) {
        file.clear();
        file.seekg(static_cast<std::streamoff>(cursor), std::ios::beg);
        if (!file) return false;
        RecordHeader record{};
        file.read(reinterpret_cast<char*>(&record), sizeof(record));
        if (file.gcount() != sizeof(record)) return false;
        if (record.reserved != 0u || (record.kind != CodeRecordKind && record.kind != RequestRecordKind)) break;
        if (record.payloadBytes > MaxPayloadBytes) break;
        const auto payloadOffset = cursor + sizeof(RecordHeader);
        if (record.payloadBytes > fileSize - payloadOffset) break;
        std::uint64_t end = 0u;
        if (!paddedChecked(payloadOffset + record.payloadBytes, end) || end > fileSize) break;
        std::array<std::byte, 16> prefix{};
        std::uint64_t hash = 0u;
        if (!streamRecordHashAndPrefix(file, record.payloadBytes, prefix, hash)) return false;
        if (hash != record.payloadHash) break;
        Hash128 id{};
        std::memcpy(&id[0], prefix.data(), sizeof(id[0]));
        std::memcpy(&id[1], prefix.data() + 8, sizeof(id[1]));
        if (record.kind == CodeRecordKind && record.payloadBytes >= CodeRecordHeaderBytes) {
            out.codes.insert(id);
        } else if (record.kind == RequestRecordKind && record.payloadBytes >= RequestRecordHeaderBytes) {
            out.requests.insert(id);
        }
        valid = end;
        cursor = end;
    }
    out.validBytes = valid;
    return true;
}

bool indexFile(const std::filesystem::path& path, IndexScan& out) {
    out = {};
    std::error_code error;
    if (!std::filesystem::exists(path, error)) return !error;
    const auto fileSize = std::filesystem::file_size(path, error);
    if (error) return false;
    std::ifstream file(path, std::ios::binary);
    if (!file) return false;
    if (fileSize < sizeof(FileHeader)) return true;
    FileHeader header{};
    file.read(reinterpret_cast<char*>(&header), sizeof(header));
    if (file.gcount() != sizeof(header)) return false;
    if (!validFileHeader(header)) return true;
    out.headerValid = true;
    const auto start = padded(sizeof(FileHeader));
    if (start > fileSize) {
        out.headerValid = false;
        return true;
    }
    return scanIndexRange(file, start, fileSize, out);
}

bool validTail(const std::filesystem::path& path, std::uint64_t from, std::uint64_t size, std::uint64_t& tailOut, std::set<Hash128>& discoveredCodes, std::set<Hash128>& discoveredRequests) {
    tailOut = from;
    if (size <= from) return true;
    std::ifstream file(path, std::ios::binary);
    if (!file) return false;
    IndexScan scan;
    if (!scanIndexRange(file, from, size, scan)) return false;
    discoveredCodes.merge(scan.codes);
    discoveredRequests.merge(scan.requests);
    tailOut = scan.validBytes;
    return true;
}

std::atomic<bool> failResizeForTest{false};

struct JournalStore {
    JournalStore(std::filesystem::path filePath, std::uint64_t limitBytes)
        : path(nativePath(filePath)), lockPath(path), maxBytes(limitBytes) {
        lockPath += ".lock";
    }

    bool indexLocked() {
        IndexScan scan;
        if (!indexFile(path, scan)) return false;
        std::lock_guard lock(mutex);
        indexed = true;
        headerValid = scan.headerValid;
        validBytes = scan.validBytes;
        writtenCodes = std::move(scan.codes);
        writtenRequests = std::move(scan.requests);
        indexEpoch.fetch_add(1u, std::memory_order_release);
        return true;
    }

    bool ensureIndexed() {
        {
            std::lock_guard lock(mutex);
            if (indexed) return true;
        }
        std::error_code error;
        if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), error);
        FileLock fileLock(lockPath);
        if (!fileLock.Held()) return false;
        {
            std::lock_guard lock(mutex);
            if (indexed) return true;
        }
        return indexLocked();
    }

    std::uint64_t snapshotIndex(std::set<Hash128>& codesOut, std::set<Hash128>& requestsOut) {
        std::lock_guard lock(mutex);
        codesOut = writtenCodes;
        requestsOut = writtenRequests;
        return indexEpoch.load(std::memory_order_relaxed);
    }

    enum class AppendResult {
        Written,
        Duplicate,
        CapStopped,
        Failed,
    };

    AppendResult appendPrepared(const PreparedRecord& prepared, std::span<const std::uint32_t> code) {
        if (!ensureIndexed()) {
            writeFailures.fetch_add(1, std::memory_order_relaxed);
            return AppendResult::Failed;
        }
        for (unsigned attempt = 0; attempt < 3u; ++attempt) {
            bool needCode = false;
            {
                std::lock_guard lock(mutex);
                if (capReached.load(std::memory_order_relaxed)) {
                    capStopped.fetch_add(1, std::memory_order_relaxed);
                    return AppendResult::CapStopped;
                }
                if (writtenRequests.contains(prepared.requestId)) {
                    duplicateRequests.fetch_add(1, std::memory_order_relaxed);
                    return AppendResult::Duplicate;
                }
                needCode = !writtenCodes.contains(prepared.codeId);
            }

            std::vector<std::byte> codePayload;
            if (needCode) {
                if (code.empty()) {
                    writeFailures.fetch_add(1, std::memory_order_relaxed);
                    return AppendResult::Failed;
                }
                codePayload = encodeCodeRecordPayload(prepared.codeId, code);
            }

            std::error_code error;
            if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), error);
            FileLock fileLock(lockPath);
            if (!fileLock.Held()) {
                if (!lockFailureReported.exchange(true, std::memory_order_relaxed)) {
                    std::fprintf(stderr, "[shader-request-journal] cannot lock %s; requests are not recorded while it cannot be locked\n", lockPath.string().c_str());
                }
                writeFailures.fetch_add(1, std::memory_order_relaxed);
                return AppendResult::Failed;
            }

            bool fresh = false;
            bool retry = false;
            bool reencode = false;
            bool failed = false;
            bool alreadyPresent = false;
            {
                std::lock_guard lock(mutex);
                if (writtenRequests.contains(prepared.requestId)) {
                    alreadyPresent = true;
                } else {
                    fresh = !headerValid;
                    const bool exists = std::filesystem::exists(path, error);
                    if (error) {
                        failed = true;
                    } else if (fresh) {
                        if (exists) {
                            const auto size = std::filesystem::file_size(path, error);
                            if (error) {
                                failed = true;
                            } else if (size >= sizeof(FileHeader)) {
                                std::ifstream existing(path, std::ios::binary);
                                FileHeader existingHeader{};
                                if (!existing || !existing.read(reinterpret_cast<char*>(&existingHeader), sizeof(existingHeader)) ||
                                    existing.gcount() != sizeof(existingHeader)) {
                                    failed = true;
                                } else if (validFileHeader(existingHeader)) {
                                    retry = true;
                                    fresh = false;
                                }
                            }
                        }
                        if (fresh && !failed) {
                            validBytes = 0u;
                            if (!writtenCodes.empty() || !writtenRequests.empty()) {
                                writtenCodes.clear();
                                writtenRequests.clear();
                                indexEpoch.fetch_add(1u, std::memory_order_release);
                            }
                        }
                    } else if (!exists) {
                        retry = true;
                    } else {
                        const auto size = std::filesystem::file_size(path, error);
                        if (error) {
                            failed = true;
                        } else if (size < validBytes) {
                            retry = true;
                        } else if (size > validBytes) {
                            std::set<Hash128> extraCodes;
                            std::set<Hash128> extraRequests;
                            std::uint64_t tail = validBytes;
                            if (!validTail(path, validBytes, size, tail, extraCodes, extraRequests)) {
                                failed = true;
                            } else {
                                if (tail < size) {
                                    if (failResizeForTest.load(std::memory_order_acquire)) {
                                        failed = true;
                                    } else {
                                        std::error_code resizeError;
                                        std::filesystem::resize_file(path, tail, resizeError);
                                        if (resizeError) failed = true;
                                    }
                                }
                                if (!failed) {
                                    writtenCodes.merge(extraCodes);
                                    writtenRequests.merge(extraRequests);
                                    validBytes = tail;
                                    if (writtenRequests.contains(prepared.requestId)) alreadyPresent = true;
                                    if (needCode && writtenCodes.contains(prepared.codeId)) {
                                        needCode = false;
                                        codePayload.clear();
                                    }
                                }
                            }
                        }
                    }
                    if (!failed && !retry && !alreadyPresent && !needCode && !writtenCodes.contains(prepared.codeId)) {
                        reencode = true;
                    }
                }
            }
            if (failed) {
                writeFailures.fetch_add(1, std::memory_order_relaxed);
                return AppendResult::Failed;
            }
            if (alreadyPresent) {
                duplicateRequests.fetch_add(1, std::memory_order_relaxed);
                return AppendResult::Duplicate;
            }
            if (retry) {
                if (!indexLocked()) {
                    writeFailures.fetch_add(1, std::memory_order_relaxed);
                    return AppendResult::Failed;
                }
                continue;
            }
            if (reencode) {
                continue;
            }

            const std::uint64_t batchSize = (needCode ? recordBytes(codePayload.size()) : 0u) + recordBytes(prepared.requestPayload.size());
            std::uint64_t baseBytes = 0u;
            {
                std::lock_guard lock(mutex);
                baseBytes = fresh ? padded(sizeof(FileHeader)) : validBytes;
                if (batchSize > maxBytes || baseBytes > maxBytes - batchSize) {
                    capReached.store(true, std::memory_order_relaxed);
                    capStopped.fetch_add(1, std::memory_order_relaxed);
                    if (!capReported.exchange(true, std::memory_order_relaxed)) {
                        std::fprintf(stderr, "[shader-request-journal] %s reached APS5_SHADER_REQUEST_JOURNAL_MAX_MIB; further requests are not recorded\n", path.string().c_str());
                    }
                    return AppendResult::CapStopped;
                }
            }

            std::vector<std::byte> batch;
            batch.reserve(static_cast<std::size_t>(batchSize));
            const auto appendRecord = [&](std::uint32_t kind, std::span<const std::byte> payload) {
                const RecordHeader header{kind, 0u, payload.size(), ShaderRecompiler::HashBytes(payload)};
                Writer writer(batch);
                writer.Raw(header);
                batch.insert(batch.end(), payload.begin(), payload.end());
                batch.resize(static_cast<std::size_t>(padded(batch.size())));
            };
            if (needCode) appendRecord(CodeRecordKind, codePayload);
            appendRecord(RequestRecordKind, prepared.requestPayload);

            std::vector<std::byte> prefix;
            if (fresh) {
                const FileHeader header{FileMagic, FileFormat, 0u, 0u, {0u, 0u}};
                Writer writer(prefix);
                writer.Raw(header);
                prefix.resize(static_cast<std::size_t>(padded(prefix.size())));
            }

            std::ofstream file(path, fresh ? std::ios::binary | std::ios::trunc : std::ios::binary | std::ios::app);
            if (!file) {
                writeFailures.fetch_add(1, std::memory_order_relaxed);
                return AppendResult::Failed;
            }
            if (!prefix.empty()) file.write(reinterpret_cast<const char*>(prefix.data()), static_cast<std::streamsize>(prefix.size()));
            file.write(reinterpret_cast<const char*>(batch.data()), static_cast<std::streamsize>(batch.size()));
            file.flush();
            if (file.fail()) {
                writeFailures.fetch_add(1, std::memory_order_relaxed);
                return AppendResult::Failed;
            }

            {
                std::lock_guard lock(mutex);
                headerValid = true;
                validBytes = baseBytes + batch.size();
                if (needCode) writtenCodes.insert(prepared.codeId);
                writtenRequests.insert(prepared.requestId);
            }
            if (needCode) recordedCodes.fetch_add(1, std::memory_order_relaxed);
            recordedRequests.fetch_add(1, std::memory_order_relaxed);
            writtenBytes.fetch_add(prefix.size() + batch.size(), std::memory_order_relaxed);
            return AppendResult::Written;
        }
        writeFailures.fetch_add(1, std::memory_order_relaxed);
        return AppendResult::Failed;
    }

    ShaderRequestJournalCounters totals() const {
        ShaderRequestJournalCounters result;
        result.recordedCodes = recordedCodes.load(std::memory_order_relaxed);
        result.recordedRequests = recordedRequests.load(std::memory_order_relaxed);
        result.duplicateRequests = duplicateRequests.load(std::memory_order_relaxed);
        result.writtenBytes = writtenBytes.load(std::memory_order_relaxed);
        result.writeFailures = writeFailures.load(std::memory_order_relaxed);
        result.capStopped = capStopped.load(std::memory_order_relaxed);
        return result;
    }

    std::filesystem::path path;
    std::filesystem::path lockPath;
    std::uint64_t maxBytes = 0u;
    std::mutex mutex;
    bool indexed = false;
    bool headerValid = false;
    std::atomic<bool> capReached{false};
    std::uint64_t validBytes = 0u;
    std::set<Hash128> writtenCodes;
    std::set<Hash128> writtenRequests;
    std::atomic<std::uint64_t> indexEpoch{0u};
    std::atomic<std::uint64_t> recordedCodes{0u};
    std::atomic<std::uint64_t> recordedRequests{0u};
    std::atomic<std::uint64_t> duplicateRequests{0u};
    std::atomic<std::uint64_t> writtenBytes{0u};
    std::atomic<std::uint64_t> writeFailures{0u};
    std::atomic<std::uint64_t> capStopped{0u};
    std::atomic<bool> lockFailureReported{false};
    std::atomic<bool> capReported{false};
};

} // namespace

struct ShaderRequestJournalWriter::State : JournalStore {
    using JournalStore::JournalStore;
};

ShaderRequestJournalWriter::ShaderRequestJournalWriter(std::filesystem::path path, std::uint64_t maxBytes)
    : state(std::make_unique<State>(std::move(path), maxBytes)) {}

ShaderRequestJournalWriter::~ShaderRequestJournalWriter() = default;

bool ShaderRequestJournalWriter::Record(const ShaderRecompiler::RecompileRequest& request) {
    PreparedRecord prepared;
    if (!prepareRequestRecord(request, prepared)) return false;
    return state->appendPrepared(prepared, request.shader.code) == JournalStore::AppendResult::Written;
}

ShaderRequestJournalCounters ShaderRequestJournalWriter::Totals() const {
    return state->totals();
}

namespace {

constexpr std::size_t MaxQueuedBytes = 64u * 1024u * 1024u;

std::atomic<unsigned> runningWorkers{0u};

class Journal {
public:
    static Journal& Instance() {
        static auto* journal = Create();
        return *journal;
    }

    static Journal* Existing() {
        auto& state = lifecycle();
        std::lock_guard lock(state.mutex);
        return state.created;
    }

    static void ShutdownGlobal() {
        Journal* journal = nullptr;
        {
            auto& state = lifecycle();
            std::lock_guard lock(state.mutex);
            state.stopped = true;
            journal = state.created;
        }
        if (journal != nullptr) journal->Shutdown();
    }

    [[nodiscard]] bool Enabled() const { return enabled; }
    [[nodiscard]] const std::filesystem::path& Path() const { return path; }

    void Record(const ShaderRecompiler::RecompileRequest& request) {
        if (!enabled || stopped.load(std::memory_order_acquire)) return;
        if (writer->capReached.load(std::memory_order_relaxed)) {
            writer->capStopped.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        PreparedRecord prepared;
        if (!prepareRequestRecord(request, prepared)) return;
        Pending pending;
        pending.prepared = std::move(prepared);
        {
            std::lock_guard lock(mutex);
            if (stopping) return;
            const Hash128 requestId = pending.prepared.requestId;
            const Hash128 codeId = pending.prepared.codeId;
            if (seenRequests.contains(requestId)) {
                fastDuplicates.fetch_add(1, std::memory_order_relaxed);
                return;
            }
            std::shared_ptr<const std::vector<std::uint32_t>> codeToAttach;
            std::size_t codeBytes = 0u;
            bool tracksInflightCode = false;
            bool needNewCode = false;
            bool codeChargeNeeded = false;
            if (!confirmedCodes.contains(codeId)) {
                auto found = inflightCodes.find(codeId);
                if (found != inflightCodes.end()) {
                    codeToAttach = found->second.code.lock();
                    if (codeToAttach != nullptr) {
                        codeBytes = codeToAttach->size() * sizeof(std::uint32_t);
                        codeChargeNeeded = found->second.queuedCount == 0u;
                    }
                }
                if (codeToAttach == nullptr) {
                    needNewCode = true;
                    codeBytes = request.shader.code.size() * sizeof(std::uint32_t);
                    codeChargeNeeded = true;
                }
                tracksInflightCode = true;
            }
            const std::size_t requestBytes = pending.prepared.requestPayload.size();
            const std::size_t addedBytes = requestBytes + (codeChargeNeeded ? codeBytes : 0u);
            if (!queue.empty() && (addedBytes > MaxQueuedBytes || queuedBytes > MaxQueuedBytes - addedBytes)) {
                writer->writeFailures.fetch_add(1, std::memory_order_relaxed);
                if (!queueLimitReported.exchange(true, std::memory_order_relaxed)) {
                    std::fprintf(stderr, "[shader-request-journal] pending capture queue reached %zu MiB; skipping captures until queue drains\n", MaxQueuedBytes >> 20u);
                }
                return;
            }
            if (needNewCode) {
                codeToAttach = std::make_shared<std::vector<std::uint32_t>>(request.shader.code.begin(), request.shader.code.end());
            }
            pending.code = std::move(codeToAttach);
            pending.requestBytes = requestBytes;
            pending.tracksInflightCode = tracksInflightCode;

            auto inflightIt = inflightCodes.end();
            bool insertedInflight = false;
            bool insertedSeen = false;
            try {
                if (tracksInflightCode) {
                    auto [it, inserted] = inflightCodes.try_emplace(codeId);
                    inflightIt = it;
                    insertedInflight = inserted;
                }
                insertedSeen = seenRequests.insert(requestId).second;
                queue.push_back(std::move(pending));
            } catch (...) {
                if (insertedSeen) seenRequests.erase(requestId);
                if (insertedInflight) inflightCodes.erase(inflightIt);
                throw;
            }
            if (tracksInflightCode) {
                inflightIt->second.code = queue.back().code;
                inflightIt->second.bytes = codeBytes;
                ++inflightIt->second.queuedCount;
            }
            queuedBytes += addedBytes;
        }
        wake.notify_one();
    }

    void Flush() {
        if (!enabled) return;
        std::unique_lock lock(mutex);
        idle.wait(lock, [&] { return startupDone && queue.empty() && !writing; });
    }

    void Shutdown() {
        if (!enabled) return;
        if (workerId != std::thread::id{} && workerId == std::this_thread::get_id()) {
            {
                std::lock_guard lock(mutex);
                stopping = true;
                stopped.store(true, std::memory_order_release);
                if (worker.joinable()) worker.detach();
            }
            wake.notify_all();
            idle.notify_all();
            return;
        }
        std::lock_guard stopLock(stopMutex);
        std::thread toJoin;
        {
            std::lock_guard lock(mutex);
            stopping = true;
            stopped.store(true, std::memory_order_release);
            toJoin = std::move(worker);
        }
        wake.notify_all();
        if (toJoin.joinable()) toJoin.join();
        {
            std::lock_guard lock(mutex);
            startupDone = true;
        }
        idle.notify_all();
    }

    ShaderRequestJournalCounters Totals() const {
        if (!enabled || writer == nullptr) return {};
        auto result = writer->totals();
        result.duplicateRequests += fastDuplicates.load(std::memory_order_relaxed);
        return result;
    }

    [[nodiscard]] std::size_t InflightCodeCount() const {
        if (!enabled) return 0u;
        std::lock_guard lock(mutex);
        return inflightCodes.size();
    }

private:
    struct Pending {
        PreparedRecord prepared;
        std::shared_ptr<const std::vector<std::uint32_t>> code;
        std::size_t requestBytes = 0u;
        bool tracksInflightCode = false;
    };

    struct InflightCode {
        std::weak_ptr<const std::vector<std::uint32_t>> code;
        std::size_t queuedCount = 0u;
        std::size_t bytes = 0u;
    };

    struct Lifecycle {
        std::mutex mutex;
        Journal* created = nullptr;
        bool stopped = false;
    };

    static Lifecycle& lifecycle() {
        static auto* state = new Lifecycle();
        return *state;
    }

    static Journal* Create() {
        auto& state = lifecycle();
        std::lock_guard lock(state.mutex);
        state.created = new Journal(state.stopped);
        return state.created;
    }

    explicit Journal(bool preStopped) {
        const char* flag = std::getenv("APS5_SHADER_REQUEST_JOURNAL");
        if (flag == nullptr || *flag == '\0' || std::strcmp(flag, "0") == 0) return;
        auto directory = ShaderRecompiler::ShaderCacheDirectory();
        if (directory.empty()) return;
        directory = nativePath(directory);
        path = directory / "requests.journal";
        const auto maxBytes = configured("APS5_SHADER_REQUEST_JOURNAL_MAX_MIB", DefaultMaxMiB, std::numeric_limits<std::uint64_t>::max() >> 20u) << 20u;
        writer = std::make_unique<JournalStore>(path, maxBytes);
        enabled = true;
        stopping = preStopped;
        stopped.store(preStopped, std::memory_order_release);
        if (stopping) {
            startupDone = true;
            return;
        }
        runningWorkers.fetch_add(1u, std::memory_order_acq_rel);
        try {
            worker = Libc::StartHostThread([this] { run(); });
            workerId = worker.get_id();
        } catch (...) {
            runningWorkers.fetch_sub(1u, std::memory_order_acq_rel);
            stopping = true;
            stopped.store(true, std::memory_order_release);
            startupDone = true;
            throw;
        }
    }

    void run() {
        struct ExitGuard {
            Journal& self;
            ~ExitGuard() {
                {
                    std::lock_guard lock(self.mutex);
                    self.startupDone = true;
                    self.writing = false;
                }
                self.idle.notify_all();
                runningWorkers.fetch_sub(1u, std::memory_order_acq_rel);
            }
        } exitGuard{*this};

        bool skipIndex = false;
        {
            std::lock_guard lock(mutex);
            skipIndex = stopping && queue.empty();
        }
        if (!skipIndex) {
            try {
                if (writer->ensureIndexed()) {
                    std::set<Hash128> diskCodes;
                    std::set<Hash128> diskRequests;
                    const auto epoch = writer->snapshotIndex(diskCodes, diskRequests);
                    std::lock_guard lock(mutex);
                    syncedEpoch = epoch;
                    for (const auto& codeId : diskCodes) {
                        confirmedCodes.insert(codeId);
                        if (auto it = inflightCodes.find(codeId); it != inflightCodes.end() && it->second.queuedCount == 0u) {
                            inflightCodes.erase(it);
                        }
                    }
                    seenRequests.merge(diskRequests);
                }
            } catch (const std::exception& error) {
                std::fprintf(stderr, "[shader-request-journal] initial index of %s failed: %s\n", path.string().c_str(), error.what());
            }
        }
        {
            std::lock_guard lock(mutex);
            startupDone = true;
            if (queue.empty()) idle.notify_all();
        }
        for (;;) {
            Pending pending;
            {
                std::unique_lock lock(mutex);
                wake.wait(lock, [&] { return !queue.empty() || stopping; });
                if (queue.empty()) {
                    idle.notify_all();
                    break;
                }
                pending = std::move(queue.front());
                queue.pop_front();
                queuedBytes = queuedBytes >= pending.requestBytes ? queuedBytes - pending.requestBytes : 0u;
                if (pending.tracksInflightCode) {
                    if (auto it = inflightCodes.find(pending.prepared.codeId); it != inflightCodes.end()) {
                        if (it->second.queuedCount > 0u) --it->second.queuedCount;
                        if (it->second.queuedCount == 0u) {
                            queuedBytes = queuedBytes >= it->second.bytes ? queuedBytes - it->second.bytes : 0u;
                        }
                    }
                }
                writing = true;
            }
            auto result = JournalStore::AppendResult::Failed;
            try {
                const std::span<const std::uint32_t> codeSpan = pending.code != nullptr ? std::span<const std::uint32_t>(*pending.code) : std::span<const std::uint32_t>{};
                result = writer->appendPrepared(pending.prepared, codeSpan);
            } catch (const std::exception& error) {
                writer->writeFailures.fetch_add(1, std::memory_order_relaxed);
                static std::atomic<std::uint64_t> reported{0u};
                if (reported.fetch_add(1u, std::memory_order_relaxed) < 4u) {
                    std::fprintf(stderr, "[shader-request-journal] cannot write %s: %s\n", path.string().c_str(), error.what());
                }
            }
            pending.code.reset();
            std::set<Hash128> diskCodes;
            std::set<Hash128> diskRequests;
            bool resynced = false;
            std::uint64_t currentEpoch = writer->indexEpoch.load(std::memory_order_acquire);
            {
                std::lock_guard lock(mutex);
                resynced = currentEpoch != syncedEpoch;
            }
            if (resynced) {
                currentEpoch = writer->snapshotIndex(diskCodes, diskRequests);
            }
            {
                std::lock_guard lock(mutex);
                if (resynced) {
                    syncedEpoch = currentEpoch;
                    confirmedCodes = std::move(diskCodes);
                    seenRequests = std::move(diskRequests);
                    for (const auto& entry : queue) {
                        seenRequests.insert(entry.prepared.requestId);
                    }
                }
                if (result == JournalStore::AppendResult::Written) {
                    confirmedCodes.insert(pending.prepared.codeId);
                } else if (result == JournalStore::AppendResult::Failed) {
                    seenRequests.erase(pending.prepared.requestId);
                }
                if (auto it = inflightCodes.find(pending.prepared.codeId); it != inflightCodes.end()) {
                    if (it->second.queuedCount == 0u && (confirmedCodes.contains(pending.prepared.codeId) || it->second.code.expired())) {
                        inflightCodes.erase(it);
                    }
                }
                writing = false;
                if (queue.empty()) idle.notify_all();
            }
        }
    }

    bool enabled = false;
    std::filesystem::path path;
    std::unique_ptr<JournalStore> writer;
    std::mutex stopMutex;
    mutable std::mutex mutex;
    std::condition_variable wake;
    std::condition_variable idle;
    std::deque<Pending> queue;
    std::size_t queuedBytes = 0u;
    std::uint64_t syncedEpoch = 0u;
    std::set<Hash128> confirmedCodes;
    std::map<Hash128, InflightCode> inflightCodes;
    std::set<Hash128> seenRequests;
    bool startupDone = false;
    bool writing = false;
    bool stopping = false;
    std::atomic<bool> stopped{false};
    std::thread worker;
    std::thread::id workerId{};
    std::atomic<std::uint64_t> fastDuplicates{0u};
    std::atomic<bool> queueLimitReported{false};
};

} // namespace

bool ShaderRequestJournalEnabled() {
    return Journal::Instance().Enabled();
}

std::filesystem::path ShaderRequestJournalPath() {
    return Journal::Instance().Path();
}

void RecordShaderRequest(const ShaderRecompiler::RecompileRequest& request) {
    Journal::Instance().Record(request);
}

void FlushShaderRequestJournal() {
    auto* journal = Journal::Existing();
    if (journal != nullptr && journal->Enabled()) journal->Flush();
}

void ShutdownShaderRequestJournal() {
    Journal::ShutdownGlobal();
}

unsigned ShaderRequestJournalWorkers() {
    return runningWorkers.load(std::memory_order_acquire);
}

void SetShaderRequestJournalFailResizeForTest(bool fail) {
    failResizeForTest.store(fail, std::memory_order_release);
}

std::size_t ShaderRequestJournalInflightCodesForTest() {
    auto* journal = Journal::Existing();
    return journal != nullptr ? journal->InflightCodeCount() : 0u;
}

ShaderRequestJournalCounters ShaderRequestJournalTotals() {
    return Journal::Instance().Totals();
}

bool IsShaderRequestJournalFile(const std::filesystem::path& path) {
    const auto resolved = nativePath(path);
    std::ifstream file(resolved, std::ios::binary);
    if (!file) return false;
    std::uint32_t magic = 0u;
    file.read(reinterpret_cast<char*>(&magic), sizeof(magic));
    return file.gcount() == sizeof(magic) && magic == FileMagic;
}

bool LoadShaderRequestJournal(const std::filesystem::path& path, std::vector<JournaledShaderRequest>& out, ShaderRequestJournalLoadStats* stats) {
    out.clear();
    ShaderRequestJournalLoadStats localStats{};
    const auto finish = [&](bool result) {
        if (stats != nullptr) *stats = localStats;
        return result;
    };

    const auto resolved = nativePath(path);
    std::error_code error;
    if (!std::filesystem::is_regular_file(resolved, error) || error) return finish(false);

    auto lockPath = resolved;
    lockPath += ".lock";
    FileLock fileLock(lockPath, FileLock::Mode::SharedExisting);

    const auto fileSize = std::filesystem::file_size(resolved, error);
    if (error) return finish(false);
    localStats.fileBytes = fileSize;
    if (fileSize < sizeof(FileHeader)) return finish(false);

    std::ifstream file(resolved, std::ios::binary);
    if (!file) return finish(false);

    FileHeader header{};
    file.read(reinterpret_cast<char*>(&header), sizeof(header));
    if (file.gcount() != sizeof(header) || !validFileHeader(header)) return finish(false);
    localStats.headerValid = true;

    const auto start = padded(sizeof(FileHeader));
    if (start > fileSize) {
        localStats.headerValid = false;
        return finish(false);
    }

    std::map<Hash128, std::shared_ptr<const std::vector<std::uint32_t>>> codes;
    std::set<Hash128> seenRequests;
    std::vector<std::byte> payload;
    std::uint64_t cursor = start;
    std::uint64_t valid = start;

    while (cursor + sizeof(RecordHeader) <= fileSize) {
        file.clear();
        file.seekg(static_cast<std::streamoff>(cursor), std::ios::beg);
        if (!file) break;
        RecordHeader record{};
        file.read(reinterpret_cast<char*>(&record), sizeof(record));
        if (file.gcount() != sizeof(record)) break;
        if (record.reserved != 0u || (record.kind != CodeRecordKind && record.kind != RequestRecordKind)) break;
        if (record.payloadBytes > MaxPayloadBytes) break;
        const auto payloadOffset = cursor + sizeof(RecordHeader);
        if (record.payloadBytes > fileSize - payloadOffset) break;
        std::uint64_t end = 0u;
        if (!paddedChecked(payloadOffset + record.payloadBytes, end) || end > fileSize) break;

        payload.resize(static_cast<std::size_t>(record.payloadBytes));
        if (!payload.empty()) {
            file.read(reinterpret_cast<char*>(payload.data()), static_cast<std::streamsize>(payload.size()));
            if (file.gcount() != static_cast<std::streamsize>(payload.size())) break;
        }
        if (ShaderRecompiler::HashBytes(payload) != record.payloadHash) break;

        if (record.kind == CodeRecordKind) {
            Hash128 codeId{};
            std::vector<std::uint32_t> words;
            if (!decodeCodeRecordPayload(payload, codeId, words)) {
                ++localStats.droppedRecords;
            } else if (codes.contains(codeId)) {
                ++localStats.duplicateCodes;
            } else {
                codes.emplace(codeId, std::make_shared<const std::vector<std::uint32_t>>(std::move(words)));
                ++localStats.codeRecords;
            }
        } else {
            JournaledShaderRequest decoded;
            if (!decodeRequestRecordPayload(payload, decoded)) {
                ++localStats.droppedRecords;
            } else {
                const auto foundCode = codes.find(decoded.codeId);
                if (foundCode == codes.end()) {
                    ++localStats.droppedRecords;
                } else if (!seenRequests.insert(decoded.requestId).second) {
                    ++localStats.duplicateRequests;
                } else {
                    decoded.code = foundCode->second;
                    out.push_back(std::move(decoded));
                    ++localStats.requestRecords;
                }
            }
        }

        valid = end;
        cursor = end;
    }

    if (valid < fileSize) ++localStats.droppedRecords;
    localStats.validBytes = valid;
    return finish(true);
}

} // namespace AgcDriver::Graphics
