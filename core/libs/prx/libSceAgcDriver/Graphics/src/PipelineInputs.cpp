#include "prx/libSceAgcDriver/Graphics/include/PipelineInputs.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineJournal.hpp"
#include "prx/libSceAgcDriver/Graphics/src/CacheFileLock.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "ShaderCacheDirectory.hpp"
#include "ShaderDiskCache.hpp"
#include <cstddef>
#include <algorithm>
#include <atomic>
#include <bit>
#include <charconv>
#include <chrono>
#include <cstring>
#include <fstream>
#include <functional>
#include <limits>
#include <mbedtls/sha256.h>
#include <optional>
#include <random>
#include <set>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <zstd.h>

namespace AgcDriver::Graphics {

namespace {

constexpr const char* ShutdownIncomplete = "incomplete: the input store's writer did not finish its work";

std::filesystem::path incompletePath(const std::filesystem::path& store) {
    std::error_code error;
#ifdef _WIN32
    const auto& text = store.native();
    auto path = text.starts_with(L"\\\\?\\UNC\\") ? std::filesystem::path(L"\\\\" + text.substr(8)) : text.starts_with(L"\\\\?\\") ? std::filesystem::path(text.substr(4)) : store;
    path = std::filesystem::weakly_canonical(path, error);
    if (!error) path = ShaderRecompiler::NativeCachePath_nid_no_patch(path, error);
#else
    auto path = std::filesystem::weakly_canonical(store, error);
#endif
    if (error) path = store;
    path += ".incomplete";
    return path;
}

struct IncompleteMark {
    bool present = false;
    bool readable = false;
    bool unknownGeneration = false;
    std::string detail;
    std::vector<std::uint64_t> generations;
};

IncompleteMark readIncompleteMark(const std::filesystem::path& store) {
    IncompleteMark mark;
    const auto file = incompletePath(store);
    std::error_code error;
    const bool exists = std::filesystem::exists(file, error);
    if (!error && !exists) return mark;
    mark.present = true;
    if (error) return mark;
    std::ifstream in(file, std::ios::binary);
    if (!in || !std::getline(in, mark.detail)) return mark;
    const auto trim = [](std::string& line) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
    };
    trim(mark.detail);
    std::string line;
    while (std::getline(in, line)) {
        trim(line);
        if (line.empty()) continue;
        if (line == "unknown generation") {
            mark.unknownGeneration = true;
            continue;
        }
        constexpr std::string_view Prefix = "generation ";
        if (!line.starts_with(Prefix)) return mark;
        std::uint64_t generation = 0;
        const auto* begin = line.data() + Prefix.size();
        const auto* end = line.data() + line.size();
        const auto parsed = std::from_chars(begin, end, generation, 16);
        if (begin == end || parsed.ec != std::errc{} || parsed.ptr != end) return mark;
        mark.generations.push_back(generation);
    }
    if (in.bad()) return mark;
    mark.readable = true;
    return mark;
}

bool markBinds(const IncompleteMark& mark, std::optional<std::uint64_t> generation) {
    if (!generation || !mark.readable || mark.unknownGeneration || mark.generations.empty()) return true;
    return std::ranges::find(mark.generations, *generation) != mark.generations.end();
}

std::string markReason(const IncompleteMark& mark) {
    if (!mark.readable) return std::string(ShutdownIncomplete) + " (the mark beside the store cannot be read)";
    const auto unresolved = mark.unknownGeneration ? ", unresolved store generation" : "";
    return std::string(ShutdownIncomplete) + " (" + mark.detail + unresolved + ")";
}

struct TargetFlag {
    const char* name;
    bool ShaderRecompiler::SpirvTarget::*member;
    bool offWhenAbsent = false;
};

constexpr std::array<TargetFlag, 18> targetFlags{{
    {"pixelWave32Subgroups", &ShaderRecompiler::SpirvTarget::pixelWave32Subgroups},
    {"robustBufferAccess2", &ShaderRecompiler::SpirvTarget::robustBufferAccess2},
    {"exactRobustLoads", &ShaderRecompiler::SpirvTarget::exactRobustLoads},
    {"waveLdsMemoryBarriers", &ShaderRecompiler::SpirvTarget::waveLdsMemoryBarriers},
    {"deviceScopeLdsMemoryBarriers", &ShaderRecompiler::SpirvTarget::deviceScopeLdsMemoryBarriers},
    {"ldsLockFences", &ShaderRecompiler::SpirvTarget::ldsLockFences},
    {"deviceAtomicWorkgroupMemoryBarriers", &ShaderRecompiler::SpirvTarget::deviceAtomicWorkgroupMemoryBarriers},
    {"meshWindowBuffer", &ShaderRecompiler::SpirvTarget::meshWindowBuffer},
    {"float16HostNans", &ShaderRecompiler::SpirvTarget::float16HostNans},
    {"float16FusedFma", &ShaderRecompiler::SpirvTarget::float16FusedFma, true},
    {"meshInlineFunctions", &ShaderRecompiler::SpirvTarget::meshInlineFunctions},
    {"spannedShuffleThroughMemory", &ShaderRecompiler::SpirvTarget::spannedShuffleThroughMemory},
    {"spannedUnreachableStays", &ShaderRecompiler::SpirvTarget::spannedUnreachableStays},
    {"spannedUnreachableVerify", &ShaderRecompiler::SpirvTarget::spannedUnreachableVerify},
    {"twoLaneSpanReadInline", &ShaderRecompiler::SpirvTarget::twoLaneSpanReadInline},
    {"nullDescriptor", &ShaderRecompiler::SpirvTarget::nullDescriptor},
    {"runtimeBufferDescriptors", &ShaderRecompiler::SpirvTarget::runtimeBufferDescriptors},
    {"allowBdaLookupUnroll", &ShaderRecompiler::SpirvTarget::allowBdaLookupUnroll},
}};

constexpr std::array<TargetFlag, 5> optionalTargetFlags{{
    {"inlineNanRepairs", &ShaderRecompiler::SpirvTarget::inlineNanRepairs},
    {"barycentricBuiltinsReadFragCoord", &ShaderRecompiler::SpirvTarget::barycentricBuiltinsReadFragCoord},
    {"laneOrderedLdsAtomics", &ShaderRecompiler::SpirvTarget::laneOrderedLdsAtomics},
    {"laneReadShuffle", &ShaderRecompiler::SpirvTarget::laneReadShuffle},
    {"coherentLoopLoadBarriers", &ShaderRecompiler::SpirvTarget::coherentLoopLoadBarriers},
}};

constexpr std::array<const char*, 2> storageReadFormatNames{"storageReadFormats0", "storageReadFormats1"};
constexpr const char* BindlessImagesName = "bindlessImages";
constexpr const char* GcnGuestShadersName = "gcnGuestShaders";
constexpr const char* ConvertedSamplesName = "convertedSamples";
constexpr const char* LayerRowSamplesName = "layerRowSamples";

struct FileHeader {
    std::uint32_t magic;
    std::uint32_t format;
    std::uint64_t generation;
};
static_assert(sizeof(FileHeader) == 16 && std::is_trivially_copyable_v<FileHeader>);
constexpr FileHeader CurrentHeader{PipelineInputsMagic, PipelineInputsFormat, 0u};

struct RecordHeader {
    std::uint32_t kind;
    std::uint32_t version;
    std::uint64_t payloadBytes;
    std::uint64_t payloadHash;
    std::uint64_t headerHash;
};
static_assert(sizeof(RecordHeader) == 32 && std::is_trivially_copyable_v<RecordHeader>);

constexpr std::uint32_t HashedRecordHeaderFormat = 4u;
static_assert(PipelineJournalFileFormat == 24u, "portable graphics records store a journal recipe without its version: raise PipelineInputsRecordVersion and PortableGraphicsMinimumRecordVersion with the recipe layout");

bool readableFormat(std::uint32_t format) {
    return format >= PipelineInputsMinimumFormat && format <= PipelineInputsFormat;
}

std::size_t recordHeaderBytes(std::uint32_t format) {
    return format < HashedRecordHeaderFormat ? offsetof(RecordHeader, headerHash) : sizeof(RecordHeader);
}

std::uint64_t recordHeaderHash(const RecordHeader& header) {
    return ShaderRecompiler::HashBytes(std::as_bytes(std::span(&header, 1)).first(offsetof(RecordHeader, headerHash)));
}

struct FieldHeader {
    std::uint32_t tag;
    std::uint32_t reserved;
    std::uint64_t bytes;
};
static_assert(sizeof(FieldHeader) == 16 && std::is_trivially_copyable_v<FieldHeader>);

constexpr std::uint64_t RecordAlignment = 8u;

std::uint64_t padded(std::uint64_t bytes) {
    return (bytes + RecordAlignment - 1u) / RecordAlignment * RecordAlignment;
}

class Bytes {
public:
    template<typename TValue>
    Bytes& Raw(const TValue& value) requires std::is_trivially_copyable_v<TValue> {
        const auto offset = out.size();
        out.resize(offset + sizeof(value));
        std::memcpy(out.data() + offset, &value, sizeof(value));
        return *this;
    }

    Bytes& Span(std::span<const std::byte> bytes) {
        out.insert(out.end(), bytes.begin(), bytes.end());
        return *this;
    }

    Bytes& Text(std::string_view text) {
        Raw(static_cast<std::uint32_t>(text.size()));
        return Span(std::as_bytes(std::span(text.data(), text.size())));
    }

    Bytes& Id(const PipelineInputId& id) { return Raw(id[0]).Raw(id[1]); }
    Bytes& Identity(const ShaderRecompiler::PipelineIdentity& identity) { return Raw(identity.low).Raw(identity.high); }

    std::vector<std::byte> out;
};

class Cursor {
public:
    explicit Cursor(std::span<const std::byte> bytes) : bytes(bytes) {}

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

    [[nodiscard]] std::string Text() {
        const auto length = Raw<std::uint32_t>();
        if (!ok || bytes.size() - position < length) {
            ok = false;
            return {};
        }
        std::string text(reinterpret_cast<const char*>(bytes.data() + position), length);
        position += length;
        return text;
    }

    [[nodiscard]] PipelineInputId Id() {
        PipelineInputId id{};
        id[0] = Raw<std::uint64_t>();
        id[1] = Raw<std::uint64_t>();
        return id;
    }

    [[nodiscard]] ShaderRecompiler::PipelineIdentity Identity() {
        ShaderRecompiler::PipelineIdentity identity;
        identity.low = Raw<std::uint64_t>();
        identity.high = Raw<std::uint64_t>();
        return identity;
    }

