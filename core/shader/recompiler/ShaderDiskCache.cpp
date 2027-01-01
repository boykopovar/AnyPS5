#include "ShaderDiskCache.hpp"
#include <vector>
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "RdnaDecoder/DiagnosticSink.hpp"
#include "prx/libc/include/HostThread.hpp"
#include "CacheKey.hpp"
#include "PipelineSpecialization.hpp"
#include "ShaderCachePack.hpp"
#include "ShaderCacheDirectory.hpp"
#include "SpirvBackend/src/SpirvInstructionOperands.hpp"
#include "ThreadOwned.hpp"
#include "Optimization/ResourceMaterializer.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#endif
#ifndef _WIN32
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#include "ShaderCacheSourceVersion.hpp"
#include "prx/libc/include/RemoveTree.hpp"
#include <spirv-tools/libspirv.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <deque>
#include <fstream>
#include <functional>
#include <limits>
#include <list>
#include <map>
#include <mutex>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <zstd.h>

namespace ShaderRecompiler {

std::filesystem::path ShaderCacheDirectory() {
    const char* disabled = std::getenv("ANYPS5_NO_SHADER_CACHE");
    if (disabled != nullptr && *disabled != '\0' && std::strcmp(disabled, "0") != 0) return {};
#ifdef _WIN32
    const wchar_t* directory = _wgetenv(L"ANYPS5_SHADER_CACHE_DIR");
    if (directory != nullptr && *directory != L'\0') return std::filesystem::path(directory);
    std::wstring executable(MAX_PATH, L'\0');
    for (;;) {
        const auto length = GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
        if (length == 0) return {};
        if (length < executable.size()) {
            executable.resize(length);
            break;
        }
        executable.resize(executable.size() * 2);
    }
    return std::filesystem::path(executable).parent_path() / "shader_cache";
#else
    const char* directory = std::getenv("ANYPS5_SHADER_CACHE_DIR");
    if (directory != nullptr && *directory != '\0') return std::filesystem::path(directory);
    std::error_code error;
#ifdef __APPLE__
    std::uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    std::vector<char> buffer(size);
    if (_NSGetExecutablePath(buffer.data(), &size) != 0) return {};
    const auto executable = std::filesystem::canonical(buffer.data(), error);
#else
    const auto executable = std::filesystem::read_symlink("/proc/self/exe", error);
#endif
    if (error) return {};
    return executable.parent_path() / "shader_cache";
#endif
}

}

namespace ShaderRecompiler::ShaderDiskCache {

#if defined(__linux__) && defined(__x86_64__) && defined(__GLIBCXX__)
static_assert(sizeof(CompiledShaderArtifact) == 344, "CompiledShaderArtifact changed: update the artifact encoder");
static_assert(sizeof(ShaderInvocation) == 272, "ShaderInvocation changed: update the invocation encoder");
#if defined(__cpp_lib_atomic_shared_ptr)
static_assert(sizeof(RecompileResult) == 688, "RecompileResult changed: update EncodeResult and DecodeResult");
#endif
static_assert(sizeof(DescriptorBinding) == 1184, "DescriptorBinding changed: update the binding encoder");
static_assert(sizeof(VertexAttribute) == 32, "VertexAttribute changed: update the attribute encoder");
static_assert(sizeof(VertexInput) == 16, "VertexInput changed: update the vertex input encoder");
static_assert(sizeof(FragmentParameter) == 16, "FragmentParameter changed: update the parameter encoder");
static_assert(sizeof(CompiledShaderInfo) == 360, "CompiledShaderInfo changed: update the info encoder");
static_assert(sizeof(ShaderInfo) == 232, "ShaderInfo changed: update the info encoder");
static_assert(sizeof(BufferResource) == 64, "BufferResource changed: update the info encoder");
static_assert(sizeof(ImageResource) == 248, "ImageResource changed: update the info encoder");
static_assert(sizeof(SamplerResource) == 24, "SamplerResource changed: update the info encoder");
static_assert(sizeof(SampledResourcePair) == 16, "SampledResourcePair changed: update the info encoder");
static_assert(sizeof(StageInput) == 56, "StageInput changed: update the info encoder");
static_assert(sizeof(StageOutput) == 48, "StageOutput changed: update the info encoder");
static_assert(sizeof(IrBindingLayout) == 88, "IrBindingLayout changed: update the layout encoder");
static_assert(sizeof(IrDescriptorBinding) == 32, "IrDescriptorBinding changed: update the layout encoder");
static_assert(sizeof(BindingAllocationResult) == 192, "BindingAllocationResult changed: update the allocation encoder");
static_assert(sizeof(CompiledBindingLayout) == 96, "CompiledBindingLayout changed: update the allocation encoder");
static_assert(sizeof(BindingLayout) == 16, "BindingLayout changed: update BuildKey");
static_assert(sizeof(IrResourcePlan) == 792, "IrResourcePlan changed: update EncodePlan and DecodePlan");
static_assert(sizeof(IrValue) == 144, "IrValue changed: update the plan value encoder");
static_assert(sizeof(GuestRegister) == 8, "GuestRegister changed: update the plan value encoder");
static_assert(sizeof(MemoryInfo) == 88, "MemoryInfo changed: update the plan encoder");
static_assert(sizeof(DescriptorSource) == 248, "DescriptorSource changed: update the plan encoder");
static_assert(sizeof(TableColumn) == 144, "TableColumn changed: update the plan encoder");
static_assert(sizeof(KeyDomain) == 16, "KeyDomain changed: update the plan encoder");
static_assert(sizeof(ResourceBlock) == 104, "ResourceBlock changed: update the plan encoder");
static_assert(sizeof(SrtRead) == 16, "SrtRead changed: update the plan encoder");
static_assert(sizeof(UniformFill) == 28, "UniformFill changed: update the plan encoder");
static_assert(sizeof(UniformFillPlan) == 64, "UniformFillPlan changed: update the plan encoder");
#endif

namespace {

struct AnyField {
    template<typename TField>
    operator TField() const;
};

template<typename TStruct, std::size_t... Index>
constexpr bool bracedWith(std::index_sequence<Index...>) {
    return requires { TStruct{(static_cast<void>(Index), AnyField{})...}; };
}

template<typename TStruct, std::size_t Count = 0>
constexpr std::size_t fieldCount() {
    if constexpr (bracedWith<TStruct>(std::make_index_sequence<Count + 1>{})) {
        return fieldCount<TStruct, Count + 1>();
    } else {
        return Count;
    }
}

static_assert(fieldCount<ShaderInfo>() == 24, "ShaderInfo changed: update the info encoder");
static_assert(fieldCount<BufferResource>() == 18, "BufferResource changed: update the info encoder");
static_assert(fieldCount<ImageResource>() == 58, "ImageResource changed: update the info encoder");
static_assert(fieldCount<SamplerResource>() == 9, "SamplerResource changed: update the info encoder");
static_assert(fieldCount<SampledResourcePair>() == 5, "SampledResourcePair changed: update the info encoder");
static_assert(fieldCount<StageInput>() == 5, "StageInput changed: update the info encoder");
static_assert(fieldCount<StageOutput>() == 4, "StageOutput changed: update the info encoder");
static_assert(fieldCount<IrResourcePlan>() == 25, "IrResourcePlan changed: update EncodePlan and DecodePlan");
static_assert(fieldCount<GuestRegister>() == 2, "GuestRegister changed: update the plan value encoder");
static_assert(fieldCount<MemoryInfo>() == 36, "MemoryInfo changed: update the plan encoder");
static_assert(fieldCount<DescriptorSource>() == 4, "DescriptorSource changed: update the plan encoder");
static_assert(fieldCount<TableColumn>() == 25, "TableColumn changed: update the plan encoder");
static_assert(fieldCount<KeyDomain>() == 4, "KeyDomain changed: update the plan encoder");
static_assert(fieldCount<ResourceBlock>() == 5, "ResourceBlock changed: update the plan encoder");
static_assert(fieldCount<SrtRead>() == 2, "SrtRead changed: update the plan encoder");
static_assert(fieldCount<UniformFill>() == 5, "UniformFill changed: update the plan encoder");
static_assert(fieldCount<UniformFillPlan>() == 2, "UniformFillPlan changed: update the plan encoder");

constexpr std::uint32_t FileMagic = 0x46535041u;

struct FileHeader {
    std::uint32_t magic;
    std::uint32_t layout;
    std::uint32_t format;
    std::uint32_t reserved;
    std::uint64_t sourceVersion;
    std::uint64_t frontVersion;
    std::uint64_t keyBytes;
    std::uint64_t fixedBytes;
    std::uint64_t payloadBytes;
    std::uint64_t keyHash;
    std::uint64_t fixedHash;
    std::uint64_t payloadHash;
};

enum class SpirvCodec : std::uint32_t {
    Raw,
    Zstd,
};

std::atomic<bool>& zstdEnabled() {
    static std::atomic<bool> enabled{[] {
        const char* disabled = std::getenv("APS5_NO_SHADER_CACHE_ZSTD");
        return disabled == nullptr || *disabled == '\0' || std::strcmp(disabled, "0") == 0;
    }()};
    return enabled;
}

struct ZstdContexts {
    ZstdContexts() : compress(ZSTD_createCCtx()), decompress(ZSTD_createDCtx()) {
        if (compress == nullptr || decompress == nullptr) {
            ZSTD_freeCCtx(compress);
            ZSTD_freeDCtx(decompress);
            throw std::runtime_error("shader disk cache: cannot create a zstd context");
        }
    }
    ~ZstdContexts() {
        ZSTD_freeCCtx(compress);
        ZSTD_freeDCtx(decompress);
    }
    std::byte* CompressBuffer(std::size_t needed) {
        if (needed > compressCapacity) {
            compressBuffer = std::make_unique_for_overwrite<std::byte[]>(needed);
            compressCapacity = needed;
        }
        return compressBuffer.get();
    }
    void TrimCompressBuffer() {
        if (compressCapacity > (8u << 20u)) {
            compressBuffer.reset();
            compressCapacity = 0;
        }
    }
    ZstdContexts(const ZstdContexts&) = delete;
    ZstdContexts& operator=(const ZstdContexts&) = delete;
    ZSTD_CCtx* compress;
    ZSTD_DCtx* decompress;
    std::unique_ptr<std::byte[]> compressBuffer;
    std::size_t compressCapacity = 0;
};

ZstdContexts& zstdContexts() {
    thread_local ZstdContexts* slot = nullptr;
    return ThreadOwned(slot);
}

class MaterializedSpirv {
public:
    void Retain(const std::shared_ptr<const SharedSpirv::Buffer>& words) {
        const auto bytes = static_cast<std::uint64_t>(words->count) * sizeof(std::uint32_t);
        if (bytes > budgetBytes.load(std::memory_order_relaxed)) return;
        std::list<Entry> evicted;
        {
            std::lock_guard lock(mutex);
            if (bytes > budget) return;
            if (const auto found = index.find(words.get()); found != index.end()) {
                if (std::next(found->second) != retained.end()) retained.splice(retained.end(), retained, found->second);
                return;
            }
            const auto it = retained.insert(retained.end(), {words, bytes});
            try {
                index.emplace(words.get(), it);
            } catch (...) {
                retained.erase(it);
                throw;
            }
            held += bytes;
            trim(evicted);
        }
    }

    void SetBudget(std::uint64_t bytes) {
        std::list<Entry> evicted;
        {
            std::lock_guard lock(mutex);
            budget = bytes;
            budgetBytes.store(bytes, std::memory_order_relaxed);
            trim(evicted);
        }
    }

    [[nodiscard]] std::uint64_t Budget() const {
        return budgetBytes.load(std::memory_order_relaxed);
    }

    [[nodiscard]] std::uint64_t Held() {
        std::lock_guard lock(mutex);
        return held;
    }

private:
    struct Entry {
        std::shared_ptr<const SharedSpirv::Buffer> words;
        std::uint64_t bytes;
    };

    void trim(std::list<Entry>& evicted) {
        while (held > budget && !retained.empty()) {
            index.erase(retained.front().words.get());
            held -= retained.front().bytes;
            evicted.splice(evicted.end(), retained, retained.begin());
        }
    }

    std::mutex mutex;
    std::list<Entry> retained;
    std::unordered_map<const SharedSpirv::Buffer*, std::list<Entry>::iterator> index;
    std::uint64_t held = 0;
    std::uint64_t budget = [] {
        const char* value = std::getenv("APS5_SPIRV_MATERIALIZED_MB");
        const std::uint64_t megabytes = value == nullptr || *value == '\0' ? 64u : std::strtoull(value, nullptr, 10);
        return std::min<std::uint64_t>(megabytes, std::numeric_limits<std::uint64_t>::max() >> 20u) << 20u;
    }();
    std::atomic<std::uint64_t> budgetBytes{budget};
};

MaterializedSpirv& materializedSpirv() {
    static auto* instance = new MaterializedSpirv();
    return *instance;
}

void TouchMaterializedSpirv(const std::shared_ptr<const SharedSpirv::Buffer>& words) {
    materializedSpirv().Retain(words);
}

std::shared_ptr<const SharedSpirv::Buffer> MaterializeZstd(std::span<const std::byte> bytes, std::size_t wordCount, SpirvContentHash expectedHash, std::array<std::uint32_t, 2> expectedHeader, bool verify) {
    auto words = std::make_unique_for_overwrite<std::uint32_t[]>(wordCount);
    const auto expectedBytes = wordCount * sizeof(std::uint32_t);
    const auto written = ZSTD_decompressDCtx(zstdContexts().decompress, words.get(), expectedBytes, bytes.data(), bytes.size());
    if (ZSTD_isError(written)) throw std::runtime_error(std::string("shader disk cache: zstd SPIR-V decompression failed: ") + ZSTD_getErrorName(written));
    if (written != expectedBytes) throw std::runtime_error("shader disk cache: zstd SPIR-V returned a different byte count");
    if (verify) {
        if ((wordCount > 0u && words[0] != expectedHeader[0]) || (wordCount > 1u && words[1] != expectedHeader[1])) throw std::runtime_error("shader disk cache: decompressed SPIR-V header differs");
        const auto hash = HashSpirvContent({words.get(), wordCount});
        if (hash != expectedHash) throw std::runtime_error("shader disk cache: decompressed SPIR-V content hash differs");
    }
    auto result = std::make_shared<const SharedSpirv::Buffer>(SharedSpirv::Buffer{std::move(words), wordCount});
    materializedSpirv().Retain(result);
    return result;
}

std::size_t AlignEntry(std::size_t offset) {
    constexpr std::size_t alignment = 8;
    return (offset + alignment - 1) / alignment * alignment;
}

std::size_t FixedOffset(std::size_t keyBytes) {
    return AlignEntry(sizeof(FileHeader) + keyBytes);
}

std::size_t SpecializedEntryBytes(std::size_t keyBytes, std::size_t words) {
    return AlignEntry(FixedOffset(keyBytes) + 4u * sizeof(std::uint64_t) + words * sizeof(std::uint32_t));
}

std::uint64_t entryKeyHash(FileHeader header, std::span<const std::byte> key) {
    header.keyHash = 0;
    return HashBytes(key, HashBytes(std::as_bytes(std::span(&header, 1))));
}

class SharedPlanTable {
public:
    std::shared_ptr<const IrResourcePlan> Get(std::span<const std::byte> payload, std::uint64_t shaderHash) {
        const auto hashes = HashBytes<2>(payload, {0u, 0x5eed0003ull});
        const Key key{hashes[0], hashes[1], payload.size(), shaderHash};
        {
            std::lock_guard lock(mutex);
            if (const auto found = plans.find(key); found != plans.end()) {
                if (auto plan = found->second.lock()) return plan;
            }
        }
        IrResourcePlan decoded;
        if (!DecodePlan(payload, decoded)) return nullptr;
        decoded.shaderHash = shaderHash;
        auto plan = std::make_shared<const IrResourcePlan>(std::move(decoded));
        std::lock_guard lock(mutex);
        auto& slot = plans[key];
        if (auto existing = slot.lock()) return existing;
        slot = plan;
        if (++inserts % 1024u == 0u) std::erase_if(plans, [](const auto& entry) { return entry.second.expired(); });
        return plan;
    }

private:
    struct Key {
        std::uint64_t low;
        std::uint64_t high;
        std::uint64_t bytes;
        std::uint64_t shaderHash;
        bool operator==(const Key&) const = default;
    };
    struct KeyHash {
        std::size_t operator()(const Key& key) const { return static_cast<std::size_t>(key.low ^ (key.high * 0x9e3779b97f4a7c15ull) ^ (key.shaderHash * 0xff51afd7ed558ccdull)); }
    };
    std::mutex mutex;
    std::unordered_map<Key, std::weak_ptr<const IrResourcePlan>, KeyHash> plans;
    std::uint64_t inserts = 0;
};

SharedPlanTable& sharedPlans() {
    static SharedPlanTable table;
    return table;
}

std::atomic<std::uint64_t> mappedFileBytes{0};

class MappedFile {
public:
    MappedFile(const void* data, std::size_t size) : data(data), size(size) { mappedFileBytes.fetch_add(size, std::memory_order_relaxed); }
    MappedFile(const MappedFile&) = delete;
    MappedFile& operator=(const MappedFile&) = delete;
    ~MappedFile() {
#ifdef _WIN32
        UnmapViewOfFile(data);
#else
        munmap(const_cast<void*>(data), size);
#endif
        mappedFileBytes.fetch_sub(size, std::memory_order_relaxed);
    }

    [[nodiscard]] std::span<const std::byte> Bytes() const { return {static_cast<const std::byte*>(data), size}; }

private:
    const void* data;
    std::size_t size;
};

std::shared_ptr<const MappedFile> MapFile(const std::filesystem::path& path, std::uint64_t expectedBytes = 0) {
#ifdef _WIN32
    std::error_code error;
    const auto filename = NativeCachePath_nid_no_patch(path, error);
    if (error) return nullptr;
    const HANDLE file = CreateFileW(filename.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return nullptr;
    LARGE_INTEGER length{};
    if (!GetFileSizeEx(file, &length) || length.QuadPart <= 0 || static_cast<unsigned long long>(length.QuadPart) > std::numeric_limits<std::size_t>::max() ||
        (expectedBytes != 0 && static_cast<std::uint64_t>(length.QuadPart) != expectedBytes)) {
        CloseHandle(file);
        return nullptr;
    }
    const HANDLE mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
    CloseHandle(file);
    if (mapping == nullptr) return nullptr;
    const void* data = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0);
    CloseHandle(mapping);
    if (data == nullptr) return nullptr;
    try {
        return std::make_shared<const MappedFile>(data, static_cast<std::size_t>(length.QuadPart));
    } catch (...) {
        UnmapViewOfFile(data);
        throw;
    }
#else
    const int descriptor = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (descriptor < 0) return nullptr;
    struct stat status{};
    void* data = MAP_FAILED;
    if (fstat(descriptor, &status) == 0 && status.st_size > 0 && (expectedBytes == 0 || static_cast<std::uint64_t>(status.st_size) == expectedBytes)) data = mmap(nullptr, static_cast<std::size_t>(status.st_size), PROT_READ, MAP_PRIVATE, descriptor, 0);
    close(descriptor);
    if (data == MAP_FAILED) return nullptr;
    try {
        return std::make_shared<const MappedFile>(data, static_cast<std::size_t>(status.st_size));
    } catch (...) {
        munmap(data, static_cast<std::size_t>(status.st_size));
        throw;
    }
#endif
}
static_assert(sizeof(FileHeader) == EntryHeaderBytes && std::is_trivially_copyable_v<FileHeader>);

class Writer {
public:
    explicit Writer(std::vector<std::byte>& out) : out(out) {}

    template<typename TValue>
    void Value(TValue value) requires (std::is_integral_v<TValue> || std::is_enum_v<TValue>) {
        if constexpr (std::is_same_v<TValue, bool>) {
            Raw(static_cast<std::uint8_t>(value ? 1u : 0u));
        } else if constexpr (std::is_enum_v<TValue>) {
            Raw(static_cast<std::uint32_t>(value));
        } else {
            Raw(value);
        }
    }

    template<typename TValue>
    void Values(std::span<const TValue> values) requires std::is_integral_v<TValue> {
        Value<std::uint64_t>(values.size());
        const auto bytes = std::as_bytes(values);
        out.insert(out.end(), bytes.begin(), bytes.end());
    }

    void Spirv(const SharedSpirv& spirv, bool compress) {
        const auto words = spirv.Words();
        if (words.size() > MaxCachedSpirvWords) throw std::runtime_error("shader disk cache: SPIR-V exceeds the cached-entry word limit");
        const auto raw = std::as_bytes(std::span<const std::uint32_t>(words));
        const auto hash = spirv.ContentHash();
        if (compress && zstdEnabled().load(std::memory_order_relaxed) && !words.empty()) {
            auto& contexts = zstdContexts();
            const auto bound = ZSTD_compressBound(raw.size());
            auto* compressed = contexts.CompressBuffer(bound);
            const auto written = ZSTD_compressCCtx(contexts.compress, compressed, bound, raw.data(), raw.size(), 1);
            if (ZSTD_isError(written)) {
                contexts.TrimCompressBuffer();
                throw std::runtime_error(std::string("shader disk cache: zstd SPIR-V compression failed: ") + ZSTD_getErrorName(written));
            }
            if (written < raw.size()) {
                out.reserve(out.size() + 44u + written + 4096u);
                Value(SpirvCodec::Zstd);
                Value<std::uint64_t>(words.size());
                Value(hash.low);
                Value(hash.high);
                Value<std::uint32_t>(words.size() > 0u ? words[0] : 0u);
                Value<std::uint32_t>(words.size() > 1u ? words[1] : 0u);
                Value<std::uint64_t>(written);
                out.insert(out.end(), compressed, compressed + written);
                contexts.TrimCompressBuffer();
                return;
            }
            contexts.TrimCompressBuffer();
        }
        out.reserve(out.size() + 36u + raw.size() + 4096u);
        Value(SpirvCodec::Raw);
        Value<std::uint64_t>(words.size());
        Value(hash.low);
        Value(hash.high);
        Value<std::uint64_t>(raw.size());
        out.insert(out.end(), raw.begin(), raw.end());
    }