    [[nodiscard]] bool Done() const { return ok && position == bytes.size(); }
    [[nodiscard]] bool Ok() const { return ok; }
    void Fail() { ok = false; }

private:
    std::span<const std::byte> bytes;
    std::size_t position = 0;
    bool ok = true;
};

PipelineInputId hashId(std::span<const std::byte> bytes, std::uint64_t seed) {
    const auto hashes = ShaderRecompiler::HashBytes<2>(bytes, {seed, seed ^ 0x9e3779b97f4a7c15ull});
    return {hashes[0], hashes[1]};
}

std::vector<std::byte> encodeSwitches(const PipelineInputSwitches& switches) {
    Bytes bytes;
    bytes.Raw(static_cast<std::uint32_t>(switches.size()));
    for (const auto& [name, value] : switches) bytes.Text(name).Text(value);
    return std::move(bytes.out);
}

bool decodeSwitches(std::span<const std::byte> field, PipelineInputSwitches& switches) {
    Cursor cursor(field);
    const auto count = cursor.Raw<std::uint32_t>();
    if (!cursor.Ok() || count > 4096u) return false;
    switches.clear();
    for (std::uint32_t index = 0; index < count; ++index) {
        auto name = cursor.Text();
        auto value = cursor.Text();
        switches.emplace_back(std::move(name), std::move(value));
    }
    return cursor.Done();
}

std::vector<std::byte> encodeNamed(const PipelineInputTarget& values) {
    Bytes bytes;
    bytes.Raw(static_cast<std::uint32_t>(values.size()));
    for (const auto& [name, value] : values) bytes.Text(name).Raw(value);
    return std::move(bytes.out);
}

bool decodeNamed(std::span<const std::byte> field, PipelineInputTarget& values) {
    Cursor cursor(field);
    const auto count = cursor.Raw<std::uint32_t>();
    if (!cursor.Ok() || count > 4096u) return false;
    values.clear();
    for (std::uint32_t index = 0; index < count; ++index) {
        auto name = cursor.Text();
        const auto value = cursor.Raw<std::uint64_t>();
        values.emplace_back(std::move(name), value);
    }
    return cursor.Done();
}

std::vector<std::byte> encodeImageViews(std::span<const PipelineInputImageView> views) {
    Bytes bytes;
    bytes.Raw(static_cast<std::uint32_t>(views.size()));
    for (const auto& view : views) bytes.Raw(view.provenance).Raw(view.effective);
    return std::move(bytes.out);
}

bool decodeImageViews(std::span<const std::byte> field, std::vector<PipelineInputImageView>& views) {
    Cursor cursor(field);
    const auto count = cursor.Raw<std::uint32_t>();
    if (!cursor.Ok() || count > 65536u) return false;
    views.clear();
    for (std::uint32_t index = 0; index < count; ++index) {
        PipelineInputImageView view;
        view.provenance = cursor.Raw<std::array<std::uint32_t, 8>>();
        view.effective = cursor.Raw<std::array<std::uint32_t, 8>>();
        views.push_back(view);
    }
    return cursor.Done();
}

Bytes& appendSpecialization(Bytes& bytes, const PipelineInputSpecialization& specialization) {
    bytes.Raw(static_cast<std::uint32_t>(specialization.size()));
    for (const auto& [id, value] : specialization) bytes.Raw(id).Raw(value);
    return bytes;
}

bool readSpecialization(Cursor& cursor, PipelineInputSpecialization& specialization) {
    const auto count = cursor.Raw<std::uint32_t>();
    if (!cursor.Ok() || count > 4096u) return false;
    specialization.clear();
    for (std::uint32_t index = 0; index < count; ++index) {
        const auto id = cursor.Raw<std::uint32_t>();
        const auto value = cursor.Raw<std::uint32_t>();
        specialization.emplace_back(id, value);
    }
    return cursor.Ok();
}

std::vector<std::byte> encodeStages(std::span<const PipelineInputStage> stages) {
    Bytes bytes;
    bytes.Raw(static_cast<std::uint64_t>(stages.size()));
    for (const auto& stage : stages) {
        bytes.Raw(static_cast<std::uint32_t>(stage.stage)).Raw(static_cast<std::uint32_t>(stage.generator)).Raw(static_cast<std::uint8_t>(stage.substitution)).Raw(stage.pushConstantOffset).Id(stage.request).Identity(stage.output);
        bytes.Raw(static_cast<std::uint32_t>(stage.parameters.size()));
        for (const auto value : stage.parameters) bytes.Raw(value);
        appendSpecialization(bytes, stage.specialization);
    }
    return std::move(bytes.out);
}

bool validShaderStage(std::uint32_t stage) {
    return stage <= static_cast<std::uint32_t>(ShaderRecompiler::ShaderStage::Mesh);
}

bool decodeStages(std::span<const std::byte> bytes, std::vector<PipelineInputStage>& stages) {
    Cursor cursor(bytes);
    const auto count = cursor.Raw<std::uint64_t>();
    if (!cursor.Ok() || count > 8u) return false;
    stages.clear();
    for (std::uint64_t index = 0; index < count; ++index) {
        PipelineInputStage stage;
        const auto shaderStage = cursor.Raw<std::uint32_t>();
        if (!validShaderStage(shaderStage)) return false;
        stage.stage = static_cast<ShaderRecompiler::ShaderStage>(shaderStage);
        const auto generator = cursor.Raw<std::uint32_t>();
        if (generator > static_cast<std::uint32_t>(PipelineInputGenerator::StereoGeometry)) return false;
        stage.generator = static_cast<PipelineInputGenerator>(generator);
        const auto substitution = cursor.Raw<std::uint8_t>();
        if (substitution > static_cast<std::uint8_t>(PipelineInputSubstitution::Copied)) return false;
        stage.substitution = static_cast<PipelineInputSubstitution>(substitution);
        stage.pushConstantOffset = cursor.Raw<std::uint32_t>();
        stage.request = cursor.Id();
        stage.output = cursor.Identity();
        const auto parameters = cursor.Raw<std::uint32_t>();
        if (!cursor.Ok() || parameters > 64u) return false;
        for (std::uint32_t parameter = 0; parameter < parameters; ++parameter) stage.parameters.push_back(cursor.Raw<std::uint32_t>());
        if (!readSpecialization(cursor, stage.specialization)) return false;
        stages.push_back(std::move(stage));
    }
    return cursor.Done();
}

const char* fieldName(std::uint32_t tag) {
    switch (static_cast<PipelineInputField>(tag)) {
        case PipelineInputField::Id: return "id";
        case PipelineInputField::Stage: return "stage";
        case PipelineInputField::Switches: return "switches";
        case PipelineInputField::Request: return "request";
        case PipelineInputField::Output: return "output";
        case PipelineInputField::Build: return "build";
        case PipelineInputField::RequestId: return "request id";
        case PipelineInputField::PushConstants: return "push constants";
        case PipelineInputField::Stages: return "stages";
        case PipelineInputField::Recipe: return "recipe";
        case PipelineInputField::RecipeFormat: return "recipe format";
        case PipelineInputField::Target: return "target";
        case PipelineInputField::Context: return "context";
        case PipelineInputField::ImageViews: return "image views";
        case PipelineInputField::ShaderSha256: return "shader SHA-256";
        case PipelineInputField::GuestAbi: return "guest ABI";
        case PipelineInputField::EntryOffset: return "entry offset";
        case PipelineInputField::GuestIsa: return "guest ISA";
        case PipelineInputField::ShaderSource: return "shader source";
        case PipelineInputField::LinkedShaders: return "linked shaders";
        case PipelineInputField::FixedPushSlots: return "fixed push slots";
        case PipelineInputField::GraphicsStages: return "graphics stages";
        case PipelineInputField::GraphicsRecipe: return "graphics recipe";
    }
    return "unknown";
}

std::span<const PipelineInputField> fieldsOf(PipelineInputKind kind) {
    using enum PipelineInputField;
    static constexpr std::array request{Id, Stage, Switches, Target, Context, ImageViews, Request, Output, Build};
    static constexpr std::array compute{Id, RequestId, PushConstants, Output};
    static constexpr std::array graphics{Id, Stages, RecipeFormat, Recipe};
    static constexpr std::array gap{Id, Subject, Output, Reason};
    static constexpr std::array portableCompute{Id, Stage, ShaderSha256, GuestAbi, EntryOffset, PushConstants, GuestIsa, Request};
    static constexpr std::array portableStage{Id, Stage, ShaderSource, ShaderSha256, GuestAbi, EntryOffset, GuestIsa, FixedPushSlots, LinkedShaders, Request};
    static constexpr std::array portableGraphics{Id, GraphicsStages, GraphicsRecipe};
    switch (kind) {
        case PipelineInputKind::Request: return request;
        case PipelineInputKind::Compute: return compute;
        case PipelineInputKind::Graphics: return graphics;
        case PipelineInputKind::Gap: return gap;
        case PipelineInputKind::PortableCompute: return portableCompute;
        case PipelineInputKind::PortableStage: return portableStage;
        case PipelineInputKind::PortableGraphics: return portableGraphics;
    }
    return {};
}

std::span<const PipelineInputField> optionalFieldsOf(PipelineInputKind kind) {
    using enum PipelineInputField;
    static constexpr std::array output{Output};
    switch (kind) {
        case PipelineInputKind::PortableCompute:
        case PipelineInputKind::PortableStage: return output;
        default: return {};
    }
}

bool knownKind(std::uint32_t kind) {
    switch (static_cast<PipelineInputKind>(kind)) {
        case PipelineInputKind::Request:
        case PipelineInputKind::Compute:
        case PipelineInputKind::Graphics:
        case PipelineInputKind::Gap:
        case PipelineInputKind::PortableCompute:
        case PipelineInputKind::PortableStage:
        case PipelineInputKind::PortableGraphics:
            return true;
    }
    return false;
}

using Fields = std::map<std::uint32_t, std::span<const std::byte>>;

std::string parseFields(std::span<const std::byte> payload, PipelineInputKind kind, Fields& fields) {
    fields.clear();
    std::size_t position = 0;
    while (position < payload.size()) {
        if (payload.size() - position < sizeof(FieldHeader)) return "unreadable: malformed fields";
        FieldHeader header{};
        std::memcpy(&header, payload.data() + position, sizeof(header));
        position += sizeof(header);
        if (header.bytes > payload.size() - position) return "unreadable: malformed fields";
        if (!fields.emplace(header.tag, payload.subspan(position, static_cast<std::size_t>(header.bytes))).second) return std::string("unreadable: duplicate field ") + fieldName(header.tag);
        position += static_cast<std::size_t>(header.bytes);
    }
    const auto known = fieldsOf(kind);
    const auto optional = optionalFieldsOf(kind);
    for (const auto& [tag, bytes] : fields) {
        if (std::ranges::find(known, static_cast<PipelineInputField>(tag)) == known.end() &&
            std::ranges::find(optional, static_cast<PipelineInputField>(tag)) == optional.end()) return "incompatible: unknown field " + std::to_string(tag);
    }
    for (const auto field : known) {
        if (!fields.contains(static_cast<std::uint32_t>(field))) return std::string("incompatible: input missing: ") + fieldName(static_cast<std::uint32_t>(field));
    }
    return {};
}

std::string recordProblem(const RecordHeader& record) {
    if (!knownKind(record.kind)) return "incompatible: unknown record kind " + std::to_string(record.kind);
    const auto minimum = record.kind == static_cast<std::uint32_t>(PipelineInputKind::PortableGraphics) ? PortableGraphicsMinimumRecordVersion : PipelineInputsMinimumRecordVersion;
    if (record.version < minimum) return "incompatible: record version " + std::to_string(record.version) + " below minimum " + std::to_string(minimum);
    if (record.version > PipelineInputsRecordVersion) return "incompatible: record version " + std::to_string(record.version) + " above this build's " + std::to_string(PipelineInputsRecordVersion);
    return {};
}

struct ScannedRecord {
    std::uint64_t offset = 0;
    RecordHeader header{};
    std::span<const std::byte> payload;
};

struct Scan {
    bool present = false;
    bool headerValid = false;
    bool repairableHeader = false;
    bool checksumMismatch = false;
    bool oversizedRecord = false;
    std::uint32_t format = 0;
    std::uint64_t generation = 0;
    std::uint64_t size = 0;
    std::uint64_t validBytes = 0;
};

constexpr std::uint64_t MaxEncodedRecordBytes = std::uint64_t{128} << 20u;

Scan scanFile(const std::filesystem::path& path, std::uint64_t from, const std::function<void(const ScannedRecord&)>& visit, bool singleRecord = false) {
    Scan scan;
    std::error_code error;
#ifdef _WIN32
    const auto native = ShaderRecompiler::NativeCachePath_nid_no_patch(path, error);
    if (error) throw std::runtime_error(error.message());
#else
    const auto& native = path;
#endif
    const bool present = std::filesystem::exists(native, error);
    if (error) throw std::runtime_error(error.message());
    if (!present) return scan;
    scan.present = true;
    if (!std::filesystem::is_regular_file(native, error)) throw std::runtime_error(path.string() + " is not a file");
    scan.size = std::filesystem::file_size(native, error);
    if (error) throw std::runtime_error("cannot size " + path.string());
    std::ifstream in(native, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open " + path.string());
    FileHeader header{};
    in.read(reinterpret_cast<char*>(&header), sizeof(header));
    const auto headerBytes = static_cast<std::uint64_t>(in.gcount());
    if (in.bad() || headerBytes != std::min<std::uint64_t>(scan.size, sizeof(header))) {
        throw std::runtime_error("cannot read the pipeline input store header");
    }
    if (headerBytes < sizeof(header)) {
        for (auto format = PipelineInputsMinimumFormat; format <= PipelineInputsFormat; ++format) {
            auto expected = CurrentHeader;
            expected.format = format;
            scan.repairableHeader = scan.repairableHeader || std::memcmp(&header, &expected, std::min<std::size_t>(headerBytes, offsetof(FileHeader, generation))) == 0;
        }
        return scan;
    }
    scan.format = header.format;
    scan.generation = header.generation;
    scan.headerValid = header.magic == PipelineInputsMagic && readableFormat(header.format);
    if (!scan.headerValid) return scan;
    const auto headerSize = recordHeaderBytes(header.format);
    auto cursor = std::max<std::uint64_t>(from, padded(sizeof(FileHeader)));
    scan.validBytes = cursor;
    std::vector<std::byte> payload;
    while (cursor <= scan.size && headerSize <= scan.size - cursor &&
           cursor <= static_cast<std::uint64_t>(std::numeric_limits<std::streamoff>::max())) {
        in.clear();
        in.seekg(static_cast<std::streamoff>(cursor), std::ios::beg);
        RecordHeader record{};
        in.read(reinterpret_cast<char*>(&record), static_cast<std::streamsize>(headerSize));
        if (in.gcount() != static_cast<std::streamsize>(headerSize)) throw std::runtime_error("cannot read a pipeline input record header");
        if (record.payloadBytes > MaxEncodedRecordBytes) {
            scan.oversizedRecord = true;
            break;
        }
        if (header.format >= HashedRecordHeaderFormat && recordHeaderHash(record) != record.headerHash) {
            scan.checksumMismatch = true;
            break;
        }
        const auto payloadOffset = cursor + headerSize;
        if (record.payloadBytes > scan.size - payloadOffset ||
            record.payloadBytes > static_cast<std::uint64_t>(std::numeric_limits<std::streamsize>::max()) ||
            record.payloadBytes > std::numeric_limits<std::size_t>::max()) break;
        const auto payloadEnd = payloadOffset + record.payloadBytes;
        if (payloadEnd > std::numeric_limits<std::uint64_t>::max() - (RecordAlignment - 1)) break;
        const auto end = padded(payloadEnd);
        if (end > scan.size) break;
        payload.resize(static_cast<std::size_t>(record.payloadBytes));
        in.read(reinterpret_cast<char*>(payload.data()), static_cast<std::streamsize>(payload.size()));
        if (in.gcount() != static_cast<std::streamsize>(payload.size())) throw std::runtime_error("cannot read a pipeline input record");
        if (ShaderRecompiler::HashBytes(payload) != record.payloadHash) {
            scan.checksumMismatch = true;
            break;
        }
        visit({cursor, record, payload});
        cursor = end;
        scan.validBytes = cursor;
        if (singleRecord) break;
    }
    return scan;
}

std::vector<std::byte> frameRecord(std::uint32_t kind, std::uint32_t version, std::span<const std::byte> payload) {
    Bytes record;
    RecordHeader header{kind, version, payload.size(), ShaderRecompiler::HashBytes(payload), 0u};
    header.headerHash = recordHeaderHash(header);
    record.Raw(header).Span(payload);
    record.out.resize(static_cast<std::size_t>(padded(record.out.size())));
    return std::move(record.out);
}

std::vector<std::byte> field(PipelineInputField tag, std::span<const std::byte> bytes) {
    Bytes out;
    out.Raw(FieldHeader{static_cast<std::uint32_t>(tag), 0u, bytes.size()}).Span(bytes);
    return std::move(out.out);
}

constexpr std::uint64_t MaxDecodedRequestBytes = std::uint64_t{64} << 20u;
constexpr std::size_t RecordBookkeepingBytes = 128u;
constexpr std::string_view HoldLimitReason = "unreadable: pipeline input records exceed the ";
std::atomic<std::size_t> readHoldLimit{std::size_t{512} << 20u};

std::size_t heldRequestBytes(const PipelineInputRequest& request) {
    auto bytes = sizeof(request) + request.request.size() + request.imageViews.size() * sizeof(PipelineInputImageView);
    bytes += request.switches.size() * sizeof(PipelineInputSwitches::value_type);
    for (const auto& [name, value] : request.switches) bytes += name.size() + value.size();
    for (const auto* named : {&request.target, &request.context}) {
        bytes += named->size() * sizeof(PipelineInputTarget::value_type);
        for (const auto& entry : *named) bytes += entry.first.size();
    }
    return bytes;
}

std::size_t heldGraphicsBytes(const PipelineInputGraphics& graphics) {
    auto bytes = sizeof(graphics) + graphics.recipe.size() + graphics.stages.size() * sizeof(PipelineInputStage);
    for (const auto& stage : graphics.stages) {
        bytes += stage.parameters.size() * sizeof(std::uint32_t) + stage.specialization.size() * sizeof(PipelineInputSpecialization::value_type);
    }
    return bytes;
}

std::vector<std::byte> compressRequest(std::string_view text) {
    if (text.size() > MaxDecodedRequestBytes) throw std::length_error("the decoded pipeline input request exceeds 64 MiB");
    std::vector<std::byte> out(sizeof(std::uint64_t) + ZSTD_compressBound(text.size()));
    const std::uint64_t raw = text.size();
    std::memcpy(out.data(), &raw, sizeof(raw));
    const auto compressed = ZSTD_compress(out.data() + sizeof(raw), out.size() - sizeof(raw), text.data(), text.size(), 3);
    if (ZSTD_isError(compressed)) throw std::runtime_error(std::string("cannot compress a request: ") + ZSTD_getErrorName(compressed));
    out.resize(sizeof(raw) + compressed);
    return out;
}

bool expandRequest(std::span<const std::byte> bytes, std::string& text) {
    if (bytes.size() < sizeof(std::uint64_t)) return false;
    std::uint64_t raw = 0;
    std::memcpy(&raw, bytes.data(), sizeof(raw));
    const auto frame = bytes.subspan(sizeof(raw));
    if (raw > MaxDecodedRequestBytes || ZSTD_getFrameContentSize(frame.data(), frame.size()) != raw) return false;
    text.resize(static_cast<std::size_t>(raw));
    const auto expanded = ZSTD_decompress(text.data(), text.size(), frame.data(), frame.size());
    return !ZSTD_isError(expanded) && expanded == raw;
}

template<typename TValue>
std::vector<std::byte> rawBytes(const TValue& value) {
    Bytes bytes;
    bytes.Raw(value);
    return std::move(bytes.out);
}

std::vector<std::byte> idBytes(const PipelineInputId& id) {
    Bytes bytes;
    bytes.Id(id);
    return std::move(bytes.out);
}

std::vector<std::byte> identityBytes(const ShaderRecompiler::PipelineIdentity& identity) {
    Bytes bytes;
    bytes.Identity(identity);
    return std::move(bytes.out);
}

bool readId(std::span<const std::byte> bytes, PipelineInputId& id) {
    Cursor cursor(bytes);
    id = cursor.Id();
    return cursor.Done();
}

bool readIdentity(std::span<const std::byte> bytes, ShaderRecompiler::PipelineIdentity& identity) {
    Cursor cursor(bytes);
    identity = cursor.Identity();
    return cursor.Done();
}

template<typename TValue>
bool readRaw(std::span<const std::byte> bytes, TValue& value) {
    Cursor cursor(bytes);
    value = cursor.Raw<TValue>();
    return cursor.Done();
}

std::span<const std::byte> at(const Fields& fields, PipelineInputField tag) {
    return fields.at(static_cast<std::uint32_t>(tag));
}

PipelineInputId requestIdOver(std::string_view text, const PipelineInputRequest& request) {
    Bytes bytes;
    bytes.Raw(static_cast<std::uint64_t>(text.size())).Span(std::as_bytes(std::span(text.data(), text.size())));
    bytes.Span(encodeSwitches(request.switches)).Span(encodeNamed(request.target)).Span(encodeNamed(request.context)).Span(encodeImageViews(request.imageViews));
    return hashId(bytes.out, 0x5049524551000002ull);
}

PipelineInputId portableId(const PortableComputeInput& input) {
    Bytes bytes;
    bytes.Raw(static_cast<std::uint32_t>(input.stage)).Raw(input.shaderSha256).Raw(input.guestAbi)
         .Raw(input.entryOffset).Raw(std::uint8_t{input.pushConstants}).Raw(std::uint8_t{input.gcnGuest});
    bytes.Span(std::as_bytes(std::span(input.request)));
    return hashId(bytes.out, 0x5049504300000001ull);
}

using Stage = ShaderRecompiler::ShaderStage;
using Binary = ShaderRecompiler::ShaderBinary;

bool graphicsStage(Stage stage) {
    return stage >= Stage::Vertex && stage <= Stage::Mesh && stage != Stage::Local;
}

bool validSource(PortableShaderSource source, const PipelineShaderSha256& digest) {
    return source <= PortableShaderSource::StencilCopyMsaa &&
        (source == PortableShaderSource::Registered) == (digest != PipelineShaderSha256{});
}

bool validAbi(PortableShaderSource source, const PipelineShaderSha256& guestAbi) {
    return source == PortableShaderSource::Registered || guestAbi == PipelineShaderSha256{};
}

bool validLinkedRef(const PortableLinkedShaderRef& ref) {
    return validSource(ref.shaderSource, ref.shaderSha256) && validAbi(ref.shaderSource, ref.guestAbi) &&
        ref.entryOffset % 4 == 0 && ref.wordCount != 0;
}

std::vector<std::byte> encodeLinked(std::span<const PortableLinkedShaderRef> linked) {
    Bytes bytes;
    bytes.Raw(static_cast<std::uint32_t>(linked.size()));
    for (const auto& shader : linked) {
        bytes.Raw(shader.shaderSource).Raw(shader.shaderSha256).Raw(shader.entryOffset).Raw(shader.wordCount);
        if (shader.shaderSource == PortableShaderSource::Registered) bytes.Raw(shader.guestAbi);
    }
    return std::move(bytes.out);
}

bool decodeLinked(std::span<const std::byte> bytes, std::vector<PortableLinkedShaderRef>& shaders) {
    shaders.clear();
    Cursor cursor(bytes);
    const auto count = cursor.Raw<std::uint32_t>();
    if (!cursor.Ok() || count > 64) return false;
    for (std::uint32_t i = 0; i < count; ++i) {
        PortableLinkedShaderRef ref{};
        ref.shaderSource = cursor.Raw<PortableShaderSource>();
        ref.shaderSha256 = cursor.Raw<PipelineShaderSha256>();
        ref.entryOffset = cursor.Raw<std::uint32_t>();
        ref.wordCount = cursor.Raw<std::uint32_t>();
        if (cursor.Ok() && ref.shaderSource == PortableShaderSource::Registered) ref.guestAbi = cursor.Raw<PipelineShaderSha256>();
        if (!cursor.Ok() || !validLinkedRef(ref)) return false;
        shaders.push_back(ref);
    }
    return cursor.Done();
}

std::vector<std::byte> encodeStages(std::span<const PortableGraphicsStageRef> stages) {
    Bytes bytes;
    bytes.Raw(static_cast<std::uint32_t>(stages.size()));
    for (const auto& stage : stages) bytes.Raw(static_cast<std::uint32_t>(stage.stage)).Id(stage.stageInputId).Raw(stage.pushConstantOffset);
    return std::move(bytes.out);
}

bool decodeStages(std::span<const std::byte> bytes, std::vector<PortableGraphicsStageRef>& stages) {
    stages.clear();
    Cursor cursor(bytes);
    const auto count = cursor.Raw<std::uint32_t>();
    if (!cursor.Ok() || count == 0 || count > 6) return false;
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto rawStage = cursor.Raw<std::uint32_t>();
        if (!cursor.Ok() || rawStage > static_cast<std::uint32_t>(Stage::Mesh) || !graphicsStage(static_cast<Stage>(rawStage))) return false;
        const auto id = cursor.Id();
        const auto offset = cursor.Raw<std::uint32_t>();
        if (!cursor.Ok()) return false;
        stages.push_back({static_cast<Stage>(rawStage), id, offset});
    }
    return cursor.Done();
}

PipelineInputId portableId(const PortableStageInput& input) {
    Bytes bytes;
    bytes.Raw(static_cast<std::uint32_t>(input.stage)).Raw(input.shaderSource).Raw(input.shaderSha256).Raw(input.guestAbi)
         .Raw(input.entryOffset).Raw(std::uint8_t{input.fixedPushSlots}).Raw(std::uint8_t{input.gcnGuest});
    bytes.Span(encodeLinked(input.linkedShaders)).Span(std::as_bytes(std::span(input.request)));
    return hashId(bytes.out, 0x5049505300000001ull);
}

PipelineInputId portableId(const PortableGraphicsRecipe& input) {
    Bytes bytes;
    bytes.Span(encodeStages(input.stages)).Span(input.recipeBytes);
    return hashId(bytes.out, 0x5049504700000001ull);
}

bool rangeOverlaps(const ShaderRecompiler::MemoryRegion& region, std::uint64_t address, std::size_t size) {
    if (region.bytes.size() > std::numeric_limits<std::uint64_t>::max() - region.guestAddress ||
        size > std::numeric_limits<std::uint64_t>::max() - address) return true;
    return size != 0 && !region.bytes.empty() && address < region.guestAddress + region.bytes.size() && region.guestAddress < address + size;
}

bool memoryOverlaps(ShaderRecompiler::MemoryRegionView memory, const Binary& shader) {
    for (const auto& region : memory) {
        if (rangeOverlaps(region, shader.codeAddress, shader.code.size_bytes()) ||
            rangeOverlaps(region, shader.headerAddress, shader.header.size())) return true;
    }
    return false;
}

void checkMemory(ShaderRecompiler::MemoryRegionView memory, const Binary& shader, const char* message) {
    if (memoryOverlaps(memory, shader)) throw std::runtime_error(message);
}

bool supportedStageRequest(const ShaderRecompiler::RecompileRequest& request) {
    return graphicsStage(request.shader.stage) && request.graphics && !request.context.compute &&
        request.context.splitState.empty() && request.context.linkedCallFallbacks.empty() &&
        !request.graphics->emulateBarycentrics && request.graphics->linkedPrograms.size() <= 64 &&
        (request.context.waveSize == 32 || request.context.waveSize == 64);
}

bool emptyBinary(const Binary& binary) {
    return binary.codeAddress == 0 && binary.code.empty() && binary.headerAddress == 0 && binary.header.empty();
}

std::uint32_t entryOffset(const Binary& request, const Binary& local) {
    const auto offset = request.codeAddress - local.codeAddress;
    if (request.stage != local.stage || request.codeAddress < local.codeAddress || offset > UINT32_MAX ||
        offset % 4 != 0 || offset >= local.code.size_bytes() || request.code.empty() ||
        request.code.size_bytes() > local.code.size_bytes() - offset ||
        !std::ranges::equal(request.code, local.code.subspan(offset / 4, request.code.size())) ||
        request.headerAddress != local.headerAddress || !std::ranges::equal(request.header, local.header)) {
        throw std::runtime_error("portable stage request does not match the local shader");
    }
    return static_cast<std::uint32_t>(offset);
}

bool makeShaderSlice(const PortableLocalShader& local, const PortableLinkedShaderRef& ref, Stage stage, Binary& out) {
    auto binary = local.binary;
    if (!validSource(ref.shaderSource, ref.shaderSha256) || local.source != ref.shaderSource ||
        local.digest != ref.shaderSha256 || binary.stage != stage ||
        ref.entryOffset % 4 != 0 || ref.entryOffset >= binary.code.size_bytes() ||
        ref.entryOffset > UINT64_MAX - binary.codeAddress ||
        ref.wordCount > binary.code.size() - ref.entryOffset / 4) return false;
    binary.codeAddress += ref.entryOffset;
    binary.code = binary.code.subspan(ref.entryOffset / 4, ref.wordCount == 0 ? std::dynamic_extent : ref.wordCount);
    out = binary;
    return true;
}

bool validGraphicsRecipe(const GraphicsPipelineRecipe& recipe, std::span<const PortableGraphicsStageRef> refs) {
    if (refs.empty() || refs.size() > 6 || recipe.stages.size() != refs.size() || recipe.state.tessellationCapture != nullptr) return false;
    std::set<Stage> stages;
    for (std::size_t i = 0; i < refs.size(); ++i) {
        const auto& stage = recipe.stages[i];
        const auto& ref = refs[i];
        if (stage.generated || GeneratedPipelineStage(recipe.state, {}, stage.stage) || !graphicsStage(stage.stage) ||
            !stages.insert(stage.stage).second || ref.stage != stage.stage ||
            ref.stageInputId == PipelineInputId{} || ref.pushConstantOffset != stage.pushConstantOffset) return false;
    }
    return true;
}

void applyLocalTarget(ShaderRecompiler::RecompileRequest& request, const ShaderRecompiler::SpirvTarget& target) {
    request.target = target;
    request.context.convertedSamples = false;
    request.context.layerRowSamples = false;
}

std::string decodePortableCompute(const PipelineInputId& id, const Fields& fields, PortableComputeInput& input) {
    using enum PipelineInputField;
    input = PortableComputeInput{};
    input.id = id;
    std::uint32_t stage = 0;
    std::uint8_t push = 0, gcn = 0;
    if (!readRaw(at(fields, Stage), stage) || stage != static_cast<std::uint32_t>(input.stage) ||
        !readRaw(at(fields, ShaderSha256), input.shaderSha256) || !readRaw(at(fields, GuestAbi), input.guestAbi) ||
        !readRaw(at(fields, EntryOffset), input.entryOffset) || input.entryOffset % 4 != 0 ||
        !readRaw(at(fields, PushConstants), push) || push > 1 ||
        !readRaw(at(fields, GuestIsa), gcn) || gcn > 1) return "unreadable: malformed portable compute fields";
    input.pushConstants = push != 0;
    input.gcnGuest = gcn != 0;
    if (const auto output = fields.find(static_cast<std::uint32_t>(Output)); output != fields.end() &&
        !readIdentity(output->second, input.output)) return "unreadable: malformed portable compute output";
    if (!expandRequest(at(fields, Request), input.request)) return "unreadable: request does not decompress";
    if (portableId(input) != id) return "unreadable: input id mismatch";
    return {};
}

std::string decodePortableStage(const PipelineInputId& id, const Fields& fields, PortableStageInput& input) {
    using enum PipelineInputField;
    input = PortableStageInput{};
    input.id = id;
    std::uint32_t stage = 0;
    std::uint8_t fixed = 0, gcn = 0;
    if (!readRaw(at(fields, Stage), stage) || stage > static_cast<std::uint32_t>(ShaderRecompiler::ShaderStage::Mesh) ||
        !readRaw(at(fields, ShaderSource), input.shaderSource) ||
        !readRaw(at(fields, ShaderSha256), input.shaderSha256) || !validSource(input.shaderSource, input.shaderSha256) ||
        !readRaw(at(fields, GuestAbi), input.guestAbi) ||
        !validAbi(input.shaderSource, input.guestAbi) ||
        !readRaw(at(fields, EntryOffset), input.entryOffset) || input.entryOffset % 4 != 0 ||
        !readRaw(at(fields, FixedPushSlots), fixed) || fixed > 1 ||
        !readRaw(at(fields, GuestIsa), gcn) || gcn > 1 ||
        !decodeLinked(at(fields, LinkedShaders), input.linkedShaders)) return "unreadable: malformed portable stage fields";
    input.stage = static_cast<ShaderRecompiler::ShaderStage>(stage);
    if (!graphicsStage(input.stage)) return "unreadable: malformed graphics stage";
    input.fixedPushSlots = fixed != 0;
    input.gcnGuest = gcn != 0;
    if (const auto output = fields.find(static_cast<std::uint32_t>(Output)); output != fields.end() &&
        !readIdentity(output->second, input.output)) return "unreadable: malformed portable stage output";
    if (!expandRequest(at(fields, Request), input.request)) return "unreadable: request does not decompress";
    if (portableId(input) != id) return "unreadable: input id mismatch";
    return {};
}

std::string decodePortableGraphics(const PipelineInputId& id, const Fields& fields, PortableGraphicsRecipe& input) {
    input = PortableGraphicsRecipe{};
    input.id = id;
    if (!decodeStages(at(fields, PipelineInputField::GraphicsStages), input.stages)) return "unreadable: malformed graphics stages";
    const auto bytes = at(fields, PipelineInputField::GraphicsRecipe);
    input.recipeBytes.assign(bytes.begin(), bytes.end());
    if (portableId(input) != id) return "unreadable: input id mismatch";
    if (!ResolvePortableGraphicsRecipe(input).has_value()) return "unreadable: malformed portable graphics recipe";
    return {};
}

bool readablePortableRecord(PipelineInputKind kind, const Fields& fields, const PipelineInputId& id) {
    if (kind == PipelineInputKind::PortableCompute) {
        PortableComputeInput input;
        return decodePortableCompute(id, fields, input).empty();
    }
    if (kind == PipelineInputKind::PortableStage) {
        PortableStageInput input;
        return decodePortableStage(id, fields, input).empty();
    }
    if (kind == PipelineInputKind::PortableGraphics) {
        PortableGraphicsRecipe input;
        return decodePortableGraphics(id, fields, input).empty();
    }
    return false;
}

struct PendingPortableRecord {
    PipelineInputKind kind{};
    PipelineInputId id{};
    std::vector<std::byte> encoded;
    ShaderRecompiler::PipelineIdentity output{};
    bool pushConstants = false;
    const PortableGraphicsRecipe* graphics = nullptr;
};

class PortableInputBound {
public:
    void StoreStageOutput(const PipelineInputId& id, const ShaderRecompiler::PipelineIdentity& output) {
        if (!output.Empty()) stageOutputs.emplace(id, output);
    }