    void Flags(const ElementFlags& flags) {
        Value<std::uint64_t>(flags.size());
        for (const bool flag : flags) Value(flag);
    }

    void Compact(std::uint64_t value) {
        while (value >= 0x80u) {
            Raw(static_cast<std::uint8_t>(value | 0x80u));
            value >>= 7u;
        }
        Raw(static_cast<std::uint8_t>(value));
    }

    void Text(const std::string& text) {
        Value<std::uint64_t>(text.size());
        const auto bytes = std::as_bytes(std::span(text.data(), text.size()));
        out.insert(out.end(), bytes.begin(), bytes.end());
    }

    template<typename TList, typename TEncode>
    void List(const TList& values, TEncode&& encode) {
        Value<std::uint64_t>(values.size());
        for (const auto& value : values) encode(*this, value);
    }

private:
    template<typename TValue>
    void Raw(TValue value) {
        const auto offset = out.size();
        out.resize(offset + sizeof(value));
        std::memcpy(out.data() + offset, &value, sizeof(value));
    }

    std::vector<std::byte>& out;
};

constexpr auto lastEnum(DescriptorKind) { return DescriptorKind::Sampler; }
constexpr auto lastEnum(DescriptorRole) { return DescriptorRole::ImageStorageTable; }
constexpr auto lastEnum(DescriptorImageShape) { return DescriptorImageShape::Image2DMultisampleArray; }
constexpr auto lastEnum(ImageResourceClass) { return ImageResourceClass::Storage; }
constexpr auto lastEnum(IrTextureNumericClass) { return IrTextureNumericClass::Sint; }
constexpr auto lastEnum(RdnaImageDimension) { return RdnaImageDimension::Dim2DMsaaArray; }
constexpr auto lastEnum(ImageMipMode) { return ImageMipMode::DynamicStorage; }
constexpr auto lastEnum(TableOperation) { return TableOperation::Unsupported; }
constexpr auto lastEnum(StageInputKind) { return StageInputKind::SampleMask; }
constexpr auto lastEnum(StageOutputKind) { return StageOutputKind::StereoX; }
constexpr auto lastEnum(RasterPrimitive) { return RasterPrimitive::Rectangle; }
constexpr auto lastEnum(IrShaderStage) { return IrShaderStage::TessellationEvaluation; }
constexpr auto lastEnum(ResourceKind) { return ResourceKind::Sampler; }
constexpr auto lastEnum(UniformFillKind) { return UniformFillKind::Image; }
constexpr auto lastEnum(SpirvCodec) { return SpirvCodec::Zstd; }

template<typename TValue>
constexpr bool validEnum(std::uint32_t raw, TValue value) {
    return raw <= static_cast<std::uint32_t>(lastEnum(value));
}

constexpr bool validEnum(std::uint32_t raw, IrBufferFormat) {
    return raw <= static_cast<std::uint32_t>(IrBufferFormat::Format32_32_32_32Float) ||
        (raw >= static_cast<std::uint32_t>(IrBufferFormat::Format8Srgb) && raw <= static_cast<std::uint32_t>(IrBufferFormat::Format4_4UNorm)) ||
        (raw >= static_cast<std::uint32_t>(IrBufferFormat::Format8_24UNorm) && raw <= static_cast<std::uint32_t>(IrBufferFormat::FormatX24_8_32Float)) ||
        (raw >= static_cast<std::uint32_t>(IrBufferFormat::Fmask8_S2_F1) && raw <= static_cast<std::uint32_t>(IrBufferFormat::Bc7Srgb));
}

constexpr bool validEnum(std::uint32_t raw, RuntimeAbi::Binding) {
    return raw < static_cast<std::uint32_t>(RuntimeAbi::Binding::Count) || raw == static_cast<std::uint32_t>(RuntimeAbi::Binding::ImageTable) || raw == static_cast<std::uint32_t>(RuntimeAbi::Binding::ImageStorageTable);
}

class Reader {
public:
    explicit Reader(std::span<const std::byte> bytes, std::shared_ptr<const void> owner = nullptr, bool mapped = false) : bytes(bytes), owner(std::move(owner)), mapped(mapped) {}

    [[nodiscard]] bool Ok() const { return ok; }
    [[nodiscard]] bool Done() const { return ok && position == bytes.size(); }
    [[nodiscard]] std::size_t Remaining() const { return ok ? bytes.size() - position : 0; }
    void Fail() { ok = false; }

    [[nodiscard]] std::uint64_t Compact() {
        std::uint64_t value = 0;
        for (std::uint32_t shift = 0; shift < 64u; shift += 7u) {
            const auto byte = Raw<std::uint8_t>();
            if (!ok) return 0;
            value |= static_cast<std::uint64_t>(byte & 0x7fu) << shift;
            if ((byte & 0x80u) != 0u) continue;
            if ((byte == 0u && shift != 0u) || (shift == 63u && byte > 1u)) ok = false;
            return ok ? value : 0;
        }
        ok = false;
        return 0;
    }

    template<typename TValue>
    void Value(TValue& value) requires (std::is_integral_v<TValue> || std::is_enum_v<TValue>) {
        if constexpr (std::is_same_v<TValue, bool>) {
            const auto raw = Raw<std::uint8_t>();
            if (raw > 1u) ok = false;
            value = raw == 1u;
        } else if constexpr (std::is_enum_v<TValue>) {
            const auto raw = Raw<std::uint32_t>();
            if (!validEnum(raw, TValue{})) ok = false;
            if (ok) value = static_cast<TValue>(raw);
        } else {
            value = Raw<TValue>();
        }
    }

    template<typename TValue>
    [[nodiscard]] TValue Get() {
        TValue value{};
        Value(value);
        return value;
    }

    template<typename TValue>
    void Values(std::vector<TValue>& values) requires std::is_integral_v<TValue> {
        const auto count = Count(sizeof(TValue));
        values.resize(count);
        if (count != 0) {
            std::memcpy(values.data(), bytes.data() + position, count * sizeof(TValue));
            position += count * sizeof(TValue);
        }
    }

    SharedSpirv Words() {
        const auto count = Count(sizeof(std::uint32_t));
        const auto stored = bytes.subspan(position, count * sizeof(std::uint32_t));
        position += stored.size();
        if (owner != nullptr && count != 0 && reinterpret_cast<std::uintptr_t>(stored.data()) % alignof(std::uint32_t) == 0) return SharedSpirv(owner, std::span(reinterpret_cast<const std::uint32_t*>(stored.data()), count), mapped);
        std::vector<std::uint32_t> words(count);
        if (count != 0) std::memcpy(words.data(), stored.data(), stored.size());
        return SharedSpirv(std::move(words));
    }

    SharedSpirv Spirv() {
        const auto codec = Get<SpirvCodec>();
        const auto encodedCount = Get<std::uint64_t>();
        const SpirvContentHash hash{Get<std::uint64_t>(), Get<std::uint64_t>()};
        std::array<std::uint32_t, 2> header{0u, 0u};
        if (codec == SpirvCodec::Zstd) {
            header[0] = Get<std::uint32_t>();
            header[1] = Get<std::uint32_t>();
        }
        const auto byteCount = Count(1);
        if (!ok || encodedCount > MaxCachedSpirvWords || encodedCount > std::numeric_limits<std::size_t>::max() / sizeof(std::uint32_t)) {
            ok = false;
            return {};
        }
        const auto wordCount = static_cast<std::size_t>(encodedCount);
        const auto expectedBytes = wordCount * sizeof(std::uint32_t);
        auto payload = bytes.subspan(position, byteCount);
        position += byteCount;
        if (codec == SpirvCodec::Raw) {
            if (byteCount != expectedBytes) {
                ok = false;
                return {};
            }
            const auto* first = payload.data();
            if (owner != nullptr && reinterpret_cast<std::uintptr_t>(first) % alignof(std::uint32_t) == 0) return SharedSpirv(owner, std::span(reinterpret_cast<const std::uint32_t*>(first), wordCount), mapped);
            std::vector<std::uint32_t> words(wordCount);
            if (wordCount != 0) std::memcpy(words.data(), first, expectedBytes);
            return SharedSpirv(std::move(words));
        }
        if (codec != SpirvCodec::Zstd || wordCount == 0u || payload.empty()) {
            ok = false;
            return {};
        }
        const auto frameBytes = ZSTD_findFrameCompressedSize(payload.data(), payload.size());
        const auto contentBytes = ZSTD_getFrameContentSize(payload.data(), payload.size());
        if (ZSTD_isError(frameBytes) || frameBytes != payload.size() || contentBytes != expectedBytes) {
            ok = false;
            return {};
        }
        std::shared_ptr<const void> storage = owner;
        if (storage == nullptr) {
            auto copy = std::make_shared<const std::vector<std::byte>>(payload.begin(), payload.end());
            payload = std::span<const std::byte>(*copy);
            storage = std::move(copy);
        }
        return SharedSpirv(std::move(storage), payload, wordCount, hash, header, mapped && owner != nullptr, MaterializeZstd, TouchMaterializedSpirv);
    }

    void Flags(ElementFlags& flags) {
        const auto count = Count(1);
        flags.clear();
        for (std::size_t i = 0; i < count; ++i) flags.push_back(Get<bool>());
    }

    void Text(std::string& text) {
        const auto count = Count(1);
        text.assign(reinterpret_cast<const char*>(bytes.data() + position), count);
        position += count;
    }

    template<typename TValue, typename TDecode>
    void List(std::vector<TValue>& values, std::size_t minimum, TDecode&& decode) {
        const auto count = Count(minimum);
        values.assign(count, TValue{});
        for (auto& value : values) {
            if (!ok) break;
            decode(*this, value);
        }
    }

private:
    template<typename TValue>
    TValue Raw() {
        TValue value{};
        if (!ok || bytes.size() - position < sizeof(value)) {
            ok = false;
            return value;
        }
        std::memcpy(&value, bytes.data() + position, sizeof(value));
        position += sizeof(value);
        return value;
    }

    std::size_t Count(std::size_t elementBytes) {
        const auto count = Raw<std::uint64_t>();
        if (!ok || elementBytes == 0 || count > (bytes.size() - position) / elementBytes) {
            ok = false;
            return 0;
        }
        return static_cast<std::size_t>(count);
    }