    void CountModule(PipelineInputKind kind, const ShaderRecompiler::PipelineIdentity& output, bool pushConstants) {
        if (!output.Empty()) ++modules[{kind, output, pushConstants}];
    }

    void CountPipeline(const PortableGraphicsRecipe& recipe) {
        if (const auto id = pipelineId(recipe)) ++pipelines[*id];
    }

    [[nodiscard]] std::uint64_t Modules(PipelineInputKind kind, const ShaderRecompiler::PipelineIdentity& output, bool pushConstants) const {
        const auto found = modules.find({kind, output, pushConstants});
        return found == modules.end() ? 0u : found->second;
    }

    [[nodiscard]] std::uint64_t Pipelines(const PortableGraphicsRecipe& recipe) const {
        const auto id = pipelineId(recipe);
        const auto found = id ? pipelines.find(*id) : pipelines.end();
        return found == pipelines.end() ? 0u : found->second;
    }

private:
    std::optional<PipelineInputId> pipelineId(const PortableGraphicsRecipe& recipe) const {
        Bytes bytes;
        for (const auto& stage : recipe.stages) {
            const auto output = stageOutputs.find(stage.stageInputId);
            if (output == stageOutputs.end()) return std::nullopt;
            bytes.Raw(static_cast<std::uint32_t>(stage.stage)).Identity(output->second).Raw(stage.pushConstantOffset);
        }
        bytes.Span(recipe.recipeBytes);
        return hashId(bytes.out, 0x5049504200000001ull);
    }