    std::span<const std::byte> bytes;
    std::shared_ptr<const void> owner;
    bool mapped = false;
    std::size_t position = 0;
    bool ok = true;
};

void encodeOverwrite(Writer& out, const ImageOverwrite& proof) {
    out.Value(proof.proved);
    out.Value(proof.fullGroups);
    for (const auto& axis : proof.axes) {
        out.Value(axis.groupAxis);
        out.Value(axis.tile);
        out.Value(axis.offsetRegister);
        out.Value(axis.boundRegister);
        out.Value(axis.boundImmediate);
        out.Value(axis.maxLane);
    }
    for (const auto& range : proof.ranges) {
        out.Value(range.groupAxis);
        out.Value(range.scale);
        out.Value(range.minLane);
        out.Value(range.maxLane);
        out.Value(range.bits);
    }
}

void decodeOverwrite(Reader& in, ImageOverwrite& proof) {
    in.Value(proof.proved);
    in.Value(proof.fullGroups);
    for (auto& axis : proof.axes) {
        in.Value(axis.groupAxis);
        in.Value(axis.tile);
        in.Value(axis.offsetRegister);
        in.Value(axis.boundRegister);
        in.Value(axis.boundImmediate);
        in.Value(axis.maxLane);
    }
    for (auto& range : proof.ranges) {
        in.Value(range.groupAxis);
        in.Value(range.scale);
        in.Value(range.minLane);
        in.Value(range.maxLane);
        in.Value(range.bits);
    }
}

void encodeBinding(Writer& writer, const DescriptorBinding& binding) {
    writer.Value(binding.kind);
    writer.Value(binding.role);
    writer.Value(binding.descriptorSet);
    writer.Value(binding.binding);
    writer.Value(binding.count);
    writer.Values(std::span<const std::uint32_t>(binding.guestDescriptor));
    writer.Value(binding.readOnly);
    writer.Value(binding.imageShape.has_value());
    writer.Value(binding.imageShape.value_or(DescriptorImageShape::Image1D));
    writer.Flags(binding.samplerDepthCompare);
    writer.Flags(binding.imageWritten);
    writer.Flags(binding.imageDepthCompare);
    writer.Flags(binding.imageAtomic);
    writer.Flags(binding.imageAtomic64);
    writer.Flags(binding.imageUintStorage);
    writer.List(binding.imageShapes, [](Writer& out, DescriptorImageShape shape) { out.Value(shape); });
    writer.Flags(binding.bufferAtomic);
    writer.Flags(binding.bufferWritten);
    writer.Flags(binding.samplerUnnormalized);
    writer.Flags(binding.samplerScaledUnnormalized);
    writer.Flags(binding.imageUnnormalized);
    writer.Flags(binding.imageUnnormalizedBaseLevel);
    writer.Flags(binding.imageUnnormalizedScaled);
    writer.Flags(binding.samplerIntegerBorder);
    writer.Flags(binding.samplerCoordinatesIgnored);
    writer.Flags(binding.samplerAnisotropyScaled);
    writer.Values(std::span<const std::uint64_t>(binding.imageSamplers));
    writer.Flags(binding.bufferRead);
    writer.Values(std::span<const std::uint32_t>(binding.bufferExtent));
    writer.Values(std::span<const std::uint32_t>(binding.bufferReadBound));
    writer.Values(std::span<const std::uint32_t>(binding.bufferReadExtent));
    writer.List(binding.imageOverwrites, [](Writer& out, const ImageOverwrite& proof) { encodeOverwrite(out, proof); });
    writer.Values(std::span<const std::uint32_t>(binding.imageMips));
}

void decodeBinding(Reader& reader, DescriptorBinding& binding) {
    reader.Value(binding.kind);
    reader.Value(binding.role);
    reader.Value(binding.descriptorSet);
    reader.Value(binding.binding);
    reader.Value(binding.count);
    reader.Values(binding.guestDescriptor);
    reader.Value(binding.readOnly);
    const bool hasShape = reader.Get<bool>();
    const auto shape = reader.Get<DescriptorImageShape>();
    binding.imageShape = hasShape ? std::optional(shape) : std::nullopt;
    reader.Flags(binding.samplerDepthCompare);
    reader.Flags(binding.imageWritten);
    reader.Flags(binding.imageDepthCompare);
    reader.Flags(binding.imageAtomic);
    reader.Flags(binding.imageAtomic64);
    reader.Flags(binding.imageUintStorage);
    reader.List(binding.imageShapes, 4, [](Reader& in, DescriptorImageShape& shape) { in.Value(shape); });
    reader.Flags(binding.bufferAtomic);
    reader.Flags(binding.bufferWritten);
    reader.Flags(binding.samplerUnnormalized);
    reader.Flags(binding.samplerScaledUnnormalized);
    reader.Flags(binding.imageUnnormalized);
    reader.Flags(binding.imageUnnormalizedBaseLevel);
    reader.Flags(binding.imageUnnormalizedScaled);
    reader.Flags(binding.samplerIntegerBorder);
    reader.Flags(binding.samplerCoordinatesIgnored);
    reader.Flags(binding.samplerAnisotropyScaled);
    reader.Values(binding.imageSamplers);
    reader.Flags(binding.bufferRead);
    reader.Values(binding.bufferExtent);
    reader.Values(binding.bufferReadBound);
    reader.Values(binding.bufferReadExtent);
    reader.List(binding.imageOverwrites, 133, [](Reader& in, ImageOverwrite& proof) { decodeOverwrite(in, proof); });
    reader.Values(binding.imageMips);
}

void encodeArtifact(Writer& writer, const CompiledShaderArtifact& result, bool words = true) {
    writer.Value(result.runtimeAbiVersion);
    if (words) writer.Spirv(result.spirv, false);
    writer.Value(result.bdaAbiVersion);
    writer.Value(result.windowLaneGuards);
    writer.Value(result.descriptorFaults);
    writer.Value(result.memoryOffsetDword);
    writer.Value(result.shaderDataDwords);
    writer.Value(result.imageMetadataDword);
    writer.Value(result.runtimeImageCount);
    writer.Values(std::span<const std::uint32_t>(result.runtimeImageResources));
    writer.Value(result.registrationModule);
    writer.List(result.vertexInputPatches, [](Writer& out, const VertexInputPatch& patch) {
        out.Value(patch.location);
        out.Value(patch.word);
        for (const auto value : patch.values) out.Value(value);
    });
    writer.List(result.vertexInputs, [](Writer& out, const VertexInput& attribute) {
        out.Value(attribute.location);
        out.Value(attribute.components);
        out.Value(attribute.fetchIndex);
        out.Value(attribute.outputMask);
    });
    writer.Value(result.vertexOffsetSgpr);
    writer.Value(result.instanceOffsetSgpr);
    writer.Value(result.vertexOffsetShared);
    writer.Value(result.instanceOffsetShared);
    writer.Value(result.observesVertexIndex);
    writer.Value(result.vertexOffsetConflict);
    writer.Value(result.instanceOffsetConflict);
    writer.Value(result.hostSubgroupSize);
    writer.Value(result.fullSubgroups);
    writer.Value(result.windowSelects);
    writer.Value(result.groupMultiplier);
    writer.Value(result.functionLdsBuffer);
    writer.Value(result.meshWindowBuffer);
    writer.Value(result.dispatchThreadLimit);
    writer.Value(result.splitStateLanes);
    writer.Value(result.scratchPoolSlotDwords);
    writer.Value(result.orderedAppend);
    writer.Value(result.geometryItemDwords);
    writer.Values(std::span<const std::uint32_t>(result.parameterExports));
    writer.List(result.fragmentParameters, [](Writer& out, const FragmentParameter& parameter) {
        out.Value(parameter.location);
        out.Value(parameter.sourceLocation);
        out.Value(parameter.flat);
        out.Value(parameter.perVertex);
        out.Value(parameter.custom);
        out.Value(parameter.flatP10);
        out.Value(parameter.vertexOrder);
        out.Value(parameter.flatP20);
    });
    writer.Value(result.barycentricEmulation.active);
    writer.Value(result.barycentricEmulation.smooth);
    writer.Value(result.barycentricEmulation.linear);
    writer.Value(result.barycentricEmulation.smoothOffset);
    writer.Value(result.meshBarycentrics.has_value());
    if (result.meshBarycentrics) {
        writer.Value(result.meshBarycentrics->emulation.active);
        writer.Value(result.meshBarycentrics->emulation.smooth);
        writer.Value(result.meshBarycentrics->emulation.linear);
        writer.List(result.meshBarycentrics->parameters, [](Writer& out, const FragmentParameter& parameter) {
            out.Value(parameter.location);
            out.Value(parameter.sourceLocation);
            out.Value(parameter.perVertex);
        });
    }
    writer.Value(result.meshLayerLocation);
    writer.Values(std::span<const std::uint32_t>(result.stencilReferences));
    writer.Value(result.stencilReplaySafe);
    writer.Value(result.stencilAttachmentExport);
    writer.Value(result.bdaWrites);
    writer.Value(result.layerReplaySafe);
    writer.Value(result.stencilReferenceDword);
    writer.Value(result.bindlessHeap);
    writer.Values(std::span<const std::uint32_t>(result.liftedOffsetValues));
}

void decodeArtifact(Reader& reader, CompiledShaderArtifact& result, bool words = true) {
    reader.Value(result.runtimeAbiVersion);
    if (words) result.spirv = reader.Spirv();
    reader.Value(result.bdaAbiVersion);
    reader.Value(result.windowLaneGuards);
    reader.Value(result.descriptorFaults);
    reader.Value(result.memoryOffsetDword);
    reader.Value(result.shaderDataDwords);
    reader.Value(result.imageMetadataDword);
    reader.Value(result.runtimeImageCount);
    reader.Values(result.runtimeImageResources);
    reader.Value(result.registrationModule);
    reader.List(result.vertexInputPatches, 20, [](Reader& in, VertexInputPatch& patch) {
        in.Value(patch.location);
        in.Value(patch.word);
        for (auto& value : patch.values) in.Value(value);
    });
    reader.List(result.vertexInputs, 16, [](Reader& in, VertexInput& attribute) {
        in.Value(attribute.location);
        in.Value(attribute.components);
        in.Value(attribute.fetchIndex);
        in.Value(attribute.outputMask);
    });
    reader.Value(result.vertexOffsetSgpr);
    reader.Value(result.instanceOffsetSgpr);
    reader.Value(result.vertexOffsetShared);
    reader.Value(result.instanceOffsetShared);
    reader.Value(result.observesVertexIndex);
    reader.Value(result.vertexOffsetConflict);
    reader.Value(result.instanceOffsetConflict);
    reader.Value(result.hostSubgroupSize);
    reader.Value(result.fullSubgroups);
    reader.Value(result.windowSelects);
    reader.Value(result.groupMultiplier);
    reader.Value(result.functionLdsBuffer);
    reader.Value(result.meshWindowBuffer);
    reader.Value(result.dispatchThreadLimit);
    reader.Value(result.splitStateLanes);
    reader.Value(result.scratchPoolSlotDwords);
    reader.Value(result.orderedAppend);
    reader.Value(result.geometryItemDwords);
    reader.Values(result.parameterExports);
    reader.List(result.fragmentParameters, 10, [](Reader& in, FragmentParameter& parameter) {
        in.Value(parameter.location);
        in.Value(parameter.sourceLocation);
        in.Value(parameter.flat);
        in.Value(parameter.perVertex);
        in.Value(parameter.custom);
        in.Value(parameter.flatP10);
        in.Value(parameter.vertexOrder);
        in.Value(parameter.flatP20);
    });
    reader.Value(result.barycentricEmulation.active);
    reader.Value(result.barycentricEmulation.smooth);
    reader.Value(result.barycentricEmulation.linear);
    reader.Value(result.barycentricEmulation.smoothOffset);
    bool hasMeshBarycentrics = false;
    reader.Value(hasMeshBarycentrics);
    result.meshBarycentrics.reset();
    if (hasMeshBarycentrics) {
        MeshBarycentricLayout layout;
        reader.Value(layout.emulation.active);
        reader.Value(layout.emulation.smooth);
        reader.Value(layout.emulation.linear);
        reader.List(layout.parameters, 9, [](Reader& in, FragmentParameter& parameter) {
            in.Value(parameter.location);
            in.Value(parameter.sourceLocation);
            in.Value(parameter.perVertex);
        });
        result.meshBarycentrics = std::move(layout);
    }
    reader.Value(result.meshLayerLocation);
    reader.Values(result.stencilReferences);
    reader.Value(result.stencilReplaySafe);
    reader.Value(result.stencilAttachmentExport);
    reader.Value(result.bdaWrites);
    reader.Value(result.layerReplaySafe);
    reader.Value(result.stencilReferenceDword);
    reader.Value(result.bindlessHeap);
    reader.Values(result.liftedOffsetValues);
    result.variantId = 0;
}

void encodeInvocation(Writer& writer, const ShaderInvocation& invocation) {
    writer.List(invocation.specialization, [](Writer& out, const PipelineSpecializationConstant& constant) {
        out.Value(constant.id);
        out.Value(constant.value);
    });
    writer.List(invocation.bindings, encodeBinding);
    writer.Value<std::uint64_t>(invocation.pushConstants.size());
    for (const auto byte : invocation.pushConstants) writer.Value(static_cast<std::uint8_t>(byte));
    writer.Value(invocation.readsDepthRemapPush);
    writer.List(invocation.vertexAttributes, [](Writer& out, const VertexAttribute& attribute) {
        out.Value(attribute.location);
        out.Value(attribute.components);
        for (const auto field : attribute.resource.fields) out.Value(field);
        out.Value(attribute.fetchIndex);
        out.Value(attribute.formatComponents);
    });
    writer.Value(invocation.userDataRegisterReads);
    writer.Value(invocation.poisonedSrtReads);
    writer.List(invocation.imageTablePoison, [](Writer& out, const ImageTableEntryPoison& poison) {
        for (const auto word : poison.words) out.Value(word);
        out.Value(poison.dwordCount);
        out.Value(poison.resource);
        out.Value(poison.reason);
    });
    writer.List(invocation.imageTableRanges, [](Writer& out, const std::pair<std::uint64_t, std::uint64_t>& range) {
        out.Value(range.first);
        out.Value(range.second);
    });
    writer.List(invocation.imageTableReadRanges, [](Writer& out, const auto& ranges) {
        out.List(ranges, [](Writer& rangeWriter, const auto& range) {
            rangeWriter.Value(range.first);
            rangeWriter.Value(range.second);
        });
    });
    writer.List(invocation.imageTableRecords, [](Writer& out, const ImageTableRecordLayout& layout) {
        out.Value(layout.start);
        out.Value(layout.stride);
        out.Value(layout.bytes);
    });
    writer.Value(invocation.imageTableShader);
    writer.Value(invocation.imageTableFaults);
    writer.List(invocation.bindlessTables, [](Writer& out, const BindlessImageAbi::TableRegistration& table) {
        out.Value(table.base);
        out.Value(table.records);
        out.Value(table.stride);
        out.List(table.uses.Values(), [](Writer& use, const BindlessImageAbi::TableUse& entry) {
            use.Value(entry.interfaceId);
            use.Value(entry.samplerClass);
            for (const auto word : entry.sampler) use.Value(word);
        });
        out.Value(table.dwords);
    });
}

void decodeInvocation(Reader& reader, ShaderInvocation& invocation) {
    invocation.specializationId = 0;
    reader.List(invocation.specialization, 8, [](Reader& in, PipelineSpecializationConstant& constant) {
        in.Value(constant.id);
        in.Value(constant.value);
    });
    std::vector<DescriptorBinding> bindings;
    reader.List(bindings, 8, decodeBinding);
    invocation.bindings = std::move(bindings);
    std::vector<std::uint8_t> pushConstants;
    reader.Values(pushConstants);
    invocation.pushConstants.resize(pushConstants.size());
    if (!pushConstants.empty()) std::memcpy(invocation.pushConstants.data(), pushConstants.data(), pushConstants.size());
    reader.Value(invocation.readsDepthRemapPush);
    reader.List(invocation.vertexAttributes, 32, [](Reader& in, VertexAttribute& attribute) {
        in.Value(attribute.location);
        in.Value(attribute.components);
        for (auto& field : attribute.resource.fields) in.Value(field);
        in.Value(attribute.fetchIndex);
        in.Value(attribute.formatComponents);
    });
    reader.Value(invocation.userDataRegisterReads);
    reader.Value(invocation.poisonedSrtReads);
    reader.List(invocation.imageTablePoison, 44, [](Reader& in, ImageTableEntryPoison& poison) {
        for (auto& word : poison.words) in.Value(word);
        in.Value(poison.dwordCount);
        in.Value(poison.resource);
        in.Value(poison.reason);
    });
    reader.List(invocation.imageTableRanges, 16, [](Reader& in, std::pair<std::uint64_t, std::uint64_t>& range) {
        in.Value(range.first);
        in.Value(range.second);
    });
    reader.List(invocation.imageTableReadRanges, 8, [](Reader& in, auto& ranges) {
        in.List(ranges, 16, [](Reader& rangeReader, auto& range) {
            rangeReader.Value(range.first);
            rangeReader.Value(range.second);
        });
    });
    reader.List(invocation.imageTableRecords, 16, [](Reader& in, ImageTableRecordLayout& layout) {
        in.Value(layout.start);
        in.Value(layout.stride);
        in.Value(layout.bytes);
    });
    reader.Value(invocation.imageTableShader);
    reader.Value(invocation.imageTableFaults);
    std::set<BindlessImageAbi::TableUses> useLists;
    reader.List(invocation.bindlessTables, 24, [&](Reader& in, BindlessImageAbi::TableRegistration& table) {
        in.Value(table.base);
        in.Value(table.records);
        in.Value(table.stride);
        std::vector<BindlessImageAbi::TableUse> uses;
        in.List(uses, 28, [](Reader& use, BindlessImageAbi::TableUse& entry) {
            use.Value(entry.interfaceId);
            use.Value(entry.samplerClass);
            for (auto& word : entry.sampler) use.Value(word);
        });
        table.uses = *useLists.emplace(std::move(uses)).first;
        in.Value(table.dwords);
    });
}

void encodeLayout(Writer& writer, const IrBindingLayout& layout) {
    writer.Value(layout.pushDataStartDword);
    writer.Value(layout.stencilReferenceDword);
    writer.Value(layout.memoryOffsetDword);
    writer.Value(layout.memoryOffsetCount);
    writer.Value(layout.dispatchThreadLimit);
    writer.Value(layout.runtimeImageCount);
    writer.Value(layout.runtimeStateDwords);
    writer.Value(layout.sampledImageStateCount);
    writer.Value(layout.liftedOffsetCount);
    writer.Values(std::span<const std::uint32_t>(layout.userDataRegisters));
    writer.List(layout.descriptors, [](Writer& out, const IrDescriptorBinding& descriptor) {
        out.Value(descriptor.kind);
        out.Values(std::span<const std::uint32_t>(descriptor.resources));
    });
}

void decodeLayout(Reader& reader, IrBindingLayout& layout) {
    reader.Value(layout.pushDataStartDword);
    reader.Value(layout.stencilReferenceDword);
    reader.Value(layout.memoryOffsetDword);
    reader.Value(layout.memoryOffsetCount);
    reader.Value(layout.dispatchThreadLimit);
    reader.Value(layout.runtimeImageCount);
    reader.Value(layout.runtimeStateDwords);
    reader.Value(layout.sampledImageStateCount);
    reader.Value(layout.liftedOffsetCount);
    if (layout.liftedOffsetCount > LiftedOffsetCapacity) {
        reader.Fail();
        layout.liftedOffsetCount = 0;
    }
    reader.Values(layout.userDataRegisters);
    reader.List(layout.descriptors, 12, [](Reader& in, IrDescriptorBinding& descriptor) {
        in.Value(descriptor.kind);
        in.Values(descriptor.resources);
    });
}

void encodeShaderInfo(Writer& writer, const ShaderInfo& info) {
    writer.Value(info.scratchDwords);
    writer.Value(info.sharedMemoryBytes);
    writer.List(info.buffers, [](Writer& out, const BufferResource& buffer) {
        out.Value(buffer.source);
        out.Value(buffer.firstUsePc);
        out.Value(buffer.maxByteExtent);
        out.Value(buffer.imageAlias);
        out.Value(buffer.read);
        out.Value(buffer.written);
        out.Value(buffer.atomic);
        out.Value(buffer.ignoresPrevious);
        out.Value(buffer.formatted);
        out.Value(buffer.descriptorFormatted);
        out.Value(buffer.formattedReadMask);
        out.Value(buffer.scalar);
        out.Value(buffer.typedAlignment);
        out.Value(buffer.dynamicAccess);
        out.Value(buffer.staticReadExtent);
        out.Value(buffer.baseFormattedReads);
        out.Value(buffer.returnsData);
        out.List(buffer.baseReadZeroMasks, [](Writer& nested, const BufferReadZeroMask& proof) {
            nested.Value(proof.slot);
            nested.Value(proof.mask);
        });
    });
    writer.List(info.images, [](Writer& out, const ImageResource& image) {
        out.Value(image.source);
        out.Value(image.firstUsePc);
        out.Value(image.resourceClass);
        out.Value(image.numericClass);
        out.Value(image.dimension);
        out.Value(image.mipMode);
        out.Value(image.mipCount);
        out.Value(image.conversionFormat);
        out.Value(image.shaderSwizzle);
        out.Value(image.read);
        out.Value(image.written);
        out.Value(image.atomic);
        out.Value(image.atomic64);
        out.Value(image.narrowAtomicCompatible);
        out.Value(image.depthCompare);
        out.Value(image.cube);
        out.Value(image.r128);
        out.Value(image.srgbDecode);
        out.Value(image.srgbDecodeCompatible);
        out.Value(image.srgbDecodeFormats);
        out.Value(image.depthBits);
        out.Value(image.depthUnorm16);
        out.Value(image.packed);
        out.Value(image.fmaskCompatible);
        out.Value(image.depthBitsCompatible);
        out.Value(image.constantSwizzle);
        out.Value(image.constantSwizzleCompatible);
        out.Value(image.cubeFaceCompatible);
        out.Value(image.shortCubeCompatible);
        out.Value(image.flatVolumeCompatible);
        out.Value(image.singleMipPlaneBiasCompatible);
        out.Value(image.volumeArraySampleCompatible);
        out.Value(image.adjustedSample);
        out.Value(image.flatLineCompatible);
        out.Value(image.flatVolumeLineCompatible);
        out.Value(image.dimensionQueryOnly);
        out.Value(image.sampledOnly);
        out.Value(image.foldTexelOffsetsOnly);
        out.Value(image.cubeTexelOffsetsOnly);
        out.Value(image.convertedSamples);
        out.Value(image.remappedDepth1D);
        out.Value(image.gathered);
        out.Value(image.layerRowsCompatible);
        out.Value(image.layerRows);
        out.Value(image.maxArrayLayers);
        out.Value(image.optionalDescriptor);
        out.Value(image.volumeGather);
        out.Value(image.byElements);
        out.Value(image.byComponents);
        out.Value(image.byTexelBytes);
        out.Value(image.packedFormat);
        out.Value(image.emulatedCompare);
        out.Value(image.table);
        out.Value(image.tableOperation);
        out.Value(image.nestedTable);
        out.Value(image.laneTable);
        out.Value(image.targetMerge);
        encodeOverwrite(out, image.overwrite);
    });
    writer.Value(!info.runtimeImageModes.empty());
    writer.List(info.samplers, [](Writer& out, const SamplerResource& sampler) {
        out.Value(sampler.source);
        out.Value(sampler.firstUsePc);
        out.Value(sampler.copyOf);
        out.Value(sampler.forcePointFiltering);
        out.Value(sampler.depthCompare);
        out.Value(sampler.uses);
        out.Value(sampler.foldTexelOffsetsOnly);
        out.Value(sampler.nestedTable);
        out.Value(sampler.table);
    });
    writer.List(info.sampledPairs, [](Writer& out, const SampledResourcePair& pair) {
        out.Value(pair.image);
        out.Value(pair.sampler);
        out.Value(pair.firstUsePc);
        out.Value(pair.volumeGather);
        out.Value(pair.packedGather);
    });
    writer.List(info.inputs, [](Writer& out, const StageInput& input) {
        out.Value(input.kind);
        out.Value(input.location);
        out.Value(input.componentCount);
        out.Text(input.debugName);
        out.Value(input.perVertex);
    });
    writer.List(info.outputs, [](Writer& out, const StageOutput& output) {
        out.Value(output.kind);
        out.Value(output.index);
        out.Value(output.location);
        out.Text(output.debugName);
    });
    for (const auto components : info.vertexFetchComponents) writer.Value(components);
    writer.Value(info.vertexOffsetSgpr);
    writer.Value(info.instanceOffsetSgpr);
    writer.Value(info.vertexOffsetShared);
    writer.Value(info.instanceOffsetShared);
    writer.Value(info.vertexOffsetConflict);
    writer.Value(info.instanceOffsetConflict);
    writer.Value(info.hasBitwiseXor);
    writer.Value(info.usesDma);
    writer.Value(info.bdaWrites);
    writer.Value(info.usesFaultBuffer);
    writer.Value(info.dispatchThreadLimit);
    writer.Value(info.rasterPrimitive);
    writer.Value(info.layerExported);
    writer.Value(info.smoothOffsetBarycentrics);
}

void decodeShaderInfo(Reader& reader, ShaderInfo& info) {
    reader.Value(info.scratchDwords);
    reader.Value(info.sharedMemoryBytes);
    reader.List(info.buffers, 42, [](Reader& in, BufferResource& buffer) {
        in.Value(buffer.source);
        in.Value(buffer.firstUsePc);
        in.Value(buffer.maxByteExtent);
        in.Value(buffer.imageAlias);
        in.Value(buffer.read);
        in.Value(buffer.written);
        in.Value(buffer.atomic);
        in.Value(buffer.ignoresPrevious);
        in.Value(buffer.formatted);
        in.Value(buffer.descriptorFormatted);
        in.Value(buffer.formattedReadMask);
        in.Value(buffer.scalar);
        in.Value(buffer.typedAlignment);
        in.Value(buffer.dynamicAccess);
        in.Value(buffer.staticReadExtent);
        in.Value(buffer.baseFormattedReads);
        in.Value(buffer.returnsData);
        in.List(buffer.baseReadZeroMasks, 8, [](Reader& nested, BufferReadZeroMask& proof) {
            nested.Value(proof.slot);
            nested.Value(proof.mask);
        });
    });
    reader.List(info.images, 236, [](Reader& in, ImageResource& image) {
        in.Value(image.source);
        in.Value(image.firstUsePc);
        in.Value(image.resourceClass);
        in.Value(image.numericClass);
        in.Value(image.dimension);
        in.Value(image.mipMode);
        in.Value(image.mipCount);
        in.Value(image.conversionFormat);
        in.Value(image.shaderSwizzle);
        in.Value(image.read);
        in.Value(image.written);
        in.Value(image.atomic);
        in.Value(image.atomic64);
        in.Value(image.narrowAtomicCompatible);
        in.Value(image.depthCompare);
        in.Value(image.cube);
        in.Value(image.r128);
        in.Value(image.srgbDecode);
        in.Value(image.srgbDecodeCompatible);
        in.Value(image.srgbDecodeFormats);
        in.Value(image.depthBits);
        in.Value(image.depthUnorm16);
        in.Value(image.packed);
        in.Value(image.fmaskCompatible);
        in.Value(image.depthBitsCompatible);
        in.Value(image.constantSwizzle);
        in.Value(image.constantSwizzleCompatible);
        in.Value(image.cubeFaceCompatible);
        in.Value(image.shortCubeCompatible);
        in.Value(image.flatVolumeCompatible);
        in.Value(image.singleMipPlaneBiasCompatible);
        in.Value(image.volumeArraySampleCompatible);
        in.Value(image.adjustedSample);
        in.Value(image.flatLineCompatible);
        in.Value(image.flatVolumeLineCompatible);
        in.Value(image.dimensionQueryOnly);
        in.Value(image.sampledOnly);
        in.Value(image.foldTexelOffsetsOnly);
        in.Value(image.cubeTexelOffsetsOnly);
        in.Value(image.convertedSamples);
        in.Value(image.remappedDepth1D);
        in.Value(image.gathered);
        in.Value(image.layerRowsCompatible);
        in.Value(image.layerRows);
        in.Value(image.maxArrayLayers);
        in.Value(image.optionalDescriptor);
        in.Value(image.volumeGather);
        in.Value(image.byElements);
        in.Value(image.byComponents);
        in.Value(image.byTexelBytes);
        in.Value(image.packedFormat);
        in.Value(image.emulatedCompare);
        in.Value(image.table);
        in.Value(image.tableOperation);
        in.Value(image.nestedTable);
        in.Value(image.laneTable);
        in.Value(image.targetMerge);
        decodeOverwrite(in, image.overwrite);
    });
    bool preparedImageModes = false;
    reader.Value(preparedImageModes);
    if (reader.Ok() && preparedImageModes) ResourceMaterializer::PrepareImageModes(info);
    reader.List(info.samplers, 22, [](Reader& in, SamplerResource& sampler) {
        in.Value(sampler.source);
        in.Value(sampler.firstUsePc);
        in.Value(sampler.copyOf);
        in.Value(sampler.forcePointFiltering);
        in.Value(sampler.depthCompare);
        in.Value(sampler.uses);
        in.Value(sampler.foldTexelOffsetsOnly);
        in.Value(sampler.nestedTable);
        in.Value(sampler.table);
    });
    reader.List(info.sampledPairs, 14, [](Reader& in, SampledResourcePair& pair) {
        in.Value(pair.image);
        in.Value(pair.sampler);
        in.Value(pair.firstUsePc);
        in.Value(pair.volumeGather);
        in.Value(pair.packedGather);
    });
    reader.List(info.inputs, 21, [](Reader& in, StageInput& input) {
        in.Value(input.kind);
        in.Value(input.location);
        in.Value(input.componentCount);
        in.Text(input.debugName);
        in.Value(input.perVertex);
    });
    reader.List(info.outputs, 20, [](Reader& in, StageOutput& output) {
        in.Value(output.kind);
        in.Value(output.index);
        in.Value(output.location);
        in.Text(output.debugName);
    });
    for (auto& components : info.vertexFetchComponents) reader.Value(components);
    reader.Value(info.vertexOffsetSgpr);
    reader.Value(info.instanceOffsetSgpr);
    reader.Value(info.vertexOffsetShared);
    reader.Value(info.instanceOffsetShared);
    reader.Value(info.vertexOffsetConflict);
    reader.Value(info.instanceOffsetConflict);
    reader.Value(info.hasBitwiseXor);
    reader.Value(info.usesDma);
    reader.Value(info.bdaWrites);
    reader.Value(info.usesFaultBuffer);
    reader.Value(info.dispatchThreadLimit);
    reader.Value(info.rasterPrimitive);
    reader.Value(info.layerExported);
    reader.Value(info.smoothOffsetBarycentrics);
}

void encodeInfo(Writer& writer, const CompiledShaderInfo& compiled) {
    writer.Value(compiled.stage);
    writer.Value(compiled.shaderHash);
    writer.Value(compiled.waveSize);
    writer.Value(compiled.userDataBase);
    writer.Value(compiled.userDataCount);
    writer.Value(compiled.scratchDwords);
    writer.Value(compiled.paramExportMask);
    encodeShaderInfo(writer, compiled.info);
    encodeLayout(writer, compiled.bindings);
}

void decodeInfo(Reader& reader, CompiledShaderInfo& compiled) {
    reader.Value(compiled.stage);
    reader.Value(compiled.shaderHash);
    reader.Value(compiled.waveSize);
    reader.Value(compiled.userDataBase);
    reader.Value(compiled.userDataCount);
    reader.Value(compiled.scratchDwords);
    reader.Value(compiled.paramExportMask);
    decodeShaderInfo(reader, compiled.info);
    decodeLayout(reader, compiled.bindings);
}

void encodeAllocation(Writer& writer, const CompiledBindingLayout& allocation) {
    encodeLayout(writer, allocation.layout);
    writer.Value(allocation.pushConstantOffsetBytes);
    writer.Value(allocation.pushConstantSizeBytes);
}

void decodeAllocation(Reader& reader, CompiledBindingLayout& allocation) {
    decodeLayout(reader, allocation.layout);
    reader.Value(allocation.pushConstantOffsetBytes);
    reader.Value(allocation.pushConstantSizeBytes);
}

constexpr std::uint32_t PlanEntryKind = 0x4e414c50u;
constexpr std::uint32_t NoPlanIndex = std::numeric_limits<std::uint32_t>::max();

void encodeMemoryInfo(Writer& out, const MemoryInfo& memory) {
    out.Value(memory.kind);
    out.Value(memory.resource);
    out.Value(memory.sampler);
    out.Value(memory.offset);
    out.Value(memory.secondaryOffset);
    out.Value(memory.dmask);
    out.Value(memory.dataDwords);
    out.Value(memory.dataBits);
    out.Value(memory.componentIndex);
    out.Value(memory.componentCount);
    out.Value(memory.dataFormat);
    out.Value(memory.numberFormat);
    out.Value(memory.imageSampleFlags);
    out.Value(memory.imageDimension);
    out.Value(memory.imageAddressComponents);
    out.Value(memory.addressIsFull);
    out.Value(memory.dataSigned);
    out.Value(memory.typed);
    out.Value(memory.formatted);
    out.Value(memory.d16);
    out.Value(memory.imageHasMip);
    out.Value(memory.imageR128);
    out.Value(memory.imagePacked);
    out.Value(memory.imageByElements);
    out.Value(memory.idxen);
    out.Value(memory.offen);
    out.Value(memory.planningOnly);
    out.Value(memory.ignoresPrevious);
    out.Value(memory.coherent);
    out.Value(memory.gpuDescriptor);
    out.Value(memory.flushDenormals);
    out.Value(memory.flushDenormalResults);
    out.Value(memory.descriptorWebArm);
    out.Value(memory.orderedConditionalExchange);
    out.Value(memory.orderedWriteExchange);
    out.Value(memory.liftedOffsetSlot);
}

void decodeMemoryInfo(Reader& in, MemoryInfo& memory) {
    in.Value(memory.kind);
    in.Value(memory.resource);
    in.Value(memory.sampler);
    in.Value(memory.offset);
    in.Value(memory.secondaryOffset);
    in.Value(memory.dmask);
    in.Value(memory.dataDwords);
    in.Value(memory.dataBits);
    in.Value(memory.componentIndex);
    in.Value(memory.componentCount);
    in.Value(memory.dataFormat);
    in.Value(memory.numberFormat);
    in.Value(memory.imageSampleFlags);
    in.Value(memory.imageDimension);
    in.Value(memory.imageAddressComponents);
    in.Value(memory.addressIsFull);
    in.Value(memory.dataSigned);
    in.Value(memory.typed);
    in.Value(memory.formatted);
    in.Value(memory.d16);
    in.Value(memory.imageHasMip);
    in.Value(memory.imageR128);
    in.Value(memory.imagePacked);
    in.Value(memory.imageByElements);
    in.Value(memory.idxen);
    in.Value(memory.offen);
    in.Value(memory.planningOnly);
    in.Value(memory.ignoresPrevious);
    in.Value(memory.coherent);
    in.Value(memory.gpuDescriptor);
    in.Value(memory.flushDenormals);
    in.Value(memory.flushDenormalResults);
    in.Value(memory.descriptorWebArm);
    in.Value(memory.orderedConditionalExchange);
    in.Value(memory.orderedWriteExchange);
    in.Value(memory.liftedOffsetSlot);
}

bool encodePlan(Writer& writer, const IrResourcePlan& plan) {
    const bool fromCompact = plan.valueStorage.Size() == 0 && !plan.compact.values.empty();
    const auto& compact = plan.compact;
    std::unordered_map<const IrValue*, std::uint32_t> values;
    std::unordered_map<const IrBlock*, std::uint32_t> blocks;
    bool owned = true;
    if (fromCompact) {
        if (compact.sourceDwords.size() != plan.descriptorSources.size() * 8u || compact.conditions.size() != plan.controlFlow.size() || compact.srtReads.size() != plan.srtReads.size()) return false;
    } else {
        if (std::ranges::any_of(plan.blockStorage, [](const auto& block) { return block == nullptr; })) return false;
        values.reserve(plan.valueStorage.Size());
        blocks.reserve(plan.blockStorage.size());
        for (std::size_t index = 0; index < plan.valueStorage.Size(); ++index) values.emplace(&plan.valueStorage[index], static_cast<std::uint32_t>(index));
        for (std::size_t index = 0; index < plan.blockStorage.size(); ++index) blocks.emplace(plan.blockStorage[index].get(), static_cast<std::uint32_t>(index));
        owned = values.size() == plan.valueStorage.Size() && blocks.size() == plan.blockStorage.size();
    }
    const auto valueIndex = [&](const IrValue* value) {
        if (value == nullptr) return NoPlanIndex;
        const auto found = values.find(value);
        if (found == values.end()) {
            owned = false;
            return NoPlanIndex;
        }
        return found->second;
    };
    writer.Value(plan.stage);
    writer.Value(plan.shaderHash);
    writer.Value(plan.userDataBase);
    writer.Value(plan.userDataCount);
    writer.Value(plan.srgbDecodeFormats);
    writer.Value(plan.maxImageArrayLayers);
    if (fromCompact) {
        writer.Values(std::span<const std::uint32_t>(compact.phiBlockIds));
        writer.Value<std::uint64_t>(compact.values.size());
        for (std::size_t current = 0; current < compact.values.size(); ++current) {
            const auto& value = compact.values[current];
            if (value.registerBank > 0xfu) return false;
            writer.Compact(static_cast<std::uint32_t>(value.opcode));
            writer.Compact(static_cast<std::uint32_t>(value.type));
            writer.Compact(static_cast<std::uint32_t>(current));
            writer.Compact(value.flags);
            writer.Compact((static_cast<std::uint64_t>(value.registerIndex) << 4u) | (static_cast<std::uint64_t>(value.registerBank) & 0xfu));
            writer.Compact((static_cast<std::uint64_t>(value.argumentCount) << 1u) | (value.hasImmediate ? 1u : 0u));
            if (value.hasImmediate) writer.Compact(value.immediate);
            if (static_cast<std::size_t>(value.firstArgument) + value.argumentCount > compact.arguments.size()) return false;
            for (std::size_t operand = 0; operand < value.argumentCount; ++operand) {
                const auto index = compact.arguments[value.firstArgument + operand];
                if (index == NoPlanIndex) {
                    writer.Compact(0u);
                    continue;
                }
                const auto delta = static_cast<std::int64_t>(index) - static_cast<std::int64_t>(current);
                writer.Compact(((static_cast<std::uint64_t>(delta) << 1u) ^ static_cast<std::uint64_t>(delta >> 63)) + 1u);
            }
            if (value.opcode == IrOpcode::Phi) {
                if (value.firstPhiBlock == CompactResourcePlan::NoValue || static_cast<std::size_t>(value.firstPhiBlock) + value.argumentCount > compact.phiBlocks.size()) return false;
                for (std::size_t operand = 0; operand < value.argumentCount; ++operand) {
                    const auto block = compact.phiBlocks[value.firstPhiBlock + operand];
                    if (block >= compact.phiBlockIds.size()) return false;
                    writer.Compact(block);
                }
            }
        }
    } else {
        writer.List(plan.blockStorage, [](Writer& out, const std::unique_ptr<IrBlock>& block) { out.Value(block->Id()); });
        writer.Value<std::uint64_t>(plan.valueStorage.Size());
        std::uint32_t current = 0;
        for (const auto& stored : plan.valueStorage) {
            const auto* value = &stored;
            const auto bank = static_cast<std::uint32_t>(value->Register().bank);
            if (bank > 0xfu) owned = false;
            writer.Compact(static_cast<std::uint32_t>(value->Opcode()));
            writer.Compact(static_cast<std::uint32_t>(value->Type()));
            writer.Compact(value->Id());
            writer.Compact(value->Flags<std::uint64_t>());
            writer.Compact((static_cast<std::uint64_t>(value->Register().index) << 4u) | (bank & 0xfu));
            writer.Compact((static_cast<std::uint64_t>(value->ArgumentCount()) << 1u) | (value->HasImmediate() ? 1u : 0u));
            if (value->HasImmediate()) writer.Compact(value->ImmediateU64());
            for (const auto* argument : value->Arguments()) {
                const auto index = valueIndex(argument);
                const auto delta = static_cast<std::int64_t>(index) - static_cast<std::int64_t>(current);
                writer.Compact(argument == nullptr ? 0u : ((static_cast<std::uint64_t>(delta) << 1u) ^ static_cast<std::uint64_t>(delta >> 63)) + 1u);
            }
            if (value->IsPhi() && value->PhiBlockCount() != value->ArgumentCount()) owned = false;
            for (std::size_t operand = 0; value->IsPhi() && operand < value->ArgumentCount(); ++operand) {
                const auto found = operand < value->PhiBlockCount() ? blocks.find(value->PhiBlock(operand)) : blocks.end();
                if (found == blocks.end()) owned = false;
                writer.Compact(found != blocks.end() ? found->second : 0u);
            }
            ++current;
        }
    }
    writer.List(plan.memoryInfo, encodeMemoryInfo);
    std::size_t sourceIndex = 0;
    writer.List(plan.descriptorSources, [&](Writer& out, const DescriptorSource& source) {
        if (fromCompact) {
            for (std::size_t dword = 0; dword < source.dwords.size(); ++dword) out.Value(compact.sourceDwords[sourceIndex * 8u + dword]);
            ++sourceIndex;
        } else {
            for (const auto* dword : source.dwords) out.Value(valueIndex(dword));
        }
        out.Value(source.dwordCount);
        const auto column = source.tableColumn.value_or(TableColumn{});
        out.Value(source.tableColumn.has_value());
        out.Value(column.heapSource);
        out.Value(column.stride);
        out.Value(column.addend);
        out.Value(column.offset);
        out.Value(column.dwordCount);
        out.Value(column.maxKey);
        out.Value(column.sampler);
        out.Value(column.address);
        out.Value(column.buffer);
        out.List(column.keyDomains, [](Writer& domains, const KeyDomain& domain) {
            domains.Value(domain.source);
            domains.Value(domain.offset);
            domains.Value(domain.stride);
            domains.Value(domain.value);
        });
        out.Value(column.unkeyed);
        out.Value(column.indirect);
        out.Value(column.laneKey);
        out.Value(column.implicitDerivatives);
        out.Value(column.indirectOffset);
        out.Value(column.indirectImmediate);
        out.List(column.pointerHops, [](Writer& hops, const PointerHop& hop) {
            hops.Value(hop.offset);
            hops.Value(hop.immediate);
        });
        out.List(column.pointerChases, [](Writer& chases, const PointerChase& chase) {
            chases.Value(chase.offset);
            chases.Value(chase.immediate);
            chases.Value(chase.readOffset);
            chases.Value(chase.readImmediate);
            chases.Value(chase.readHighImmediate);
            chases.Value(chase.direct);
            for (const auto& edit : chase.edits) {
                chases.Value(edit.shift);
                chases.Value(edit.mask);
                chases.Value(edit.bits);
            }
        });
        out.Value(column.pointerChaseDepth);
        out.Value(column.foldedAddend);
        out.Value(column.foldedCarry);
        out.Value(column.selected);
        out.Value(column.selection);
        out.Value(column.pointerKeyed);
        out.Value(column.dynamic);
        out.Values(std::span<const std::uint32_t>(source.requiredBlocks));
    });
    std::size_t blockIndex = 0;
    writer.List(plan.controlFlow, [&](Writer& out, const ResourceBlock& block) {
        out.Value(fromCompact ? compact.conditions[blockIndex++] : valueIndex(block.condition));
        out.Values(std::span<const std::uint32_t>(block.successors));
        out.Values(std::span<const std::uint32_t>(block.sources));
        out.Values(std::span<const std::uint32_t>(block.images));
        out.Values(std::span<const std::uint32_t>(block.flatSlots));
    });
    writer.Values(std::span<const std::uint32_t>(plan.materializationSources));
    std::size_t slotIndex = 0;
    writer.List(plan.srtReads, [&](Writer& out, const SrtRead& read) {
        out.Value(fromCompact ? compact.srtReads[slotIndex++] : valueIndex(read.value));
        out.Value(read.flatOffset);
    });
    writer.Values(std::span<const std::uint32_t>(plan.guardedSrtSlots));
    writer.Value(plan.srtGuardOffset);
    writer.Values(std::span<const std::uint8_t>(plan.cleanFlatSlots));
    writer.Values(std::span<const std::uint8_t>(plan.pureFlatSlots));
    writer.Value(plan.denseValueIds);
    writer.Value(plan.requiresSpecializationMemory);
    writer.Value(plan.srtPlanComplete);
    writer.Value(plan.resourceTrackingComplete);
    encodeShaderInfo(writer, plan.info);
    const auto& fill = plan.uniformFill.fill;
    writer.Value(fill.kind);
    writer.Value(fill.resource);
    for (const auto stride : fill.groupStride) writer.Value(stride);
    writer.Value(fill.words);
    writer.Value(fill.value);
    if (fromCompact) {
        for (const auto index : compact.uniformFillValues) writer.Value(index);
    } else {
        for (const auto* value : plan.uniformFill.values) writer.Value(valueIndex(value));
    }
    return owned;
}

struct PlanValueRecord {
    IrOpcode opcode = IrOpcode::Identity;
    IrType type = IrType::Void;
    std::uint32_t id = 0;
    std::uint64_t flags = 0;
    bool hasImmediate = false;
    std::uint64_t immediate = 0;
    GuestRegister registerValue{};
    std::vector<std::uint32_t> arguments;
    std::vector<std::uint32_t> phiBlocks;
};

bool decodePlan(Reader& reader, IrResourcePlan& plan) {
    reader.Value(plan.stage);
    reader.Value(plan.shaderHash);
    reader.Value(plan.userDataBase);
    reader.Value(plan.userDataCount);
    reader.Value(plan.srgbDecodeFormats);
    reader.Value(plan.maxImageArrayLayers);
    std::vector<std::uint32_t> blockIds;
    reader.Values(blockIds);
    std::vector<PlanValueRecord> records;
    std::uint32_t current = 0;
    reader.List(records, 6, [&](Reader& in, PlanValueRecord& record) {
        constexpr std::uint64_t Word = std::numeric_limits<std::uint32_t>::max();
        const auto opcode = in.Compact();
        const auto type = in.Compact();
        const auto id = in.Compact();
        record.flags = in.Compact();
        const auto registerValue = in.Compact();
        const auto shape = in.Compact();
        const auto arguments = shape >> 1u;
        if (opcode >= static_cast<std::uint64_t>(IrOpcode::Count) || type >= (static_cast<std::uint64_t>(IrType::ImageAddress) << 1u) || id > Word || (registerValue >> 4u) > Word || (registerValue & 0xfu) > static_cast<std::uint64_t>(RegisterBank::UserData) || arguments > in.Remaining()) {
            in.Fail();
            return;
        }
        record.opcode = static_cast<IrOpcode>(opcode);
        record.type = static_cast<IrType>(type);
        record.id = static_cast<std::uint32_t>(id);
        record.registerValue = {static_cast<RegisterBank>(registerValue & 0xfu), static_cast<std::uint32_t>(registerValue >> 4u)};
        record.hasImmediate = (shape & 1u) != 0u;
        if (record.hasImmediate) record.immediate = in.Compact();
        record.arguments.resize(static_cast<std::size_t>(arguments));
        for (auto& argument : record.arguments) {
            const auto code = in.Compact();
            if (code == 0u) {
                argument = NoPlanIndex;
                continue;
            }
            const auto zigzag = code - 1u;
            const auto delta = static_cast<std::int64_t>(zigzag >> 1u) ^ -static_cast<std::int64_t>(zigzag & 1u);
            const auto base = static_cast<std::int64_t>(current);
            const auto limit = static_cast<std::int64_t>(records.size());
            if (delta < -base || delta >= limit - base) {
                in.Fail();
                return;
            }
            argument = static_cast<std::uint32_t>(base + delta);
        }
        if (record.opcode == IrOpcode::Phi) {
            record.phiBlocks.resize(record.arguments.size());
            for (auto& block : record.phiBlocks) {
                const auto index = in.Compact();
                block = index < blockIds.size() ? static_cast<std::uint32_t>(index) : NoPlanIndex;
                if (block == NoPlanIndex) in.Fail();
            }
        }
        ++current;
    });
    if (!reader.Ok()) return false;
    bool valid = true;
    const auto checkIndex = [&](std::uint32_t index) -> std::uint32_t {
        if (index == NoPlanIndex) return NoPlanIndex;
        if (index >= records.size()) {
            valid = false;
            return NoPlanIndex;
        }
        return index;
    };
    reader.List(plan.memoryInfo, 79, decodeMemoryInfo);
    std::vector<std::array<std::uint32_t, 8>> sourceDwordIds;
    reader.List(plan.descriptorSources, 82, [&](Reader& in, DescriptorSource& source) {
        std::array<std::uint32_t, 8> dwords{};
        for (auto& dword : dwords) dword = checkIndex(in.Get<std::uint32_t>());
        sourceDwordIds.push_back(dwords);
        in.Value(source.dwordCount);
        const bool table = in.Get<bool>();
        TableColumn column;
        in.Value(column.heapSource);
        in.Value(column.stride);
        in.Value(column.addend);
        in.Value(column.offset);
        in.Value(column.dwordCount);
        in.Value(column.maxKey);
        in.Value(column.sampler);
        in.Value(column.address);
        in.Value(column.buffer);
        in.List(column.keyDomains, 13, [](Reader& domains, KeyDomain& domain) {
            domains.Value(domain.source);
            domains.Value(domain.offset);
            domains.Value(domain.stride);
            domains.Value(domain.value);
        });
        in.Value(column.unkeyed);
        in.Value(column.indirect);
        in.Value(column.laneKey);
        in.Value(column.implicitDerivatives);
        in.Value(column.indirectOffset);
        in.Value(column.indirectImmediate);
        in.List(column.pointerHops, 8, [](Reader& hops, PointerHop& hop) {
            hops.Value(hop.offset);
            hops.Value(hop.immediate);
        });
        in.List(column.pointerChases, 64, [](Reader& chases, PointerChase& chase) {
            chases.Value(chase.offset);
            chases.Value(chase.immediate);
            chases.Value(chase.readOffset);
            chases.Value(chase.readImmediate);
            chases.Value(chase.readHighImmediate);
            chases.Value(chase.direct);
            for (auto& edit : chase.edits) {
                chases.Value(edit.shift);
                chases.Value(edit.mask);
                chases.Value(edit.bits);
            }
        });
        in.Value(column.pointerChaseDepth);
        in.Value(column.foldedAddend);
        in.Value(column.foldedCarry);
        in.Value(column.selected);
        in.Value(column.selection);
        in.Value(column.pointerKeyed);
        in.Value(column.dynamic);
        source.tableColumn = table ? std::optional(std::move(column)) : std::nullopt;
        in.Values(source.requiredBlocks);
    });
    std::vector<std::uint32_t> conditionIds;
    reader.List(plan.controlFlow, 36, [&](Reader& in, ResourceBlock& block) {
        conditionIds.push_back(checkIndex(in.Get<std::uint32_t>()));
        in.Values(block.successors);
        in.Values(block.sources);
        in.Values(block.images);
        in.Values(block.flatSlots);
    });
    reader.Values(plan.materializationSources);
    std::vector<std::uint32_t> srtReadIds;
    reader.List(plan.srtReads, 8, [&](Reader& in, SrtRead& read) {
        srtReadIds.push_back(checkIndex(in.Get<std::uint32_t>()));
        in.Value(read.flatOffset);
    });
    reader.Values(plan.guardedSrtSlots);
    reader.Value(plan.srtGuardOffset);
    reader.Values(plan.cleanFlatSlots);
    reader.Values(plan.pureFlatSlots);
    reader.Value(plan.denseValueIds);
    reader.Value(plan.requiresSpecializationMemory);
    reader.Value(plan.srtPlanComplete);
    reader.Value(plan.resourceTrackingComplete);
    decodeShaderInfo(reader, plan.info);
    auto& fill = plan.uniformFill.fill;
    reader.Value(fill.kind);
    reader.Value(fill.resource);
    for (auto& stride : fill.groupStride) reader.Value(stride);
    reader.Value(fill.words);
    reader.Value(fill.value);
    std::array<std::uint32_t, 4> uniformFillIds{};
    for (auto& value : uniformFillIds) value = checkIndex(reader.Get<std::uint32_t>());
    if (!valid || !reader.Done() || fill.words > plan.uniformFill.values.size()) return false;
    const auto knownSource = [&](std::uint32_t source) { return source < plan.descriptorSources.size(); };
    if (!std::ranges::all_of(plan.descriptorSources, [&](const DescriptorSource& source) { return std::ranges::all_of(source.requiredBlocks, [&](std::uint32_t block) { return block < plan.controlFlow.size(); }); })) return false;
    if (!std::ranges::all_of(plan.materializationSources, knownSource)) return false;
    if (!std::ranges::all_of(plan.descriptorSources, [&](const DescriptorSource& source) { return source.dwordCount <= source.dwords.size() && (!source.tableColumn.has_value() || (knownSource(source.tableColumn->heapSource) && (!source.tableColumn->selected || knownSource(source.tableColumn->selection)) && std::ranges::all_of(source.tableColumn->keyDomains, [&](const KeyDomain& domain) { return knownSource(domain.source); }))); })) return false;
    for (const auto& source : plan.descriptorSources) {
        if (!source.tableColumn.has_value()) continue;
        const auto& column = *source.tableColumn;
        if (column.buffer && (column.sampler || column.dwordCount != 4u)) return false;
        if (column.laneKey && column.dwordCount != 8u) return false;
        const auto& parent = plan.descriptorSources[column.heapSource].tableColumn;
        if (parent.has_value() && (column.buffer || column.address || column.indirect || !parent->buffer || !parent->indirect || plan.descriptorSources[parent->heapSource].tableColumn.has_value())) return false;
        if (column.pointerKeyed && (!column.indirect || column.buffer || parent.has_value())) return false;
        if (column.pointerChases.empty() != (column.pointerChaseDepth == 0u) || column.pointerChaseDepth > MaxPointerChaseDepth || (column.pointerChaseDepth != 0u && !column.pointerKeyed)) return false;
        if (std::ranges::any_of(column.pointerChases, [](const PointerChase& chase) { return chase.readHighImmediate % sizeof(std::uint32_t) != 0u || chase.readHighImmediate == (chase.direct ? chase.immediate : chase.readImmediate); })) return false;
        if (std::ranges::any_of(column.pointerChases, [](const PointerChase& chase) { return chase.direct && (chase.immediate % sizeof(std::uint32_t) != 0u || chase.readOffset != 0u || chase.readImmediate != 0u || chase.edits != std::array<DescriptorWordEdit, 4>{}); })) return false;
        if (std::ranges::any_of(column.pointerChases, [](const PointerChase& chase) { return std::ranges::any_of(chase.edits, [](const DescriptorWordEdit& edit) { return edit.shift > 31u; }); })) return false;
    }
    if (!std::ranges::all_of(plan.info.buffers, [&](const BufferResource& buffer) { return knownSource(buffer.source); })) return false;
    if (!std::ranges::all_of(plan.info.images, [&](const ImageResource& image) { return knownSource(image.source); })) return false;
    if (!std::ranges::all_of(plan.info.samplers, [&](const SamplerResource& sampler) { return knownSource(sampler.source); })) return false;
    bool blocksValid = true;
    for (std::size_t index = 0; index < plan.controlFlow.size(); ++index) {
        const auto& block = plan.controlFlow[index];
        if ((conditionIds[index] != NoPlanIndex && block.successors.size() != 2u) ||
            !std::ranges::all_of(block.successors, [&](std::uint32_t successor) { return successor < plan.controlFlow.size(); }) ||
            !std::ranges::all_of(block.sources, knownSource) ||
            !std::ranges::all_of(block.images, [&](std::uint32_t image) { return image < plan.info.images.size(); }) ||
            !std::ranges::all_of(block.flatSlots, [&](std::uint32_t slot) { return slot < plan.srtReads.size(); })) {
            blocksValid = false;
            break;
        }
    }
    if (!blocksValid) return false;
    const bool keepIr = std::getenv("APS5_VERIFY_SRT_COMPACT") != nullptr;
    bool recordsDense = true;
    bool hasIdentity = false;
    for (std::size_t index = 0; index < records.size(); ++index) {
        if (records[index].id != index) recordsDense = false;
        if (records[index].opcode == IrOpcode::Identity) hasIdentity = true;
    }
    if (plan.denseValueIds && !recordsDense) plan.denseValueIds = false;
    bool directCompact = !keepIr && plan.denseValueIds && !hasIdentity && !records.empty() && records.size() < CompactResourcePlan::NoValue;
    if (directCompact) {
        for (const auto& record : records) {
            if (record.arguments.size() > 0xffu || std::ranges::any_of(record.arguments, [](std::uint32_t arg) { return arg == NoPlanIndex; })) {
                directCompact = false;
                break;
            }
        }
    }
    if (directCompact) {
        for (std::size_t source = 0; source < plan.descriptorSources.size(); ++source) {
            for (std::uint32_t dword = 0; dword < plan.descriptorSources[source].dwordCount; ++dword) {
                if (sourceDwordIds[source][dword] == NoPlanIndex) {
                    directCompact = false;
                    break;
                }
            }
            if (!directCompact) break;
        }
    }
    if (directCompact && std::ranges::any_of(srtReadIds, [](std::uint32_t id) { return id == NoPlanIndex; })) directCompact = false;
    if (directCompact) {
        CompactResourcePlan compact;
        compact.phiBlockIds = std::move(blockIds);
        compact.values.reserve(records.size());
        std::size_t totalArgs = 0;
        std::size_t totalPhiBlocks = 0;
        for (const auto& record : records) {
            totalArgs += record.arguments.size();
            if (record.opcode == IrOpcode::Phi) totalPhiBlocks += record.phiBlocks.size();
        }
        compact.arguments.reserve(totalArgs);
        compact.phiBlocks.reserve(totalPhiBlocks);
        for (const auto& record : records) {
            CompactPlanValue entry;
            entry.immediate = record.immediate;
            entry.flags = record.flags;
            entry.firstArgument = static_cast<std::uint32_t>(compact.arguments.size());
            entry.registerIndex = record.registerValue.index;
            entry.type = record.type;
            entry.opcode = record.opcode;
            entry.argumentCount = static_cast<std::uint8_t>(record.arguments.size());
            entry.registerBank = static_cast<std::uint8_t>(record.registerValue.bank);
            entry.hasImmediate = record.hasImmediate;
            compact.arguments.insert(compact.arguments.end(), record.arguments.begin(), record.arguments.end());
            if (record.opcode == IrOpcode::Phi) {
                entry.firstPhiBlock = static_cast<std::uint32_t>(compact.phiBlocks.size());
                compact.phiBlocks.insert(compact.phiBlocks.end(), record.phiBlocks.begin(), record.phiBlocks.end());
            }
            compact.values.push_back(entry);
        }
        compact.sourceDwords.resize(plan.descriptorSources.size() * 8u, CompactResourcePlan::NoValue);
        for (std::size_t source = 0; source < plan.descriptorSources.size(); ++source) {
            for (std::size_t dword = 0; dword < 8u; ++dword) compact.sourceDwords[source * 8u + dword] = sourceDwordIds[source][dword];
        }
        compact.srtReads = std::move(srtReadIds);
        compact.conditions = std::move(conditionIds);
        compact.uniformFillValues = uniformFillIds;
        plan.compact = std::move(compact);
        return true;
    }
    plan.blockStorage.reserve(blockIds.size());
    for (const auto id : blockIds) plan.blockStorage.push_back(std::make_unique<IrBlock>(id));
    plan.valueStorage.Reserve(records.size());
    for (const auto& record : records) {
        auto* value = plan.valueStorage.Create(record.opcode, record.type, record.id);
        value->SetFlags(record.flags);
        if (record.hasImmediate) value->SetImmediateU64(record.immediate);
        value->SetRegister(record.registerValue);
    }
    const auto valueAt = [&](std::uint32_t index) -> IrValue* {
        return index == NoPlanIndex ? nullptr : &plan.valueStorage[index];
    };
    for (std::size_t index = 0; index < records.size(); ++index) {
        const auto& record = records[index];
        auto& value = plan.valueStorage[index];
        std::vector<IrValue*> arguments;
        std::vector<IrBlock*> phiBlocks;
        arguments.reserve(record.arguments.size());
        for (std::size_t operand = 0; operand < record.arguments.size(); ++operand) {
            arguments.push_back(valueAt(record.arguments[operand]));
            if (value.IsPhi()) phiBlocks.push_back(plan.blockStorage[record.phiBlocks[operand]].get());
        }
        value.SetDetachedOperands(std::move(arguments), std::move(phiBlocks));
    }
    for (std::size_t source = 0; source < plan.descriptorSources.size(); ++source) {
        for (std::size_t dword = 0; dword < 8u; ++dword) plan.descriptorSources[source].dwords[dword] = valueAt(sourceDwordIds[source][dword]);
    }
    for (std::size_t index = 0; index < plan.controlFlow.size(); ++index) plan.controlFlow[index].condition = valueAt(conditionIds[index]);
    for (std::size_t slot = 0; slot < plan.srtReads.size(); ++slot) plan.srtReads[slot].value = valueAt(srtReadIds[slot]);
    for (std::size_t index = 0; index < plan.uniformFill.values.size(); ++index) plan.uniformFill.values[index] = valueAt(uniformFillIds[index]);
    ResourceMaterializer::CompactPlan(plan);
    return true;
}

constexpr std::string_view NeutralSwitches[] = {
    "APS5_PROFILE_DRAW",
    "APS5_SHADER_CACHE_NO_PRUNE",
    "APS5_SHADER_CACHE_MAX_MB",
    "APS5_DUMP_IR",
    "APS5_DUMP_SPIRV",
    "APS5_KEEP_SPECIALIZED_MIB",
    "APS5_NO_CODE_HASH_KEY",
    "APS5_NO_FAILURE_MEMO",
    "APS5_NO_MAPPED_SPECIALIZED",
    "APS5_NO_SHADER_CACHE_ZSTD",
    "APS5_NO_PERF_FRONTEND_PAIR",
    "APS5_NO_PERF_DISK_PLANS",
    "APS5_NO_PERF_DOM_INTERSECTION",
    "APS5_NO_PERF_ITERATION_SELECTION",
    "APS5_NO_PERF_LAYOUT_PAIR",
    "APS5_NO_RESULT_MEMO",
    "APS5_NO_RESULT_MEMO_GROWTH",
    "APS5_NO_SHARED_RESULT_BINDINGS",
    "APS5_NO_SPECIALIZED_CACHE",
    "APS5_NO_TABLE_RESOLUTION_REUSE",
    "APS5_NO_TABLE_SNAPSHOT_REUSE",
    "APS5_RESOURCE_PLAN_MB",
    "APS5_RESULT_MEMO_MB",
    "APS5_SPIRV_MATERIALIZED_MB",
    "APS5_TRACE_SPECIALIZATION_VARIANTS",
    "APS5_VERIFY_SHADER_REUSE",
    "APS5_VERIFY_TABLE_RESOLUTION_REUSE",
};

std::vector<std::byte> switchKeyFor(const std::function<const char*(const char*)>& environment) {
    std::vector<std::byte> bytes;
    Writer writer(bytes);
    for (const auto name : Generated::RecompilerSwitches) {
        if (std::find(std::begin(NeutralSwitches), std::end(NeutralSwitches), name) != std::end(NeutralSwitches)) continue;
        const std::string text(name);
        const char* value = environment(text.c_str());
        if (value == nullptr) continue;
        if (name == PipelineSpecialization::RuntimeDescriptorFieldsSwitch) {
            if (!PipelineSpecialization::SwitchValueOn(value)) continue;
            value = "1";
        }
        if (name == PipelineSpecialization::RuntimeGraphicsFieldsSwitch) {
            value = PipelineSpecialization::RuntimeGraphicsFieldsValue(value);
            if (value == nullptr) continue;
        }
        writer.Text(text);
        writer.Text(value);
    }
    return bytes;
}

const std::vector<std::byte>& switchKey() {
    static const auto key = switchKeyFor([](const char* name) -> const char* { return std::getenv(name); });
    return key;
}

constexpr std::string_view PipelineCachePrefix = "vk-pipelines-";
constexpr std::string_view PipelineCacheExtension = ".bin";
constexpr std::string_view SeedMarkerSuffix = ".seeded";

std::string hex(std::uint64_t value) {
    char text[17];
    std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(value));
    return text;
}

std::vector<std::byte> wrapEntry(std::span<const std::byte> key, std::span<const std::byte> fixed, std::span<const std::byte> payload, std::uint64_t frontVersion = FrontVersion(), std::uint32_t format = FormatVersion) {
    FileHeader header{FileMagic, EntryLayoutVersion, format, 0u, SourceVersion(), frontVersion, key.size(), fixed.size(), payload.size(), 0u, HashBytes(fixed), HashBytes(payload)};
    header.keyHash = entryKeyHash(header, key);
    const auto fixedOffset = FixedOffset(key.size());
    const auto payloadOffset = AlignEntry(fixedOffset + fixed.size());
    std::vector<std::byte> file(payloadOffset + payload.size());
    std::memcpy(file.data(), &header, sizeof(header));
    std::memcpy(file.data() + sizeof(header), key.data(), key.size());
    if (!fixed.empty()) std::memcpy(file.data() + fixedOffset, fixed.data(), fixed.size());
    if (!payload.empty()) std::memcpy(file.data() + payloadOffset, payload.data(), payload.size());
    return file;
}

std::vector<std::byte> wrapEntry(std::span<const std::byte> key, std::span<const std::byte> payload) {
    return wrapEntry(key, {}, payload);
}

LoadStatus unwrapEntry(std::span<const std::byte> file, std::span<const std::byte> key, std::span<const std::byte>& fixed, std::span<const std::byte>& payload, std::vector<std::byte>* stablePayload = nullptr) {
    if (file.size() < sizeof(FileHeader)) return LoadStatus::Rejected;
    FileHeader header;
    std::memcpy(&header, file.data(), sizeof(header));
    if (header.magic != FileMagic || header.layout != EntryLayoutVersion || header.reserved != 0u || header.sourceVersion != SourceVersion()) return LoadStatus::Rejected;
    const auto body = file.size() - sizeof(header);
    if (header.keyBytes > body || header.fixedBytes > body) return LoadStatus::Rejected;
    const auto fixedOffset = FixedOffset(static_cast<std::size_t>(header.keyBytes));
    if (fixedOffset > file.size() || header.fixedBytes > file.size() - fixedOffset) return LoadStatus::Rejected;
    const auto payloadOffset = AlignEntry(fixedOffset + static_cast<std::size_t>(header.fixedBytes));
    if (payloadOffset > file.size() || header.payloadBytes > file.size() - payloadOffset) return LoadStatus::Rejected;
    const auto storedKey = file.subspan(sizeof(header), static_cast<std::size_t>(header.keyBytes));
    fixed = file.subspan(fixedOffset, static_cast<std::size_t>(header.fixedBytes));
    payload = file.subspan(payloadOffset, static_cast<std::size_t>(header.payloadBytes));
    const auto zero = [](std::span<const std::byte> bytes) { return std::ranges::all_of(bytes, [](std::byte value) { return value == std::byte{0}; }); };
    if (!zero(file.subspan(sizeof(header) + storedKey.size(), fixedOffset - sizeof(header) - storedKey.size())) || !zero(file.subspan(fixedOffset + fixed.size(), payloadOffset - fixedOffset - fixed.size()))) return LoadStatus::Rejected;
    if (entryKeyHash(header, storedKey) != header.keyHash) return LoadStatus::Rejected;
    if (storedKey.size() != key.size() || !std::equal(storedKey.begin(), storedKey.end(), key.begin())) return LoadStatus::KeyMismatch;
    if (HashBytes(fixed) != header.fixedHash) return LoadStatus::Rejected;
    if (header.format != FormatVersion) return LoadStatus::Rejected;
    if (header.frontVersion != FrontVersion()) return LoadStatus::Stale;
    if (stablePayload != nullptr) {
        stablePayload->assign(payload.begin(), payload.end());
        payload = *stablePayload;
    }
    if (HashBytes(payload) != header.payloadHash) return fixed.empty() ? LoadStatus::Rejected : LoadStatus::Stale;
    return LoadStatus::Loaded;
}

LoadStatus unwrapEntry(std::span<const std::byte> file, std::span<const std::byte> key, std::span<const std::byte>& payload) {
    std::span<const std::byte> fixed;
    return unwrapEntry(file, key, fixed, payload);
}

std::vector<std::byte> encodeFixedPart(const SpirvContentHash& input, std::span<const std::uint32_t> words);
bool decodeFixedPart(std::span<const std::byte> fixed, SpirvContentHash& input, SharedSpirv& words, bool checkSeal, std::shared_ptr<const void> mappedOwner);

LoadStatus missWhenStale(LoadStatus status) {
    return status == LoadStatus::Stale ? LoadStatus::KeyMismatch : status;
}

std::uint64_t finalStepSeal(const SpirvContentHash& input, const SpirvContentHash& output) {
    const std::array<std::uint32_t, 8> words{static_cast<std::uint32_t>(input.low), static_cast<std::uint32_t>(input.low >> 32u), static_cast<std::uint32_t>(input.high), static_cast<std::uint32_t>(input.high >> 32u),
                                             static_cast<std::uint32_t>(output.low), static_cast<std::uint32_t>(output.low >> 32u), static_cast<std::uint32_t>(output.high), static_cast<std::uint32_t>(output.high >> 32u)};
    return HashSpirvWords(words, 0x5eed5ea100000001ull);
}

std::vector<std::byte> encodeFixedPart(const SpirvContentHash& input, std::span<const std::uint32_t> words) {
    std::vector<std::byte> fixed;
    fixed.reserve(words.size() * sizeof(std::uint32_t) + 32);
    Writer writer(fixed);
    writer.Value(input.low);
    writer.Value(input.high);
    writer.Value(finalStepSeal(input, {HashSpirvWords(words, 0x5eed5a1d00000001ull), HashSpirvWords(words, 0x5eed5a1d00000002ull)}));
    writer.Values(words);
    return fixed;
}

bool decodeFixedPart(std::span<const std::byte> fixed, SpirvContentHash& input, SharedSpirv& words, bool checkSeal, std::shared_ptr<const void> mappedOwner) {
    Reader reader(fixed, std::move(mappedOwner), true);
    reader.Value(input.low);
    reader.Value(input.high);
    const auto seal = reader.Get<std::uint64_t>();
    words = reader.Words();
    if (!reader.Done()) return false;
    if (!checkSeal) return true;
    const auto stored = words.Words();
    return seal == finalStepSeal(input, {HashSpirvWords(stored, 0x5eed5a1d00000001ull), HashSpirvWords(stored, 0x5eed5a1d00000002ull)});
}

bool completeSpirvModule(std::span<const std::uint32_t> words) {
    if (words.size() < 5u || words[0] != spv::MagicNumber) return false;
    try {
        for (std::size_t cursor = 5; cursor < words.size();) cursor += SpirvInstructions::InstructionWordCount(words, cursor);
    } catch (const std::runtime_error&) {
        return false;
    }
    return true;
}

constexpr std::uint32_t CompleteModule = 1u;
constexpr std::uint32_t DeclaresLockTable = 2u;

std::vector<std::byte> encodeVariantFixedPart(const CompiledVariant& variant) {
    std::vector<std::byte> fixed;
    Writer writer(fixed);
    writer.Value(variant.finalStepInput.low);
    writer.Value(variant.finalStepInput.high);
    writer.Value(finalStepSeal(variant.finalStepInput, variant.artifact.spirv.ContentHash()));
    std::uint32_t flags = 0;
    {
        const auto words = variant.artifact.spirv.Words();
        if (completeSpirvModule(words)) {
            flags |= CompleteModule;
            if (variant.atomicLockTable.has_value() ? *variant.atomicLockTable : DeclaresAtomicLockTable(words)) flags |= DeclaresLockTable;
        }
    }
    writer.Value(flags);
    writer.Spirv(variant.artifact.spirv, true);
    return fixed;
}

bool intactSpirv(const SharedSpirv& spirv) {
    if (!spirv.Compressed()) return true;
    try {
        return !spirv.Words().empty();
    } catch (const std::runtime_error&) {
        return false;
    }
}

std::vector<std::byte> encodeMetadata(const CompiledVariant& variant) {
    std::vector<std::byte> payload;
    payload.reserve(4096);
    Writer writer(payload);
    encodeArtifact(writer, variant.artifact, false);
    encodeInfo(writer, variant.info);
    encodeAllocation(writer, variant.bindings);
    return payload;
}

class PatchFile {
public:
    explicit PatchFile(const std::filesystem::path& path) {
#ifdef _WIN32
        std::error_code error;
        const auto native = NativeCachePath_nid_no_patch(path, error);
        if (error) return;
        handle = CreateFileW(native.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
#else
        descriptor = open(path.c_str(), O_RDWR | O_CLOEXEC);
#endif
    }
    PatchFile(const PatchFile&) = delete;
    PatchFile& operator=(const PatchFile&) = delete;
    ~PatchFile() {
#ifdef _WIN32
        if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
#else
        if (descriptor >= 0) close(descriptor);
#endif
    }

    [[nodiscard]] bool Open() const {
#ifdef _WIN32
        return handle != INVALID_HANDLE_VALUE;
#else
        return descriptor >= 0;
#endif
    }

    [[nodiscard]] std::optional<std::uint64_t> Size() const {
#ifdef _WIN32
        LARGE_INTEGER length{};
        if (!GetFileSizeEx(handle, &length) || length.QuadPart < 0) return std::nullopt;
        return static_cast<std::uint64_t>(length.QuadPart);
#else
        struct stat status{};
        if (fstat(descriptor, &status) != 0 || status.st_size < 0) return std::nullopt;
        return static_cast<std::uint64_t>(status.st_size);
#endif
    }

    [[nodiscard]] bool Read(std::uint64_t offset, std::span<std::byte> bytes) const {
        for (std::size_t done = 0; done < bytes.size();) {
            const auto chunk = std::min<std::size_t>(bytes.size() - done, std::size_t{1} << 30u);
#ifdef _WIN32
            OVERLAPPED at{};
            at.Offset = static_cast<DWORD>(offset + done);
            at.OffsetHigh = static_cast<DWORD>((offset + done) >> 32u);
            DWORD read = 0;
            if (!ReadFile(handle, bytes.data() + done, static_cast<DWORD>(chunk), &read, &at) || read == 0) return false;
#else
            const auto read = pread(descriptor, bytes.data() + done, chunk, static_cast<off_t>(offset + done));
            if (read <= 0) return false;
#endif
            done += static_cast<std::size_t>(read);
        }
        return true;
    }

    [[nodiscard]] bool Write(std::uint64_t offset, std::span<const std::byte> bytes) const {
        for (std::size_t done = 0; done < bytes.size();) {
            const auto chunk = std::min<std::size_t>(bytes.size() - done, std::size_t{1} << 30u);
#ifdef _WIN32
            OVERLAPPED at{};
            at.Offset = static_cast<DWORD>(offset + done);
            at.OffsetHigh = static_cast<DWORD>((offset + done) >> 32u);
            DWORD written = 0;
            if (!WriteFile(handle, bytes.data() + done, static_cast<DWORD>(chunk), &written, &at) || written == 0) return false;
#else
            const auto written = pwrite(descriptor, bytes.data() + done, chunk, static_cast<off_t>(offset + done));
            if (written <= 0) return false;
#endif
            done += static_cast<std::size_t>(written);
        }
        return true;
    }

private:
#ifdef _WIN32
    HANDLE handle = INVALID_HANDLE_VALUE;
#else
    int descriptor = -1;
#endif
};

std::function<void(const std::filesystem::path&)>& refreshProbe() {
    static std::function<void(const std::filesystem::path&)> probe;
    return probe;
}

std::optional<std::uint64_t> refreshEntry(const std::filesystem::path& path, std::span<const std::byte> key, std::span<const std::byte> fixed, std::span<const std::byte> payload) {
    FileHeader current{};
    std::uint64_t written = sizeof(FileHeader);
    {
        PatchFile file(path);
        if (!file.Open()) return std::nullopt;
        FileHeader header{};
        if (!file.Read(0, std::as_writable_bytes(std::span(&header, 1)))) return std::nullopt;
        if (header.magic != FileMagic || header.layout != EntryLayoutVersion || header.reserved != 0u || header.sourceVersion != SourceVersion() || header.keyBytes != key.size() || header.fixedBytes != fixed.size() || header.fixedHash != HashBytes(fixed)) return std::nullopt;
        const auto fixedOffset = FixedOffset(key.size());
        const auto payloadOffset = AlignEntry(fixedOffset + fixed.size());
        const auto size = file.Size();
        if (!size || *size < payloadOffset + header.payloadBytes) return std::nullopt;
        std::vector<std::byte> stored(std::max(key.size(), std::max(fixed.size(), payload.size())));
        const auto matches = [&](std::uint64_t offset, std::span<const std::byte> expected) {
            const auto bytes = std::span(stored).first(expected.size());
            return file.Read(offset, bytes) && std::ranges::equal(bytes, expected);
        };
        if (!matches(sizeof(FileHeader), key) || !matches(fixedOffset, fixed)) return std::nullopt;
        const bool samePayload = header.payloadBytes == payload.size() && header.payloadHash == HashBytes(payload) && matches(payloadOffset, payload);
        if (!samePayload) {
            if (!file.Write(payloadOffset, payload)) return std::nullopt;
            written += payload.size();
        }
        current = header;
        current.format = FormatVersion;
        current.frontVersion = FrontVersion();
        current.payloadBytes = payload.size();
        current.payloadHash = HashBytes(payload);
        current.keyHash = entryKeyHash(current, key);
        if (const auto& probe = refreshProbe()) probe(path);
        if (!file.Write(0, std::as_bytes(std::span(&current, 1)))) return std::nullopt;
    }
    PatchFile published(path);
    FileHeader onPath{};
    if (!published.Open() || !published.Read(0, std::as_writable_bytes(std::span(&onPath, 1))) || std::memcmp(&onPath, &current, sizeof(current)) != 0) return std::nullopt;
    return written;
}

std::atomic<unsigned> runningWriters{0};

class KeyFolderLock {
public:
    KeyFolderLock() = default;
    KeyFolderLock(const std::filesystem::path& path, bool exclusive, bool wait) {
        Acquire(path, exclusive, wait);
    }
    ~KeyFolderLock() { Release(); }
    KeyFolderLock(const KeyFolderLock&) = delete;
    KeyFolderLock& operator=(const KeyFolderLock&) = delete;