    std::map<std::tuple<PipelineInputKind, ShaderRecompiler::PipelineIdentity, bool>, std::uint64_t> modules;
    std::map<PipelineInputId, ShaderRecompiler::PipelineIdentity> stageOutputs;
    std::map<PipelineInputId, std::uint64_t> pipelines;
};

std::filesystem::path nativeStorePath(const std::filesystem::path& path) {
#ifdef _WIN32
    std::error_code error;
    auto native = ShaderRecompiler::NativeCachePath_nid_no_patch(path, error);
    if (error) throw std::runtime_error(error.message());
    return native;
#else
    return path;
#endif
}

void copyStore(const std::filesystem::path& native, const Scan& scan, std::ofstream& out) {
    std::ifstream previous(native, std::ios::binary);
    if (!previous) throw std::runtime_error("cannot read previous pipeline inputs");
    if (scan.format == PipelineInputsFormat) {
        out << previous.rdbuf();
        if (previous.bad() || static_cast<std::uint64_t>(out.tellp()) != scan.size) throw std::runtime_error("cannot copy previous pipeline inputs");
        return;
    }
    FileHeader header{};
    previous.read(reinterpret_cast<char*>(&header), sizeof(header));
    if (previous.gcount() != sizeof(header)) throw std::runtime_error("cannot copy previous pipeline inputs");
    header.format = PipelineInputsFormat;
    out.write(reinterpret_cast<const char*>(&header), sizeof(header));
    const auto copied = scanFile(native, 0, [&](const ScannedRecord& record) {
        const auto framed = frameRecord(record.header.kind, record.header.version, record.payload);
        out.write(reinterpret_cast<const char*>(framed.data()), static_cast<std::streamsize>(framed.size()));
    });
    if (copied.validBytes != scan.size) throw std::runtime_error("cannot copy previous pipeline inputs");
}

void rewriteStore(const std::filesystem::path& native, const Scan& scan, std::span<const std::span<const std::byte>> additions) {
    auto temporary = native;
    temporary += ".tmp";
    try {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out.exceptions(std::ios::badbit | std::ios::failbit);
        if (scan.present) copyStore(native, scan, out);
        for (const auto bytes : additions) out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        out.close();
        std::filesystem::rename(temporary, native);
    } catch (...) {
        std::error_code error;
        std::filesystem::remove(temporary, error);
        throw;
    }
}

void requireIntactStore(const Scan& scan) {
    if (scan.present && (!scan.headerValid || scan.validBytes != scan.size)) throw std::runtime_error("cannot extend a damaged pipeline inputs file");
}

std::size_t appendPortableBatch(const std::filesystem::path& path, std::span<const PendingPortableRecord> records, std::size_t* refused) {
    if (refused) *refused = 0;
    if (records.empty()) return 0;
    std::set<std::pair<PipelineInputKind, PipelineInputId>> wanted;
    for (const auto& record : records) wanted.emplace(record.kind, record.id);

    const auto native = nativeStorePath(path);
    const CacheFileLock lock(PipelineInputsLockPath(path));
    if (!lock.Held()) throw std::runtime_error("cannot lock portable pipeline inputs");
    std::set<std::pair<PipelineInputKind, PipelineInputId>> existing;
    PortableInputBound bound;
    std::vector<PortableGraphicsRecipe> storedGraphics;
    std::uint64_t storedRecords = 0;
    const auto scan = scanFile(native, 0, [&](const ScannedRecord& record) {
        ++storedRecords;
        if (!recordProblem(record.header).empty()) return;
        const auto kind = static_cast<PipelineInputKind>(record.header.kind);
        if (kind != PipelineInputKind::PortableCompute &&
            kind != PipelineInputKind::PortableStage &&
            kind != PipelineInputKind::PortableGraphics) return;
        Fields fields;
        PipelineInputId id{};
        if (!parseFields(record.payload, kind, fields).empty() ||
            !readId(at(fields, PipelineInputField::Id), id)) return;
        const std::pair key{kind, id};
        ShaderRecompiler::PipelineIdentity output;
        const auto named = fields.find(static_cast<std::uint32_t>(PipelineInputField::Output));
        const bool hasOutput = named != fields.end() && readIdentity(named->second, output) && !output.Empty();
        const bool bounded = hasOutput || kind == PipelineInputKind::PortableGraphics;
        if ((!wanted.contains(key) && !bounded) || existing.contains(key) || !readablePortableRecord(kind, fields, id)) return;
        existing.insert(key);
        if (kind == PipelineInputKind::PortableGraphics) {
            auto& recipe = storedGraphics.emplace_back();
            if (!decodePortableGraphics(id, fields, recipe).empty()) storedGraphics.pop_back();
        } else if (hasOutput) {
            std::uint8_t pushConstants = 0;
            if (kind == PipelineInputKind::PortableCompute) static_cast<void>(readRaw(at(fields, PipelineInputField::PushConstants), pushConstants));
            else bound.StoreStageOutput(id, output);
            bound.CountModule(kind, output, pushConstants != 0);
        }
    });
    requireIntactStore(scan);

    for (const auto& recipe : storedGraphics) bound.CountPipeline(recipe);
    for (const auto& record : records) {
        if (record.kind == PipelineInputKind::PortableStage) bound.StoreStageOutput(record.id, record.output);
    }
    const auto perPipeline = PipelineInputsPerPipeline();
    std::set<PipelineInputId> requiredStages;
    std::set<std::pair<PipelineInputKind, PipelineInputId>> admitted;
    bool newPipeline = false;
    const auto refuse = [&] { if (refused) ++*refused; };
    for (const auto& record : records) {
        if (!record.graphics || existing.contains({record.kind, record.id}) || admitted.contains({record.kind, record.id})) continue;
        const auto count = bound.Pipelines(*record.graphics);
        if (count >= perPipeline) {
            refuse();
            continue;
        }
        newPipeline |= count == 0;
        bound.CountPipeline(*record.graphics);
        admitted.emplace(record.kind, record.id);
        for (const auto& stage : record.graphics->stages) requiredStages.insert(stage.stageInputId);
    }
    for (const auto& record : records) {
        if (record.graphics || existing.contains({record.kind, record.id}) || admitted.contains({record.kind, record.id})) continue;
        const auto count = bound.Modules(record.kind, record.output, record.pushConstants);
        const bool required = record.kind == PipelineInputKind::PortableStage && requiredStages.contains(record.id);
        if (count >= perPipeline && !required) {
            refuse();
            continue;
        }
        newPipeline |= count == 0;
        bound.CountModule(record.kind, record.output, record.pushConstants);
        admitted.emplace(record.kind, record.id);
    }

    const auto header = scan.present ? std::vector<std::byte>{} : EncodePipelineInputsHeader(NewPipelineInputStoreGeneration());
    std::vector<std::span<const std::byte>> additions{header};
    for (const auto& record : records) {
        if (admitted.erase({record.kind, record.id}) != 0) additions.push_back(record.encoded);
    }
    const auto added = additions.size() - 1;
    if (added == 0) return 0;
    auto bytes = scan.size;
    if (scan.present) bytes += storedRecords * (sizeof(RecordHeader) - recordHeaderBytes(scan.format));
    for (const auto addition : additions) bytes += addition.size();
    const auto maxBytes = PipelineInputsMaxBytes();
    if (bytes > (newPipeline ? maxBytes : maxBytes - maxBytes / 4u)) throw std::runtime_error("the pipeline input store reached its size limit");
    rewriteStore(native, scan, additions);
    return added;
}

}