    bool Acquire(const std::filesystem::path& path, bool exclusive, bool wait) {
        Release();
        busy = false;
#ifdef _WIN32
        handle = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE,
                             FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE) return false;
        OVERLAPPED overlapped{};
        const DWORD flags = (exclusive ? LOCKFILE_EXCLUSIVE_LOCK : 0u) | (wait ? 0u : LOCKFILE_FAIL_IMMEDIATELY);
        if (!LockFileEx(handle, flags, 0, 1, 0, &overlapped)) {
            busy = GetLastError() == ERROR_LOCK_VIOLATION;
            CloseHandle(handle);
            handle = INVALID_HANDLE_VALUE;
            return false;
        }
        return true;
#else
        descriptor = ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
        if (descriptor < 0) return false;
        const int flags = (exclusive ? LOCK_EX : LOCK_SH) | (wait ? 0 : LOCK_NB);
        int result = -1;
        do {
            result = ::flock(descriptor, flags);
        } while (result != 0 && errno == EINTR);
        if (result != 0) {
            busy = errno == EWOULDBLOCK;
            ::close(descriptor);
            descriptor = -1;
            return false;
        }
        return true;
#endif
    }

    void Release() {
#ifdef _WIN32
        if (handle == INVALID_HANDLE_VALUE) return;
        OVERLAPPED overlapped{};
        UnlockFileEx(handle, 0, 1, 0, &overlapped);
        CloseHandle(handle);
        handle = INVALID_HANDLE_VALUE;
#else
        if (descriptor < 0) return;
        ::flock(descriptor, LOCK_UN);
        ::close(descriptor);
        descriptor = -1;
#endif
    }