bool SkipsOnlyPortableInputs(const PipelineInputsContents& contents, std::string_view reason) {
    return !contents.recordErrors && reason.starts_with(HoldLimitReason);
}

std::uint64_t PipelineInputsMaxBytes() {
    return std::min(PipelineSwitch("APS5_PIPELINE_INPUTS_MAX_MIB", 1024u), std::numeric_limits<std::uint64_t>::max() >> 20u) << 20u;
}

std::uint64_t PipelineInputsPerPipeline() {
    return std::max(PipelineSwitch("APS5_PIPELINE_INPUTS_PER_MODULE", 2u), std::uint64_t{1});
}

std::filesystem::path PipelineInputsLockPath(const std::filesystem::path& path) {
    auto lockPath = nativeStorePath(path);
    lockPath += ".lock";
    return lockPath;
}

bool UpgradeLockedPipelineInputs(const std::filesystem::path& path) {
    const auto native = nativeStorePath(path);
    const auto scan = scanFile(native, 0, [](const ScannedRecord&) {});
    requireIntactStore(scan);
    if (!scan.present || scan.format == PipelineInputsFormat) return false;
    rewriteStore(native, scan, {});
    return true;
}

bool UpgradePipelineInputs(const std::filesystem::path& path) {
    const CacheFileLock lock(PipelineInputsLockPath(path));
    if (!lock.Held()) throw std::runtime_error("could not lock the pipeline input store");
    return UpgradeLockedPipelineInputs(path);
}

PipelineShaderSha256 ShaderCodeSha256(std::span<const std::uint32_t> code) {
    static_assert(std::endian::native == std::endian::little);
    const auto bytes = std::as_bytes(code);
    PipelineShaderSha256 sha{};
    if (mbedtls_sha256(reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size(), sha.data(), 0) != 0) {
        throw std::runtime_error("could not hash shader words");
    }
    return sha;
}

ShaderRecompiler::DeserializedRequest DecodePipelineInputForTarget(
        const PipelineInputRequest& input, const ShaderRecompiler::SpirvTarget& target) {
    if (PipelineRequestInputId(input) != input.id) throw std::runtime_error("pipeline input ID mismatch");
    auto decoded = ShaderRecompiler::RequestSerializer{}.Deserialize(input.request);
    if (decoded.request.shader.stage != input.stage) throw std::runtime_error("pipeline input stage mismatch");
    applyLocalTarget(decoded.request, target);
    return decoded;
}

PortableComputeInput MakePortableComputeInput(const ShaderRecompiler::RecompileRequest& request,
        const ShaderRecompiler::ShaderBinary& registered, const PipelineShaderSha256& guestAbi, bool pushConstants, bool gcnGuest,
        ShaderRecompiler::PipelineIdentity output) {
    using ShaderRecompiler::ShaderStage;
    if (registered.stage != ShaderStage::Compute || request.shader.stage != registered.stage || request.graphics ||
        !request.context.compute || request.context.vertex || request.context.pixel ||
        !request.context.splitState.empty() || !request.context.linkedCallFallbacks.empty() ||
        (request.context.waveSize != 32 && request.context.waveSize != 64) ||
        request.shader.codeAddress < registered.codeAddress) throw std::runtime_error("unsupported portable compute request");
    const auto offset = request.shader.codeAddress - registered.codeAddress;
    if (offset >= registered.code.size_bytes() || offset % sizeof(std::uint32_t) != 0 ||
        offset > std::numeric_limits<std::uint32_t>::max() || request.shader.code.data() != registered.code.data() + offset / 4 ||
        request.shader.code.size_bytes() != registered.code.size_bytes() - offset ||
        request.shader.headerAddress != registered.headerAddress || request.shader.header.data() != registered.header.data() ||
        request.shader.header.size() != registered.header.size()) throw std::runtime_error("request does not match the registered shader");
    checkMemory(request.context.memory, registered, "portable compute memory overlaps the shader");
    auto stripped = request;
    stripped.shader = {registered.stage, 0, {}, 0, {}};
    applyLocalTarget(stripped, {});
    stripped.useCache = true;
    PortableComputeInput input;
    input.shaderSha256 = ShaderCodeSha256(registered.code);
    input.guestAbi = guestAbi;
    input.entryOffset = static_cast<std::uint32_t>(offset);
    input.pushConstants = pushConstants;
    input.gcnGuest = gcnGuest;
    input.request = ShaderRecompiler::RequestSerializer{}.Serialize(stripped);
    input.id = portableId(input);
    input.output = output;
    return input;
}

PortableResolveResult ResolvePortableComputeInput(const PortableComputeInput& input,
        const PortableLocalShader* local, const ShaderRecompiler::SpirvTarget& target, bool gcnGuest) {
    if (local == nullptr) return {PortableResolveStatus::MissingShader, std::nullopt};
    if (input.stage != ShaderRecompiler::ShaderStage::Compute) return {PortableResolveStatus::InvalidRecord, std::nullopt};
    if (input.gcnGuest != gcnGuest) return {PortableResolveStatus::IsaMismatch, std::nullopt};
    Binary resolvedBinary;
    if (!makeShaderSlice(*local, {PortableShaderSource::Registered, input.shaderSha256, input.entryOffset, 0, input.guestAbi}, input.stage, resolvedBinary)) {
        return {PortableResolveStatus::ShaderMismatch, std::nullopt};
    }
    if (input.guestAbi != local->guestAbi) return {PortableResolveStatus::AbiMismatch, std::nullopt};

    ShaderRecompiler::DeserializedRequest decoded;
    try {
        decoded = ShaderRecompiler::RequestSerializer{}.Deserialize(input.request);
    } catch (const std::exception&) {
        return {PortableResolveStatus::InvalidRecord, std::nullopt};
    }
    auto& request = decoded.request;
    if (request.shader.stage != input.stage || !emptyBinary(request.shader) || request.graphics || !request.context.compute ||
        request.context.pixel || request.context.vertex || !request.context.splitState.empty() ||
        !request.context.linkedCallFallbacks.empty() || (request.context.waveSize != 32 && request.context.waveSize != 64) ||
        memoryOverlaps(request.context.memory, local->binary) || portableId(input) != input.id) {
        return {PortableResolveStatus::InvalidRecord, std::nullopt};
    }
    request.shader = resolvedBinary;
    applyLocalTarget(request, target);
    request.useCache = true;
    return {PortableResolveStatus::Resolved, std::move(decoded)};
}

std::vector<std::byte> EncodePortableComputeInput(const PortableComputeInput& input) {
    using enum PipelineInputField;
    std::vector<std::pair<std::uint32_t, std::vector<std::byte>>> fields{
        {static_cast<std::uint32_t>(Id), idBytes(input.id)},
        {static_cast<std::uint32_t>(Stage), rawBytes(static_cast<std::uint32_t>(input.stage))},
        {static_cast<std::uint32_t>(ShaderSha256), rawBytes(input.shaderSha256)},
        {static_cast<std::uint32_t>(GuestAbi), rawBytes(input.guestAbi)},
        {static_cast<std::uint32_t>(EntryOffset), rawBytes(input.entryOffset)},
        {static_cast<std::uint32_t>(PushConstants), rawBytes(std::uint8_t{input.pushConstants})},
        {static_cast<std::uint32_t>(GuestIsa), rawBytes(std::uint8_t{input.gcnGuest})},
        {static_cast<std::uint32_t>(Request), compressRequest(input.request)},
    };
    if (!input.output.Empty()) fields.emplace_back(static_cast<std::uint32_t>(Output), identityBytes(input.output));
    return EncodePipelineInputRecord(PipelineInputKind::PortableCompute, PipelineInputsRecordVersion, fields);
}

bool AppendPortableComputeInput(const std::filesystem::path& path, const PortableComputeInput& input) {
    return AppendPortableInputs(path, std::span{&input, 1}) == 1;
}

PortableStageInput MakePortableStageInput(const ShaderRecompiler::RecompileRequest& request,
        const PortableLocalShader& primary, std::span<const PortableLocalShader> linked, bool gcnGuest,
        ShaderRecompiler::PipelineIdentity output) {
    if (!supportedStageRequest(request) || linked.size() != request.graphics->linkedPrograms.size() ||
        !validSource(primary.source, primary.digest) || !validAbi(primary.source, primary.guestAbi)) {
        throw std::runtime_error("unsupported portable stage request");
    }
    PortableStageInput input;
    input.stage = request.shader.stage;
    input.shaderSource = primary.source;
    input.shaderSha256 = primary.digest;
    input.guestAbi = primary.guestAbi;
    input.entryOffset = entryOffset(request.shader, primary.binary);
    if (request.shader.code.size_bytes() != primary.binary.code.size_bytes() - input.entryOffset) {
        throw std::runtime_error("portable stage primary shader is not a registered suffix");
    }
    input.gcnGuest = gcnGuest;
    input.fixedPushSlots = request.target.fixedPushSlots;
    checkMemory(request.context.memory, primary.binary, "portable stage memory overlaps a shader");
    auto stripped = request;
    stripped.shader = {input.stage, 0, {}, 0, {}};
    std::vector<ShaderRecompiler::LinkedProgram> programs(request.graphics->linkedPrograms.begin(), request.graphics->linkedPrograms.end());
    for (std::size_t i = 0; i < linked.size(); ++i) {
        const auto& local = linked[i];
        auto& binary = programs[i].binary;
        if (!validSource(local.source, local.digest) || !validAbi(local.source, local.guestAbi) ||
            binary.code.size() > UINT32_MAX) throw std::runtime_error("invalid portable linked shader");
        checkMemory(request.context.memory, local.binary, "portable stage memory overlaps a shader");
        input.linkedShaders.push_back({local.source, local.digest, entryOffset(binary, local.binary),
            static_cast<std::uint32_t>(binary.code.size()),
            local.source == PortableShaderSource::Registered ? local.guestAbi : PipelineShaderSha256{}});
        binary = {binary.stage, 0, {}, 0, {}};
    }
    stripped.graphics->draw.indexAddress = 0;
    stripped.graphics->linkedPrograms = programs;
    applyLocalTarget(stripped, {});
    stripped.useCache = true;
    input.request = ShaderRecompiler::RequestSerializer{}.Serialize(stripped);
    input.id = portableId(input);
    input.output = output;
    return input;
}

PortableResolveResult ResolvePortableStageInput(const PortableStageInput& input,
        const PortableLocalShader* primary, std::span<const PortableLocalShader* const> linked,
        const ShaderRecompiler::SpirvTarget& target, bool gcnGuest) {
    if (!validSource(input.shaderSource, input.shaderSha256) || !validAbi(input.shaderSource, input.guestAbi) ||
        !graphicsStage(input.stage) ||
        std::ranges::any_of(input.linkedShaders, [](const auto& ref) { return !validLinkedRef(ref); })) {
        return {PortableResolveStatus::InvalidRecord, std::nullopt};
    }
    if (primary == nullptr || linked.size() != input.linkedShaders.size() ||
        std::ranges::any_of(linked, [](const auto* shader) { return shader == nullptr; })) {
        return {PortableResolveStatus::MissingShader, std::nullopt};
    }
    if (input.gcnGuest != gcnGuest) return {PortableResolveStatus::IsaMismatch, std::nullopt};
    if (input.fixedPushSlots != target.fixedPushSlots) return {PortableResolveStatus::TargetMismatch, std::nullopt};

    Binary primaryBinary;
    if (!makeShaderSlice(*primary, {input.shaderSource, input.shaderSha256, input.entryOffset, 0, input.guestAbi}, input.stage, primaryBinary)) {
        return {PortableResolveStatus::ShaderMismatch, std::nullopt};
    }
    if (input.shaderSource == PortableShaderSource::Registered && input.guestAbi != primary->guestAbi) {
        return {PortableResolveStatus::AbiMismatch, std::nullopt};
    }

    ShaderRecompiler::DeserializedRequest decoded;
    try {
        decoded = ShaderRecompiler::RequestSerializer{}.Deserialize(input.request);
    } catch (const std::exception&) {
        return {PortableResolveStatus::InvalidRecord, std::nullopt};
    }
    auto& request = decoded.request;
    if (!supportedStageRequest(request) || request.shader.stage != input.stage || !emptyBinary(request.shader) ||
        request.graphics->draw.indexAddress != 0 ||
        !decoded.graphicsStorage || decoded.graphicsStorage->linkedPrograms.size() != linked.size() ||
        memoryOverlaps(request.context.memory, primary->binary)) {
        return {PortableResolveStatus::InvalidRecord, std::nullopt};
    }
    request.shader = primaryBinary;
    for (std::size_t i = 0; i < linked.size(); ++i) {
        const auto& ref = input.linkedShaders[i];
        auto& binary = decoded.graphicsStorage->linkedPrograms[i].binary;
        if (!emptyBinary(binary) || memoryOverlaps(request.context.memory, linked[i]->binary)) {
            return {PortableResolveStatus::InvalidRecord, std::nullopt};
        }
        if (!makeShaderSlice(*linked[i], ref, binary.stage, binary)) {
            return {PortableResolveStatus::ShaderMismatch, std::nullopt};
        }
        if (ref.shaderSource == PortableShaderSource::Registered && ref.guestAbi != linked[i]->guestAbi) {
            return {PortableResolveStatus::AbiMismatch, std::nullopt};
        }
    }
    if (portableId(input) != input.id) return {PortableResolveStatus::InvalidRecord, std::nullopt};
    applyLocalTarget(request, target);
    request.useCache = true;
    return {PortableResolveStatus::Resolved, std::move(decoded)};
}

std::vector<std::byte> EncodePortableStageInput(const PortableStageInput& input) {
    using enum PipelineInputField;
    std::vector<std::pair<std::uint32_t, std::vector<std::byte>>> fields{
        {static_cast<std::uint32_t>(Id), idBytes(input.id)},
        {static_cast<std::uint32_t>(Stage), rawBytes(static_cast<std::uint32_t>(input.stage))},
        {static_cast<std::uint32_t>(ShaderSource), rawBytes(input.shaderSource)},
        {static_cast<std::uint32_t>(ShaderSha256), rawBytes(input.shaderSha256)},
        {static_cast<std::uint32_t>(GuestAbi), rawBytes(input.guestAbi)},
        {static_cast<std::uint32_t>(EntryOffset), rawBytes(input.entryOffset)},
        {static_cast<std::uint32_t>(GuestIsa), rawBytes(std::uint8_t{input.gcnGuest})},
        {static_cast<std::uint32_t>(FixedPushSlots), rawBytes(std::uint8_t{input.fixedPushSlots})},
        {static_cast<std::uint32_t>(LinkedShaders), encodeLinked(input.linkedShaders)},
        {static_cast<std::uint32_t>(Request), compressRequest(input.request)},
    };
    if (!input.output.Empty()) fields.emplace_back(static_cast<std::uint32_t>(Output), identityBytes(input.output));
    return EncodePipelineInputRecord(PipelineInputKind::PortableStage, PipelineInputsRecordVersion, fields);
}

bool AppendPortableStageInput(const std::filesystem::path& path, const PortableStageInput& input) {
    return AppendPortableInputs(path, {}, std::span{&input, 1}) == 1;
}

PortableGraphicsRecipe MakePortableGraphicsRecipe(GraphicsPipelineRecipe recipe, std::span<const PortableGraphicsStageRef> stages) {
    if (!validGraphicsRecipe(recipe, stages)) throw std::runtime_error("unsupported portable graphics recipe");
    recipe.state = CanonicalPipelineState(recipe.state);
    recipe.mainLayoutKey.clear();
    recipe.fragmentLayoutKey.clear();
    recipe.splitSets = false;
    for (auto& stage : recipe.stages) stage.identity = {};
    PortableGraphicsRecipe input{{}, {stages.begin(), stages.end()}, EncodeGraphicsPipelineRecipe(recipe)};
    input.id = portableId(input);
    if (!ResolvePortableGraphicsRecipe(input).has_value()) throw std::runtime_error("unsupported portable graphics recipe");
    return input;
}

std::optional<GraphicsPipelineRecipe> ResolvePortableGraphicsRecipe(const PortableGraphicsRecipe& input) {
    if (portableId(input) != input.id) return std::nullopt;
    GraphicsPipelineRecipe recipe{};
    if (!DecodeGraphicsPipelineRecipe(input.recipeBytes, recipe) || !validGraphicsRecipe(recipe, input.stages) ||
        !recipe.mainLayoutKey.empty() || !recipe.fragmentLayoutKey.empty() || recipe.splitSets ||
        std::ranges::any_of(recipe.stages, [](const auto& stage) { return !stage.identity.Empty(); })) {
        return std::nullopt;
    }
    return recipe;
}

PipelineInputId PortableComputeInputId(const PortableComputeInput& input) {
    return portableId(input);
}

PipelineInputId PortableStageInputId(const PortableStageInput& input) {
    return portableId(input);
}

PipelineInputId PortableGraphicsRecipeId(const PortableGraphicsRecipe& input) {
    return portableId(input);
}

std::vector<std::byte> EncodePortableGraphicsRecipe(const PortableGraphicsRecipe& input) {
    using enum PipelineInputField;
    const std::vector<std::pair<std::uint32_t, std::vector<std::byte>>> fields{
        {static_cast<std::uint32_t>(Id), idBytes(input.id)},
        {static_cast<std::uint32_t>(GraphicsStages), encodeStages(input.stages)},
        {static_cast<std::uint32_t>(GraphicsRecipe), input.recipeBytes},
    };
    return EncodePipelineInputRecord(PipelineInputKind::PortableGraphics, PipelineInputsRecordVersion, fields);
}

bool AppendPortableGraphicsRecipe(const std::filesystem::path& path, const PortableGraphicsRecipe& input) {
    return AppendPortableInputs(path, {}, {}, std::span{&input, 1}) == 1;
}

std::size_t AppendPortableInputs(const std::filesystem::path& path,
        std::span<const PortableComputeInput> compute,
        std::span<const PortableStageInput> stages,
        std::span<const PortableGraphicsRecipe> graphics, std::size_t* refused) {
    std::vector<PendingPortableRecord> records;
    records.reserve(compute.size() + stages.size() + graphics.size());
    for (const auto& input : compute) {
        if (input.id != portableId(input)) throw std::runtime_error("portable compute input ID mismatch");
        records.push_back({PipelineInputKind::PortableCompute, input.id, EncodePortableComputeInput(input), input.output, input.pushConstants});
    }
    for (const auto& input : stages) {
        if (input.id != portableId(input)) throw std::runtime_error("portable stage input ID mismatch");
        records.push_back({PipelineInputKind::PortableStage, input.id, EncodePortableStageInput(input), input.output});
    }
    for (const auto& input : graphics) {
        if (input.id != portableId(input)) throw std::runtime_error("portable graphics input ID mismatch");
        records.push_back({PipelineInputKind::PortableGraphics, input.id, EncodePortableGraphicsRecipe(input), {}, false, &input});
    }
    return appendPortableBatch(path, records, refused);
}

PortableCarryResult CarryPortableInputs(const std::filesystem::path& source, const std::filesystem::path& target) {
    const auto native = nativeStorePath(target);
    const CacheFileLock lock(PipelineInputsLockPath(target));
    if (!lock.Held()) throw std::runtime_error("cannot lock portable pipeline inputs");
    const auto visitPortable = [](const ScannedRecord& record, const auto& visit) {
        if (!recordProblem(record.header).empty()) return;
        const auto kind = static_cast<PipelineInputKind>(record.header.kind);
        Fields fields;
        PipelineInputId id{};
        if (parseFields(record.payload, kind, fields).empty() && readId(at(fields, PipelineInputField::Id), id) &&
            readablePortableRecord(kind, fields, id)) visit(kind, id, fields);
    };
    PortableCarryResult result;
    std::set<std::pair<PipelineInputKind, PipelineInputId>> stored;
    std::uint64_t storedRecords = 0;
    const auto scan = scanFile(native, 0, [&](const ScannedRecord& record) {
        ++storedRecords;
        visitPortable(record, [&](PipelineInputKind kind, const PipelineInputId& id, const Fields&) { stored.emplace(kind, id); });
    });
    if (scan.checksumMismatch || scan.oversizedRecord || (scan.present && !scan.headerValid && !scan.repairableHeader)) {
        throw std::runtime_error("cannot extend a damaged pipeline inputs file");
    }
    const auto valid = scan.headerValid ? scan.validBytes : 0u;
    const auto start = scan.headerValid ? valid + storedRecords * (sizeof(RecordHeader) - recordHeaderBytes(scan.format)) : 0u;
    const auto limit = PipelineInputsMaxBytes();
    auto bytes = start;
    std::ofstream out;
    bool changed = false;
    const auto write = [&](std::span<const std::byte> record) {
        out.write(reinterpret_cast<const char*>(record.data()), static_cast<std::streamsize>(record.size()));
        bytes += record.size();
    };
    try {
        scanFile(source, 0, [&](const ScannedRecord& record) {
            visitPortable(record, [&](PipelineInputKind kind, const PipelineInputId& id, const Fields& fields) {
                if (!stored.emplace(kind, id).second) {
                    ++result.alreadyStored;
                    return;
                }
                std::vector<std::pair<std::uint32_t, std::vector<std::byte>>> kept;
                for (const auto& [tag, value] : fields) {
                    if (tag != static_cast<std::uint32_t>(PipelineInputField::Output)) kept.emplace_back(tag, std::vector<std::byte>(value.begin(), value.end()));
                }
                const auto encoded = EncodePipelineInputRecord(kind, record.header.version, kept);
                const auto header = bytes == 0 ? EncodePipelineInputsHeader(NewPipelineInputStoreGeneration()) : std::vector<std::byte>{};
                if (bytes > limit || header.size() + encoded.size() > limit - bytes) {
                    ++result.lost;
                    return;
                }
                if (!changed) {
                    if (scan.present && scan.size != valid) std::filesystem::resize_file(native, valid);
                    if (scan.headerValid) UpgradeLockedPipelineInputs(target);
                    changed = true;
                    out.open(native, std::ios::binary | std::ios::app);
                    if (!out) throw std::runtime_error("could not open the target pipeline input store");
                    out.exceptions(std::ios::badbit | std::ios::failbit);
                }
                write(header);
                write(encoded);
                ++result.carried;
            });
        });
        if (changed) out.close();
    } catch (...) {
        if (changed) {
            std::error_code error;
            out.exceptions(std::ios::goodbit);
            out.close();
            if (scan.present) std::filesystem::resize_file(native, start, error);
            else std::filesystem::remove(native, error);
        }
        throw;
    }
    return result;
}

std::optional<std::uint64_t> ReadPipelineInputsGeneration(const std::filesystem::path& path) {
#ifdef _WIN32
    std::error_code error;
    const auto native = ShaderRecompiler::NativeCachePath_nid_no_patch(path, error);
    if (error) return std::nullopt;
#else
    const auto& native = path;
#endif
    std::ifstream in(native, std::ios::binary);
    FileHeader header{};
    in.read(reinterpret_cast<char*>(&header), sizeof(header));
    if (in.gcount() != sizeof(header) || header.magic != PipelineInputsMagic || !readableFormat(header.format)) return std::nullopt;
    return header.generation;
}

std::uint64_t NewPipelineInputStoreGeneration() {
    std::random_device random;
    const auto clock = static_cast<std::uint64_t>(std::chrono::high_resolution_clock::now().time_since_epoch().count());
    const auto value = ((static_cast<std::uint64_t>(random()) << 32u) | random()) ^ clock;
    return value == 0 ? 1u : value;
}