    [[nodiscard]] bool Held() const {
#ifdef _WIN32
        return handle != INVALID_HANDLE_VALUE;
#else
        return descriptor >= 0;
#endif
    }

    [[nodiscard]] bool Busy() const { return busy; }

private:
    bool busy = false;
#ifdef _WIN32
    HANDLE handle = INVALID_HANDLE_VALUE;
#else
    int descriptor = -1;
#endif
};

std::filesystem::path KeyLockPath(const std::filesystem::path& folder) {
    return folder.parent_path() / (folder.filename().native() + std::filesystem::path(".lock").native());
}

class DiskStore {
public:
    explicit DiskStore(bool stopped) {
        const auto root = ShaderCacheDirectory();
        if (root.empty()) return;
        this->root = root;
        directory = root / hex(SourceVersion());
        discoverPrebuilt();
        stopping = stopped;
        if (stopping) return;
        acquireActiveLock();
        writer = Libc::StartHostThread([this] { run(); });
        runningWriters.fetch_add(1, std::memory_order_acq_rel);
    }

    [[nodiscard]] bool Enabled() const { return !directory.empty(); }
    [[nodiscard]] const std::filesystem::path& Directory() const { return directory; }

    LoadStatus Find(std::span<const std::byte> key, CompiledVariant& variant, bool nonConstantImageOffsets) {
        if (loadPrebuilt(key, variant, nonConstantImageOffsets)) return LoadStatus::Loaded;
        return load(key, [&](std::span<const std::byte> file, std::shared_ptr<const void> owner) {
            const bool mapped = owner != nullptr;
            return DecodeEntry(file, key, variant, std::move(owner), mapped);
        }, hits, misses, loadFailures);
    }