bool MarkPipelineInputsIncomplete(const std::filesystem::path& path, std::size_t pendingJobs,
                                  std::span<const std::uint64_t> lostGenerations, bool unresolvedGeneration) {
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path());
    auto lockPath = path;
    lockPath += ".incomplete.lock";
    const CacheFileLock lock(lockPath);
    if (!lock.Held()) return false;
    const auto previous = readIncompleteMark(path);
    const bool unknownPreviousGeneration = previous.present && (!previous.readable || previous.generations.empty());
    std::set<std::uint64_t> generations(previous.generations.begin(), previous.generations.end());
    generations.insert(lostGenerations.begin(), lostGenerations.end());
    auto text = std::to_string(pendingJobs) + " input writes failed or remained pending at shutdown\n";
    if (unresolvedGeneration || lostGenerations.empty() || previous.unknownGeneration || unknownPreviousGeneration) text += "unknown generation\n";
    for (const auto generation : generations) {
        std::array<char, 16> digits{};
        const auto converted = std::to_chars(digits.data(), digits.data() + digits.size(), generation, 16);
        text += "generation ";
        text.append(digits.data(), converted.ptr);
        text += '\n';
    }
    return ShaderRecompiler::WriteFileAtomically(incompletePath(path), std::as_bytes(std::span(text)));
}

PipelineInputId PipelineRequestInputId(const PipelineInputRequest& request) {
    return requestIdOver(request.request, request);
}

PipelineInputTarget PipelineInputTargetFields(const ShaderRecompiler::SpirvTarget& target) {
    PipelineInputTarget fields;
    for (const auto& flag : targetFlags) fields.emplace_back(flag.name, target.*flag.member ? 1u : 0u);
    fields.emplace_back(BindlessImagesName, target.bindlessImages ? 1u : 0u);
    for (std::size_t index = 0; index < storageReadFormatNames.size(); ++index) fields.emplace_back(storageReadFormatNames[index], target.storageReadFormats[index]);
    fields.emplace_back(GcnGuestShadersName, ShaderRecompiler::GcnGuestShaders() ? 1u : 0u);
    for (const auto& flag : optionalTargetFlags) {
        if (target.*flag.member) fields.emplace_back(flag.name, 1u);
    }
    return fields;
}

PipelineInputTarget PipelineInputContextFields(const ShaderRecompiler::GuestContext& context) {
    return {{ConvertedSamplesName, context.convertedSamples ? 1u : 0u}, {LayerRowSamplesName, context.layerRowSamples ? 1u : 0u}};
}

std::string ApplyPipelineInputTarget(const PipelineInputTarget& recorded, ShaderRecompiler::SpirvTarget& target, bool& gcnGuestShaders) {
    const auto value = [&](const char* name) -> std::optional<std::uint64_t> {
        const auto found = std::ranges::find_if(recorded, [&](const auto& entry) { return entry.first == name; });
        return found == recorded.end() ? std::nullopt : std::optional(found->second);
    };
    for (const auto& [name, ignored] : recorded) {
        const auto named = [&](const TargetFlag& flag) { return name == flag.name; };
        const bool known = std::ranges::any_of(targetFlags, named) || std::ranges::any_of(optionalTargetFlags, named) || std::ranges::find(storageReadFormatNames, name) != storageReadFormatNames.end() || name == GcnGuestShadersName || name == BindlessImagesName;
        if (!known) return "incompatible: unknown target field " + name;
    }
    if (const auto heap = value(BindlessImagesName); heap && *heap != 0u) return "incompatible: a request needs bindless images";
    for (const auto& flag : targetFlags) {
        const auto recordedValue = value(flag.name);
        if (!recordedValue && !flag.offWhenAbsent) return std::string("incompatible: input missing: target ") + flag.name;
        if (recordedValue.value_or(0u) > 1u) return std::string("unreadable: malformed target ") + flag.name;
        target.*flag.member = recordedValue.value_or(0u) == 1u;
    }
    for (std::size_t index = 0; index < storageReadFormatNames.size(); ++index) {
        const auto recordedValue = value(storageReadFormatNames[index]);
        if (!recordedValue) return std::string("incompatible: input missing: target ") + storageReadFormatNames[index];
        target.storageReadFormats[index] = *recordedValue;
    }
    for (const auto& flag : optionalTargetFlags) {
        const auto recordedValue = value(flag.name).value_or(0u);
        if (recordedValue > 1u) return std::string("unreadable: malformed target ") + flag.name;
        target.*flag.member = recordedValue == 1u;
    }
    const auto gcn = value(GcnGuestShadersName);
    if (!gcn) return std::string("incompatible: input missing: target ") + GcnGuestShadersName;
    if (*gcn > 1u) return std::string("unreadable: malformed target ") + GcnGuestShadersName;
    gcnGuestShaders = *gcn == 1u;
    return {};
}

std::string ApplyPipelineInputContext(const PipelineInputTarget& recorded, ShaderRecompiler::GuestContext& context) {
    for (const auto& [name, ignored] : recorded) {
        if (name != ConvertedSamplesName && name != LayerRowSamplesName) return "incompatible: unknown context field " + name;
    }
    for (const auto& [name, member] : {std::pair{ConvertedSamplesName, &ShaderRecompiler::GuestContext::convertedSamples}, std::pair{LayerRowSamplesName, &ShaderRecompiler::GuestContext::layerRowSamples}}) {
        const auto found = std::ranges::find_if(recorded, [&](const auto& entry) { return entry.first == name; });
        if (found == recorded.end()) return std::string("incompatible: input missing: context ") + name;
        if (found->second > 1u) return std::string("unreadable: malformed context ") + name;
        context.*member = found->second == 1u;
    }
    return {};
}

PipelineInputId ComputePipelineInputId(const PipelineInputId& request) {
    Bytes bytes;
    bytes.Id(request);
    return hashId(bytes.out, 0x5049435000000002ull);
}

void SetPipelineInputsReadLimitForTest(std::size_t bytes) {
    readHoldLimit.store(bytes, std::memory_order_relaxed);
}

std::size_t PipelineInputsReadHoldLimit() {
    return readHoldLimit.load(std::memory_order_relaxed);
}

std::size_t PipelineInputMetadataHeldBytes(const PipelineInputRequest& request) {
    return RecordBookkeepingBytes + heldRequestBytes(request) - request.request.size();
}

std::size_t PipelineInputMetadataHeldBytes(const PipelineInputCompute&) {
    return RecordBookkeepingBytes;
}

std::size_t PipelineInputMetadataHeldBytes(const PipelineInputGraphics& graphics) {
    return RecordBookkeepingBytes + heldGraphicsBytes(graphics);
}

std::size_t PipelineInputMetadataHeldBytes(const PipelineInputGap& gap) {
    return RecordBookkeepingBytes + sizeof(gap) + gap.reason.size();
}

PipelineInputId PipelineInputGapId(PipelineInputGapSubject subject, const ShaderRecompiler::PipelineIdentity& output, std::string_view reason) {
    Bytes bytes;
    bytes.Raw(static_cast<std::uint32_t>(subject)).Identity(output).Text(reason);
    return hashId(bytes.out, 0x5049474100000001ull);
}

ShaderRecompiler::PipelineIdentity PipelineInputRecipeSubject(std::span<const std::byte> journalRecipe) {
    const auto id = hashId(journalRecipe, 0x5049475300000001ull);
    ShaderRecompiler::PipelineIdentity identity;
    identity.low = id[0];
    identity.high = id[1];
    return identity;
}

std::vector<std::byte> EncodePipelineInputsHeader(std::uint64_t generation) {
    Bytes bytes;
    bytes.Raw(FileHeader{PipelineInputsMagic, PipelineInputsFormat, generation});
    return std::move(bytes.out);
}

std::vector<std::byte> EncodePipelineInputRecord(PipelineInputKind kind, std::uint32_t version, std::span<const std::pair<std::uint32_t, std::vector<std::byte>>> fields) {
    std::vector<std::byte> payload;
    for (const auto& [tag, bytes] : fields) {
        const auto encoded = field(static_cast<PipelineInputField>(tag), bytes);
        if (encoded.size() > MaxEncodedRecordBytes - payload.size()) throw std::length_error("the encoded pipeline input record exceeds 128 MiB");
        payload.insert(payload.end(), encoded.begin(), encoded.end());
    }
    return frameRecord(static_cast<std::uint32_t>(kind), version, payload);
}

std::vector<std::byte> EncodePipelineInputRequest(const PipelineInputRequest& request) {
    using enum PipelineInputField;
    Bytes build;
    build.Raw(request.buildSourceVersion).Raw(request.sourceVersion);
    auto compressed = compressRequest(request.request);
    const std::array<std::pair<std::uint32_t, std::vector<std::byte>>, 9> fields{{
        {static_cast<std::uint32_t>(Id), idBytes(request.id)},
        {static_cast<std::uint32_t>(Stage), rawBytes(static_cast<std::uint32_t>(request.stage))},
        {static_cast<std::uint32_t>(Switches), encodeSwitches(request.switches)},
        {static_cast<std::uint32_t>(Target), encodeNamed(request.target)},
        {static_cast<std::uint32_t>(Context), encodeNamed(request.context)},
        {static_cast<std::uint32_t>(ImageViews), encodeImageViews(request.imageViews)},
        {static_cast<std::uint32_t>(Request), std::move(compressed)},
        {static_cast<std::uint32_t>(Output), identityBytes(request.output)},
        {static_cast<std::uint32_t>(Build), std::move(build.out)},
    }};
    return EncodePipelineInputRecord(PipelineInputKind::Request, PipelineInputsRecordVersion, fields);
}

std::vector<std::byte> EncodePipelineInputCompute(const PipelineInputCompute& compute) {
    using enum PipelineInputField;
    const std::array<std::pair<std::uint32_t, std::vector<std::byte>>, 4> fields{{
        {static_cast<std::uint32_t>(Id), idBytes(compute.id)},
        {static_cast<std::uint32_t>(RequestId), idBytes(compute.request)},
        {static_cast<std::uint32_t>(PushConstants), rawBytes(static_cast<std::uint8_t>(compute.pushConstants ? 1u : 0u))},
        {static_cast<std::uint32_t>(Output), identityBytes(compute.output)},
    }};
    return EncodePipelineInputRecord(PipelineInputKind::Compute, PipelineInputsRecordVersion, fields);
}

std::vector<std::byte> EncodePipelineInputRecipeKey(GraphicsPipelineRecipe recipe) {
    auto& state = recipe.state;
    state.depthBiasClamp = state.depth && state.depthBias && state.depthBiasClamp != 0.0f ? 1.0f : 0.0f;
    return EncodeGraphicsPipelineRecipe(recipe);
}

PipelineInputId PipelineInputRecipeId(std::span<const std::byte> recipe) {
    GraphicsPipelineRecipe decoded;
    if (!DecodeGraphicsPipelineRecipe(recipe, decoded)) throw std::invalid_argument("invalid graphics pipeline recipe");
    return hashId(EncodePipelineInputRecipeKey(std::move(decoded)), 0x5049475243ull);
}

PipelineInputId GraphicsPipelineInputId(std::span<const PipelineInputStage> stages, std::span<const std::byte> canonicalRecipe) {
    Bytes bytes;
    bytes.Raw(static_cast<std::uint64_t>(stages.size()));
    for (const auto& stage : stages) {
        bytes.Raw(static_cast<std::uint32_t>(stage.stage)).Raw(static_cast<std::uint32_t>(stage.generator)).Raw(stage.pushConstantOffset).Id(stage.request);
        bytes.Raw(static_cast<std::uint32_t>(stage.parameters.size()));
        for (const auto value : stage.parameters) bytes.Raw(value);
        appendSpecialization(bytes, stage.specialization);
    }
    if (std::ranges::any_of(stages, &PipelineInputStage::Substituted)) {
        for (const auto& stage : stages) bytes.Raw(static_cast<std::uint32_t>(stage.substitution));
    }
    bytes.Raw(PipelineInputsRecipeVersion).Span(canonicalRecipe);
    return hashId(bytes.out, 0x5049475000000002ull);
}

std::vector<std::byte> EncodePipelineInputGraphics(const PipelineInputGraphics& graphics) {
    using enum PipelineInputField;
    const std::array<std::pair<std::uint32_t, std::vector<std::byte>>, 4> fields{{
        {static_cast<std::uint32_t>(Id), idBytes(graphics.id)},
        {static_cast<std::uint32_t>(Stages), encodeStages(graphics.stages)},
        {static_cast<std::uint32_t>(RecipeFormat), rawBytes(graphics.recipeFormat)},
        {static_cast<std::uint32_t>(Recipe), graphics.recipe},
    }};
    return EncodePipelineInputRecord(PipelineInputKind::Graphics, PipelineInputsRecordVersion, fields);
}

std::vector<std::byte> EncodePipelineInputGap(const PipelineInputGap& gap) {
    using enum PipelineInputField;
    Bytes reason;
    reason.Text(gap.reason);
    const std::array<std::pair<std::uint32_t, std::vector<std::byte>>, 4> fields{{
        {static_cast<std::uint32_t>(Id), idBytes(gap.id)},
        {static_cast<std::uint32_t>(Subject), rawBytes(static_cast<std::uint32_t>(gap.subject))},
        {static_cast<std::uint32_t>(Output), identityBytes(gap.output)},
        {static_cast<std::uint32_t>(Reason), std::move(reason.out)},
    }};
    return EncodePipelineInputRecord(PipelineInputKind::Gap, PipelineInputsRecordVersion, fields);
}