    bool LoadPlan(std::span<const std::byte> key, IrResourcePlan& plan) {
        return load(key, [&](std::span<const std::byte> file, std::shared_ptr<const void>) { return missWhenStale(DecodePlanEntry(file, key, plan)); }, planHits, planMisses, planLoadFailures) == LoadStatus::Loaded;
    }

    void NoteFrontEndChange(bool reused) {
        (reused ? frontReused : frontRebuilt).fetch_add(1, std::memory_order_relaxed);
    }

    void NoteReuseCheck(bool mismatch) {
        reuseChecks.fetch_add(1, std::memory_order_relaxed);
        if (mismatch) reuseMismatches.fetch_add(1, std::memory_order_relaxed);
    }

    std::shared_ptr<const IrResourcePlan> LoadSharedPlan(std::span<const std::byte> key, std::uint64_t shaderHash) {
        std::shared_ptr<const IrResourcePlan> plan;
        load(key, [&](std::span<const std::byte> file, std::shared_ptr<const void>) {
            std::span<const std::byte> payload;
            const auto status = unwrapEntry(file, key, payload);
            if (status != LoadStatus::Loaded) return missWhenStale(status);
            plan = sharedPlans().Get(payload, shaderHash);
            return plan != nullptr ? LoadStatus::Loaded : LoadStatus::Rejected;
        }, planHits, planMisses, planLoadFailures);
        return plan;
    }

    void Store(std::vector<std::byte> key, std::shared_ptr<const CompiledVariant> variant) {
        enqueue({std::move(key), std::move(variant), nullptr});
    }

    void StorePlan(std::vector<std::byte> key, std::shared_ptr<const IrResourcePlan> plan) {
        enqueue({std::move(key), nullptr, std::move(plan)});
    }

    LoadStatus FindSpecialized(std::span<const std::byte> key, SharedSpirv& words, SpirvContentHash& input, bool* pending, std::size_t expectedWords) {
        if (pending != nullptr) *pending = false;
        std::shared_ptr<const SpecializedWords> queued;
        {
            std::lock_guard lock(mutex);
            if (const auto found = pendingWords.find(key); found != pendingWords.end()) queued = found->second;
        }
        if (queued != nullptr && (expectedWords == 0 || queued->words.size() == expectedWords)) {
            words = queued->words;
            input = queued->input;
            specializedHits.fetch_add(1, std::memory_order_relaxed);
            if (pending != nullptr) *pending = true;
            return LoadStatus::Loaded;
        }
        return load(key, [&](std::span<const std::byte> file, std::shared_ptr<const void> owner) {
            std::span<const std::byte> fixed;
            std::span<const std::byte> payload;
            const auto status = unwrapEntry(file, key, fixed, payload);
            if (status != LoadStatus::Loaded && status != LoadStatus::Stale) return status;
            if (!payload.empty() || !decodeFixedPart(fixed, input, words, status == LoadStatus::Stale, MapsSpecialized() ? std::move(owner) : nullptr) || words.size() < 5u) return LoadStatus::Rejected;
            if (expectedWords != 0 && words.size() != expectedWords) return LoadStatus::Rejected;
            return status;
        }, specializedHits, specializedMisses, specializedLoadFailures, expectedWords != 0 ? SpecializedEntryBytes(key.size(), expectedWords) : 0);
    }

    void StoreSpecialized(std::vector<std::byte> key, std::vector<std::uint32_t> words, SpirvContentHash input) {
        enqueue({std::move(key), nullptr, nullptr, std::make_shared<const SpecializedWords>(SpecializedWords{std::move(words), input})});
    }

    void noteRefresh(std::uint64_t written) {
        refreshes.fetch_add(1, std::memory_order_relaxed);
        bytesWritten.fetch_add(written, std::memory_order_relaxed);
    }

    void NoteSpecializedFrontEndChange(bool reused) {
        (reused ? specializedReused : specializedRebuilt).fetch_add(1, std::memory_order_relaxed);
    }

    std::shared_ptr<const CompiledVariant> Refresh(std::span<const std::byte> key, const CompiledVariant& variant) {
        const auto path = directory / EntryName(key);
        std::vector<std::byte> fixed;
        try {
            fixed = encodeVariantFixedPart(variant);
        } catch (const std::runtime_error&) {
            return nullptr;
        }
        const auto written = refreshEntry(path, key, fixed, encodeMetadata(variant));
        if (!written) return nullptr;
        noteRefresh(*written);
        auto mapped = MapFile(path);
        if (mapped == nullptr) return nullptr;
        auto persisted = std::make_shared<CompiledVariant>();
        const auto bytes = mapped->Bytes();
        if (DecodeEntry(bytes, key, *persisted, std::move(mapped), true) != LoadStatus::Loaded) return nullptr;
        ReleaseMapped(persisted->artifact.spirv);
        persisted->layout = variant.layout;
        persisted->artifact.variantId = variant.artifact.variantId;
        return persisted;
    }

    bool RefreshSpecialized(std::span<const std::byte> key, std::span<const std::uint32_t> words, const SpirvContentHash& input) {
        const auto written = refreshEntry(directory / EntryName(key), key, encodeFixedPart(input, words), {});
        if (written) noteRefresh(*written);
        return written.has_value();
    }

    std::shared_ptr<const CompiledVariant> Persist(std::span<const std::byte> key, const CompiledVariant& variant) {
        const auto path = directory / EntryName(key);
        std::vector<std::byte> file;
        try {
            file = EncodeEntry(key, variant);
        } catch (const std::exception& error) {
            const auto failures = writeFailures.fetch_add(1, std::memory_order_relaxed);
            if (failures < 4) std::fprintf(stderr, "[shader-disk-cache] cannot encode %s: %s\n", path.string().c_str(), error.what());
            return nullptr;
        }
        if (!WriteFileAtomically(path, file)) return nullptr;
        writes.fetch_add(1, std::memory_order_relaxed);
        bytesWritten.fetch_add(file.size(), std::memory_order_relaxed);
        auto mapped = MapFile(path);
        if (mapped == nullptr) return nullptr;
        auto persisted = std::make_shared<CompiledVariant>();
        const auto bytes = mapped->Bytes();
        if (DecodeEntry(bytes, key, *persisted, std::move(mapped), true) != LoadStatus::Loaded) return nullptr;
        ReleaseMapped(persisted->artifact.spirv);
        persisted->layout = variant.layout;
        persisted->artifact.variantId = variant.artifact.variantId;
        return persisted;
    }

    void Flush() {
        std::unique_lock lock(mutex);
        idle.wait(lock, [&] { return jobs.empty() && !writing; });
    }

    void HoldWrites(bool held) {
        {
            std::lock_guard lock(mutex);
            holding = held;
        }
        wake.notify_all();
    }

    void Shutdown() {
        std::thread stopped;
        {
            std::lock_guard lock(mutex);
            stopping = true;
            stopped = std::move(writer);
        }
        wake.notify_all();
        if (!stopped.joinable()) {
            activeLock.Release();
            return;
        }
        if (stopped.get_id() == std::this_thread::get_id()) stopped.detach();
        else stopped.join();
        activeLock.Release();
    }

    Counters Totals() const {
        Counters counters;
        counters.hits = hits.load(std::memory_order_relaxed);
        counters.misses = misses.load(std::memory_order_relaxed);
        counters.writes = writes.load(std::memory_order_relaxed);
        counters.loadFailures = loadFailures.load(std::memory_order_relaxed);
        counters.writeFailures = writeFailures.load(std::memory_order_relaxed);
        counters.bytesRead = bytesRead.load(std::memory_order_relaxed);
        counters.bytesWritten = bytesWritten.load(std::memory_order_relaxed);
        counters.planHits = planHits.load(std::memory_order_relaxed);
        counters.planMisses = planMisses.load(std::memory_order_relaxed);
        counters.planWrites = planWrites.load(std::memory_order_relaxed);
        counters.planLoadFailures = planLoadFailures.load(std::memory_order_relaxed);
        counters.specializedHits = specializedHits.load(std::memory_order_relaxed);
        counters.specializedMisses = specializedMisses.load(std::memory_order_relaxed);
        counters.specializedWrites = specializedWrites.load(std::memory_order_relaxed);
        counters.specializedLoadFailures = specializedLoadFailures.load(std::memory_order_relaxed);
        counters.prebuiltHits = prebuiltHits.load(std::memory_order_relaxed);
        counters.prebuiltMisses = prebuiltMisses.load(std::memory_order_relaxed);
        counters.prebuiltRejected = prebuiltRejected.load(std::memory_order_relaxed);
        counters.lookupNanoseconds = lookupNanoseconds.load(std::memory_order_relaxed);
        counters.readNanoseconds = readNanoseconds.load(std::memory_order_relaxed);
        counters.decodeNanoseconds = decodeNanoseconds.load(std::memory_order_relaxed);
        counters.loadNanoseconds = loadNanoseconds.load(std::memory_order_relaxed);
        counters.maxLoadNanoseconds = maxLoadNanoseconds.load(std::memory_order_relaxed);
        counters.prebuiltBytesRead = prebuiltBytesRead.load(std::memory_order_relaxed);
        counters.prebuiltLoadNanoseconds = prebuiltLoadNanoseconds.load(std::memory_order_relaxed);
        counters.frontReused = frontReused.load(std::memory_order_relaxed);
        counters.frontRebuilt = frontRebuilt.load(std::memory_order_relaxed);
        counters.reuseChecks = reuseChecks.load(std::memory_order_relaxed);
        counters.reuseMismatches = reuseMismatches.load(std::memory_order_relaxed);
        counters.specializedReused = specializedReused.load(std::memory_order_relaxed);
        counters.specializedRebuilt = specializedRebuilt.load(std::memory_order_relaxed);
        counters.refreshes = refreshes.load(std::memory_order_relaxed);
        return counters;
    }

private:
    void discoverPrebuilt() {
        const auto start = std::chrono::steady_clock::now();
        std::size_t entries = 0;
        auto remainingIndexBytes = MaxPrebuiltIndexBytes;
        const auto addPack = [&](const std::filesystem::path& path) {
            try {
                auto pack = std::make_unique<CachePack>(path, remainingIndexBytes);
                if (!pack->Valid()) {
                    std::fprintf(stderr, "[shader-prebuilt] ignored %s: %s\n", path.string().c_str(), pack->Error().c_str());
                    return;
                }
                const auto count = pack->Count();
                packs.push_back(std::move(pack));
                entries += count;
                remainingIndexBytes -= count * sizeof(PackRecord);
            } catch (const std::bad_alloc&) {
                std::fprintf(stderr, "[shader-prebuilt] ignored a pack: cannot allocate its index\n");
            }
        };
        for (const auto& candidate : PrebuiltCachePaths(root)) {
            std::error_code error;
#ifdef _WIN32
            const auto path = NativeCachePath_nid_no_patch(candidate, error);
            if (error) continue;
#else
            const auto& path = candidate;
#endif
            if (std::filesystem::is_regular_file(path, error)) { addPack(path); continue; }
            if (!std::filesystem::is_directory(path, error)) continue;
            bool loose = false;
            std::vector<std::filesystem::path> packPaths;
            const auto collect = [&](const std::filesystem::path& entry) {
                const auto extension = entry.extension();
                if (extension == ".pack") packPaths.push_back(entry);
                if (extension == ".bin" && entry.stem().string().size() == 32) loose = true;
            };
            File::ForEachDirectoryEntry(path, error, collect);
            std::sort(packPaths.begin(), packPaths.end());
            for (const auto& item : packPaths) addPack(item);
            if (loose) looseDirectories.push_back(path);
            const auto versioned = path / hex(SourceVersion());
            if (std::filesystem::is_directory(versioned, error)) looseDirectories.push_back(versioned);
        }
        if (!packs.empty() || !looseDirectories.empty()) std::fprintf(stderr, "[shader-prebuilt] mapped %zu packs, %zu entries, %zu loose folders in %.3f ms; exact source/ABI/request keys required\n", packs.size(), entries, looseDirectories.size(), std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
    }

    struct SpecializedWords {
        std::vector<std::uint32_t> words;
        SpirvContentHash input;
    };

    struct Job {
        std::vector<std::byte> key;
        std::shared_ptr<const CompiledVariant> variant;
        std::shared_ptr<const IrResourcePlan> plan;
        std::shared_ptr<const SpecializedWords> words;
    };

    bool loadPrebuilt(std::span<const std::byte> key, CompiledVariant& variant, bool nonConstantImageOffsets) {
        if (packs.empty() && looseDirectories.empty()) return false;
        const auto started = std::chrono::steady_clock::now();
        const auto elapsed = [](auto start) { return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count()); };
        bool loaded = false;
        PackLoadTimings timing;
        for (const auto& pack : packs) {
            const auto status = pack->Load(key, variant, timing, nonConstantImageOffsets);
            if (status == LoadStatus::Loaded) { loaded = true; break; }
            if (status == LoadStatus::Rejected) prebuiltRejected.fetch_add(1, std::memory_order_relaxed);
        }
        lookupNanoseconds.fetch_add(timing.lookupNanoseconds, std::memory_order_relaxed);
        decodeNanoseconds.fetch_add(timing.decodeNanoseconds, std::memory_order_relaxed);
        prebuiltBytesRead.fetch_add(timing.bytes, std::memory_order_relaxed);
        if (!loaded) {
            const auto name = EntryName(key);
            thread_local std::vector<std::byte>* fileSlot = nullptr;
            auto& file = ThreadOwned(fileSlot);
            for (const auto& path : looseDirectories) {
                const auto start = std::chrono::steady_clock::now();
                const auto read = ReadWholeFile(path / name, file);
                readNanoseconds.fetch_add(elapsed(start), std::memory_order_relaxed);
                if (!read) continue;
                const auto decode = std::chrono::steady_clock::now();
                const auto status = DecodePrebuiltEntry(file, key, variant, nonConstantImageOffsets);
                decodeNanoseconds.fetch_add(elapsed(decode), std::memory_order_relaxed);
                prebuiltBytesRead.fetch_add(file.size(), std::memory_order_relaxed);
                if (status == LoadStatus::Rejected) {
                    const auto failures = prebuiltRejected.fetch_add(1, std::memory_order_relaxed);
                    if (failures < 8) std::fprintf(stderr, "[shader-prebuilt] rejected %s (%zu bytes): truncated, corrupt or another format; recompiling\n", name.c_str(), file.size());
                }
                if (status == LoadStatus::Loaded) { loaded = true; break; }
            }
            if (file.capacity() > (4u << 20u)) std::vector<std::byte>().swap(file);
        }
        if (loaded) {
            const auto previous = prebuiltHits.fetch_add(1, std::memory_order_relaxed);
            if (previous == 0) std::fprintf(stderr, "[shader-prebuilt] first exact-key hit loaded in %.3f ms\n", elapsed(started) / 1e6);
        } else prebuiltMisses.fetch_add(1, std::memory_order_relaxed);
        if (loaded) {
            const auto duration = elapsed(started);
            prebuiltLoadNanoseconds.fetch_add(duration, std::memory_order_relaxed);
            auto maximum = maxLoadNanoseconds.load(std::memory_order_relaxed);
            while (maximum < duration && !maxLoadNanoseconds.compare_exchange_weak(maximum, duration, std::memory_order_relaxed)) {}
            report(false);
        }
        return loaded;
    }

    template<typename TDecode>
    LoadStatus load(std::span<const std::byte> key, TDecode&& decode, std::atomic<std::uint64_t>& hitCount, std::atomic<std::uint64_t>& missCount, std::atomic<std::uint64_t>& failureCount, std::uint64_t expectedBytes = 0) {
        const auto started = std::chrono::steady_clock::now();
        const auto name = EntryName(key);
        thread_local std::vector<std::byte>* fileSlot = nullptr;
        auto& file = ThreadOwned(fileSlot);
        auto loaded = LoadStatus::Absent;
        std::span<const std::byte> bytes;
        std::shared_ptr<const void> owner;
        std::error_code sizeError;
        const auto size = expectedBytes != 0 ? std::filesystem::file_size(directory / name, sizeError) : 0;
        const bool sized = expectedBytes == 0 || sizeError || size == expectedBytes;
        if (!sized) {
            const auto failures = failureCount.fetch_add(1, std::memory_order_relaxed);
            if (failures < 8) std::fprintf(stderr, "[shader-disk-cache] rejected %s (%llu bytes): its module needs %llu bytes; recompiling\n", name.c_str(), static_cast<unsigned long long>(size), static_cast<unsigned long long>(expectedBytes));
            loaded = LoadStatus::Rejected;
        } else if (auto mapped = MapFile(directory / name, expectedBytes)) {
            bytes = mapped->Bytes();
            owner = std::move(mapped);
        }
        const bool present = sized && (owner != nullptr || ReadWholeFile(directory / name, file, expectedBytes));
        if (owner == nullptr) bytes = file;
        if (sized && !present) {
            missCount.fetch_add(1, std::memory_order_relaxed);
        } else if (present) {
            loaded = decode(bytes, std::move(owner));
            switch (loaded) {
                case LoadStatus::Loaded:
                    hitCount.fetch_add(1, std::memory_order_relaxed);
                    bytesRead.fetch_add(bytes.size(), std::memory_order_relaxed);
                    break;
                case LoadStatus::Stale:
                    bytesRead.fetch_add(bytes.size(), std::memory_order_relaxed);
                    break;
                case LoadStatus::Absent:
                case LoadStatus::KeyMismatch:
                    missCount.fetch_add(1, std::memory_order_relaxed);
                    break;
                case LoadStatus::Rejected: {
                    const auto failures = failureCount.fetch_add(1, std::memory_order_relaxed);
                    if (failures < 8) std::fprintf(stderr, "[shader-disk-cache] rejected %s (%zu bytes): truncated, corrupt or another format; recompiling\n", name.c_str(), bytes.size());
                    break;
                }
            }
        }
        if (file.capacity() > (4u << 20u)) std::vector<std::byte>().swap(file);
        loadNanoseconds.fetch_add(static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - started).count()), std::memory_order_relaxed);
        report(false);
        return loaded;
    }

    void enqueue(Job job) {
        std::vector<std::byte> indexKey;
        if (job.words != nullptr) indexKey = job.key;
        {
            std::unique_lock lock(mutex);
            if (stopping) {
                lock.unlock();
                write(job);
                return;
            }
            if (job.words == nullptr) {
                jobs.push_back(std::move(job));
            } else {
                const auto words = job.words;
                auto indexed = pendingWords.find(indexKey);
                const bool created = indexed == pendingWords.end();
                std::shared_ptr<const SpecializedWords> previous;
                if (created) {
                    indexed = pendingWords.emplace(std::move(indexKey), words).first;
                } else {
                    previous = std::exchange(indexed->second, words);
                }
                try {
                    jobs.push_back(std::move(job));
                } catch (...) {
                    if (created) {
                        pendingWords.erase(indexed);
                    } else {
                        indexed->second = std::move(previous);
                    }
                    throw;
                }
            }
        }
        wake.notify_one();
    }

    void run() {
        std::fprintf(stderr, "[shader-disk-cache] %s (source version %s, front end %s, format %u)\n", directory.string().c_str(), hex(SourceVersion()).c_str(), hex(FrontVersion()).c_str(), FormatVersion);
        housekeeping();
        std::unique_lock lock(mutex);
        while (true) {
            wake.wait_for(lock, std::chrono::seconds(10), [&] { return (!jobs.empty() && !holding) || stopping; });
            while (!jobs.empty() && (!holding || stopping)) {
                auto job = std::move(jobs.front());
                jobs.pop_front();
                writing = true;
                lock.unlock();
                try {
                    write(job);
                } catch (const std::exception&) {
                    writeFailures.fetch_add(1, std::memory_order_relaxed);
                }
                lock.lock();
                if (job.words != nullptr) {
                    if (const auto found = pendingWords.find(job.key); found != pendingWords.end() && found->second == job.words) pendingWords.erase(found);
                }
                lock.unlock();
                job = {};
                lock.lock();
                writing = false;
            }
            idle.notify_all();
            if (stopping) break;
            lock.unlock();
            report(false);
            lock.lock();
        }
        runningWriters.fetch_sub(1, std::memory_order_acq_rel);
    }

    void write(const Job& job) {
        std::vector<std::byte> file;
        try {
            file = job.plan != nullptr ? EncodePlanEntry(job.key, *job.plan) : job.words != nullptr ? wrapEntry(job.key, encodeFixedPart(job.words->input, job.words->words), {}) : EncodeEntry(job.key, *job.variant);
        } catch (const std::exception& error) {
            const auto failures = writeFailures.fetch_add(1, std::memory_order_relaxed);
            if (failures < 4) std::fprintf(stderr, "[shader-disk-cache] cannot encode %s: %s\n", (directory / EntryName(job.key)).string().c_str(), error.what());
            return;
        }
        if (!file.empty() && WriteFileAtomically(directory / EntryName(job.key), file)) {
            (job.plan != nullptr ? planWrites : job.words != nullptr ? specializedWrites : writes).fetch_add(1, std::memory_order_relaxed);
            bytesWritten.fetch_add(file.size(), std::memory_order_relaxed);
        } else {
            const auto failures = writeFailures.fetch_add(1, std::memory_order_relaxed);
            if (failures < 4) std::fprintf(stderr, "[shader-disk-cache] cannot write %s\n", (directory / EntryName(job.key)).string().c_str());
        }
    }

    static std::optional<std::chrono::system_clock::time_point> lastWriteTime(const std::filesystem::path& path) {
#ifdef _WIN32
        WIN32_FILE_ATTRIBUTE_DATA data{};
        if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return std::nullopt;
        const auto ticks = static_cast<std::int64_t>((static_cast<std::uint64_t>(data.ftLastWriteTime.dwHighDateTime) << 32) | data.ftLastWriteTime.dwLowDateTime);
        const std::chrono::duration<std::int64_t, std::ratio<1, 10000000>> sinceEpoch(ticks - 116444736000000000LL);
        return std::chrono::system_clock::time_point(std::chrono::duration_cast<std::chrono::system_clock::duration>(sinceEpoch));
#else
        std::error_code error;
        const auto written = std::filesystem::last_write_time(path, error);
        if (error) return std::nullopt;
        return std::chrono::time_point_cast<std::chrono::system_clock::duration>(std::chrono::file_clock::to_sys(written));
#endif
    }

    static void refreshWriteTime(const std::filesystem::path& path) {
#ifdef _WIN32
        const HANDLE file = CreateFileW(path.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return;
        FILETIME now{};
        GetSystemTimePreciseAsFileTime(&now);
        static_cast<void>(SetFileTime(file, nullptr, nullptr, &now));
        CloseHandle(file);
#else
        std::error_code error;
        std::filesystem::last_write_time(path, std::filesystem::file_time_type::clock::now(), error);
#endif
    }

    static constexpr std::size_t KeptOtherVersions = 1;

    static std::uint64_t CacheCapBytes() {
        constexpr std::uint64_t DefaultMiB = 10 * 1024;
        const char* value = std::getenv("APS5_SHADER_CACHE_MAX_MB");
        if (value == nullptr || *value == '\0') return DefaultMiB << 20;
        char* end = nullptr;
        const auto mib = std::strtoull(value, &end, 10);
        if (end == value || *end != '\0') return DefaultMiB << 20;
        return mib > (UINT64_MAX >> 20) ? UINT64_MAX : mib << 20;
    }

    static std::uint64_t TreeBytes(const std::filesystem::path& folder) {
        std::uint64_t bytes = 0;
        std::error_code error;
#ifdef _WIN32
        File::ForEachDirectoryEntry(folder, error, [&](const std::filesystem::path& entry) {
            WIN32_FILE_ATTRIBUTE_DATA data{};
            if (!GetFileAttributesExW(entry.c_str(), GetFileExInfoStandard, &data)) return;
            if ((data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) return;
            if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) bytes += TreeBytes(entry);
            else bytes += (static_cast<std::uint64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
        });
#else
        for (std::filesystem::recursive_directory_iterator it(folder, std::filesystem::directory_options::skip_permission_denied, error), end;
             !error && it != end; it.increment(error)) {
            std::error_code statusError;
            const auto status = it->symlink_status(statusError);
            if (statusError || !std::filesystem::is_regular_file(status)) continue;
            const auto size = it->file_size(statusError);
            if (!statusError) bytes += size;
        }
#endif
        return bytes;
    }

    void acquireActiveLock() {
        std::error_code error;
#ifdef _WIN32
        const auto cacheRoot = NativeCachePath_nid_no_patch(root, error);
        if (error) return;
#else
        const auto& cacheRoot = root;
#endif
        std::filesystem::create_directories(cacheRoot, error);
        if (error) return;
        activeLock.Acquire(KeyLockPath(cacheRoot / directory.filename()), false, true);
    }

    void housekeeping() {
        std::error_code error;
#ifdef _WIN32
        const auto cacheRoot = NativeCachePath_nid_no_patch(root, error);
        if (error) return;
#else
        const auto& cacheRoot = root;
#endif
        const auto active = cacheRoot / directory.filename();
        std::filesystem::create_directories(active, error);
        if (!activeLock.Held()) activeLock.Acquire(KeyLockPath(active), false, true);
#ifdef _WIN32
        const auto attributes = GetFileAttributesW(active.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) return;
#endif
        const auto stamp = active / "last-used";
        std::ofstream(stamp, std::ios::binary | std::ios::trunc).close();
        refreshWriteTime(stamp);
        const auto now = std::chrono::system_clock::now();
        if (const char* noPrune = std::getenv("APS5_SHADER_CACHE_NO_PRUNE"); noPrune == nullptr || *noPrune == '\0' || std::strcmp(noPrune, "0") == 0) {
            const auto hexDigits = std::filesystem::path("0123456789abcdef").native();
            struct OtherVersion {
                std::filesystem::path path;
                std::chrono::system_clock::time_point used;
                bool stamped;
                bool onlyPipelineCaches;
            };
            struct PipelineCacheFile {
                std::filesystem::path path;
                std::chrono::system_clock::time_point written;
            };
            std::vector<OtherVersion> others;
            std::map<std::filesystem::path, PipelineCacheFile> newestPipelineCaches;
            File::ForEachDirectoryEntry(cacheRoot, error, [&](const auto& entry) {
                const auto name = entry.filename().native();
                std::error_code entryError;
                if (entry == active || name.size() != 16 || name.find_first_not_of(hexDigits) != name.npos ||
                    !std::filesystem::is_directory(entry, entryError)) return;
                auto used = lastWriteTime(entry / "last-used");
                const bool stamped = used.has_value();
                if (!used) used = lastWriteTime(entry);
                if (!used) return;
                const bool linked = std::filesystem::symlink_status(entry, entryError).type() != std::filesystem::file_type::directory;
                bool onlyPipelineCaches = true;
                File::ForEachDirectoryEntry(entry, entryError, [&](const std::filesystem::path& file) {
                    const auto fileName = file.filename();
                    if (!IsPipelineCacheFileName(fileName)) {
                        onlyPipelineCaches = false;
                        return;
                    }
                    std::error_code fileError;
                    if (linked || std::filesystem::symlink_status(file, fileError).type() != std::filesystem::file_type::regular) return;
                    const auto written = lastWriteTime(file);
                    if (!written) return;
                    const auto newest = newestPipelineCaches.find(fileName);
                    if (newest == newestPipelineCaches.end()) newestPipelineCaches.emplace(fileName, PipelineCacheFile{file, *written});
                    else if (*written > newest->second.written || (*written == newest->second.written && file < newest->second.path)) newest->second = {file, *written};
                });
                others.push_back({entry, *used, stamped, onlyPipelineCaches && !entryError});
            });
            std::vector<std::filesystem::path> unseeded;
            if (!newestPipelineCaches.empty()) {
                std::vector<std::filesystem::path> markers;
                File::ForEachDirectoryEntry(active, error, [&](const std::filesystem::path& entry) {
                    auto marked = entry.filename();
                    if (marked.extension() != std::filesystem::path(SeedMarkerSuffix)) return;
                    marked.replace_extension();
                    if (IsPipelineCacheFileName(marked)) markers.push_back(marked);
                });
                for (const auto& [name, file] : newestPipelineCaches) {
                    if (std::ranges::find(markers, name) != markers.end()) continue;
                    if (markers.empty() || now - file.written <= std::chrono::hours(24 * 14)) unseeded.push_back(file.path);
                }
            }
            const auto prune = [&](const OtherVersion& version, bool requireStale) {
                KeyFolderLock guard(KeyLockPath(version.path), true, false);
                if (!guard.Held()) return false;
                const auto refreshed = lastWriteTime(version.path / "last-used");
                if (refreshed && (!version.stamped || *refreshed > version.used)) return false;
                if (requireStale && refreshed && now - *refreshed <= std::chrono::hours(24 * 14)) return false;
                std::error_code entryError;
                if (std::ranges::none_of(unseeded, [&](const auto& file) { return file.parent_path() == version.path; })) {
                    RemoveTree(version.path, entryError);
                    return true;
                }
                std::vector<std::filesystem::path> removed;
                File::ForEachDirectoryEntry(version.path, entryError, [&](const std::filesystem::path& entry) {
                    if (std::ranges::find(unseeded, entry) == unseeded.end()) removed.push_back(entry);
                });
                for (const auto& entry : removed) RemoveTree(entry, entryError);
                return true;
            };
            std::ranges::sort(others, [](const OtherVersion& left, const OtherVersion& right) { return left.stamped != right.stamped ? left.stamped : left.used > right.used; });
            std::vector<OtherVersion> kept;
            for (const auto& version : others) {
                const bool fresh = now - version.used <= std::chrono::hours(24 * 14);
                if (kept.size() < KeptOtherVersions && !(version.onlyPipelineCaches && !version.stamped) && fresh) kept.push_back(version);
                else prune(version, !fresh);
            }
            if (const auto cap = CacheCapBytes(); cap != 0 && !kept.empty()) {
                std::vector<std::uint64_t> sizes;
                auto total = TreeBytes(active);
                for (const auto& version : kept) total += sizes.emplace_back(TreeBytes(version.path));
                for (std::size_t index = kept.size(); index-- > 0 && total > cap;) {
                    if (prune(kept[index], false)) total -= sizes[index];
                }
            }
        }
        const auto temporaryMarker = std::filesystem::path(".tmp.").native();
        File::ForEachDirectoryEntry(active, error, [&](const auto& entry) {
            if (entry.filename().native().find(temporaryMarker) == std::filesystem::path::string_type::npos) return;
            const auto written = lastWriteTime(entry);
            if (written && now - *written > std::chrono::hours(1)) {
                std::error_code removeError;
                std::filesystem::remove(entry, removeError);
            }
        });
    }

    void report(bool force) {
        const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
        auto last = lastReport.load(std::memory_order_relaxed);
        if (last == 0) {
            lastReport.compare_exchange_strong(last, now, std::memory_order_relaxed);
            return;
        }
        if (!force && (now - last < std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::seconds(10)).count() || !lastReport.compare_exchange_strong(last, now, std::memory_order_relaxed))) return;
        std::lock_guard lock(reportMutex);
        const auto totals = Totals();
        const auto loadNs = loadNanoseconds.load(std::memory_order_relaxed);
        const auto delta = [](std::uint64_t after, std::uint64_t before) { return static_cast<unsigned long long>(after - before); };
        const auto baseChanged = totals.hits != reported.hits || totals.misses != reported.misses || totals.writes != reported.writes || totals.loadFailures != reported.loadFailures || totals.writeFailures != reported.writeFailures || totals.planHits != reported.planHits || totals.planMisses != reported.planMisses || totals.planWrites != reported.planWrites || totals.planLoadFailures != reported.planLoadFailures || totals.specializedHits != reported.specializedHits || totals.specializedMisses != reported.specializedMisses || totals.specializedWrites != reported.specializedWrites || totals.specializedLoadFailures != reported.specializedLoadFailures || totals.frontReused != reported.frontReused || totals.frontRebuilt != reported.frontRebuilt || totals.reuseChecks != reported.reuseChecks || totals.reuseMismatches != reported.reuseMismatches || totals.specializedReused != reported.specializedReused || totals.specializedRebuilt != reported.specializedRebuilt || totals.refreshes != reported.refreshes;
        const auto prebuiltChanged = totals.prebuiltHits != reported.prebuiltHits || totals.prebuiltMisses != reported.prebuiltMisses || totals.prebuiltRejected != reported.prebuiltRejected;
        if (!baseChanged && !prebuiltChanged) return;
        if (baseChanged) ShaderRecompiler::ProfileLine("[shader-disk-cache] (10 s): %llu hits, %llu misses, %llu writes (%.1f MiB), %llu load failures, %llu write failures; resource plans: %llu hits, %llu misses, %llu writes, %llu load failures; specialized modules: %llu hits, %llu misses, %llu writes, %llu load failures; after a front-end change: %llu reused, %llu rebuilt, specialized %llu reused, %llu rebuilt, %llu entries updated in place, %llu reuse checks, %llu reuse mismatches; %.1f MiB read in %.1f ms (totals: %llu hits, %llu misses, %llu writes; plans %llu hits, %llu misses; front end %llu reused, %llu rebuilt; specialized %llu reused, %llu rebuilt; %llu checked, %llu mismatched)\n",
                     delta(totals.hits, reported.hits), delta(totals.misses, reported.misses), delta(totals.writes, reported.writes), static_cast<double>(totals.bytesWritten - reported.bytesWritten) / (1024.0 * 1024.0),
                     delta(totals.loadFailures, reported.loadFailures), delta(totals.writeFailures, reported.writeFailures),
                     delta(totals.planHits, reported.planHits), delta(totals.planMisses, reported.planMisses), delta(totals.planWrites, reported.planWrites), delta(totals.planLoadFailures, reported.planLoadFailures),
                     delta(totals.specializedHits, reported.specializedHits), delta(totals.specializedMisses, reported.specializedMisses), delta(totals.specializedWrites, reported.specializedWrites), delta(totals.specializedLoadFailures, reported.specializedLoadFailures),
                     delta(totals.frontReused, reported.frontReused), delta(totals.frontRebuilt, reported.frontRebuilt), delta(totals.specializedReused, reported.specializedReused), delta(totals.specializedRebuilt, reported.specializedRebuilt), delta(totals.refreshes, reported.refreshes), delta(totals.reuseChecks, reported.reuseChecks), delta(totals.reuseMismatches, reported.reuseMismatches),
                     static_cast<double>(totals.bytesRead - reported.bytesRead) / (1024.0 * 1024.0), static_cast<double>(loadNs - reportedLoadNs) / 1e6,
                     static_cast<unsigned long long>(totals.hits), static_cast<unsigned long long>(totals.misses), static_cast<unsigned long long>(totals.writes), static_cast<unsigned long long>(totals.planHits), static_cast<unsigned long long>(totals.planMisses),
                     static_cast<unsigned long long>(totals.frontReused), static_cast<unsigned long long>(totals.frontRebuilt), static_cast<unsigned long long>(totals.specializedReused), static_cast<unsigned long long>(totals.specializedRebuilt), static_cast<unsigned long long>(totals.reuseChecks), static_cast<unsigned long long>(totals.reuseMismatches));
        if (prebuiltChanged && (!packs.empty() || !looseDirectories.empty())) ShaderRecompiler::ProfileLine("[shader-prebuilt] interval: %llu hits, %llu misses, %llu rejected; lookup %.3f ms, file read %.3f ms, decode %.3f ms; total load %.3f ms, max %.3f ms (lifetime hits %llu)\n",
                     delta(totals.prebuiltHits, reported.prebuiltHits), delta(totals.prebuiltMisses, reported.prebuiltMisses), delta(totals.prebuiltRejected, reported.prebuiltRejected),
                     (totals.lookupNanoseconds - reported.lookupNanoseconds) / 1e6, (totals.readNanoseconds - reported.readNanoseconds) / 1e6, (totals.decodeNanoseconds - reported.decodeNanoseconds) / 1e6,
                     (totals.prebuiltLoadNanoseconds - reported.prebuiltLoadNanoseconds) / 1e6, totals.maxLoadNanoseconds / 1e6, static_cast<unsigned long long>(totals.prebuiltHits));
        reported = totals;
        reportedLoadNs = loadNs;
    }

    std::filesystem::path root;
    std::filesystem::path directory;
    KeyFolderLock activeLock;
    std::vector<std::unique_ptr<CachePack>> packs;
    std::vector<std::filesystem::path> looseDirectories;
    std::mutex mutex;
    std::condition_variable wake;
    std::condition_variable idle;
    std::deque<Job> jobs;
    struct KeyLess {
        using is_transparent = void;
        bool operator()(std::span<const std::byte> left, std::span<const std::byte> right) const { return std::ranges::lexicographical_compare(left, right); }
    };
    std::map<std::vector<std::byte>, std::shared_ptr<const SpecializedWords>, KeyLess> pendingWords;
    bool writing = false;
    bool stopping = false;
    bool holding = false;
    std::thread writer;
    std::atomic<std::uint64_t> hits{0}, misses{0}, writes{0}, loadFailures{0}, writeFailures{0}, bytesRead{0}, bytesWritten{0}, loadNanoseconds{0};
    std::atomic<std::uint64_t> planHits{0}, planMisses{0}, planWrites{0}, planLoadFailures{0};
    std::atomic<std::uint64_t> specializedHits{0}, specializedMisses{0}, specializedWrites{0}, specializedLoadFailures{0};
    std::atomic<std::uint64_t> frontReused{0}, frontRebuilt{0}, reuseChecks{0}, reuseMismatches{0}, specializedReused{0}, specializedRebuilt{0}, refreshes{0};
    std::atomic<std::uint64_t> prebuiltHits{0}, prebuiltMisses{0}, prebuiltRejected{0}, lookupNanoseconds{0}, readNanoseconds{0}, decodeNanoseconds{0}, maxLoadNanoseconds{0}, prebuiltBytesRead{0}, prebuiltLoadNanoseconds{0};
    std::atomic<std::int64_t> lastReport{0};
    std::mutex reportMutex;
    Counters reported;
    std::uint64_t reportedLoadNs = 0;
};