PipelineInputsContents ReadPipelineInputs(const std::filesystem::path& path,
    const std::function<void(const PipelineInputRequest&)>& visitRequest,
    const std::function<void(const PipelineInputGraphics&)>& visitGraphics, PipelineInputReadMode mode) {
    const auto mark = readIncompleteMark(path);
    PipelineInputsContents contents;
    std::set<std::tuple<PipelineInputId, ShaderRecompiler::ShaderStage, std::uint64_t, ShaderRecompiler::PipelineIdentity>> seenRequests;
    std::set<std::tuple<PipelineInputId, ShaderRecompiler::PipelineIdentity, bool>> seenCompute;
    std::set<std::pair<PipelineInputId, PipelineInputId>> seenGraphics;
    std::set<PipelineInputId> seenGaps;
    std::set<PipelineInputId> seenPortable;
    std::vector<std::pair<PipelineInputKind, std::size_t>> portableOrder;
    const auto holdLimit = readHoldLimit.load(std::memory_order_relaxed);
    const auto holdLimitReason = std::string(HoldLimitReason) + std::to_string(holdLimit >> 20u) + " MiB a read holds in memory";
    std::size_t heldBytes = 0;
    std::size_t heldPortableBytes = 0;
    const auto skipped = [&](const std::string& reason) { ++contents.skipped[reason]; };
    const auto displacePortable = [&] {
        const auto [kind, bytes] = portableOrder.back();
        portableOrder.pop_back();
        const auto drop = [&](auto& inputs) {
            seenPortable.erase(inputs.back().id);
            inputs.pop_back();
        };
        if (kind == PipelineInputKind::PortableCompute) drop(contents.portableCompute);
        else if (kind == PipelineInputKind::PortableStage) drop(contents.portableStages);
        else drop(contents.portableGraphics);
        heldBytes -= bytes;
        heldPortableBytes -= bytes;
        skipped(holdLimitReason);
    };
    const auto hold = [&](std::size_t bytes) {
        if (bytes > holdLimit - (heldBytes - heldPortableBytes)) return false;
        while (bytes > holdLimit - heldBytes) displacePortable();
        heldBytes += bytes;
        return true;
    };
    const auto retainPortable = [&](PipelineInputKind kind, std::size_t bytes) {
        if (bytes > holdLimit - heldBytes) {
            skipped(holdLimitReason);
            return false;
        }
        portableOrder.emplace_back(kind, bytes);
        heldBytes += bytes;
        heldPortableBytes += bytes;
        return true;
    };
    const auto badRecord = [&](const std::string& reason) {
        contents.recordErrors = true;
        skipped(reason);
    };
    Scan scan;
    try {
        scan = scanFile(path, 0, [&](const ScannedRecord& record) {
            ++contents.records;
            if (!hold(RecordBookkeepingBytes)) return badRecord(holdLimitReason);
            if (const auto problem = recordProblem(record.header); !problem.empty()) return badRecord(problem);
            const auto kind = static_cast<PipelineInputKind>(record.header.kind);
            Fields fields;
            if (const auto problem = parseFields(record.payload, kind, fields); !problem.empty()) return badRecord(problem);
            PipelineInputId id{};
            if (!readId(at(fields, PipelineInputField::Id), id)) return badRecord("unreadable: malformed id");
            if (kind == PipelineInputKind::Request) {
                PipelineInputRequest request;
                request.id = id;
                std::uint32_t stage = 0;
                if (!readRaw(at(fields, PipelineInputField::Stage), stage) || !validShaderStage(stage))
                    return badRecord("unreadable: malformed stage");
                request.stage = static_cast<ShaderRecompiler::ShaderStage>(stage);
                if (!decodeSwitches(at(fields, PipelineInputField::Switches), request.switches)) return badRecord("unreadable: malformed switches");
                if (!decodeNamed(at(fields, PipelineInputField::Target), request.target)) return badRecord("unreadable: malformed target");
                if (!decodeNamed(at(fields, PipelineInputField::Context), request.context)) return badRecord("unreadable: malformed context");
                if (!decodeImageViews(at(fields, PipelineInputField::ImageViews), request.imageViews)) return badRecord("unreadable: malformed image views");
                if (!expandRequest(at(fields, PipelineInputField::Request), request.request)) return badRecord("unreadable: request does not decompress");
                if (!readIdentity(at(fields, PipelineInputField::Output), request.output)) return badRecord("unreadable: malformed output");
                Cursor build(at(fields, PipelineInputField::Build));
                request.buildSourceVersion = build.Raw<std::uint64_t>();
                request.sourceVersion = build.Raw<std::uint64_t>();
                if (!build.Done()) return badRecord("unreadable: malformed build");
                if (PipelineRequestInputId(request) != id) return badRecord("unreadable: input id mismatch");
                if (!seenRequests.emplace(id, request.stage, request.sourceVersion, request.output).second) return skipped("duplicate: record held twice");
                if (visitRequest) return visitRequest(request);
                if (mode == PipelineInputReadMode::Metadata) {
                    request.recordOffset = record.offset;
                    std::string{}.swap(request.request);
                    if (!hold(heldRequestBytes(request))) return badRecord(holdLimitReason);
                    contents.requests.push_back(std::move(request));
                    return;
                }
                if (!hold(heldRequestBytes(request))) return badRecord(holdLimitReason);
                contents.requests.push_back(std::move(request));
            } else if (kind == PipelineInputKind::Compute) {
                PipelineInputCompute compute;
                compute.id = id;
                std::uint8_t pushConstants = 0;
                if (!readId(at(fields, PipelineInputField::RequestId), compute.request)) return badRecord("unreadable: malformed request id");
                if (!readRaw(at(fields, PipelineInputField::PushConstants), pushConstants) || pushConstants > 1u) return badRecord("unreadable: malformed push constants");
                compute.pushConstants = pushConstants == 1u;
                if (!readIdentity(at(fields, PipelineInputField::Output), compute.output)) return badRecord("unreadable: malformed output");
                if (ComputePipelineInputId(compute.request) != id) return badRecord("unreadable: input id mismatch");
                if (!seenCompute.emplace(id, compute.output, compute.pushConstants).second) return skipped("duplicate: record held twice");
                contents.compute.push_back(compute);
            } else if (kind == PipelineInputKind::Graphics) {
                PipelineInputGraphics graphics;
                graphics.id = id;
                if (!decodeStages(at(fields, PipelineInputField::Stages), graphics.stages)) return badRecord("unreadable: malformed graphics stages");
                if (!readRaw(at(fields, PipelineInputField::RecipeFormat), graphics.recipeFormat)) return badRecord("unreadable: malformed graphics recipe format");
                if (graphics.recipeFormat != PipelineInputsRecipeVersion) return skipped("incompatible: graphics recipe format");
                const auto recipe = at(fields, PipelineInputField::Recipe);
                GraphicsPipelineRecipe decoded;
                if (!DecodeGraphicsPipelineRecipe(recipe, decoded)) return badRecord("unreadable: malformed graphics recipe");
                const bool stagesMatch = std::ranges::equal(graphics.stages, decoded.stages,
                    [](const PipelineInputStage& input, const GraphicsPipelineRecipe::Stage& stage) {
                        return input.stage == stage.stage && input.output == stage.identity &&
                               input.pushConstantOffset == stage.pushConstantOffset && input.Generated() == stage.generated;
                    });
                if (!stagesMatch) return badRecord("unreadable: graphics stages differ from recipe");
                for (auto& stage : decoded.stages) stage.identity = {};
                if (GraphicsPipelineInputId(graphics.stages, EncodeGraphicsPipelineRecipe(decoded)) != id)
                    return badRecord("unreadable: graphics input id mismatch");
                if (!seenGraphics.emplace(id, PipelineInputRecipeId(recipe)).second) return skipped("duplicate: record held twice");
                graphics.recipe.assign(recipe.begin(), recipe.end());
                if (visitGraphics) return visitGraphics(graphics);
                if (!hold(heldGraphicsBytes(graphics))) return badRecord(holdLimitReason);
                contents.graphics.push_back(std::move(graphics));
            } else if (kind == PipelineInputKind::Gap) {
                PipelineInputGap gap;
                gap.id = id;
                std::uint32_t subject = 0;
                if (!readRaw(at(fields, PipelineInputField::Subject), subject) ||
                    subject < static_cast<std::uint32_t>(PipelineInputGapSubject::Module) ||
                    subject > static_cast<std::uint32_t>(PipelineInputGapSubject::Store)) return skipped("unreadable: malformed loss subject");
                gap.subject = static_cast<PipelineInputGapSubject>(subject);
                if (!readIdentity(at(fields, PipelineInputField::Output), gap.output)) return skipped("unreadable: malformed loss output");
                const auto reasonBytes = at(fields, PipelineInputField::Reason);
                if (reasonBytes.size() > 4096u) return skipped("unreadable: loss reason exceeds the limit");
                Cursor reason(reasonBytes);
                gap.reason = reason.Text();
                if (!reason.Done() || gap.reason.empty() || PipelineInputGapId(gap.subject, gap.output, gap.reason) != id) {
                    return skipped("unreadable: malformed loss reason");
                }
                if (!seenGaps.insert(id).second) return skipped("duplicate: record held twice");
                if (!hold(sizeof(gap) + gap.reason.size())) return badRecord(holdLimitReason);
                contents.gaps.push_back(std::move(gap));
            } else if (kind == PipelineInputKind::PortableCompute) {
                PortableComputeInput input;
                if (const auto problem = decodePortableCompute(id, fields, input); !problem.empty()) return badRecord(problem);
                if (seenPortable.contains(id)) return skipped("duplicate: record held twice");
                if (mode == PipelineInputReadMode::Metadata) std::string{}.swap(input.request);
                if (retainPortable(kind, sizeof(input) + input.request.size())) {
                    seenPortable.insert(id);
                    contents.portableCompute.push_back(std::move(input));
                }
            } else if (kind == PipelineInputKind::PortableStage) {
                PortableStageInput input;
                if (const auto problem = decodePortableStage(id, fields, input); !problem.empty()) return badRecord(problem);
                if (seenPortable.contains(id)) return skipped("duplicate: record held twice");
                if (mode == PipelineInputReadMode::Metadata) std::string{}.swap(input.request);
                if (retainPortable(kind, sizeof(input) + input.request.size())) {
                    seenPortable.insert(id);
                    contents.portableStages.push_back(std::move(input));
                }
            } else if (kind == PipelineInputKind::PortableGraphics) {
                PortableGraphicsRecipe input;
                if (const auto problem = decodePortableGraphics(id, fields, input); !problem.empty()) return badRecord(problem);
                if (seenPortable.contains(id)) return skipped("duplicate: record held twice");
                if (mode == PipelineInputReadMode::Metadata) std::vector<std::byte>{}.swap(input.recipeBytes);
                if (retainPortable(kind, sizeof(input) + input.recipeBytes.size())) {
                    seenPortable.insert(id);
                    contents.portableGraphics.push_back(std::move(input));
                }
            }
        });
    } catch (const std::exception& error) {
        contents.present = true;
        contents.headerValid = false;
        skipped(std::string("unreadable: ") + error.what());
        return contents;
    }
    contents.present = scan.present;
    contents.headerValid = scan.headerValid;
    contents.repairableHeader = scan.repairableHeader;
    contents.format = scan.format;
    contents.generation = scan.generation;
    contents.validBytes = scan.validBytes;
    contents.bytes = scan.size;
    contents.heldBytes = heldBytes - heldPortableBytes;
    if (scan.oversizedRecord) badRecord("unreadable: the encoded pipeline input record exceeds 128 MiB");
    if (scan.present && !scan.headerValid) skipped(scan.size < sizeof(FileHeader) ? std::string("unreadable: file header missing") : "incompatible: file format " + std::to_string(scan.format) + ", this build reads " + std::to_string(PipelineInputsMinimumFormat) + " to " + std::to_string(PipelineInputsFormat));
    if (scan.checksumMismatch) badRecord("unreadable: record checksum mismatch");
    else if (scan.headerValid && scan.validBytes < scan.size) skipped("unreadable: torn tail");
    if (mark.present && markBinds(mark, scan.headerValid ? std::optional(scan.generation) : std::nullopt)) {
        skipped(markReason(mark));
    }
    return contents;
}

std::string ReadPipelineInputRequestBody(const std::filesystem::path& path, const PipelineInputRequest& request) {
    if (request.recordOffset == 0) return request.request;
    std::optional<std::string> body;
    scanFile(path, request.recordOffset, [&](const ScannedRecord& record) {
        Fields fields;
        PipelineInputId id{};
        std::string decoded;
        if (record.offset != request.recordOffset ||
            record.header.kind != static_cast<std::uint32_t>(PipelineInputKind::Request) ||
            !recordProblem(record.header).empty() ||
            !parseFields(record.payload, PipelineInputKind::Request, fields).empty() ||
            !readId(at(fields, PipelineInputField::Id), id) || id != request.id ||
            !expandRequest(at(fields, PipelineInputField::Request), decoded) ||
            requestIdOver(decoded, request) != request.id) {
            throw std::runtime_error("the recorded pipeline input request no longer matches the scanned store");
        }
        body = std::move(decoded);
    }, true);
    if (!body) throw std::runtime_error("the recorded pipeline input request could not be read");
    return std::move(*body);
}

}