struct StoreLifecycle {
    std::mutex mutex;
    DiskStore* created = nullptr;
    bool stopped = false;
};

StoreLifecycle& lifecycle() {
    static auto* state = new StoreLifecycle();
    return *state;
}

DiskStore& store() {
    static DiskStore* instance = [] {
        auto& state = lifecycle();
        std::lock_guard lock(state.mutex);
        state.created = new DiskStore(state.stopped);
        return state.created;
    }();
    return *instance;
}

}

std::uint64_t SourceVersion() {
    return SourceVersionFor(NanSpeculation(), ExactF32Arithmetic());
}

std::vector<std::byte> SwitchKey(const std::function<const char*(const char*)>& environment) {
    return switchKeyFor(environment);
}

std::string PipelineJournalNameFor(const std::function<const char*(const char*)>& environment) {
    const bool compute = PipelineSpecialization::SwitchValueOn(environment(PipelineSpecialization::RuntimeDescriptorFieldsSwitch));
    const bool graphics = PipelineSpecialization::SwitchValueOn(environment(PipelineSpecialization::RuntimeGraphicsFieldsSwitch));
    if (!compute && !graphics) return "pipelines.journal";
    const auto runtimeFields = HashBytes(switchKeyFor([&](const char* name) -> const char* {
        const std::string_view text(name);
        if (graphics && text == PipelineSpecialization::RuntimeGraphicsFieldsSwitch) return environment(name);
        return compute && text == PipelineSpecialization::RuntimeDescriptorFieldsSwitch ? "1" : nullptr;
    }));
    return "pipelines-" + hex(runtimeFields) + ".journal";
}

std::string PipelineJournalName() {
    static const auto name = PipelineJournalNameFor([](const char* name) -> const char* { return std::getenv(name); });
    return name;
}

std::uint64_t SourceVersionFor(const NanSpeculationConfig& speculation, bool exactF32) {
    return SourceVersionFor(Generated::FinalStepVersion, speculation, exactF32);
}

std::uint64_t SourceVersionFor(std::uint64_t finalStepVersion, const NanSpeculationConfig& speculation, bool exactF32) {
    auto version = finalStepVersion;
    const auto mix = [&](std::uint64_t value) {
        version = (version ^ value) * 0x9e3779b97f4a7c15ull;
        version ^= version >> 29u;
    };
    mix(EntryLayoutVersion);
    if (!exactF32) version ^= 0x9e3779b97f4a7c15ull;
    if (!speculation.enabled) return version;
    mix(0x6a09e667f3bcc909ull);
    mix(speculation.minimumVectorInstructions);
    mix(speculation.maximumVectorInstructions);
    mix(speculation.stageMask);
    for (std::size_t stage = 0; stage < speculation.stageMinimum.size(); ++stage) mix((static_cast<std::uint64_t>(stage) << 32u) | speculation.stageMinimum[stage]);
    mix((static_cast<std::uint64_t>(speculation.minimumFastOps) << 32u) | speculation.minimumDensityPercent);
    return version;
}

std::uint64_t FrontVersion() {
    return Generated::FrontVersion;
}

std::uint64_t BuildVersion() {
    auto version = (SourceVersion() ^ FrontVersion()) * 0x9e3779b97f4a7c15ull;
    return version ^ (version >> 29u) ^ FrontVersion();
}

void BuildKey(const RecompileRequest& request, std::uint32_t hostSubgroupSize, std::vector<std::byte>& key) {
    key.clear();
    Writer writer(key);
    writer.Value(FileMagic);
    writer.Value(SourceVersion());
    writer.Value(static_cast<std::uint8_t>(GcnGuestShaders()));
    thread_local std::vector<std::uint64_t>* memoryKeySlot = nullptr;
    auto& memoryKey = ThreadOwned(memoryKeySlot);
    RecompileCacheKey::Build(request, memoryKey);
    writer.Values(std::span<const std::uint64_t>(memoryKey));
    writer.Values(request.shader.code);
    writer.Value(hostSubgroupSize);
    writer.Value(request.layout.descriptorSet);
    writer.Value(request.layout.firstBinding);
    writer.Value(request.layout.pushConstantOffsetBytes);
    writer.Value(request.layout.pushConstantSizeBytes);
    const auto& switches = switchKey();
    key.insert(key.end(), switches.begin(), switches.end());
}

void BuildPlanKey(const RecompileRequest& request, std::uint32_t hostSubgroupSize, std::vector<std::byte>& key) {
    key.clear();
    Writer writer(key);
    writer.Value(FileMagic);
    writer.Value(SourceVersion());
    writer.Value(static_cast<std::uint8_t>(GcnGuestShaders()));
    writer.Value(PlanEntryKind);
    thread_local std::vector<std::uint64_t>* memoryKeySlot = nullptr;
    auto& memoryKey = ThreadOwned(memoryKeySlot);
    RecompileCacheKey::Build(request, memoryKey);
    writer.Values(std::span<const std::uint64_t>(memoryKey));
    writer.Values(request.shader.code);
    writer.Value(hostSubgroupSize);
    const auto& switches = switchKey();
    key.insert(key.end(), switches.begin(), switches.end());
}

std::string EntryName(std::span<const std::byte> key) {
    const auto hashes = HashBytes<2>(key, {0x5eed0001ull, 0x5eed0002ull});
    return hex(hashes[0]) + hex(hashes[1]) + ".bin";
}

std::string PipelineCacheFileName(std::uint32_t vendorID, std::uint32_t deviceID, std::uint32_t driverVersion, std::span<const std::uint8_t> uuid) {
    std::string digits;
    for (const auto byte : uuid) {
        char pair[3];
        std::snprintf(pair, sizeof(pair), "%02x", static_cast<unsigned>(byte));
        digits += pair;
    }
    char ids[32];
    std::snprintf(ids, sizeof(ids), "%04x-%04x-%08x-", static_cast<unsigned>(vendorID), static_cast<unsigned>(deviceID), static_cast<unsigned>(driverVersion));
    return std::string(PipelineCachePrefix) + ids + digits + std::string(PipelineCacheExtension);
}

bool IsPipelineCacheFileName(const std::filesystem::path& name) {
    const auto& text = name.native();
    const auto prefix = std::filesystem::path(PipelineCachePrefix).native();
    const auto extension = std::filesystem::path(PipelineCacheExtension).native();
    if (text.size() <= prefix.size() + extension.size() || !text.starts_with(prefix) || !text.ends_with(extension)) return false;
    const auto fields = text.substr(prefix.size(), text.size() - prefix.size() - extension.size());
    std::size_t groups = 1;
    bool empty = true;
    for (const auto character : fields) {
        if (character == '-') {
            if (empty) return false;
            ++groups;
            empty = true;
        } else if ((character >= '0' && character <= '9') || (character >= 'a' && character <= 'f')) empty = false;
        else return false;
    }
    return groups == 4 && !empty;
}

std::filesystem::path SeedMarker(const std::filesystem::path& pipelineCacheFile) {
    auto marker = pipelineCacheFile;
    marker += SeedMarkerSuffix;
    return marker;
}

void EncodeResult(const RecompileResult& result, std::vector<std::byte>& out) {
    Writer writer(out);
    encodeArtifact(writer, result);
    encodeInvocation(writer, result);
    writer.Value(result.workgroupMemoryDwords);
    writer.Values(std::span<const std::uint32_t>(result.shaderDataUserWords));
}

bool DecodeResult(std::span<const std::byte> bytes, RecompileResult& result, std::shared_ptr<const void> owner) {
    Reader reader(bytes, std::move(owner));
    RecompileResult decoded;
    decodeArtifact(reader, decoded);
    decodeInvocation(reader, decoded);
    reader.Value(decoded.workgroupMemoryDwords);
    reader.Values(decoded.shaderDataUserWords);
    if (!reader.Done() || decoded.runtimeAbiVersion != RuntimeAbi::Version) return false;
    result = std::move(decoded);
    return true;
}

bool ValidateCachedSpirv(std::span<const std::uint32_t> words, bool nonConstantImageOffsets) {
    if (words.empty()) return false;
    spvtools::SpirvTools tools(SPV_ENV_VULKAN_1_4);
    spvtools::ValidatorOptions options;
    options.SetAllowOffsetTextureOperand(nonConstantImageOffsets);
    options.SetFriendlyNames(false);
    return tools.IsValid() && tools.Validate(words.data(), words.size(), options);
}

std::vector<std::byte> EncodeEntry(std::span<const std::byte> key, const CompiledVariant& variant, std::uint64_t frontVersion) {
    return EncodeEntryAt(key, variant, frontVersion, FormatVersion);
}

std::vector<std::byte> EncodeEntryAt(std::span<const std::byte> key, const CompiledVariant& variant, std::uint64_t frontVersion, std::uint32_t format) {
    return wrapEntry(key, encodeVariantFixedPart(variant), encodeMetadata(variant), frontVersion, format);
}

LoadStatus DecodeEntry(std::span<const std::byte> file, std::span<const std::byte> key, CompiledVariant& variant, std::shared_ptr<const void> owner, bool mapped) {
    std::span<const std::byte> fixed;
    std::span<const std::byte> payload;
    std::vector<std::byte> stablePayload;
    const auto status = unwrapEntry(file, key, fixed, payload, &stablePayload);
    if (status != LoadStatus::Loaded && status != LoadStatus::Stale) return status;
    Reader fixedReader(fixed, std::move(owner), mapped);
    CompiledVariant decoded;
    fixedReader.Value(decoded.finalStepInput.low);
    fixedReader.Value(decoded.finalStepInput.high);
    const auto seal = fixedReader.Get<std::uint64_t>();
    const auto flags = fixedReader.Get<std::uint32_t>();
    auto spirv = fixedReader.Spirv();
    if (!fixedReader.Done() || (flags & ~(CompleteModule | DeclaresLockTable)) != 0u || (flags & CompleteModule) == 0u) return LoadStatus::Rejected;
    if (status == LoadStatus::Stale && (seal != finalStepSeal(decoded.finalStepInput, spirv.ContentHash()) || !intactSpirv(spirv))) return LoadStatus::Rejected;
    if (status == LoadStatus::Stale) {
        variant = {};
        variant.finalStepInput = decoded.finalStepInput;
        variant.artifact.spirv = std::move(spirv);
        return LoadStatus::Stale;
    }
    Reader reader(payload);
    decodeArtifact(reader, decoded.artifact, false);
    decodeInfo(reader, decoded.info);
    decodeAllocation(reader, decoded.bindings);
    if (!reader.Done() || decoded.artifact.runtimeAbiVersion != RuntimeAbi::Version) return LoadStatus::Rejected;
    if (decoded.artifact.liftedOffsetValues.size() != decoded.bindings.layout.liftedOffsetCount) return LoadStatus::Rejected;
    decoded.artifact.spirv = std::move(spirv);
    variant.info = std::move(decoded.info);
    variant.bindings = std::move(decoded.bindings);
    variant.artifact = std::move(decoded.artifact);
    variant.atomicLockTable = (flags & DeclaresLockTable) != 0u;
    variant.finalStepInput = decoded.finalStepInput;
    return LoadStatus::Loaded;
}

LoadStatus DecodePrebuiltEntry(std::span<const std::byte> file, std::span<const std::byte> key, CompiledVariant& variant, bool nonConstantImageOffsets) {
    CompiledVariant decoded;
    const auto status = DecodeEntry(file, key, decoded);
    if (status != LoadStatus::Loaded) return status;
    if (!ValidateCachedSpirv(decoded.artifact.spirv.Words(), nonConstantImageOffsets)) return LoadStatus::Rejected;
    variant.info = std::move(decoded.info);
    variant.bindings = std::move(decoded.bindings);
    variant.artifact = std::move(decoded.artifact);
    variant.atomicLockTable = decoded.atomicLockTable;
    variant.finalStepInput = decoded.finalStepInput;
    return LoadStatus::Loaded;
}

bool EncodePlan(const IrResourcePlan& plan, std::vector<std::byte>& out) {
    Writer writer(out);
    return encodePlan(writer, plan);
}

bool DecodePlan(std::span<const std::byte> bytes, IrResourcePlan& plan) {
    Reader reader(bytes);
    IrResourcePlan decoded;
    if (!decodePlan(reader, decoded)) return false;
    plan = std::move(decoded);
    return true;
}

std::vector<std::byte> EncodePlanEntry(std::span<const std::byte> key, const IrResourcePlan& plan) {
    std::vector<std::byte> payload;
    if (!EncodePlan(plan, payload)) return {};
    return wrapEntry(key, payload);
}

LoadStatus DecodePlanEntry(std::span<const std::byte> file, std::span<const std::byte> key, IrResourcePlan& plan) {
    std::span<const std::byte> payload;
    const auto status = unwrapEntry(file, key, payload);
    if (status != LoadStatus::Loaded) return status;
    return DecodePlan(payload, plan) ? LoadStatus::Loaded : LoadStatus::Rejected;
}

bool Enabled() {
    return store().Enabled();
}

std::filesystem::path EntryDirectory() {
    return store().Directory();
}

bool Load(std::span<const std::byte> key, CompiledVariant& variant, bool nonConstantImageOffsets) {
    return Find(key, variant, nonConstantImageOffsets) == LoadStatus::Loaded;
}

LoadStatus Find(std::span<const std::byte> key, CompiledVariant& variant, bool nonConstantImageOffsets) {
    auto& instance = store();
    return instance.Enabled() ? instance.Find(key, variant, nonConstantImageOffsets) : LoadStatus::Absent;
}

void NoteFrontEndChange(bool reused) {
    auto& instance = store();
    if (instance.Enabled()) instance.NoteFrontEndChange(reused);
}

void NoteReuseCheck(bool mismatch) {
    auto& instance = store();
    if (instance.Enabled()) instance.NoteReuseCheck(mismatch);
}

void Store(std::vector<std::byte> key, std::shared_ptr<const CompiledVariant> variant) {
    auto& instance = store();
    if (instance.Enabled()) instance.Store(std::move(key), std::move(variant));
}

bool LoadPlan(std::span<const std::byte> key, IrResourcePlan& plan) {
    auto& instance = store();
    return instance.Enabled() && instance.LoadPlan(key, plan);
}

std::shared_ptr<const IrResourcePlan> LoadSharedPlan(std::span<const std::byte> key, std::uint64_t shaderHash) {
    auto& instance = store();
    return instance.Enabled() ? instance.LoadSharedPlan(key, shaderHash) : nullptr;
}

void StorePlan(std::vector<std::byte> key, std::shared_ptr<const IrResourcePlan> plan) {
    auto& instance = store();
    if (instance.Enabled() && plan != nullptr) instance.StorePlan(std::move(key), std::move(plan));
}

std::vector<std::byte> StoredSpecializedKey(std::span<const std::byte> key) {
    const auto& switches = switchKey();
    std::vector<std::byte> full(key.begin(), key.end());
    full.insert(full.end(), switches.begin(), switches.end());
    return full;
}

LoadStatus FindSpecialized(std::span<const std::byte> key, SharedSpirv& words, SpirvContentHash& input, bool* pending, std::size_t expectedWords) {
    auto& instance = store();
    if (pending != nullptr) *pending = false;
    if (!instance.Enabled()) return LoadStatus::Absent;
    return instance.FindSpecialized(StoredSpecializedKey(key), words, input, pending, expectedWords);
}

bool LoadSpecialized(std::span<const std::byte> key, SharedSpirv& words, bool* pending, std::size_t expectedWords) {
    SpirvContentHash input;
    return FindSpecialized(key, words, input, pending, expectedWords) == LoadStatus::Loaded;
}

void StoreSpecialized(std::vector<std::byte> key, std::vector<std::uint32_t> words, SpirvContentHash input) {
    auto& instance = store();
    if (!instance.Enabled() || words.size() < 5u) return;
    const auto& switches = switchKey();
    key.insert(key.end(), switches.begin(), switches.end());
    instance.StoreSpecialized(std::move(key), std::move(words), input);
}

std::shared_ptr<const CompiledVariant> Refresh(std::span<const std::byte> key, const CompiledVariant& variant) {
    auto& instance = store();
    return instance.Enabled() ? instance.Refresh(key, variant) : nullptr;
}

bool RefreshSpecialized(std::span<const std::byte> key, std::span<const std::uint32_t> words, const SpirvContentHash& input) {
    auto& instance = store();
    if (!instance.Enabled()) return false;
    return instance.RefreshSpecialized(StoredSpecializedKey(key), words, input);
}

void NoteSpecializedFrontEndChange(bool reused) {
    auto& instance = store();
    if (instance.Enabled()) instance.NoteSpecializedFrontEndChange(reused);
}

std::shared_ptr<const CompiledVariant> Persist(std::span<const std::byte> key, const CompiledVariant& variant) {
    auto& instance = store();
    return instance.Enabled() ? instance.Persist(key, variant) : nullptr;
}

void Flush() {
    auto& instance = store();
    if (instance.Enabled()) instance.Flush();
}

void SetRefreshProbe(std::function<void(const std::filesystem::path&)> probe) {
    refreshProbe() = std::move(probe);
}

void HoldWrites(bool held) {
    auto& instance = store();
    if (instance.Enabled()) instance.HoldWrites(held);
}

void ReleaseMapped(const SharedSpirv& spirv) noexcept {
    const auto bytes = spirv.MappedBytes();
    if (bytes.empty()) return;
#ifdef _WIN32
    VirtualUnlock(const_cast<std::byte*>(bytes.data()), bytes.size());
#else
    const auto page = static_cast<std::uintptr_t>(sysconf(_SC_PAGESIZE));
    const auto first = reinterpret_cast<std::uintptr_t>(bytes.data());
    const auto begin = first / page * page;
    madvise(reinterpret_cast<void*>(begin), first + bytes.size() - begin, MADV_DONTNEED);
#endif
}

bool MapsSpecialized() noexcept {
    static const bool maps = std::getenv("APS5_NO_MAPPED_SPECIALIZED") == nullptr;
    return maps;
}

void ReleaseRead(const SharedSpirv& spirv) noexcept {
    if (MapsSpecialized()) ReleaseMapped(spirv);
}

void Shutdown() {
    DiskStore* instance = nullptr;
    {
        auto& state = lifecycle();
        std::lock_guard lock(state.mutex);
        state.stopped = true;
        instance = state.created;
    }
    if (instance != nullptr) instance->Shutdown();
}

unsigned Writers() {
    return runningWriters.load(std::memory_order_acquire);
}

std::uint64_t MappedBytes() {
    return mappedFileBytes.load(std::memory_order_relaxed);
}

Counters Totals() {
    return store().Totals();
}

void SetZstdEnabled(bool enabled) {
    zstdEnabled().store(enabled, std::memory_order_relaxed);
}

bool ZstdEnabled() {
    return zstdEnabled().load(std::memory_order_relaxed);
}

void SetMaterializedSpirvBudget(std::uint64_t bytes) {
    materializedSpirv().SetBudget(bytes);
}

std::uint64_t MaterializedSpirvBudget() {
    return materializedSpirv().Budget();
}

std::uint64_t MaterializedSpirvBytes() {
    return materializedSpirv().Held();
}

}
