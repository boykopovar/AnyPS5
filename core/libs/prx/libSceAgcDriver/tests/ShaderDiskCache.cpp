#include "BdaAbi.hpp"
#include "ShaderDiskCache.hpp"
#include "ImageTableAbi.hpp"
#include "CacheKey.hpp"
#include "ShaderCachePack.hpp"
#include "ShaderCacheSourceVersion.hpp"
#include "VertexInputSpecialization.hpp"
#include "SpirvBackend/SpirvSpecialization.hpp"
#include "Optimization/ResourceMaterializer.hpp"
#include "Optimization/ResourceProgram.hpp"
#include "Optimization/DescriptorBindingBuilder.hpp"
#include "Optimization/BindingAllocator.hpp"
#include "ShaderCacheDirectory.hpp"
#include "ShaderCacheSourceVersion.hpp"
#include "SpirvBackend/SpirvSpannedUniformity.hpp"
#include "ControlFlow/RequestSerializer.hpp"
#include "Optimization/RequestMemoryView.hpp"
#include "Optimization/SrtWalker.hpp"
#include "IntermediateRepresentation/IrBlock.hpp"
#include "tests/CommandLineArgument.hpp"
#include <spirv-tools/libspirv.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <iostream>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <random>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>
#include <spirv/unified1/spirv.hpp>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <psapi.h>
#include <io.h>
#include <fcntl.h>
#include "prx/libc/include/General.hpp"
#endif

namespace {

using namespace ShaderRecompiler;

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

void setEnvironment(const char* name, const std::string& value) {
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    setenv(name, value.c_str(), 1);
#endif
}

void clearEnvironment(const char* name) {
#ifdef _WIN32
    _putenv_s(name, "");
#else
    unsetenv(name);
#endif
}

void setPathEnvironment(const char* name, const std::filesystem::path& value) {
#ifdef _WIN32
    _wputenv_s(std::filesystem::path(name).wstring().c_str(), value.wstring().c_str());
#else
    setenv(name, value.c_str(), 1);
#endif
}

#ifdef _WIN32
void verifyHostStandardError() {
    const auto directory = std::filesystem::temp_directory_path() / ("aps5-shader-host-stderr-" + std::to_string(std::random_device{}()));
    setEnvironment("ANYPS5_NO_SHADER_CACHE", "0");
    setPathEnvironment("ANYPS5_SHADER_CACHE_DIR", directory);
    int capture[2], guest[2];
    require(::_pipe(capture, 65536, _O_BINARY) == 0, "cannot create host capture");
    require(::_pipe(guest, 65536, _O_BINARY) == 0, "cannot create guest capture");
    const int original = ::_dup(2);
    require(original >= 0 && ::_dup2(capture[1], 2) == 0, "cannot capture initial stderr");
    const int saved = ::_dup(2);
    require(saved >= 0 && AdoptHostStandardStream_nid_no_patch(2, saved), "cannot preserve host stderr");
    require(::_dup2(guest[1], 2) == 0, "cannot redirect guest stderr");
    require(ShaderDiskCache::Enabled(), "shader disk cache was disabled");
    ShaderDiskCache::Shutdown();
    std::fflush(stderr);
    std::fflush(HostStandardErrorFile_nid_no_patch());
    require(::_dup2(original, 2) == 0, "cannot restore stderr");
    ::_close(original);
    DWORD hostBytes = 0, guestBytes = 0;
    require(::PeekNamedPipe(reinterpret_cast<HANDLE>(::_get_osfhandle(capture[0])), nullptr, 0, nullptr, &hostBytes, nullptr) != 0, "cannot inspect host capture");
    require(::PeekNamedPipe(reinterpret_cast<HANDLE>(::_get_osfhandle(guest[0])), nullptr, 0, nullptr, &guestBytes, nullptr) != 0, "cannot inspect guest capture");
    std::string host(hostBytes, '\0');
    if (hostBytes != 0) require(::_read(capture[0], host.data(), hostBytes) == static_cast<int>(hostBytes), "cannot read host capture");
    ::_close(capture[0]);
    ::_close(capture[1]);
    ::_close(guest[0]);
    ::_close(guest[1]);
    std::filesystem::remove_all(directory);
    require(guestBytes == 0, "shader cache diagnostic entered the guest stderr pipe");
    require(host.find("[shader-disk-cache]") != std::string::npos, "shader cache diagnostic did not reach host stderr");
}
#endif

void removeCacheDirectory(const std::filesystem::path& directory) {
    std::error_code error;
#ifdef _WIN32
    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(directory)) {
        if (!entry.is_directory()) files.push_back(entry.path());
    }
    constexpr auto dispositionInfoEx = static_cast<FILE_INFO_BY_HANDLE_CLASS>(21);
    constexpr DWORD deleteFile = 0x00000001, posixSemantics = 0x00000002;
    bool pendingDeletes = false;
    for (const auto& file : files) {
        const auto handle = CreateFileW(file.c_str(), DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE) error.assign(static_cast<int>(GetLastError()), std::system_category());
        require(!error, "cannot open " + file.string() + " for deletion: " + error.message());
        struct Close { HANDLE file; ~Close() { CloseHandle(file); } } close{handle};
        DWORD flags = deleteFile | posixSemantics;
        if (!SetFileInformationByHandle(handle, dispositionInfoEx, &flags, sizeof(flags))) {
            const DWORD failure = GetLastError();
            FILE_DISPOSITION_INFO disposition{TRUE};
            if (failure == ERROR_INVALID_PARAMETER) {
                SetFileInformationByHandle(handle, FileDispositionInfo, &disposition, sizeof(disposition));
                pendingDeletes = true;
            } else {
                error.assign(static_cast<int>(failure), std::system_category());
            }
        }
        require(!error, "cannot delete " + file.string() + ": " + error.message());
    }
    std::filesystem::remove_all(directory, error);
    if (error && pendingDeletes) {
        std::fprintf(stderr, "shader disk cache: %s has no POSIX delete (ERROR_INVALID_PARAMETER); entries the cache still maps cannot be deleted there, so the directory was left behind\n", directory.string().c_str());
        return;
    }
#else
    std::filesystem::remove_all(directory, error);
#endif
    require(!error, "cannot remove the shader cache test directory: " + error.message());
}

bool sameBinding(const DescriptorBinding& left, const DescriptorBinding& right) {
    return left.kind == right.kind && left.role == right.role && left.descriptorSet == right.descriptorSet && left.binding == right.binding && left.count == right.count && left.guestDescriptor == right.guestDescriptor && left.readOnly == right.readOnly && left.imageShape == right.imageShape && left.samplerDepthCompare == right.samplerDepthCompare && left.imageWritten == right.imageWritten && left.imageUintStorage == right.imageUintStorage && left.imageDepthCompare == right.imageDepthCompare && left.imageAtomic == right.imageAtomic && left.imageShapes == right.imageShapes && left.bufferAtomic == right.bufferAtomic && left.bufferWritten == right.bufferWritten && left.bufferRead == right.bufferRead && left.bufferExtent == right.bufferExtent && left.bufferReadBound == right.bufferReadBound && left.bufferReadExtent == right.bufferReadExtent && left.imageOverwrites == right.imageOverwrites && left.samplerUnnormalized == right.samplerUnnormalized && left.samplerIntegerBorder == right.samplerIntegerBorder && left.samplerCoordinatesIgnored == right.samplerCoordinatesIgnored && left.imageUnnormalized == right.imageUnnormalized && left.imageUnnormalizedBaseLevel == right.imageUnnormalizedBaseLevel && left.samplerScaledUnnormalized == right.samplerScaledUnnormalized && left.imageUnnormalizedScaled == right.imageUnnormalizedScaled && left.samplerAnisotropyScaled == right.samplerAnisotropyScaled && left.imageMips == right.imageMips && left.imageSamplers == right.imageSamplers;
}

bool sameBindings(const SharedList<DescriptorBinding>& left, const SharedList<DescriptorBinding>& right) {
    if (left.size() != right.size()) return false;
    for (std::size_t i = 0; i < left.size(); ++i) {
        if (!sameBinding(left[i], right[i])) return false;
    }
    return true;
}

constexpr std::size_t HeaderMagicOffset = 0;
constexpr std::size_t HeaderLayoutOffset = 4;
constexpr std::size_t HeaderFormatOffset = 8;
constexpr std::size_t HeaderSourceVersionOffset = 16;

constexpr std::size_t HeaderFrontVersionOffset = 24;
constexpr std::size_t HeaderKeyBytesOffset = 32;
constexpr std::size_t HeaderFixedBytesOffset = 40;
constexpr std::size_t HeaderKeyHashOffset = 56;
constexpr std::size_t HeaderFixedHashOffset = 64;
constexpr std::size_t HeaderBytes = ShaderDiskCache::EntryHeaderBytes;

std::size_t entryFixedOffset(std::size_t keyBytes) {
    return (HeaderBytes + keyBytes + 7u) / 8u * 8u;
}

void resealHeader(std::vector<std::byte>& file, std::span<const std::byte> key) {
    std::array<std::byte, HeaderBytes> header{};
    std::memcpy(header.data(), file.data(), HeaderBytes);
    std::fill(header.begin() + HeaderKeyHashOffset, header.begin() + HeaderKeyHashOffset + 8, std::byte{0});
    const auto keyHash = HashBytes(key, HashBytes(header));
    std::memcpy(file.data() + HeaderKeyHashOffset, &keyHash, sizeof(keyHash));
}

std::size_t entryFixedBytes(std::span<const std::byte> file) {
    std::uint64_t bytes = 0;
    std::memcpy(&bytes, file.data() + HeaderFixedBytesOffset, sizeof(bytes));
    return static_cast<std::size_t>(bytes);
}

std::size_t entryMetadataOffset(std::span<const std::byte> file, std::size_t keyBytes) {
    return (entryFixedOffset(keyBytes) + entryFixedBytes(file) + 7u) / 8u * 8u;
}

void resealFixed(std::vector<std::byte>& file, std::span<const std::byte> key) {
    const auto fixedHash = HashBytes(std::span<const std::byte>(file).subspan(entryFixedOffset(key.size()), entryFixedBytes(file)));
    std::memcpy(file.data() + HeaderFixedHashOffset, &fixedHash, sizeof(fixedHash));
    resealHeader(file, key);
}

template <typename Field>
void restampHeaderField(std::vector<std::byte>& file, std::span<const std::byte> key, std::size_t offset, Field value) {
    require(file.size() >= HeaderBytes + key.size(), "the entry is shorter than its header and key");
    std::memcpy(file.data() + offset, &value, sizeof(value));
    resealHeader(file, key);
}

void requireSameArtifact(const CompiledShaderArtifact& left, const CompiledShaderArtifact& right, const char* what) {
    const std::string prefix = std::string(what) + ": ";
    require(left.spirv == right.spirv, prefix + "SPIR-V differs");
    require(left.meshWindowBuffer == right.meshWindowBuffer, prefix + "mesh window buffer flags differ");
    require(left.dispatchThreadLimit == right.dispatchThreadLimit && left.splitStateLanes == right.splitStateLanes, prefix + "split dispatch state differs");
    require(left.bdaAbiVersion == right.bdaAbiVersion, prefix + "BDA ABI version differs");
    require(left.descriptorFaults == right.descriptorFaults, prefix + "descriptor fault count differs");
    require(left.windowLaneGuards == right.windowLaneGuards, prefix + "window lane guards differ");
    require(left.runtimeAbiVersion == right.runtimeAbiVersion, prefix + "runtime ABI version differs");
    require(left.memoryOffsetDword == right.memoryOffsetDword, prefix + "memory offset differs");
    require(left.shaderDataDwords == right.shaderDataDwords && left.imageMetadataDword == right.imageMetadataDword && left.runtimeImageCount == right.runtimeImageCount && left.runtimeImageResources == right.runtimeImageResources, prefix + "compact data layout differs");
    require(left.hostSubgroupSize == right.hostSubgroupSize && left.fullSubgroups == right.fullSubgroups, prefix + "host subgroup size differs");
    require(left.windowSelects == right.windowSelects, prefix + "window-select form flag differs");
    require(left.geometryItemDwords == right.geometryItemDwords, prefix + "geometry item size differs");
    require(left.groupMultiplier == right.groupMultiplier, prefix + "workgroup multiplier differs");
    require(left.vertexInputs == right.vertexInputs, prefix + "vertex inputs differ");
    require(left.vertexInputPatches == right.vertexInputPatches, prefix + "vertex type patches differ");
    require(left.registrationModule == right.registrationModule, prefix + "registration module flags differ");
    require(left.vertexOffsetSgpr == right.vertexOffsetSgpr && left.instanceOffsetSgpr == right.instanceOffsetSgpr, prefix + "offset SGPRs differ");
    require(left.vertexOffsetShared == right.vertexOffsetShared && left.instanceOffsetShared == right.instanceOffsetShared && left.observesVertexIndex == right.observesVertexIndex && left.vertexOffsetConflict == right.vertexOffsetConflict && left.instanceOffsetConflict == right.instanceOffsetConflict, prefix + "offset flags differ");
    require(left.parameterExports == right.parameterExports, prefix + "parameter exports differ");
    require(left.stencilReferences == right.stencilReferences, prefix + "stencil reference set differs");
    require(left.stencilReplaySafe == right.stencilReplaySafe, prefix + "stencil replay proof differs");
    require(left.stencilAttachmentExport == right.stencilAttachmentExport, prefix + "stencil attachment mode differs");
    require(left.bdaWrites == right.bdaWrites, prefix + "BDA write flag differs");
    require(left.layerReplaySafe == right.layerReplaySafe, prefix + "layer replay proof differs");
    require(left.stencilReferenceDword == right.stencilReferenceDword, prefix + "stencil replay push offset differs");
    require(left.fragmentParameters.size() == right.fragmentParameters.size(), prefix + "fragment parameter count differs");
    for (std::size_t i = 0; i < left.fragmentParameters.size(); ++i) {
        const auto& a = left.fragmentParameters[i];
        const auto& b = right.fragmentParameters[i];
        require(a.location == b.location && a.sourceLocation == b.sourceLocation && a.flat == b.flat && a.perVertex == b.perVertex && a.custom == b.custom, prefix + "fragment parameter differs");
    }
}

void requireSameResult(const RecompileResult& left, const RecompileResult& right, const char* what) {
    requireSameArtifact(left, right, what);
    const std::string prefix = std::string(what) + ": ";
    require(sameBindings(left.bindings, right.bindings), prefix + "bindings differ");
    require(left.pushConstants == right.pushConstants, prefix + "push constants differ");
    require(left.readsDepthRemapPush == right.readsDepthRemapPush, prefix + "depth remap push reads differ");
    require(left.specialization == right.specialization, prefix + "specialization constants differ");
    require(left.workgroupMemoryDwords == right.workgroupMemoryDwords, prefix + "workgroup memory stride differs");
    require(left.poisonedSrtReads == right.poisonedSrtReads, prefix + "poisoned SRT read counts differ");
    require(left.shaderDataUserWords == right.shaderDataUserWords, prefix + "shader-data user words differ");
    require(left.imageTableRanges == right.imageTableRanges && left.imageTableShader == right.imageTableShader && left.imageTableFaults == right.imageTableFaults && left.imageTablePoison.size() == right.imageTablePoison.size(), prefix + "image table invocation data differs");
    require(left.imageTableReadRanges == right.imageTableReadRanges, prefix + "image table read ranges differ");
    require(left.imageTableRecords == right.imageTableRecords, prefix + "image table record layouts differ");
    require(left.userDataRegisterReads == right.userDataRegisterReads, prefix + "user data register read mask differs");
    for (std::size_t i = 0; i < left.imageTablePoison.size(); ++i) {
        const auto& a = left.imageTablePoison[i];
        const auto& b = right.imageTablePoison[i];
        require(a.words == b.words && a.dwordCount == b.dwordCount && a.resource == b.resource && a.reason == b.reason, prefix + "image table poison differs");
    }
    require(left.vertexAttributes.size() == right.vertexAttributes.size(), prefix + "vertex attribute count differs");
    for (std::size_t i = 0; i < left.vertexAttributes.size(); ++i) {
        const auto& a = left.vertexAttributes[i];
        const auto& b = right.vertexAttributes[i];
        require(a.location == b.location && a.components == b.components && a.resource.fields == b.resource.fields && a.fetchIndex == b.fetchIndex && a.formatComponents == b.formatComponents, prefix + "vertex attribute differs");
    }
    require(left.barycentricEmulation.active == right.barycentricEmulation.active && left.barycentricEmulation.smooth == right.barycentricEmulation.smooth && left.barycentricEmulation.linear == right.barycentricEmulation.linear, prefix + "barycentric emulation differs");
    require(left.meshBarycentrics == right.meshBarycentrics, prefix + "mesh barycentric layout differs");
}

void requireSameVariant(const CompiledVariant& left, const CompiledVariant& right, const char* what) {
    requireSameArtifact(left.artifact, right.artifact, what);
    const std::string prefix = std::string(what) + ": ";
    const auto& a = left.info;
    const auto& b = right.info;
    require(a.stage == b.stage && a.shaderHash == b.shaderHash && a.waveSize == b.waveSize && a.userDataBase == b.userDataBase && a.userDataCount == b.userDataCount && a.scratchDwords == b.scratchDwords && a.paramExportMask == b.paramExportMask, prefix + "compiled info differs");
    require(a.info == b.info, prefix + "shader info differs");
    require(a.bindings == b.bindings, prefix + "info binding layout differs");
    require(left.finalStepInput == right.finalStepInput, prefix + "final step input differs");
    require(left.bindings.layout == right.bindings.layout, prefix + "allocation layout differs");
    require(left.bindings.pushConstantOffsetBytes == right.bindings.pushConstantOffsetBytes && left.bindings.pushConstantSizeBytes == right.bindings.pushConstantSizeBytes, prefix + "push constant range differs");
}

DescriptorBinding sampleBinding(std::uint32_t seed) {
    DescriptorBinding binding{};
    binding.kind = DescriptorKind::StorageImage;
    binding.role = DescriptorRole::GuestImages;
    binding.descriptorSet = 0;
    binding.binding = 29 + seed;
    binding.count = 3;
    binding.guestDescriptor = {0x11111111u * seed, 0xdeadbeefu, 0x80000000u, 7u, 0u, 0xffffffffu, 42u, seed};
    binding.readOnly = seed % 2 == 0;
    binding.imageShape = DescriptorImageShape::Image2DArray;
    binding.samplerDepthCompare = {true, false, true};
    binding.imageDepthCompare = {false, true, false};
    binding.imageWritten = {false, true, true};
    binding.imageMips = {0u, 0u, 1u};
    binding.imageUintStorage = {true, false, seed % 2 == 0};
    binding.imageAtomic = {false, true, false};
    binding.imageShapes = {DescriptorImageShape::Image2D, DescriptorImageShape::Image3D};
    binding.bufferAtomic = {true};
    binding.bufferWritten = {false, false, true, true, false};
    binding.samplerUnnormalized = {false, true, true};
    binding.samplerIntegerBorder = {true, false, seed % 2 == 1};
    binding.samplerCoordinatesIgnored = {false, seed % 2 == 0, true};
    binding.samplerAnisotropyScaled = {seed % 2 == 1, false, true};
    binding.imageUnnormalized = {true, false, seed % 2 == 0};
    binding.imageUnnormalizedBaseLevel = {false, true, seed % 3 == 0};
    binding.samplerScaledUnnormalized = {false, false, true, seed % 2 == 0};
    binding.imageUnnormalizedScaled = {true, true, false, seed % 2 == 1};
    binding.imageSamplers = {0x5u, 0u, 0x8000000080000000u};
    binding.bufferRead = {true, false, false, true, true, false};
    binding.bufferExtent = {32, 0, 16, 4096, 8, 0};
    binding.bufferReadBound = {0, 0, 16, 0, 68, 0};
    binding.bufferReadExtent = {0, 4, 8, 12, 16, 0};
    auto& overwrite = binding.imageOverwrites.emplace_back();
    overwrite.proved = true;
    overwrite.axes[0].tile = 8;
    return binding;
}

RecompileResult sampleResult() {
    RecompileResult result;
    result.meshWindowBuffer = true;
    result.dispatchThreadLimit = true;
    result.splitStateLanes = 64u;
    constexpr std::array<std::uint32_t, 5> header{spv::MagicNumber, 0x00010300u, 0u, 1u, 0u};
    std::vector<std::uint32_t> words(1000, (1u << 16u) | spv::OpNop);
    std::ranges::copy(header, words.begin());
    result.spirv = std::move(words);
    result.bindings = {sampleBinding(1), sampleBinding(2)};
    result.bindings[1].kind = DescriptorKind::StorageBuffer;
    result.bindings[1].role = DescriptorRole::GuestBuffers;
    result.bindings[1].imageShape.reset();
    result.pushConstants = {std::byte{1}, std::byte{0xff}, std::byte{0}, std::byte{0x80}, std::byte{7}};
    result.readsDepthRemapPush = true;
    result.bdaAbiVersion = 3;
    result.descriptorFaults = 2;
    result.windowLaneGuards = 7u;
    result.memoryOffsetDword = 7;
    result.hostSubgroupSize = 32;
    result.fullSubgroups = true;
    result.windowSelects = true;
    result.groupMultiplier = 3u;
    result.workgroupMemoryDwords = 32769u;
    result.vertexInputs = {{1, 4, 2}, {5, 2, 0}};
    result.vertexInputPatches = {{1, 20, {7, 8, 9}}, {5, 40, {10, 11, 12}}};
    result.registrationModule = true;
    result.specialization = {{512, 4}, {516, 0x3f800000u}, {517, 0}};
    result.vertexAttributes = {{1, 4, {{0x1000u, 0x20000u, 0x30u, 0x4u}}, 2}, {5, 2, {{9u, 8u, 7u, 6u}}, 0}};
    result.vertexInputs[0].outputMask = 5u;
    result.vertexAttributes[0].formatComponents = 3u;
    result.vertexOffsetSgpr = 12;
    result.instanceOffsetSgpr = -1;
    result.vertexOffsetShared = true;
    result.instanceOffsetShared = false;
    result.observesVertexIndex = true;
    result.vertexOffsetConflict = false;
    result.instanceOffsetConflict = true;
    result.parameterExports = {0, 3, 7};
    result.geometryItemDwords = 31u;
    result.fragmentParameters = {{0, 1, true, false, true}, {2, 3, false, true}};
    result.stencilReferences = {0u, 17u, 255u};
    result.stencilReplaySafe = true;
    result.stencilAttachmentExport = true;
    result.bdaWrites = true;
    result.layerReplaySafe = true;
    result.stencilReferenceDword = 23u;
    result.poisonedSrtReads = 3;
    result.shaderDataUserWords = {2u, 0xffffffffu, 9u};
    result.barycentricEmulation = {true, false, true};
    result.meshBarycentrics = MeshBarycentricLayout{{true, true, false}, {FragmentParameter{0, 2, false, true}, FragmentParameter{3, 3, false, false}}};
    result.variantId = 99;
    result.imageTablePoison = {{{1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u}, 8u, 2u, 6u}, {{9u, 0u, 0u, 0u, 0u, 0u, 0u, 0u}, 4u, 0xffffffffu, 19u}};
    result.imageTableRanges = {{0x1000u, 0x200u}, {0x5000000000ull, 48u}};
    result.imageTableReadRanges = {{{0x1000u, 32u}, {0x1040u, 32u}}, {}, {{0x5000000000ull, 16u}}};
    result.imageTableRecords = {{0x1000u, 32u, 32u}, {}, {0x5000000000ull, 64u, 16u}};
    result.imageTableShader = 0x80003aa700ull;
    result.imageTableFaults = 3u;
    result.userDataRegisterReads = (std::uint64_t{1} << 63u) | (std::uint64_t{1} << 32u) | 0x25u;
    return result;
}

CompiledVariant sampleVariant() {
    CompiledVariant variant;
    variant.artifact = sampleResult();
    variant.artifact.spirv = std::vector<std::uint32_t>{
        0x07230203u, 0x00010000u, 0u, 5u, 0u,
        0x00020011u, 1u,
        0x0003000eu, 0u, 1u,
        0x0005000fu, 5u, 3u, 0x6e69616du, 0u,
        0x00060010u, 3u, 17u, 1u, 1u, 1u,
        0x00020013u, 1u,
        0x00030021u, 2u, 1u,
        0x00050036u, 1u, 3u, 0u, 2u,
        0x000200f8u, 4u,
        0x000100fdu,
        0x00010038u,
    };
    variant.layout = {0, 0, 0, 128};
    auto& info = variant.info;
    info.stage = IrShaderStage::Compute;
    info.shaderHash = 0x123456789abcdefull;
    info.waveSize = 32;
    info.userDataBase = 4;
    info.userDataCount = 16;
    info.scratchDwords = 8;
    info.paramExportMask = 0x5;
    info.info.scratchDwords = 8;
    info.info.sharedMemoryBytes = 4096;
    BufferResource buffer{};
    buffer.source = 3;
    buffer.firstUsePc = 0x40;
    buffer.maxByteExtent = 256;
    buffer.staticReadExtent = 68;
    buffer.dynamicAccess = true;
    buffer.imageAlias = 1;
    buffer.read = true;
    buffer.atomic = true;
    buffer.scalar = true;
    buffer.descriptorFormatted = true;
    buffer.formattedReadMask = 5u;
    buffer.typedAlignment = 2u;
    buffer.baseFormattedReads = true;
    buffer.returnsData = true;
    buffer.baseReadZeroMasks = {{2u, 0x00ff0000u}, {5u, 0xffffu}};
    info.info.buffers = {buffer, BufferResource{}};
    ImageResource image{};
    image.source = 5;
    image.firstUsePc = 0x80;
    image.resourceClass = ImageResourceClass::Storage;
    image.numericClass = IrTextureNumericClass::Uint;
    image.mipMode = ImageMipMode::DynamicStorage;
    image.mipCount = 4;
    image.shaderSwizzle = 0x321u;
    image.written = true;
    image.srgbDecode = true;
    image.cube = true;
    image.r128 = true;
    image.fmaskCompatible = false;
    image.depthBitsCompatible = false;
    image.constantSwizzle = true;
    image.constantSwizzleCompatible = false;
    image.cubeFaceCompatible = false;
    image.flatVolumeCompatible = false;
    image.singleMipPlaneBiasCompatible = true;
    image.volumeArraySampleCompatible = true;
    image.flatLineCompatible = false;
    image.flatVolumeLineCompatible = false;
    image.dimensionQueryOnly = false;
    image.sampledOnly = false;
    image.foldTexelOffsetsOnly = true;
    image.cubeTexelOffsetsOnly = true;
    image.remappedDepth1D = true;
    image.gathered = true;
    image.layerRowsCompatible = false;
    image.layerRows = true;
    image.maxArrayLayers = 0x01020304u;
    image.optionalDescriptor = true;
    image.byElements = 4;
    image.byComponents = 1;
    image.emulatedCompare = 0x1a07u;
    image.table = 0;
    image.tableOperation = TableOperation::Unsupported;
    image.targetMerge = true;
    info.info.images = {image};
    ResourceMaterializer::PrepareImageModes(info.info);
    info.info.samplers = {{7, 0x10, 3, true, false, SamplerUseExplicitLod | SamplerUseGather, true, 1}};
    info.info.usesFaultBuffer = true;
    info.info.sampledPairs = {{0, 0, 0x10, false, true}};
    StageInput input{};
    input.kind = StageInputKind::GlobalInvocationId;
    input.location = 2;
    input.componentCount = 3;
    input.debugName = "gid";
    input.perVertex = true;
    info.info.inputs = {input};
    StageOutput output{};
    output.kind = StageOutputKind::Mrt;
    output.index = 1;
    output.location = 4;
    output.debugName = "mrt1";
    StageOutput stereoX{};
    stereoX.kind = StageOutputKind::StereoX;
    stereoX.location = 5;
    stereoX.debugName = "out_stereo_x";
    info.info.outputs = {output, stereoX};
    info.info.vertexFetchComponents[3] = 4;
    info.info.vertexOffsetSgpr = 6;
    info.info.hasBitwiseXor = true;
    info.info.usesDma = true;
    info.info.usesFaultBuffer = true;
    info.info.rasterPrimitive = true;
    info.info.layerExported = true;
    info.bindings.pushDataStartDword = 2;
    info.bindings.memoryOffsetDword = 1;
    info.bindings.memoryOffsetCount = 5;
    info.bindings.sampledImageStateCount = 4;
    info.bindings.stencilReferenceDword = 23u;
    info.bindings.userDataRegisters = {4, 5, 9};
    info.bindings.descriptors = {{DescriptorBindingKind::Buffers, {0, 1}}, {DescriptorBindingKind::FlattenedSrt, {}}};
    variant.bindings.layout = info.bindings;
    variant.bindings.pushConstantOffsetBytes = 16;
    variant.bindings.pushConstantSizeBytes = 112;
    return variant;
}

struct SampleRequest {
    std::vector<std::uint32_t> code{0xe0700000u, 0x80000000u, 0xbf810000u, 0x12345678u};
    std::vector<std::uint32_t> userData{0x10000000u, 0x00100000u, 0x40u, 0x00027facu};
    std::array<std::uint32_t, 2> capabilities{1u, 61u};
    std::array<std::string_view, 1> extensions{"SPV_KHR_storage_buffer_storage_class"};
    std::array<std::byte, 16> header{};
    RecompileRequest request{};
    std::uint32_t hostSubgroupSize = 32;

    SampleRequest() {
        request.shader = {ShaderStage::Compute, 0x20000u, code, 0x1f000u, header};
        request.context.waveSize = 64;
        request.context.userDataBaseRegister = 0;
        request.context.userData = userData;
        request.context.compute = ShaderComputeStageInfo{{64u, 1u, 1u}, 0u, {false, false, false}, false, 1u};
        request.target.vulkanVersion = 0x00403000u;
        request.target.spirvVersion = 0x00010600u;
        request.target.subgroupSize = 32;
        request.target.bdaAbiVersion = ShaderRecompiler::BdaAbi::Version;
        request.target.supportedCapabilities = capabilities;
        request.target.supportedExtensions = extensions;
        request.target.maxWorkgroupSize = {1024u, 1024u, 64u};
        request.target.maxWorkgroupInvocations = 1024;
        request.target.maxWorkgroupSharedMemoryBytes = 49152;
        request.layout = {0, 0, 0, 128};
    }

    std::vector<std::byte> Key() {
        request.shader.code = code;
        request.context.userData = userData;
        request.target.supportedCapabilities = capabilities;
        std::vector<std::byte> key;
        ShaderDiskCache::BuildKey(request, hostSubgroupSize, key);
        return key;
    }
};

void verifyResultRoundTrip() {
    const auto result = sampleResult();
    std::vector<std::byte> bytes;
    ShaderDiskCache::EncodeResult(result, bytes);
    RecompileResult decoded;
    require(ShaderDiskCache::DecodeResult(bytes, decoded), "an encoded result does not decode");
    requireSameResult(result, decoded, "result round trip");
    require(decoded.variantId == 0 && !decoded.cacheHit, "the per-process fields were stored");
    auto memoized = result;
    const auto storedMemo = std::make_shared<const std::vector<std::uint32_t>>(std::vector<std::uint32_t>{1u, 2u, 3u});
    memoized.drawKeyMemo.words.store(storedMemo);
    memoized.drawKeyMemo.raw.store(storedMemo.get());
    std::vector<std::byte> memoizedBytes;
    ShaderDiskCache::EncodeResult(memoized, memoizedBytes);
    require(memoizedBytes == bytes, "the draw key memo was stored");
    RecompileResult memoizedDecoded;
    memoizedDecoded.drawKeyMemo.words.store(storedMemo);
    memoizedDecoded.drawKeyMemo.raw.store(storedMemo.get());
    require(ShaderDiskCache::DecodeResult(memoizedBytes, memoizedDecoded) && !memoizedDecoded.drawKeyMemo.words.load() && memoizedDecoded.drawKeyMemo.raw.load() == nullptr, "a decoded result has a draw key memo");
    for (std::size_t size = 0; size < bytes.size(); size += size < 256 ? 1 : 97) {
        RecompileResult partial;
        require(!ShaderDiskCache::DecodeResult(std::span(bytes).first(size), partial), "a result truncated to " + std::to_string(size) + " bytes decodes");
    }
    auto longer = bytes;
    longer.push_back(std::byte{0});
    require(!ShaderDiskCache::DecodeResult(longer, decoded), "a result with a trailing byte decodes");
    bytes.clear();
    ShaderDiskCache::EncodeResult(RecompileResult{}, bytes);
    require(ShaderDiskCache::DecodeResult(bytes, decoded), "an empty result does not decode");
    requireSameResult(RecompileResult{}, decoded, "empty result round trip");
    auto incompatible = result;
    incompatible.runtimeAbiVersion = RuntimeAbi::Version + 1u;
    bytes.clear();
    ShaderDiskCache::EncodeResult(incompatible, bytes);
    require(!ShaderDiskCache::DecodeResult(bytes, decoded), "an incompatible runtime ABI result decodes");
}

void verifyElementFlags() {
    ElementFlags flags;
    flags.reserve(256);
    require(flags.empty(), "reserving element flags changed their size");
    std::vector<bool> expected;
    for (std::size_t index = 0; index < 70; ++index) {
        flags.push_back(index % 3 == 0);
        expected.push_back(index % 3 == 0);
        require(flags == expected, "element flags differ from a vector after " + std::to_string(index + 1) + " entries");
    }
    flags.reserve(512);
    const auto copy = flags;
    require(copy == flags && copy.size() == 70 && copy.at(69) && !copy.at(68), "a copy of spilled element flags differs");
    require(std::count(flags.begin(), flags.end(), true) == 24, "spilled element flags do not iterate");
    auto writable = flags;
    writable[69] = false;
    writable.back().flip();
    writable[0] = writable[1];
    require(writable.size() == 70 && writable.back() && !writable[0] && writable[3], "a write through a spilled flag was lost");
    writable.resize(3);
    require(writable == std::vector<bool>{false, false, false}, "shrinking spilled element flags kept the wrong entries");
    writable.resize(5, true);
    writable[1] = true;
    writable.back().flip();
    require(writable == std::vector<bool>{false, true, false, true, false}, "a write through an inline flag was lost");
    auto result = sampleResult();
    result.bindings[1].bufferWritten = flags;
    std::vector<std::byte> bytes;
    ShaderDiskCache::EncodeResult(result, bytes);
    RecompileResult decoded;
    require(ShaderDiskCache::DecodeResult(bytes, decoded) && decoded.bindings[1].bufferWritten == expected, "spilled element flags do not round trip");
    flags.assign(3, true);
    require(flags == std::vector<bool>{true, true, true}, "assigned element flags kept spilled entries");
    flags.clear();
    require(flags.empty() && flags == ElementFlags{}, "cleared element flags are not empty");
}

CompiledVariant liftedOffsetVariant(std::uint32_t count) {
    auto variant = sampleVariant();
    variant.info.bindings.liftedOffsetCount = count;
    variant.bindings.layout.liftedOffsetCount = count;
    variant.artifact.liftedOffsetValues.clear();
    for (std::uint32_t slot = 0; slot < count; ++slot) variant.artifact.liftedOffsetValues.push_back(0x40u + slot * 4u);
    return variant;
}

ShaderDiskCache::LoadStatus decodeWithoutThrow(std::span<const std::byte> file, std::span<const std::byte> key, CompiledVariant& variant, const std::string& what) {
    try {
        return ShaderDiskCache::DecodeEntry(file, key, variant);
    } catch (const std::exception& error) {
        throw std::runtime_error(what + " throws instead of being rejected: " + error.what());
    }
}

void verifyLiftedOffsetCapacity() {
    SampleRequest sample;
    const auto key = sample.Key();
    const auto atCapacity = liftedOffsetVariant(LiftedOffsetCapacity);
    CompiledVariant decoded;
    require(decodeWithoutThrow(ShaderDiskCache::EncodeEntry(key, atCapacity), key, decoded, "an entry at the lifted-offset capacity") == ShaderDiskCache::LoadStatus::Loaded, "an entry with " + std::to_string(LiftedOffsetCapacity) + " lifted offsets does not decode");
    requireSameVariant(atCapacity, decoded, "lifted offsets at capacity");
    require(decoded.artifact.liftedOffsetValues == atCapacity.artifact.liftedOffsetValues, "lifted offset values do not round trip");
    for (const bool allocation : {false, true}) {
        auto oversized = atCapacity;
        (allocation ? oversized.bindings.layout : oversized.info.bindings).liftedOffsetCount = LiftedOffsetCapacity + 1u;
        const std::string what = std::string("an entry whose ") + (allocation ? "allocation" : "info") + " layout claims " + std::to_string(LiftedOffsetCapacity + 1u) + " lifted offsets";
        CompiledVariant rejected;
        require(decodeWithoutThrow(ShaderDiskCache::EncodeEntry(key, oversized), key, rejected, what) == ShaderDiskCache::LoadStatus::Rejected, what + " is not rejected");
        require(rejected.info.bindings.liftedOffsetCount == 0 && rejected.bindings.layout.liftedOffsetCount == 0 && rejected.artifact.liftedOffsetValues.empty(), what + " changed the variant it was rejected into");
    }
    for (const std::size_t values : {std::size_t{0}, std::size_t{LiftedOffsetCapacity - 1u}, std::size_t{LiftedOffsetCapacity + 1u}}) {
        auto mismatched = atCapacity;
        mismatched.artifact.liftedOffsetValues.resize(values, 0x7cu);
        const std::string what = "an entry with " + std::to_string(values) + " lifted offset values for " + std::to_string(LiftedOffsetCapacity) + " lifted words";
        CompiledVariant rejected;
        require(decodeWithoutThrow(ShaderDiskCache::EncodeEntry(key, mismatched), key, rejected, what) == ShaderDiskCache::LoadStatus::Rejected, what + " is not rejected");
    }
}

void verifyEntryRoundTrip() {
    SampleRequest sample;
    const auto key = sample.Key();
    const auto variant = sampleVariant();
    const auto file = ShaderDiskCache::EncodeEntry(key, variant);
    CompiledVariant decoded;
    require(ShaderDiskCache::DecodeEntry(file, key, decoded) == ShaderDiskCache::LoadStatus::Loaded, "an encoded entry does not decode");
    requireSameVariant(variant, decoded, "entry round trip");
    require(decoded.artifact.variantId == 0, "the artifact stored a per-process id");

    for (const auto count : {0u, 2u}) {
        auto malformed = variant;
        malformed.artifact.spirv = std::vector<std::uint32_t>{spv::MagicNumber, 0x00010300u, 0u, 1u, 0u, (count << 16u) | spv::OpNop};
        const auto malformedFile = ShaderDiskCache::EncodeEntry(key, malformed);
        require(ShaderDiskCache::DecodeEntry(malformedFile, key, decoded) == ShaderDiskCache::LoadStatus::Rejected, "an entry with an invalid SPIR-V instruction word count loads");
    }

    for (std::size_t size = 0; size < file.size(); size += size < 512 ? 1 : 131) {
        CompiledVariant partial;
        require(ShaderDiskCache::DecodeEntry(std::span(file).first(size), key, partial) == ShaderDiskCache::LoadStatus::Rejected, "an entry truncated to " + std::to_string(size) + " bytes is not rejected");
    }
    const auto metadataOffset = entryMetadataOffset(file, key.size());
    CompiledVariant intact;
    require(ShaderDiskCache::DecodeEntry(file, key, intact) == ShaderDiskCache::LoadStatus::Loaded, "the undamaged entry does not load");
    for (std::size_t offset = 0; offset < file.size(); offset += offset < 512 ? 1 : 61) {
        auto damaged = file;
        damaged[offset] ^= std::byte{0x10};
        CompiledVariant partial;
        const auto status = ShaderDiskCache::DecodeEntry(damaged, key, partial);
        if (offset < metadataOffset) require(status == ShaderDiskCache::LoadStatus::Rejected, "an entry with byte " + std::to_string(offset) + " damaged is not rejected");
        else require(status == ShaderDiskCache::LoadStatus::Stale && partial.artifact.spirv == intact.artifact.spirv, "an entry with metadata byte " + std::to_string(offset) + " damaged is not offered as stale with its words");
    }
    auto longer = file;
    longer.push_back(std::byte{0});
    require(ShaderDiskCache::DecodeEntry(longer, key, decoded) == ShaderDiskCache::LoadStatus::Loaded, "an entry with unused bytes after its metadata does not load");
    requireSameVariant(variant, decoded, "entry with unused bytes after its metadata");
    auto otherKey = key;
    otherKey.back() ^= std::byte{1};
    require(ShaderDiskCache::DecodeEntry(file, otherKey, decoded) == ShaderDiskCache::LoadStatus::KeyMismatch, "an entry for another key loads");
    const auto previousVersion = ShaderDiskCache::EncodeEntryAt(key, variant, ShaderDiskCache::FrontVersion(), ShaderDiskCache::FormatVersion - 1u);
    CompiledVariant offered;
    require(ShaderDiskCache::DecodeEntry(previousVersion, key, offered) == ShaderDiskCache::LoadStatus::Stale && offered.artifact.spirv == variant.artifact.spirv, "an entry with the previous format version does not offer its final SPIR-V");
    const auto priorStencilVersion = ShaderDiskCache::EncodeEntryAt(key, variant, ShaderDiskCache::FrontVersion(), 32u);
    require(ShaderDiskCache::DecodeEntry(priorStencilVersion, key, offered) == ShaderDiskCache::LoadStatus::Stale && offered.artifact.spirv == variant.artifact.spirv, "an artifact with the prior stencil format does not offer its final SPIR-V");
    const auto upstreamVersion = ShaderDiskCache::EncodeEntryAt(key, variant, ShaderDiskCache::FrontVersion(), 33u);
    require(ShaderDiskCache::DecodeEntry(upstreamVersion, key, offered) == ShaderDiskCache::LoadStatus::Stale && offered.artifact.spirv == variant.artifact.spirv, "a stencil artifact with the upstream resource plan format does not offer its final SPIR-V");
    for (const auto version : {69u, 85u, 88u, 90u, 91u, 95u, 96u, 103u, 104u, 106u}) {
        const auto previousStencilVersion = ShaderDiskCache::EncodeEntryAt(key, variant, ShaderDiskCache::FrontVersion(), version);
        require(ShaderDiskCache::DecodeEntry(previousStencilVersion, key, offered) == ShaderDiskCache::LoadStatus::Stale && offered.artifact.spirv == variant.artifact.spirv, "a stencil attachment artifact with previous format " + std::to_string(version) + " does not offer its final SPIR-V");
    }
    auto incompatible = variant;
    incompatible.artifact.runtimeAbiVersion = RuntimeAbi::Version + 1u;
    const auto incompatibleFile = ShaderDiskCache::EncodeEntry(key, incompatible);
    require(ShaderDiskCache::DecodeEntry(incompatibleFile, key, decoded) == ShaderDiskCache::LoadStatus::Rejected, "an entry with an incompatible runtime ABI loads");
    auto unknownStage = variant;
    unknownStage.info.stage = static_cast<IrShaderStage>(static_cast<unsigned>(IrShaderStage::TessellationEvaluation) + 1u);
    require(ShaderDiskCache::DecodeEntry(ShaderDiskCache::EncodeEntry(key, unknownStage), key, decoded) == ShaderDiskCache::LoadStatus::Rejected, "an entry with an unknown shader stage loads");
    requireSameVariant(variant, decoded, "a rejected entry changed the decoded variant");
    verifyLiftedOffsetCapacity();
}

struct ScopedZstdEnabled {
    explicit ScopedZstdEnabled(bool enabled) : previous(ShaderDiskCache::ZstdEnabled()) {
        ShaderDiskCache::SetZstdEnabled(enabled);
    }
    ~ScopedZstdEnabled() {
        ShaderDiskCache::SetZstdEnabled(previous);
    }
    bool previous;
};

struct ScopedMaterializedSpirvBudget {
    explicit ScopedMaterializedSpirvBudget(std::uint64_t bytes) : previous(ShaderDiskCache::MaterializedSpirvBudget()) {
        ShaderDiskCache::SetMaterializedSpirvBudget(bytes);
    }
    ~ScopedMaterializedSpirvBudget() {
        ShaderDiskCache::SetMaterializedSpirvBudget(previous);
    }
    std::uint64_t previous;
};

void verifyZstdRoundTrip() {
    ScopedZstdEnabled zstdGuard(true);
    ScopedMaterializedSpirvBudget budgetGuard(0u);
    for (const std::size_t count : {0u, 1u, 7u, 16u, 1025u}) {
        std::vector<std::uint32_t> words(count);
        for (std::size_t index = 0; index < count; ++index) words[index] = static_cast<std::uint32_t>(index * 0x9e3779b1u + 0x12345678u);
        const SpirvContentHash expected{HashSpirvWords(words, 0x5eed5a1d00000001ull), HashSpirvWords(words, 0x5eed5a1d00000002ull)};
        require(HashSpirvContent(words) == expected, "single-pass SPIR-V content hash differs from two-pass hash");
    }
    SampleRequest sample;
    const auto key = sample.Key();
    auto variant = sampleVariant();
    variant.artifact.spirv = std::vector<std::uint32_t>(32768u);
    variant.artifact.spirv[0] = spv::MagicNumber;
    variant.artifact.spirv[1] = 0x00010500u;
    for (std::size_t index = 5; index < variant.artifact.spirv.size(); ++index) variant.artifact.spirv[index] = (1u << 16u) | static_cast<std::uint32_t>(index % 127u);
    variant.atomicLockTable = false;
    const auto compressed = ShaderDiskCache::EncodeEntry(key, variant);
    std::vector<std::byte> raw;
    {
        ScopedZstdEnabled rawGuard(false);
        raw = ShaderDiskCache::EncodeEntry(key, variant);
    }
    require(compressed.size() * 2u < raw.size(), "SPIR-V zstd did not reduce the encoded entry");
    auto stored = std::make_shared<const std::vector<std::byte>>(compressed);
    CompiledVariant decoded;
    require(ShaderDiskCache::DecodeEntry(*stored, key, decoded, stored) == ShaderDiskCache::LoadStatus::Loaded, "a compressed entry does not decode");
    require(decoded.artifact.spirv.Compressed() && !decoded.artifact.spirv.Mapped() && decoded.artifact.spirv.MappedBytes().empty(), "a compressed entry decoded from a heap owner reports itself as mapped");
    require(decoded.atomicLockTable == false, "decoded entry lost atomicLockTable=false");
    auto lockedVariant = variant;
    lockedVariant.atomicLockTable = true;
    CompiledVariant lockedDecoded;
    require(ShaderDiskCache::DecodeEntry(ShaderDiskCache::EncodeEntry(key, lockedVariant), key, lockedDecoded) == ShaderDiskCache::LoadStatus::Loaded && lockedDecoded.atomicLockTable == true, "decoded entry lost atomicLockTable=true");
    require(decoded.artifact.spirv.Compressed() && !decoded.artifact.spirv.Materialized(), "compressed SPIR-V was materialized while loading");
    require(decoded.artifact.spirv.ContentHash() == variant.artifact.spirv.ContentHash() && decoded.artifact.spirv.size() == variant.artifact.spirv.size(), "compressed SPIR-V metadata differs without materialization");
    require(decoded.artifact.spirv.Magic() == spv::MagicNumber && decoded.artifact.spirv.Version() == 0x00010500u, "compressed SPIR-V header metadata differs without materialization");
    require(!decoded.artifact.spirv.Materialized(), "compressed SPIR-V metadata materialized the payload");
    {
        auto invalidMagicVariant = variant;
        invalidMagicVariant.artifact.spirv[0] = 0xdeadbeefu;
        invalidMagicVariant.artifact.spirv[1] = 0x00010300u;
        const auto invalidMagicBytes = ShaderDiskCache::EncodeEntry(key, invalidMagicVariant);
        CompiledVariant invalidMagicDecoded;
        require(ShaderDiskCache::DecodeEntry(invalidMagicBytes, key, invalidMagicDecoded) == ShaderDiskCache::LoadStatus::Rejected, "a compressed entry with an invalid SPIR-V magic number loads");
        auto truncatedVariant = variant;
        truncatedVariant.artifact.spirv[variant.artifact.spirv.size() - 1u] = 2u << 16u;
        require(ShaderDiskCache::DecodeEntry(ShaderDiskCache::EncodeEntry(key, truncatedVariant), key, invalidMagicDecoded) == ShaderDiskCache::LoadStatus::Rejected, "a compressed entry whose last instruction is truncated loads");
    }
    {
        auto mutated = decoded.artifact.spirv;
        mutated[0] = 0x11223344u;
        mutated[1] = 0x00010400u;
        require(!mutated.Compressed() && mutated.Magic() == 0x11223344u && mutated.Version() == 0x00010400u, "mutated SPIR-V returned stale header metadata");
    }
    {
        const auto words = decoded.artifact.spirv.Words();
        require(decoded.artifact.spirv.Materialized() && std::ranges::equal(words, variant.artifact.spirv.Words()), "compressed SPIR-V does not round trip through a lease");
    }
    require(!decoded.artifact.spirv.Materialized(), "a released SPIR-V lease retained its decompressed words");
    {
        ScopedMaterializedSpirvBudget retainGuard(std::uint64_t{1} << 20u);
        CompiledVariant retained;
        require(ShaderDiskCache::DecodeEntry(*stored, key, retained, stored) == ShaderDiskCache::LoadStatus::Loaded && retained.artifact.spirv.Compressed(), "the retention fixture is not compressed");
        const auto first = retained.artifact.spirv.Words().data();
        require(retained.artifact.spirv.Materialized() && ShaderDiskCache::MaterializedSpirvBytes() == variant.artifact.spirv.size() * sizeof(std::uint32_t), "a released lease within the budget was not retained");
        require(retained.artifact.spirv.Words().data() == first, "a retained module was decompressed again");
        ShaderDiskCache::SetMaterializedSpirvBudget(0u);
        require(!retained.artifact.spirv.Materialized() && ShaderDiskCache::MaterializedSpirvBytes() == 0u, "a zero budget kept decompressed SPIR-V");
        require(std::ranges::equal(retained.artifact.spirv.Words(), variant.artifact.spirv.Words()), "a module decompressed again after eviction differs");
    }
    CompiledVariant rawDecoded;
    require(ShaderDiskCache::DecodeEntry(raw, key, rawDecoded) == ShaderDiskCache::LoadStatus::Loaded && !rawDecoded.artifact.spirv.Compressed(), "the zstd kill switch did not write raw SPIR-V");
    requireSameVariant(variant, rawDecoded, "raw kill switch round trip");
    auto journal = sampleResult();
    journal.spirv = std::vector<std::uint32_t>(16384u, 0x12345678u);
    std::vector<std::byte> journalBytes;
    ShaderDiskCache::EncodeResult(journal, journalBytes);
    RecompileResult journalDecoded;
    require(ShaderDiskCache::DecodeResult(journalBytes, journalDecoded) && !journalDecoded.spirv.Compressed(), "the pipeline journal SPIR-V codec is compressed instead of raw");
    require(std::ranges::equal(journalDecoded.spirv.Words(), journal.spirv.Words()), "the pipeline journal SPIR-V changed");
    const auto fixedOffset = entryFixedOffset(key.size());
    const auto metadataOffset = entryMetadataOffset(compressed, key.size());
    auto corrupt = compressed;
    corrupt[fixedOffset + entryFixedBytes(compressed) - 5u] ^= std::byte{0x40};
    require(ShaderDiskCache::DecodeEntry(corrupt, key, decoded) == ShaderDiskCache::LoadStatus::Rejected, "a corrupt compressed entry loads");
    for (std::size_t offset = 48u; offset < compressed.size(); offset += 97u) {
        auto changedCode = compressed;
        changedCode[offset] ^= std::byte{0x04};
        const auto expected = offset < metadataOffset ? ShaderDiskCache::LoadStatus::Rejected : ShaderDiskCache::LoadStatus::Stale;
        require(ShaderDiskCache::DecodeEntry(changedCode, key, decoded) == expected, "a compressed entry marked as complete loads after byte " + std::to_string(offset) + " changed");
    }
    require(ShaderDiskCache::DecodeEntry(std::span(compressed).first(compressed.size() / 2u), key, decoded) == ShaderDiskCache::LoadStatus::Rejected, "a truncated compressed entry loads");
    constexpr std::size_t spirvWordCountOffset = sizeof(std::uint64_t) * 3u + sizeof(std::uint32_t) * 2u;
    constexpr std::size_t spirvHeaderOffset = spirvWordCountOffset + sizeof(std::uint64_t) * 3u;
    constexpr std::size_t spirvByteCountOffset = spirvHeaderOffset + sizeof(std::uint32_t) * 2u;
    auto oversized = compressed;
    const std::uint64_t tooManyWords = ShaderDiskCache::MaxCachedSpirvWords + 1u;
    std::memcpy(oversized.data() + fixedOffset + spirvWordCountOffset, &tooManyWords, sizeof(tooManyWords));
    resealFixed(oversized, key);
    require(ShaderDiskCache::DecodeEntry(oversized, key, decoded) == ShaderDiskCache::LoadStatus::Rejected, "a cached SPIR-V count above the word limit loads");
    {
        const std::uint32_t spoofedMagic = 0xdeadbeefu;
        auto badHeader = compressed;
        std::memcpy(badHeader.data() + fixedOffset + spirvHeaderOffset, &spoofedMagic, sizeof(spoofedMagic));
        resealFixed(badHeader, key);
        CompiledVariant spoofedDecoded;
        require(ShaderDiskCache::DecodeEntry(badHeader, key, spoofedDecoded) == ShaderDiskCache::LoadStatus::Loaded, "spoofed header fixture failed to decode outer envelope");
        bool threw = false;
        try {
            static_cast<void>(spoofedDecoded.artifact.spirv.Words());
        } catch (const std::runtime_error&) {
            threw = true;
        }
        require(threw, "decompression accepted a zstd SPIR-V whose header metadata differed from decompressed words");
        const auto older = ShaderDiskCache::FrontVersion() ^ 0x5au;
        auto stale = ShaderDiskCache::EncodeEntry(key, variant, older);
        require(ShaderDiskCache::DecodeEntry(stale, key, spoofedDecoded) == ShaderDiskCache::LoadStatus::Stale && spoofedDecoded.artifact.spirv.Compressed() && std::ranges::equal(spoofedDecoded.artifact.spirv.Words(), variant.artifact.spirv.Words()), "a compressed entry of another front end does not offer its words");
        std::memcpy(stale.data() + fixedOffset + spirvHeaderOffset, &spoofedMagic, sizeof(spoofedMagic));
        resealFixed(stale, key);
        require(ShaderDiskCache::DecodeEntry(stale, key, spoofedDecoded) == ShaderDiskCache::LoadStatus::Rejected, "a compressed entry of another front end whose words do not decompress is offered for reuse");
    }
    {
        std::uint64_t byteCount = 0;
        std::memcpy(&byteCount, compressed.data() + fixedOffset + spirvByteCountOffset, sizeof(byteCount));
        const auto frameEnd = fixedOffset + spirvByteCountOffset + sizeof(byteCount) + static_cast<std::size_t>(byteCount);
        require(frameEnd == fixedOffset + entryFixedBytes(compressed), "the compressed words do not end the fixed part");
        std::vector<std::byte> trailing(compressed.begin(), compressed.begin() + static_cast<std::ptrdiff_t>(frameEnd));
        trailing.push_back(std::byte{0x5au});
        ++byteCount;
        std::memcpy(trailing.data() + fixedOffset + spirvByteCountOffset, &byteCount, sizeof(byteCount));
        const std::uint64_t fixedBytes = entryFixedBytes(compressed) + 1u;
        std::memcpy(trailing.data() + HeaderFixedBytesOffset, &fixedBytes, sizeof(fixedBytes));
        trailing.resize((trailing.size() + 7u) / 8u * 8u);
        trailing.insert(trailing.end(), compressed.begin() + static_cast<std::ptrdiff_t>(metadataOffset), compressed.end());
        resealFixed(trailing, key);
        require(ShaderDiskCache::DecodeEntry(trailing, key, decoded) == ShaderDiskCache::LoadStatus::Rejected, "a zstd SPIR-V payload with trailing bytes was accepted");
    }
}

void verifyZstdConcurrent() {
    ScopedZstdEnabled zstdGuard(true);
    ScopedMaterializedSpirvBudget budgetGuard(0u);
    SampleRequest sample;
    const auto key = sample.Key();
    auto variant = sampleVariant();
    variant.artifact.spirv = std::vector<std::uint32_t>(16384u, (1u << 16u) | spv::OpNop);
    std::ranges::copy(std::array<std::uint32_t, 5>{spv::MagicNumber, 0x00010300u, 0u, 1u, 0u}, variant.artifact.spirv.begin());
    const auto file = ShaderDiskCache::EncodeEntry(key, variant);
    auto stored = std::make_shared<const std::vector<std::byte>>(file);
    CompiledVariant decoded;
    require(ShaderDiskCache::DecodeEntry(*stored, key, decoded, stored) == ShaderDiskCache::LoadStatus::Loaded && decoded.artifact.spirv.Compressed(), "the concurrent fixture is not compressed");
    std::atomic<bool> start{false};
    std::atomic<unsigned> ready{0};
    std::vector<std::future<void>> readers;
    for (unsigned thread = 0; thread < 8u; ++thread) {
        readers.push_back(std::async(std::launch::async, [&] {
            ready.fetch_add(1u, std::memory_order_release);
            while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
            for (unsigned iteration = 0; iteration < 64u; ++iteration) {
                const auto words = decoded.artifact.spirv.Words();
                require(words.size() == variant.artifact.spirv.size() && words.front() == spv::MagicNumber && words.back() == ((1u << 16u) | spv::OpNop), "a concurrent compressed lease returned other words");
                require(decoded.artifact.spirv.ContentHash() == variant.artifact.spirv.ContentHash(), "a concurrent compressed read changed the identity");
            }
        }));
    }
    while (ready.load(std::memory_order_acquire) != readers.size()) std::this_thread::yield();
    start.store(true, std::memory_order_release);
    for (auto& reader : readers) reader.get();
    require(!decoded.artifact.spirv.Materialized(), "concurrent readers retained decompressed SPIR-V after their leases");
}

void verifyMaterializedLruRecency() {
    ScopedZstdEnabled zstdGuard(true);
    ScopedMaterializedSpirvBudget budgetGuard(0u);
    SampleRequest sample;
    const auto key = sample.Key();
    constexpr std::size_t words = 8192u;
    const auto bytes = static_cast<std::uint64_t>(words) * sizeof(std::uint32_t);
    const auto make = [&](std::uint32_t seed) {
        auto variant = sampleVariant();
        variant.artifact.spirv = std::vector<std::uint32_t>(words);
        std::ranges::copy(std::array<std::uint32_t, 5>{spv::MagicNumber, 0x00010300u, 0u, 1u, 0u}, variant.artifact.spirv.begin());
        for (std::size_t index = 5; index < words; ++index) variant.artifact.spirv[index] = (1u << 16u) | ((seed * 0x0101u + static_cast<std::uint32_t>(index)) & 0xffffu);
        return ShaderDiskCache::EncodeEntry(key, variant);
    };
    auto storeA = std::make_shared<const std::vector<std::byte>>(make(1u));
    auto storeB = std::make_shared<const std::vector<std::byte>>(make(2u));
    auto storeC = std::make_shared<const std::vector<std::byte>>(make(3u));
    CompiledVariant a;
    CompiledVariant b;
    CompiledVariant c;
    require(ShaderDiskCache::DecodeEntry(*storeA, key, a, storeA) == ShaderDiskCache::LoadStatus::Loaded && a.artifact.spirv.Compressed(), "the LRU fixture A is not compressed");
    require(ShaderDiskCache::DecodeEntry(*storeB, key, b, storeB) == ShaderDiskCache::LoadStatus::Loaded && b.artifact.spirv.Compressed(), "the LRU fixture B is not compressed");
    require(ShaderDiskCache::DecodeEntry(*storeC, key, c, storeC) == ShaderDiskCache::LoadStatus::Loaded && c.artifact.spirv.Compressed(), "the LRU fixture C is not compressed");
    ShaderDiskCache::SetMaterializedSpirvBudget(bytes * 2u);
    { const auto leased = a.artifact.spirv.Words(); require(leased.size() == words, "LRU fixture A materialized other words"); }
    { const auto leased = b.artifact.spirv.Words(); require(leased.size() == words, "LRU fixture B materialized other words"); }
    require(a.artifact.spirv.Materialized() && b.artifact.spirv.Materialized() && ShaderDiskCache::MaterializedSpirvBytes() == bytes * 2u, "two modules within the budget were not both retained");
    { const auto leased = a.artifact.spirv.Words(); require(leased.size() == words, "the recency refresh read other words"); }
    { const auto leased = c.artifact.spirv.Words(); require(leased.size() == words, "LRU fixture C materialized other words"); }
    require(a.artifact.spirv.Materialized(), "a touched module was evicted instead of the least recently used one");
    require(c.artifact.spirv.Materialized(), "the newly read module was not retained");
    require(!b.artifact.spirv.Materialized(), "the least recently used module survived its eviction");
    require(ShaderDiskCache::MaterializedSpirvBytes() == bytes * 2u, "the LRU budget was not restored to two modules");
    {
        const auto pinned = a.artifact.spirv.Words();
        { const auto leased = c.artifact.spirv.Words(); require(leased.size() == words, "LRU fixture C re-read failed"); }
        { const auto leased = b.artifact.spirv.Words(); require(leased.size() == words, "LRU fixture B re-read failed"); }
        { const auto hit = a.artifact.spirv.Words(); require(hit.data() == pinned.data(), "a live pinned lease re-materialized"); }
    }
    require(a.artifact.spirv.Materialized() && b.artifact.spirv.Materialized() && !c.artifact.spirv.Materialized(), "a live evicted module touched while leased was not re-retained in the LRU");
    ShaderDiskCache::SetMaterializedSpirvBudget(0u);
    require(ShaderDiskCache::MaterializedSpirvBytes() == 0u, "a zero budget kept decompressed SPIR-V");
}

void verifyLeaseLifetime() {
    const std::vector<std::uint32_t> expected{spv::MagicNumber, 0x00010000u, 1u, 2u, 3u};
    SharedSpirv::Lease raw;
    {
        SharedSpirv owned(expected);
        raw = owned.Words();
    }
    require(std::ranges::equal(raw, expected), "a raw SPIR-V lease did not retain its owner");
    SampleRequest sample;
    const auto key = sample.Key();
    auto variant = sampleVariant();
    variant.artifact.spirv = std::vector<std::uint32_t>(16384u, (1u << 16u) | spv::OpNop);
    std::ranges::copy(std::array<std::uint32_t, 5>{spv::MagicNumber, 0x00010300u, 0u, 1u, 0u}, variant.artifact.spirv.begin());
    const auto file = ShaderDiskCache::EncodeEntry(key, variant);
    SharedSpirv::Lease compressed;
    {
        CompiledVariant decoded;
        require(ShaderDiskCache::DecodeEntry(file, key, decoded) == ShaderDiskCache::LoadStatus::Loaded && decoded.artifact.spirv.Compressed(), "the lease lifetime fixture is not compressed");
        compressed = decoded.artifact.spirv.Words();
    }
    require(std::ranges::equal(compressed, variant.artifact.spirv.Words()), "a compressed SPIR-V lease did not retain its decompressed owner");
}

std::vector<std::byte> packBytes(const std::vector<std::pair<std::vector<std::byte>, std::vector<std::byte>>>& entries) {
    using namespace ShaderRecompiler::ShaderDiskCache;
    std::vector<PackRecord> records;
    std::uint64_t offset = sizeof(PackHeader) + entries.size() * sizeof(PackRecord);
    for (const auto& [key, entry] : entries) {
        records.push_back({PackKeyHash(key), offset, entry.size()});
        offset += entry.size();
    }
    std::sort(records.begin(), records.end(), [](const PackRecord& left, const PackRecord& right) { return left.hash < right.hash; });
    PackHeader header;
    header.sourceVersion = SourceVersion();
    header.fileBytes = offset;
    header.entryCount = entries.size();
    header.indexHash = ShaderRecompiler::HashBytes(std::as_bytes(std::span(records)));
    std::vector<std::byte> bytes(offset);
    std::memcpy(bytes.data(), &header, sizeof(header));
    std::memcpy(bytes.data() + sizeof(header), records.data(), records.size() * sizeof(PackRecord));
    std::size_t at = sizeof(header) + records.size() * sizeof(PackRecord);
    for (const auto& [key, entry] : entries) {
        std::memcpy(bytes.data() + at, entry.data(), entry.size());
        at += entry.size();
    }
    return bytes;
}

void verifyPrebuiltDynamicOffsets(const std::filesystem::path& directory) {
    using namespace ShaderRecompiler::ShaderDiskCache;
    constexpr auto assembly = R"(
OpCapability Shader
OpCapability ImageGatherExtended
OpMemoryModel Logical GLSL450
OpEntryPoint Fragment %main "main" %texture %uv %offset %color
OpExecutionMode %main OriginUpperLeft
OpDecorate %texture DescriptorSet 0
OpDecorate %texture Binding 0
OpDecorate %uv Location 0
OpDecorate %offset Location 1
OpDecorate %offset Flat
OpDecorate %color Location 0
%void = OpTypeVoid
%function = OpTypeFunction %void
%float = OpTypeFloat 32
%int = OpTypeInt 32 1
%coords = OpTypeVector %float 2
%texels = OpTypeVector %int 2
%rgba = OpTypeVector %float 4
%image = OpTypeImage %float 2D 0 0 0 1 Unknown
%combined = OpTypeSampledImage %image
%texturePtr = OpTypePointer UniformConstant %combined
%coordsPtr = OpTypePointer Input %coords
%texelsPtr = OpTypePointer Input %texels
%colorPtr = OpTypePointer Output %rgba
%texture = OpVariable %texturePtr UniformConstant
%uv = OpVariable %coordsPtr Input
%offset = OpVariable %texelsPtr Input
%color = OpVariable %colorPtr Output
%lod = OpConstant %float 0
%main = OpFunction %void None %function
%entry = OpLabel
%sampled = OpLoad %combined %texture
%coordsValue = OpLoad %coords %uv
%offsetValue = OpLoad %texels %offset
%sample = OpImageSampleExplicitLod %rgba %sampled %coordsValue Lod|Offset %lod %offsetValue
OpStore %color %sample
OpReturn
OpFunctionEnd
)";
    spvtools::SpirvTools tools(SPV_ENV_VULKAN_1_4);
    std::vector<std::uint32_t> words;
    require(tools.Assemble(assembly, &words), "cannot assemble the dynamic-offset shader");
    spvtools::ValidatorOptions options;
    options.SetAllowOffsetTextureOperand(true);
    require(tools.Validate(words.data(), words.size(), options), "the dynamic-offset shader fixture is invalid");

    SampleRequest sample;
    sample.request.shader.stage = ShaderStage::Fragment;
    sample.request.context.compute.reset();
    sample.request.target.nonConstantImageOffsets = true;
    const auto key = sample.Key();
    auto variant = sampleVariant();
    variant.info.stage = IrShaderStage::Pixel;
    variant.artifact.spirv = std::move(words);
    variant.finalStepInput = {0x2718u, 0x2818u};
    const auto entry = EncodeEntry(key, variant);
    const auto path = directory / "dynamic-offsets.pack";
    require(WriteFileAtomically(path, packBytes({{key, entry}})), "cannot write the dynamic-offset pack");
    const CachePack pack(path);
    require(pack.Valid(), "the dynamic-offset test pack is invalid");
    CompiledVariant decoded;
    PackLoadTimings timings;
    require(pack.Load(key, decoded, timings, false) == LoadStatus::Rejected, "a dynamic-offset pack entry loads without maintenance8");
    require(pack.Load(key, decoded, timings, sample.request.target.nonConstantImageOffsets) == LoadStatus::Loaded, "valid dynamic-offset prebuilt shader was rejected");
    requireSameVariant(variant, decoded, "packed dynamic-offset shader");
    require(DecodePrebuiltEntry(entry, key, decoded, false) == LoadStatus::Rejected, "a loose dynamic-offset entry loads without maintenance8");
    require(DecodePrebuiltEntry(entry, key, decoded, sample.request.target.nonConstantImageOffsets) == LoadStatus::Loaded, "valid loose dynamic-offset shader was rejected");
    requireSameVariant(variant, decoded, "loose dynamic-offset shader");
}

void verifyPrebuiltPackOwnership(const std::filesystem::path& directory) {
    using namespace ShaderRecompiler::ShaderDiskCache;
    SampleRequest sample;
    const auto key = sample.Key();
    const auto variant = sampleVariant();
    const auto path = directory / "ownership.pack";
    require(WriteFileAtomically(path, packBytes({{key, EncodeEntry(key, variant)}})), "cannot write the ownership test pack");
    const CachePack overBudget(path, sizeof(PackRecord) - 1u);
    require(!overBudget.Valid() && overBudget.Count() == 0, "a pack index exceeds its remaining memory budget");
    CompiledVariant first, second;
    PackLoadTimings timings;
    {
        CachePack pack(path, sizeof(PackRecord));
        require(pack.Valid(), "the ownership test pack is invalid");
        require(pack.Load(key, first, timings) == LoadStatus::Loaded, "cannot load the first packed variant");
        require(pack.Load(key, second, timings) == LoadStatus::Loaded, "cannot load the second packed variant");
        require(!first.artifact.spirv.Mapped() && !second.artifact.spirv.Mapped(), "validated SPIR-V still aliases the packed file");
    }
    {
        const auto firstWords = first.artifact.spirv.Words();
        const auto secondWords = second.artifact.spirv.Words();
        require(!firstWords.empty() && firstWords.data() != secondWords.data(), "packed SPIR-V shares storage across validated reads");
    }
    requireSameVariant(variant, first, "packed variant outlives its pack");
    auto edited = first.artifact.spirv;
    edited[0] ^= 1u;
    require(!edited.Compressed() && edited.Words()[0] != first.artifact.spirv.Words()[0], "editing a retained shader changed its original words");
    first = {};
    requireSameVariant(variant, second, "last packed variant retains its words");
    std::vector<std::byte> published;
    require(ReadWholeFile(path, published) && published == packBytes({{key, EncodeEntry(key, variant)}}), "editing packed SPIR-V modified the cache file");
    second = {};
    const auto makeUnaligned = [&](std::vector<std::byte> pack) {
        const auto offset = sizeof(PackHeader) + sizeof(PackRecord);
        pack.insert(pack.begin() + offset, std::byte{});
        PackHeader header;
        PackRecord record;
        std::memcpy(&header, pack.data(), sizeof(header));
        std::memcpy(&record, pack.data() + sizeof(header), sizeof(record));
        ++header.fileBytes;
        ++record.offset;
        std::memcpy(pack.data() + sizeof(header), &record, sizeof(record));
        header.indexHash = ShaderRecompiler::HashBytes(std::span<const std::byte>(pack).subspan(sizeof(header), sizeof(record)));
        std::memcpy(pack.data(), &header, sizeof(header));
        return pack;
    };
    {
        ScopedZstdEnabled rawGuard(false);
        const auto rawUnaligned = makeUnaligned(packBytes({{key, EncodeEntry(key, variant)}}));
        require(WriteFileAtomically(path, rawUnaligned), "cannot publish an unaligned raw packed entry");
        CachePack pack(path);
        require(pack.Valid(), "an unaligned raw packed entry was rejected");
        require(pack.Load(key, first, timings) == LoadStatus::Loaded && pack.Load(key, second, timings) == LoadStatus::Loaded, "an unaligned raw packed entry did not load");
        require(!first.artifact.spirv.Compressed() && !first.artifact.spirv.Mapped(), "an unaligned raw packed module was not copied into owned storage");
        const auto firstWords = first.artifact.spirv.Words();
        const auto secondWords = second.artifact.spirv.Words();
        require(firstWords.data() != secondWords.data(), "an unaligned raw packed module did not use aligned owned storage");
    }
    requireSameVariant(variant, first, "unaligned raw packed variant outlives its pack");
    requireSameVariant(variant, second, "second unaligned raw packed variant outlives its pack");
    {
        ScopedZstdEnabled zstdGuard(true);
        ScopedMaterializedSpirvBudget budgetGuard(0u);
        const auto zstdUnaligned = makeUnaligned(packBytes({{key, EncodeEntry(key, variant)}}));
        require(WriteFileAtomically(path, zstdUnaligned), "cannot publish an unaligned zstd packed entry");
        CachePack pack(path);
        require(pack.Valid(), "an unaligned zstd packed entry was rejected");
        require(pack.Load(key, first, timings) == LoadStatus::Loaded && pack.Load(key, second, timings) == LoadStatus::Loaded, "an unaligned zstd packed entry did not load");
        require(first.artifact.spirv.Compressed() && !first.artifact.spirv.Mapped() && !first.artifact.spirv.Materialized(), "an unaligned zstd packed entry aliases the pack or kept its decompressed words");
        require(first.artifact.spirv.Magic() == 0x07230203u && first.artifact.spirv.Version() == 0x00010000u && !first.artifact.spirv.Materialized(), "unaligned zstd packed header read materialized the payload");
        requireSameVariant(variant, first, "unaligned zstd packed variant outlives its pack");
        requireSameVariant(variant, second, "second unaligned zstd packed variant outlives its pack");
    }
}

void refreshIndexHash(std::vector<std::byte>& pack, std::size_t entries) {
    using namespace ShaderRecompiler::ShaderDiskCache;
    const auto index = std::span(pack).subspan(sizeof(PackHeader), entries * sizeof(PackRecord));
    const auto hash = ShaderRecompiler::HashBytes(index);
    std::memcpy(pack.data() + offsetof(PackHeader, indexHash), &hash, sizeof(hash));
}

void verifyPrebuiltPack(const std::filesystem::path& directory) {
    using namespace ShaderRecompiler::ShaderDiskCache;
    SampleRequest sample;
    const auto key = sample.Key();
    const auto variant = sampleVariant();
    const auto file = EncodeEntry(key, variant);
    auto otherKey = key;
    otherKey.back() ^= std::byte{1};
    const auto otherFile = EncodeEntry(otherKey, variant);
    std::filesystem::create_directories(directory);
    const auto writePack = [&](const char* name, const std::vector<std::byte>& bytes) {
        const auto path = directory / name;
        require(WriteFileAtomically(path, bytes), "cannot write the test pack");
        return path;
    };
    PackLoadTimings timings;
    CompiledVariant decoded;
    {
        CachePack pack(writePack("valid.pack", packBytes({{key, file}, {otherKey, otherFile}})));
        require(pack.Valid(), "a valid pack is rejected: " + pack.Error());
        require(pack.Count() == 2, "the pack does not hold both entries");
        require(pack.Load(key, decoded, timings) == LoadStatus::Loaded, "a pack entry does not load");
        requireSameVariant(variant, decoded, "pack round trip");
        auto missingKey = key;
        missingKey.front() ^= std::byte{1};
        require(pack.Load(missingKey, decoded, timings) == LoadStatus::Absent, "an absent key loads from the pack");
    }
    for (const auto wordCount : {0u, 5u}) {
        auto incompleteModule = variant;
        const auto leased = variant.artifact.spirv.Words();
        const auto words = std::span<const std::uint32_t>(leased).first(wordCount);
        incompleteModule.artifact.spirv = std::vector<std::uint32_t>(words.begin(), words.end());
        CachePack pack(writePack("incomplete-module.pack", packBytes({{key, EncodeEntry(key, incompleteModule)}})));
        require(pack.Valid(), "the incomplete-module test pack has an invalid index");
        require(pack.Load(key, decoded, timings) == LoadStatus::Rejected, "a pack entry without a complete SPIR-V module loads");
        requireSameVariant(variant, decoded, "a rejected packed entry changed the decoded variant");
    }
    {
        std::vector<std::pair<std::vector<std::byte>, std::vector<std::byte>>> mismatched;
        mismatched.emplace_back(otherKey, file);
        CachePack pack(writePack("mismatch.pack", packBytes(mismatched)));
        require(pack.Valid(), "the key mismatch pack is rejected: " + pack.Error());
        require(pack.Load(otherKey, decoded, timings) != LoadStatus::Loaded, "an entry stored under another key loads");
    }
    {
        auto bytes = packBytes({{key, file}});
        const auto truncated = static_cast<std::uint64_t>(file.size() / 2);
        std::memcpy(bytes.data() + sizeof(PackHeader) + offsetof(PackRecord, size), &truncated, sizeof(truncated));
        refreshIndexHash(bytes, 1);
        CachePack pack(writePack("truncated.pack", bytes));
        require(pack.Valid(), "the truncated-entry pack is rejected: " + pack.Error());
        require(pack.Load(key, decoded, timings) == LoadStatus::Rejected, "a truncated pack entry loads");
    }
    {
        auto bytes = packBytes({{key, file}});
        bytes[sizeof(PackHeader)] ^= std::byte{0x10};
        CachePack pack(writePack("corrupt-index.pack", bytes));
        require(!pack.Valid(), "a pack with a damaged index is accepted");
    }
    {
        auto bytes = packBytes({{key, file}});
        const auto outside = static_cast<std::uint64_t>(bytes.size()) + 16;
        std::memcpy(bytes.data() + sizeof(PackHeader) + offsetof(PackRecord, offset), &outside, sizeof(outside));
        refreshIndexHash(bytes, 1);
        CachePack pack(writePack("corrupt-record.pack", bytes));
        require(!pack.Valid(), "a pack with an out-of-range record is accepted");
    }
    {
        auto bytes = packBytes({{key, file}});
        const auto wrong = SourceVersion() + 1;
        std::memcpy(bytes.data() + offsetof(PackHeader, sourceVersion), &wrong, sizeof(wrong));
        CachePack pack(writePack("wrong-version.pack", bytes));
        require(!pack.Valid(), "a pack from another compiler source version is accepted");
    }
    {
        auto bytes = packBytes({{key, file}});
        bytes.front() ^= std::byte{0x10};
        CachePack pack(writePack("unknown-format.pack", bytes));
        require(!pack.Valid(), "a pack with an unknown format is accepted");
    }
}

SampleRequest prebuiltSample() {
    SampleRequest sample;
    sample.code[3] ^= 0x5a5a5a5au;
    return sample;
}

int runPrebuiltLoadingProcess() {
    using namespace ShaderRecompiler::ShaderDiskCache;
    SampleRequest sample = prebuiltSample();
    const auto key = sample.Key();
    const auto expected = sampleVariant();
    CompiledVariant loaded;
    require(Load(key, loaded), "the prebuilt pack entry does not load");
    requireSameVariant(expected, loaded, "prebuilt load");
    require(Totals().prebuiltHits == 1, "the prebuilt load was not counted");
    const auto afterPack = Totals();
    require(afterPack.prebuiltBytesRead > 0 && afterPack.prebuiltLoadNanoseconds > 0, "the prebuilt load was not timed");
    require(afterPack.hits == 0 && afterPack.loadFailures == 0 && afterPack.bytesRead == 0 && afterPack.loadNanoseconds == 0, "the prebuilt load reached the writable totals");
    auto looseKey = key;
    looseKey.back() ^= std::byte{1};
    CompiledVariant loose;
    require(Load(looseKey, loose), "the loose prebuilt entry does not load");
    requireSameVariant(expected, loose, "loose prebuilt load");
    require(Totals().prebuiltHits == 2, "the loose prebuilt load was not counted");
    require(Totals().hits == 0 && Totals().loadFailures == 0 && Totals().bytesRead == 0, "the loose prebuilt load reached the writable totals");
    auto corruptKey = looseKey;
    corruptKey.front() ^= std::byte{1};
    CompiledVariant corrupt;
    require(!Load(corruptKey, corrupt), "a corrupt loose prebuilt entry loads");
    require(Totals().prebuiltRejected >= 1, "the corrupt loose prebuilt entry was not counted as rejected");
    require(Totals().loadFailures == 0, "the corrupt loose prebuilt entry reached the writable failures");
    auto otherKey = looseKey;
    otherKey.front() ^= std::byte{1};
    CompiledVariant other;
    require(!Load(otherKey, other), "a key absent from prebuilt storage loads");
    Store(otherKey, std::make_shared<const CompiledVariant>(sampleVariant()));
    Flush();
    require(Load(otherKey, other), "the writable cache fall-through does not load");
    std::cout << "prebuilt process loaded from the pack and fell through to the writable cache\n";
    return 0;
}

int RunSelf(const std::filesystem::path& self, const char* mode) {
#ifdef _WIN32
    return _wsystem((L"\"" + self.native() + L"\" " + std::filesystem::path(mode).native()).c_str());
#else
    return std::system(("\"" + self.string() + "\" " + mode).c_str());
#endif
}

void verifyPrebuiltAcrossProcesses(const std::filesystem::path& self, const std::filesystem::path& directory) {
    using namespace ShaderRecompiler::ShaderDiskCache;
    SampleRequest sample = prebuiltSample();
    const auto prebuilt = directory / "prebuilt";
    std::filesystem::create_directories(prebuilt);
    const auto bytes = packBytes({{sample.Key(), EncodeEntry(sample.Key(), sampleVariant())}});
    require(WriteFileAtomically(prebuilt / "test.pack", bytes), "cannot write the prebuilt pack");
    auto looseKey = sample.Key();
    looseKey.back() ^= std::byte{1};
    require(WriteFileAtomically(prebuilt / EntryName(looseKey), EncodeEntry(looseKey, sampleVariant())), "cannot write the loose prebuilt entry");
    auto corruptKey = looseKey;
    corruptKey.front() ^= std::byte{1};
    auto corruptEntry = EncodeEntry(corruptKey, sampleVariant());
    corruptEntry.resize(corruptEntry.size() / 2);
    require(WriteFileAtomically(prebuilt / EntryName(corruptKey), corruptEntry), "cannot write the corrupt loose prebuilt entry");
    require(RunSelf(self, "--load-prebuilt") == 0, "the prebuilt loading process failed");
}

void verifyPrebuiltDiscovery(std::string_view layout, bool seed) {
    using namespace ShaderRecompiler::ShaderDiskCache;
    require(layout == "pack" || layout == "loose" || layout == "versioned" || layout == "file" || layout == "empty" || layout == "missing", "unknown prebuilt discovery layout");
    Shutdown();
    SampleRequest sample = prebuiltSample();
    const auto key = sample.Key();
    const auto variant = sampleVariant();
    if (seed) {
        const auto directory = ShaderRecompiler::ShaderCacheDirectory() / "prebuilt";
        const auto entry = EncodeEntry(key, variant);
        if (layout == "pack") {
            auto otherKey = key;
            otherKey.back() ^= std::byte{1};
            require(WriteFileAtomically(directory / "a.pack", packBytes({{key, entry}})), "cannot seed the matching prebuilt pack");
            require(WriteFileAtomically(directory / "z.pack", packBytes({{otherKey, EncodeEntry(otherKey, variant)}})), "cannot seed the other prebuilt pack");
        } else if (layout == "loose") {
            require(WriteFileAtomically(directory / EntryName(key), entry), "cannot seed the loose prebuilt entry");
        } else if (layout == "versioned") {
            require(WriteFileAtomically(directory / EntryDirectory().filename() / EntryName(key), entry), "cannot seed the versioned prebuilt entry");
        } else if (layout == "file") {
            require(WriteFileAtomically(directory, packBytes({{key, entry}})), "cannot seed the direct prebuilt pack");
        } else if (layout == "empty") {
            require(WriteFileAtomically(directory / "ignored.txt", entry), "cannot seed the ignored prebuilt file");
        }
        std::cout << "prebuilt discovery seeded " << layout << '\n';
        return;
    }
    CompiledVariant loaded;
    const bool expected = layout != "empty" && layout != "missing";
    require(Load(key, loaded) == expected, "prebuilt discovery returned the wrong result for " + std::string(layout));
    if (expected) requireSameVariant(variant, loaded, "prebuilt discovery");
    const auto totals = Totals();
    require(totals.prebuiltHits == (expected ? 1u : 0u) && totals.hits == 0 && totals.writes == 0 && Writers() == 0,
            "prebuilt discovery did not remain a read-only prebuilt lookup");
    std::cout << "prebuilt discovery verified " << layout << '\n';
}

void verifyArtifactStorageIsolation() {
    SampleRequest sample;
    const auto key = sample.Key();
    auto result = sampleResult();
    auto variant = sampleVariant();
    variant.artifact = result;
    const auto before = ShaderDiskCache::EncodeEntry(key, variant);
    result.bindings[0].guestDescriptor[0] ^= 0x10000u;
    result.pushConstants[0] ^= std::byte{0xff};
    result.vertexAttributes[0].resource.fields[0] ^= 0x10000u;
    variant.artifact = result;
    require(ShaderDiskCache::EncodeEntry(key, variant) == before, "invocation data changed the stored artifact");
    result.vertexInputs[0].components = 2;
    variant.artifact = result;
    require(ShaderDiskCache::EncodeEntry(key, variant) != before, "the stored artifact ignores vertex input metadata");
}

void verifyMeshBarycentricRequestSerialization() {
    for (const auto& layout : {std::optional<MeshBarycentricLayout>{}, std::optional<MeshBarycentricLayout>{MeshBarycentricLayout{{true, true, true}, {FragmentParameter{0, 2, false, true}, FragmentParameter{4, 4, false, false}}}}}) {
        SampleRequest sample;
        sample.request.shader.stage = ShaderStage::Mesh;
        sample.request.context.compute.reset();
        sample.request.graphics = GraphicsCompileContext{0, {}, MeshConfiguration{4u, 4u, 12u, 12u, 4u, 64u, 1024u, 0u, 4u}, std::nullopt, {}, layout};
        const auto text = RequestSerializer{}.Serialize(sample.request);
        const auto restored = RequestSerializer{}.Deserialize(text);
        require(restored.request.graphics.has_value() && restored.request.graphics->meshBarycentrics == layout, "a captured mesh request lost its barycentric layout");
    }
}

void verifyHashBytes() {
    constexpr std::array<std::array<std::uint64_t, 3>, 8> expected{{
        {0u, 0x840bc8c130ceedb6ull, 0x7e0452fcbd09083dull},
        {1u, 0x2bb08a6e94d5ffabull, 0xe3641007415d06d1ull},
        {7u, 0xd0ec3c76aa3e2e44ull, 0x345f41799c18a2b1ull},
        {8u, 0xa0c4caa4a9025c5aull, 0xa3829d1fdbcf4aebull},
        {9u, 0x5976a0604c948110ull, 0xeaeed8d5500a97a2ull},
        {15u, 0x55bbcd3fcf37abd7ull, 0x420b82b607b1d4f9ull},
        {16u, 0x731681f2dbac64e8ull, 0x4a9c1f25580b95a4ull},
        {17u, 0x31a156cfac950b79ull, 0xac0b4579d052a463ull},
    }};
    std::array<std::byte, 17> bytes{};
    for (std::size_t index = 0; index < bytes.size(); ++index) bytes[index] = static_cast<std::byte>(index);
    for (const auto& sample : expected) {
        const auto input = std::span<const std::byte>(bytes).first(sample[0]);
        const auto hashes = ShaderRecompiler::ShaderDiskCache::PackKeyHash(input);
        require(hashes == std::array{sample[1], sample[2]}, "paired cache hashes changed");
        require(ShaderRecompiler::HashBytes(input, 0x5eed0001ull) == sample[1] && ShaderRecompiler::HashBytes(input, 0x5eed0002ull) == sample[2], "scalar cache hashes changed");
    }
    require(ShaderRecompiler::HashBytes({}) == 0u, "empty cache checksum changed");
    require(ShaderRecompiler::ShaderDiskCache::EntryName(bytes) == "31a156cfac950b79ac0b4579d052a463.bin", "cache entry name changed");
}

void verifyKeySensitivity() {
    SampleRequest base;
    const auto key = base.Key();
    require(base.Key() == key, "the key is not deterministic");
    require(ShaderDiskCache::EntryName(key).size() == 36, "unexpected entry name length");

    const auto changes = [&](const std::string& what, const std::function<void(SampleRequest&)>& change) {
        SampleRequest sample;
        change(sample);
        const auto changed = sample.Key();
        require(changed != key, "the key ignores " + what);
        require(ShaderDiskCache::EntryName(changed) != ShaderDiskCache::EntryName(key), "the entry name ignores " + what);
    };
    for (std::size_t word = 0; word < base.code.size(); ++word) {
        for (std::uint32_t bit = 0; bit < 32; ++bit) {
            changes("code word " + std::to_string(word) + " bit " + std::to_string(bit), [&](SampleRequest& sample) { sample.code[word] ^= 1u << bit; });
        }
    }
    changes("a code word appended", [](SampleRequest& sample) { sample.code.push_back(0); });
    changes("the stage", [](SampleRequest& sample) { sample.request.shader.stage = ShaderStage::Fragment; sample.request.context.compute.reset(); });
    changes("the wave size", [](SampleRequest& sample) { sample.request.context.waveSize = 32; });
    changes("the user data base", [](SampleRequest& sample) { sample.request.context.userDataBaseRegister = 2; });
    changes("the user data count", [](SampleRequest& sample) { sample.userData.push_back(0); });
    for (std::size_t axis = 0; axis < 3; ++axis) {
        changes("thread count " + std::to_string(axis), [&](SampleRequest& sample) { sample.request.context.compute->numThreads[axis] += 1; });
        changes("group id enable " + std::to_string(axis), [&](SampleRequest& sample) { sample.request.context.compute->groupIdEnable[axis] = true; });
    }
    changes("the LDS size", [](SampleRequest& sample) { sample.request.context.compute->ldsSizeDwords = 64; });
    changes("the thread group size enable", [](SampleRequest& sample) { sample.request.context.compute->tgSizeEnable = true; });
    changes("the thread id component count", [](SampleRequest& sample) { sample.request.context.compute->threadIdComponentCount = 3; });
    changes("the Vulkan version", [](SampleRequest& sample) { sample.request.target.vulkanVersion = 0x00402000u; });
    changes("the SPIR-V version", [](SampleRequest& sample) { sample.request.target.spirvVersion = 0x00010500u; });
    changes("the target subgroup size", [](SampleRequest& sample) { sample.request.target.subgroupSize = 64; });
    changes("the BDA ABI version", [](SampleRequest& sample) { sample.request.target.bdaAbiVersion = 2; });
    changes("a capability", [](SampleRequest& sample) { sample.capabilities[1] = 62u; });
    changes("an extension", [](SampleRequest& sample) { sample.extensions[0] = "SPV_KHR_storage_buffer_storage_clasS"; });
    changes("barycentrics", [](SampleRequest& sample) { sample.request.target.fragmentShaderBarycentricEnabled = true; });
    changes("non-constant texel offsets", [](SampleRequest& sample) { sample.request.target.nonConstantImageOffsets = true; });
    changes("the sRGB formats decoded in the shader", [](SampleRequest& sample) { sample.request.target.srgbDecodeFormats = 2u; });
    changes("the narrow subgroup clock", [](SampleRequest& sample) { sample.request.target.narrowSubgroupClock = true; });
    changes("f64 denormal preservation", [](SampleRequest& sample) { sample.request.target.float64DenormPreserve = true; });
    changes("f16 denormal preservation", [](SampleRequest& sample) { sample.request.target.float16DenormPreserve = true; });
    changes("f32 denormal preservation", [](SampleRequest& sample) { sample.request.target.float32DenormPreserve = true; });
    changes("spanned waves", [](SampleRequest& sample) { sample.request.target.spannedWaves = true; });
    changes("robust buffer access 2", [](SampleRequest& sample) { sample.request.target.robustBufferAccess2 = true; });
    changes("exact robust loads", [](SampleRequest& sample) { sample.request.target.exactRobustLoads = true; });
    changes("wave LDS memory barriers", [](SampleRequest& sample) { sample.request.target.waveLdsMemoryBarriers = true; });
    changes("device-scope LDS memory barriers", [](SampleRequest& sample) { sample.request.target.deviceScopeLdsMemoryBarriers = true; });
    changes("LDS lock fences", [](SampleRequest& sample) { sample.request.target.ldsLockFences = true; });
    changes("lane-ordered LDS atomics", [](SampleRequest& sample) { sample.request.target.laneOrderedLdsAtomics = true; });
    changes("device-atomic workgroup memory barriers", [](SampleRequest& sample) { sample.request.target.deviceAtomicWorkgroupMemoryBarriers = true; });
    changes("coherent loop load barriers", [](SampleRequest& sample) { sample.request.target.coherentLoopLoadBarriers = true; });
    changes("mesh window buffers", [](SampleRequest& sample) { sample.request.target.meshWindowBuffer = true; });
    changes("mesh function inlining", [](SampleRequest& sample) { sample.request.target.meshInlineFunctions = true; });
    changes("spanned shuffles through workgroup memory", [](SampleRequest& sample) { sample.request.target.spannedShuffleThroughMemory = true; });
    changes("spanned waves kept past an OpUnreachable", [](SampleRequest& sample) { sample.request.target.spannedUnreachableStays = true; });
    changes("the check of spanned waves kept past an OpUnreachable", [](SampleRequest& sample) { sample.request.target.spannedUnreachableVerify = true; });
    changes("inlined span reads in two-lane modules", [](SampleRequest& sample) { sample.request.target.twoLaneSpanReadInline = true; });
    changes("unrolled address lookup exits", [](SampleRequest& sample) { sample.request.target.allowBdaLookupUnroll = true; });
    changes("native fused f16 fma", [](SampleRequest& sample) { sample.request.target.float16FusedFma = true; });
    changes("NaN repairs kept inline", [](SampleRequest& sample) { sample.request.target.inlineNanRepairs = true; });
    changes("native 64-bit shared memory atomics", [](SampleRequest& sample) { sample.request.target.sharedInt64Atomics = true; });
    changes("per-request GCN decoding enabled", [](SampleRequest& sample) { sample.request.gcnGuestShaders = true; });
    changes("the workgroup size limit", [](SampleRequest& sample) { sample.request.target.maxWorkgroupSize[2] = 128; });
    changes("the invocation limit", [](SampleRequest& sample) { sample.request.target.maxWorkgroupInvocations = 512; });
    changes("the shared memory limit", [](SampleRequest& sample) { sample.request.target.maxWorkgroupSharedMemoryBytes = 32768; });
    changes("the host subgroup size", [](SampleRequest& sample) { sample.hostSubgroupSize = 64; });
    changes("the descriptor set", [](SampleRequest& sample) { sample.request.layout.descriptorSet = 1; });
    changes("the first binding", [](SampleRequest& sample) { sample.request.layout.firstBinding = 1; });
    changes("the push constant offset", [](SampleRequest& sample) { sample.request.layout.pushConstantOffsetBytes = 16; });
    changes("the push constant size", [](SampleRequest& sample) { sample.request.layout.pushConstantSizeBytes = 64; });
    changes("a float mode", [](SampleRequest& sample) { sample.request.context.floatMode = ShaderFloatMode{}; });
    const ShaderFloatMode astroMode{0xc0u, true, false, false};
    const auto withMode = [&](const ShaderFloatMode& mode) {
        SampleRequest sample;
        sample.request.context.floatMode = mode;
        return std::pair{sample.Key(), RecompileCacheKey::ContextHash(sample.request)};
    };
    const auto astro = withMode(astroMode);
    require(withMode(astroMode) == astro, "the float mode key is not deterministic");
    for (const auto& [what, mode] : std::initializer_list<std::pair<const char*, ShaderFloatMode>>{
             {"FLOAT_MODE", {0x00u, true, false, false}}, {"DX10_CLAMP", {0xc0u, false, false, false}},
             {"IEEE_MODE", {0xc0u, true, true, false}}, {"FP16_OVFL", {0xc0u, true, false, true}}}) {
        const auto changed = withMode(mode);
        require(changed.first != astro.first && changed.second != astro.second, std::string("the key ignores ") + what);
    }

    const auto meshKeys = [&](const std::optional<MeshBarycentricLayout>& layout) {
        SampleRequest sample;
        sample.request.shader.stage = ShaderStage::Mesh;
        sample.request.context.compute.reset();
        sample.request.graphics = GraphicsCompileContext{0, {}, MeshConfiguration{4u, 4u, 12u, 12u, 4u, 64u, 1024u, 0u, 4u}, std::nullopt, {}, layout};
        return std::pair{sample.Key(), RecompileCacheKey::ContextHash(sample.request)};
    };
    const std::vector<std::pair<const char*, std::optional<MeshBarycentricLayout>>> meshLayouts{
        {"no mesh barycentric layout", std::nullopt},
        {"smooth mesh barycentrics", MeshBarycentricLayout{{true, true, false}, {}}},
        {"linear mesh barycentrics", MeshBarycentricLayout{{true, false, true}, {}}},
        {"smooth and linear mesh barycentrics", MeshBarycentricLayout{{true, true, true}, {}}},
        {"a per-vertex mesh parameter", MeshBarycentricLayout{{true, true, false}, {FragmentParameter{0, 0, false, true}}}},
        {"another per-vertex mesh parameter source", MeshBarycentricLayout{{true, true, false}, {FragmentParameter{0, 1, false, true}}}},
        {"a flat mesh parameter", MeshBarycentricLayout{{true, true, false}, {FragmentParameter{0, 0, false, false}}}},
    };
    for (std::size_t i = 0; i < meshLayouts.size(); ++i) {
        require(meshKeys(meshLayouts[i].second) == meshKeys(meshLayouts[i].second), std::string("the key of ") + meshLayouts[i].first + " is not deterministic");
        for (std::size_t j = i + 1; j < meshLayouts.size(); ++j) {
            const auto left = meshKeys(meshLayouts[i].second);
            const auto right = meshKeys(meshLayouts[j].second);
            require(left.first != right.first && left.second != right.second, std::string("the mesh key confuses ") + meshLayouts[i].first + " with " + meshLayouts[j].first);
        }
    }

    const auto pixelKeys = [&](bool meshPath) {
        SampleRequest sample;
        sample.request.shader.stage = ShaderStage::Fragment;
        sample.request.context.compute.reset();
        sample.request.graphics = GraphicsCompileContext{0, {}, meshPath ? std::optional(MeshConfiguration{4u, 4u, 12u, 12u, 4u, 64u, 1024u, 0u, 4u}) : std::nullopt, std::nullopt, {}, std::nullopt};
        return std::pair{sample.Key(), RecompileCacheKey::ContextHash(sample.request)};
    };
    require(pixelKeys(true).first != pixelKeys(false).first && pixelKeys(true).second != pixelKeys(false).second, "a pixel shader on the mesh path shares a key with the vertex path");

    SampleRequest moved;
    moved.userData[0] ^= 0x10000u;
    moved.request.shader.codeAddress += 0x1000000u;
    moved.request.shader.headerAddress += 0x1000000u;
    moved.header[3] = std::byte{1};
    require(moved.Key() == key, "the key depends on the user data values or the addresses");
    std::array<std::byte, 32> descriptors{};
    const std::array regions{MemoryRegion{0x100000u, descriptors}};
    moved.request.context.memory = regions;
    std::fill(moved.userData.begin(), moved.userData.end(), 0xffffffffu);
    require(moved.Key() == key, "runtime descriptors changed the artifact key");
    SampleRequest vertex;
    vertex.request.shader.stage = ShaderStage::Vertex;
    vertex.request.context.compute.reset();
    vertex.request.context.vertex.emplace();
    auto& input = *vertex.request.context.vertex;
    input.resourcesNum = 1u;
    input.resources[0].fields = {0x10000u, 16u << 16u, 64u, (22u << 12u) | 0xfacu};
    input.resourcesDst[0] = {0u, 4u, 0u, 0u};
    const auto vertexKey = vertex.Key();
    const auto contextKey = RecompileCacheKey::ContextHash(vertex.request);
    input.resources[0].fields = {0x20000u, 32u << 16u, 128u, (77u << 12u) | 0xfa9u};
    require(vertex.Key() == vertexKey && RecompileCacheKey::ContextHash(vertex.request) == contextKey, "runtime vertex format, stride, swizzle or address changed the static interface key");
    input.resources[0].fields[3] = (20u << 12u) | 0xfacu;
    require(vertex.Key() != vertexKey && RecompileCacheKey::ContextHash(vertex.request) != contextKey, "integer vertex input reused a float interface");
    input.resources[0].fields[3] = (77u << 12u) | 0xfa9u;
    input.resourcesDst[0].registersNum = 2u;
    require(vertex.Key() != vertexKey, "vertex component interface did not change the artifact key");
    input.fetchEmbedded = true;
    const auto embeddedKey = vertex.Key();
    input.resources[0].fields = {};
    input.resourcesDst[0].fetchIndex = 1u;
    require(vertex.Key() == embeddedKey, "runtime vertex fetch descriptors changed the artifact key");
    input.resources[0].fields[3] = (20u << 12u) | 0xfacu;
    require(vertex.Key() == embeddedKey, "embedded numeric class changed the prepared template key");
    input.resourcesNum = 0u;
    require(vertex.Key() != embeddedKey, "embedded semantic interface did not change the artifact key");
    SampleRequest fragment;
    fragment.request.shader.stage = ShaderStage::Fragment;
    fragment.request.context.compute.reset();
    fragment.request.context.pixel.emplace();
    fragment.request.context.pixel->targetOutputMode[0] = 9;
    const auto fragmentKey = fragment.Key();
    const auto fragmentContextKey = RecompileCacheKey::ContextHash(fragment.request);
    fragment.request.context.pixel->targetExportMapping.fill(0x1bu);
    require(fragment.Key() == fragmentKey && RecompileCacheKey::ContextHash(fragment.request) == fragmentContextKey, "runtime export mapping changed the fragment artifact key");
    fragment.request.context.pixel->targetOutputMode[0] = 7;
    require(fragment.Key() != fragmentKey, "integer fragment output reused a float interface");
}

void verifyFloatModeSerialization() {
    const RequestSerializer serializer;
    SampleRequest sample;
    require(!serializer.Deserialize(serializer.Serialize(sample.request)).request.context.floatMode.has_value(), "an unknown float mode came back from serialization");
    const ShaderFloatMode mode{0x04u, false, true, true};
    sample.request.context.floatMode = mode;
    const auto back = serializer.Deserialize(serializer.Serialize(sample.request));
    require(back.request.context.floatMode == mode, "the float mode did not survive serialization");
}

int runLargeFileWrite() {
    constexpr std::size_t size = (std::size_t{2} << 30u) + 4096u;
    const auto directory = std::filesystem::temp_directory_path() / ("aps5-shader-disk-cache-large-file-test-" + std::to_string(std::random_device{}()));
    std::error_code error;
    std::filesystem::remove_all(directory, error);
    std::filesystem::create_directories(directory, error);
    struct Cleanup {
        std::filesystem::path directory;
        ~Cleanup() {
            std::error_code error;
            std::filesystem::remove_all(directory, error);
        }
    } cleanup{directory};
    const auto space = std::filesystem::space(directory, error);
    if (error || space.available < size + (std::uintmax_t{1} << 30u)) {
        std::cout << "skipped, the host has not enough free disk space for a file of more than 2 GiB\n";
        return 77;
    }
    std::vector<std::byte> bytes;
    try {
        bytes.resize(size);
    } catch (const std::bad_alloc&) {
        std::cout << "skipped, the host cannot allocate a buffer of more than 2 GiB\n";
        return 77;
    }
    const std::array<std::size_t, 6> samples{0u, (std::size_t{1} << 30u) - 1u, std::size_t{1} << 30u, (std::size_t{2} << 30u) - 1u, std::size_t{2} << 30u, size - 1u};
    for (std::size_t index = 0; index < samples.size(); ++index) bytes[samples[index]] = static_cast<std::byte>(0xa0u + index);
    const auto path = directory / "pipelines.bin";
    auto written = std::make_shared<std::promise<bool>>();
    auto result = written->get_future();
    std::thread([written, &bytes, path] {
        try {
            written->set_value(WriteFileAtomically(path, bytes));
        } catch (...) {
            written->set_exception(std::current_exception());
        }
    }).detach();
    if (result.wait_for(std::chrono::seconds(200)) != std::future_status::ready) {
        std::cerr << "WriteFileAtomically did not return within 200 s for a file of more than 2 GiB\n";
        std::filesystem::remove_all(directory, error);
        if (error) std::cerr << "cannot remove the large file test directory: " << error.message() << '\n';
        std::cerr.flush();
        std::_Exit(1);
    }
    if (!result.get()) {
        std::error_code spaceError;
        const auto after = std::filesystem::space(directory, spaceError);
        if (!spaceError && after.available < size) {
            std::cout << "skipped, the disk filled up while the file was written: " << after.available << " bytes free afterwards, " << space.available << " before\n";
            return 77;
        }
        require(false, "cannot write a cache file of more than 2 GiB (" + std::to_string(space.available) + " bytes free before, " + (spaceError ? spaceError.message() : std::to_string(after.available) + " bytes free after") + ")");
    }
    require(std::filesystem::file_size(path) == size, "the cache file of more than 2 GiB has the wrong size");
    {
        std::ifstream file(path, std::ios::binary);
        require(static_cast<bool>(file), "cannot open the cache file of more than 2 GiB");
        for (std::size_t index = 0; index < samples.size(); ++index) {
            file.seekg(static_cast<std::streamoff>(samples[index]));
            char value = 0;
            require(file.get(value) && static_cast<std::byte>(value) == bytes[samples[index]], "the cache file of more than 2 GiB differs at byte " + std::to_string(samples[index]));
        }
    }
    std::size_t entries = 0;
    for (const auto& entry : std::filesystem::directory_iterator(directory)) {
        static_cast<void>(entry);
        ++entries;
    }
    require(entries == 1u, "the cache file of more than 2 GiB left a temporary file behind");
    std::filesystem::remove_all(directory, error);
    require(!error, "cannot remove the large file test directory: " + error.message());
    std::cout << "large cache file write test passed\n";
    return 0;
}

void verifyAtomicReplacement(const std::filesystem::path& directory) {
    struct Reader {
#ifdef _WIN32
        HANDLE file;
        explicit Reader(const std::filesystem::path& path)
            : file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)) {
            require(file != INVALID_HANDLE_VALUE, "cannot retain the cache file");
        }
        ~Reader() { CloseHandle(file); }
        std::vector<std::byte> Read() {
            require(SetFilePointerEx(file, {}, nullptr, FILE_BEGIN), "cannot seek the retained cache file");
            std::array<std::byte, 32> bytes{};
            DWORD count = 0;
            require(ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &count, nullptr), "cannot read the retained cache file");
            return {bytes.begin(), bytes.begin() + count};
        }
#else
        std::ifstream file;
        explicit Reader(const std::filesystem::path& path) : file(path, std::ios::binary) {
            require(file.is_open(), "cannot retain the cache file");
        }
        std::vector<std::byte> Read() {
            file.clear();
            file.seekg(0);
            require(!file.fail(), "cannot seek the retained cache file");
            std::array<std::byte, 32> bytes{};
            file.read(reinterpret_cast<char*>(bytes.data()), bytes.size());
            require(file.eof() && !file.bad(), "cannot read the retained cache file");
            return {bytes.begin(), bytes.begin() + file.gcount()};
        }
#endif
        Reader(const Reader&) = delete;
        Reader& operator=(const Reader&) = delete;
    };
    const auto root = directory / "atomic-replacement";
    const auto path = root / "entry.bin";
    const std::vector<std::byte> original{std::byte{0x12}, std::byte{0x00}, std::byte{0x34}};
    const std::vector<std::byte> replacement{std::byte{0xab}, std::byte{0xcd}, std::byte{0x00}, std::byte{0xef}};
    require(WriteFileAtomically(path, original), "cannot write the initial cache entry");
#ifdef _WIN32
    {
        const auto renaming = CreateFileW(path.c_str(), DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                         nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        require(renaming != INVALID_HANDLE_VALUE, "cannot retain the cache entry's rename handle");
        struct Close { HANDLE file; ~Close() { CloseHandle(file); } } close{renaming};
        std::vector<std::byte> bytes;
        require(ReadWholeFile(path, bytes) && bytes == original, "cache reader failed while the published entry retained its rename handle");
    }
    if (PosixReplaceUnsupported(root)) {
        std::fprintf(stderr, "shader disk cache: %s has no POSIX rename (ERROR_INVALID_PARAMETER), so an entry another reader holds open cannot be replaced there; skipping that case\n", root.string().c_str());
        require(std::filesystem::remove(path), "cannot remove the cache entry");
        require(std::filesystem::is_empty(root), "atomic replacement left a temporary file behind");
        require(std::filesystem::remove(root), "cannot remove the empty replacement directory");
        return;
    }
#endif
    {
        Reader old(path);
        require(old.Read() == original, "the retained reader did not read the original entry");
        require(WriteFileAtomically(path, replacement), "cannot replace cache entry with a retained reader");
        require(old.Read() == original, "replacement changed the retained original entry");
        std::vector<std::byte> fresh;
        require(ReadWholeFile(path, fresh) && fresh == replacement, "a fresh reader did not read the replacement entry");
        Reader current(path);
        require(current.Read() == replacement, "the replacement reader did not retain its entry");
        require(std::filesystem::remove(path), "cannot delete the replacement while readers retain it");
        require(!ReadWholeFile(path, fresh), "the deleted cache entry remains readable by path");
        require(old.Read() == original && current.Read() == replacement, "deletion invalidated retained cache readers");
    }
    require(std::filesystem::is_empty(root), "atomic replacement left a temporary file behind");
    require(std::filesystem::remove(root), "cannot remove the empty replacement directory");
}

void verifyStore() {
    require(ShaderDiskCache::Enabled(), "the disk cache is not enabled");
    SampleRequest sample;
    const auto key = sample.Key();
    const auto variant = std::make_shared<const CompiledVariant>(sampleVariant());
    const auto before = ShaderDiskCache::Totals();
    CompiledVariant loaded;
    require(!ShaderDiskCache::Load(key, loaded), "an entry loads before it was stored");
    ShaderDiskCache::Store(key, variant);
    ShaderDiskCache::Flush();
    require(ShaderDiskCache::Totals().writes == before.writes + 1, "the store did not write the entry");
    const auto path = ShaderDiskCache::EntryDirectory() / ShaderDiskCache::EntryName(key);
    require(std::filesystem::exists(path), "no entry file at " + path.string());
    require(ShaderDiskCache::Load(key, loaded), "a stored entry does not load");
    requireSameVariant(*variant, loaded, "store round trip");
    require(ShaderDiskCache::Totals().hits == before.hits + 1, "the load was not counted as a hit");

    std::vector<std::byte> file;
    require(ReadWholeFile(path, file), "cannot read the entry back");
#ifdef _WIN32
    if (PosixReplaceUnsupported(path.parent_path())) {
        std::fprintf(stderr, "shader disk cache: %s has no POSIX rename (ERROR_INVALID_PARAMETER), so the entry the cache has mapped cannot be replaced there; skipping the damaged-entry checks\n", path.parent_path().string().c_str());
        return;
    }
#endif
    require(WriteFileAtomically(path, std::span(file).first(file.size() / 2)), "cannot truncate the entry");
    require(!ShaderDiskCache::Load(key, loaded), "a truncated entry loads");
    auto corrupt = file;
    corrupt[entryFixedOffset(key.size()) + 40u] ^= std::byte{0x40};
    require(WriteFileAtomically(path, corrupt), "cannot damage the entry");
    require(!ShaderDiskCache::Load(key, loaded), "a corrupt entry loads");
    require(ShaderDiskCache::Totals().loadFailures == before.loadFailures + 2, "the rejected entries were not counted");
    ShaderDiskCache::Store(key, variant);
    ShaderDiskCache::Flush();
    require(ShaderDiskCache::Load(key, loaded), "a rewritten entry does not load");
}

void verifyOversizedLiftedOffsetsMiss() {
    require(ShaderDiskCache::Enabled(), "the disk cache is not enabled");
    for (const auto count : {LiftedOffsetCapacity + 1u, LiftedOffsetCapacity}) {
        SampleRequest sample;
        sample.code[3] = 0x1f7e0000u + count;
        const auto key = sample.Key();
        const auto variant = liftedOffsetVariant(count);
        const auto path = ShaderDiskCache::EntryDirectory() / ShaderDiskCache::EntryName(key);
        require(WriteFileAtomically(path, ShaderDiskCache::EncodeEntry(key, variant)), "cannot write the entry with " + std::to_string(count) + " lifted offsets");
        const auto before = ShaderDiskCache::Totals();
        CompiledVariant loaded;
        bool hit = false;
        try {
            hit = ShaderDiskCache::Load(key, loaded);
        } catch (const std::exception& error) {
            throw std::runtime_error("loading a cache entry with " + std::to_string(count) + " lifted offsets throws: " + error.what());
        }
        const auto after = ShaderDiskCache::Totals();
        if (count > LiftedOffsetCapacity) {
            require(!hit, "a cache entry with " + std::to_string(count) + " lifted offsets loads");
            require(after.loadFailures == before.loadFailures + 1 && after.hits == before.hits && after.misses == before.misses, "a cache entry with " + std::to_string(count) + " lifted offsets is not counted as one rejected entry");
        } else {
            require(hit, "a cache entry with " + std::to_string(count) + " lifted offsets does not load");
            require(after.hits == before.hits + 1 && after.loadFailures == before.loadFailures, "a cache entry with " + std::to_string(count) + " lifted offsets is not counted as a hit");
            require(loaded.artifact.liftedOffsetValues == variant.artifact.liftedOffsetValues && loaded.bindings.layout.liftedOffsetCount == count, "a cache entry with " + std::to_string(count) + " lifted offsets loads other values");
        }
    }
}

void verifyOversizedStore() {
    require(ShaderDiskCache::Enabled(), "the disk cache is not enabled");
    const std::vector<std::byte> key{std::byte{0x6f}, std::byte{0x76}, std::byte{0x72}, std::byte{0x73}, std::byte{0x7a}};
    auto oversized = sampleVariant();
    oversized.artifact.spirv = std::vector<std::uint32_t>(ShaderDiskCache::MaxCachedSpirvWords + 1u);
    const auto before = ShaderDiskCache::Totals();
    ShaderDiskCache::Store(key, std::make_shared<const CompiledVariant>(std::move(oversized)));
    ShaderDiskCache::Flush();
    require(ShaderDiskCache::Totals().writeFailures == before.writeFailures + 1, "an oversized entry was not counted as a write failure");
    require(!std::filesystem::exists(ShaderDiskCache::EntryDirectory() / ShaderDiskCache::EntryName(key)), "an oversized entry was written");
    ShaderDiskCache::Store(key, std::make_shared<const CompiledVariant>(sampleVariant()));
    ShaderDiskCache::Flush();
    CompiledVariant loaded;
    require(ShaderDiskCache::Load(key, loaded), "an entry does not load after a failed oversized write");
}

void verifySpecializedStore() {
    require(ShaderDiskCache::Enabled(), "the disk cache is not enabled");
    const std::vector<std::byte> key{std::byte{0x73}, std::byte{0x70}, std::byte{0x65}, std::byte{0x63}, std::byte{0x01}};
    auto other = key;
    other.back() = std::byte{0x02};
    const std::vector<std::uint32_t> words{0x07230203u, 0x00010600u, 0u, 16u, 0u, 0x00020011u, 1u};
    const auto before = ShaderDiskCache::Totals();
    SharedSpirv loaded;
    require(!ShaderDiskCache::LoadSpecialized(key, loaded), "a specialized module loads before it was stored");
    ShaderDiskCache::StoreSpecialized(key, words);
    ShaderDiskCache::Flush();
    require(ShaderDiskCache::Totals().specializedWrites == before.specializedWrites + 1, "the store did not write the specialized module");
    require(ShaderDiskCache::LoadSpecialized(key, loaded) && loaded == words, "a stored specialized module does not load back unchanged");
    require(loaded.Mapped(), "a stored specialized module was copied instead of mapped from its entry");
    const auto held = loaded;
    require(!ShaderDiskCache::LoadSpecialized(other, loaded), "another key loads the stored specialized module");
    const auto after = ShaderDiskCache::Totals();
    require(after.specializedHits == before.specializedHits + 1 && after.specializedMisses == before.specializedMisses + 2, "the specialized loads were not counted");
    require(after.writes == before.writes && after.planWrites == before.planWrites, "a specialized module was counted as another entry kind");

    const auto path = ShaderDiskCache::EntryDirectory() / ShaderDiskCache::EntryName(ShaderDiskCache::StoredSpecializedKey(key));
    std::vector<std::byte> file;
    require(ReadWholeFile(path, file), "cannot read the specialized entry back");
#ifdef _WIN32
    if (PosixReplaceUnsupported(path.parent_path())) return;
#endif
    require(WriteFileAtomically(path, std::span(file).first(file.size() - 2)), "cannot truncate the specialized entry");
    require(!ShaderDiskCache::LoadSpecialized(key, loaded), "a truncated specialized entry loads");
    auto corrupt = file;
    corrupt[corrupt.size() - 3] ^= std::byte{0x40};
    require(WriteFileAtomically(path, corrupt), "cannot damage the specialized entry");
    require(!ShaderDiskCache::LoadSpecialized(key, loaded), "a corrupt specialized entry loads");
    require(held == words, "replacing the entry of a live specialized module changed its words");
    require(ShaderDiskCache::Totals().specializedLoadFailures == after.specializedLoadFailures + 2, "the rejected specialized entries were not counted");
}

const std::vector<std::byte> SwitchedSpecializedKey{std::byte{0x73}, std::byte{0x70}, std::byte{0x65}, std::byte{0x63}, std::byte{0x03}};
const std::vector<std::uint32_t> SwitchedSpecializedWords{0x07230203u, 0x00010600u, 0u, 16u, 0u, 0x00020011u, 2u};

int runSwitchedSpecialized(const std::string& name) {
    const auto before = ShaderDiskCache::Totals();
    SharedSpirv loaded;
    require(!ShaderDiskCache::LoadSpecialized(SwitchedSpecializedKey, loaded), "a specialized module stored without " + name + " loads with it");
    const auto after = ShaderDiskCache::Totals();
    require(after.specializedMisses == before.specializedMisses + 1 && after.specializedLoadFailures == before.specializedLoadFailures, "the switched lookup was not a miss");
    ShaderDiskCache::StoreSpecialized(SwitchedSpecializedKey, std::vector<std::uint32_t>(SwitchedSpecializedWords.begin(), SwitchedSpecializedWords.end() - 1));
    ShaderDiskCache::Flush();
    std::cout << name << "=1 keeps its own specialized modules\n";
    return 0;
}

void verifySpecializedSwitch(const char* self) {
    ShaderDiskCache::StoreSpecialized(SwitchedSpecializedKey, SwitchedSpecializedWords);
    ShaderDiskCache::Flush();
    for (const std::string name : {"APS5_NO_NAN_PAYLOAD_ELIMINATION", "APS5_RUNTIME_TYPED_BUFFER_FORMAT", "APS5_RUNTIME_FORMATTED_BUFFER_FORMAT", "APS5_RUNTIME_WRITTEN_FORMATTED_BUFFER_FORMAT"}) {
        if (std::getenv(name.c_str()) != nullptr) continue;
        setEnvironment(name.c_str(), "1");
        const std::string command = "\"" + std::string(self) + "\" --specialized-switch " + name;
        const auto status = std::system(command.c_str());
        clearEnvironment(name.c_str());
        require(status == 0, "the process with " + name + "=1 failed");
        SharedSpirv loaded;
        require(ShaderDiskCache::LoadSpecialized(SwitchedSpecializedKey, loaded) && loaded == SwitchedSpecializedWords, "a run with " + name + "=1 replaced the default specialized module");
    }
}

void verifyPersist() {
    SampleRequest sample;
    const auto key = sample.Key();
    const auto variant = sampleVariant();
    const auto persisted = ShaderDiskCache::Persist(key, variant);
    require(persisted != nullptr, "a persisted entry was not read back");
    const auto path = ShaderDiskCache::EntryDirectory() / ShaderDiskCache::EntryName(key);
#ifdef _WIN32
    MEMORY_BASIC_INFORMATION region{};
    require(VirtualQuery(persisted->artifact.spirv.MappedBytes().data(), &region, sizeof(region)) == sizeof(region) && region.Type == MEM_MAPPED, "persisted SPIR-V is not a mapped cache entry");
    const auto close = [](void* handle) { CloseHandle(handle); };
    std::unique_ptr<void, decltype(close)> writer(CreateFileW(path.c_str(), GENERIC_WRITE | DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr), close);
    require(writer.get() != INVALID_HANDLE_VALUE, "cannot retain the published cache writer");
    CompiledVariant loaded;
    require(ShaderDiskCache::Load(key, loaded), "cannot load a cache entry while its writer retains rename access");
    const auto& loadedWords = loaded.artifact.spirv;
    require(VirtualQuery(loadedWords.MappedBytes().data(), &region, sizeof(region)) == sizeof(region) && region.Type == MEM_MAPPED, "cache loading with a retained writer did not map the entry");
    writer.reset();
#endif
    requireSameVariant(variant, *persisted, "persist round trip");
    auto detached = persisted->artifact.spirv;
    detached[0] ^= 1u;
    require(detached[0] != persisted->artifact.spirv.Words()[0], "changing a copied mapped module changed its owner");
#ifdef _WIN32
    if (PosixReplaceUnsupported(path.parent_path())) {
        std::fprintf(stderr, "shader disk cache: %s has no POSIX rename (ERROR_INVALID_PARAMETER), so a mapped persisted entry cannot be replaced there; skipping that check\n", path.parent_path().string().c_str());
        return;
    }
#endif
    require(WriteFileAtomically(path, std::vector<std::byte>(64, std::byte{0x5a})), "cannot replace the persisted entry");
    std::error_code error;
    std::filesystem::remove(path, error);
    require(!error, "cannot remove the replaced cache entry");
    requireSameArtifact(variant.artifact, persisted->artifact, "a persisted entry whose file was replaced and removed");
}

void verifyHeapOwnerIsNotMapped() {
    auto result = sampleResult();
    result.spirv = std::vector<std::uint32_t>(16384u, 0x12345678u);
    std::vector<std::byte> encoded;
    ShaderDiskCache::EncodeResult(result, encoded);
    bool aliased = false;
    for (std::size_t shift = 0; shift < sizeof(std::uint32_t); ++shift) {
        auto heap = std::make_shared<std::vector<std::byte>>(shift + encoded.size());
        std::memcpy(heap->data() + shift, encoded.data(), encoded.size());
        const std::span<const std::byte> bytes(heap->data() + shift, encoded.size());
        RecompileResult decoded;
        require(ShaderDiskCache::DecodeResult(bytes, decoded, heap), "a result with a heap owner does not decode");
        const auto* first = reinterpret_cast<const std::byte*>(decoded.spirv.Words().data());
        const bool inside = first >= heap->data() && first < heap->data() + heap->size();
        aliased = aliased || inside;
        require(!decoded.spirv.Mapped() && decoded.spirv.MappedBytes().empty(), "SPIR-V decoded from a heap buffer reports itself as mapped");
        ShaderDiskCache::ReleaseMapped(decoded.spirv);
        ShaderDiskCache::ReleaseRead(decoded.spirv);
        require(std::ranges::equal(decoded.spirv.Words(), result.spirv.Words()), "releasing SPIR-V decoded from a heap buffer changed its words");
    }
    require(aliased, "no alignment of the heap buffer let the decoded SPIR-V alias its owner");
}

void verifyReleaseMapped() {
    ScopedMaterializedSpirvBudget budgetGuard(0u);
    const std::vector<std::uint32_t> words{0x07230203u, 0x00010000u, 1u, 2u, 3u};
    const SharedSpirv owned(words);
    ShaderDiskCache::ReleaseMapped(owned);
    require(!owned.Mapped() && std::ranges::equal(words, owned.Words()), "releasing an owned module changed its words");
    SampleRequest sample;
    const auto key = sample.Key();
    const auto variant = [&] {
        auto large = sampleVariant();
        large.artifact.spirv = std::vector<std::uint32_t>(16384u, (1u << 16u) | spv::OpNop);
        std::ranges::copy(std::array<std::uint32_t, 5>{spv::MagicNumber, 0x00010300u, 0u, 1u, 0u}, large.artifact.spirv.begin());
        return large;
    }();
    const auto persisted = ShaderDiskCache::Persist(key, variant);
    require(persisted != nullptr, "a persisted entry was not read back");
    require(persisted->artifact.spirv.Compressed() && !persisted->artifact.spirv.Materialized(), "persisting compressed SPIR-V materialized it");
#ifdef _WIN32
    require(persisted->artifact.spirv.Mapped(), "persisted SPIR-V is not a mapped cache entry");
#endif
    ShaderDiskCache::ReleaseMapped(persisted->artifact.spirv);
    ShaderDiskCache::ReleaseMapped(persisted->artifact.spirv);
    require(!persisted->artifact.spirv.Materialized(), "releasing compressed pages materialized SPIR-V");
    requireSameArtifact(variant.artifact, persisted->artifact, "a mapped entry whose pages were released");
    require(!persisted->artifact.spirv.Materialized(), "comparing compressed SPIR-V retained its decompressed words");
}

void verifyReadScope() {
    const std::vector<std::byte> key{std::byte{0x72}, std::byte{0x65}, std::byte{0x61}, std::byte{0x64}};
    std::vector<std::uint32_t> words(std::size_t{1} << 16u);
    std::iota(words.begin(), words.end(), 1u);
    ShaderDiskCache::StoreSpecialized(key, words);
    ShaderDiskCache::Flush();
    SharedSpirv loaded;
    require(ShaderDiskCache::LoadSpecialized(key, loaded) && loaded.Mapped(), "a stored specialized module does not load mapped");
#ifdef _WIN32
    const auto resident = [&] {
        constexpr std::size_t pageWords = 4096u / sizeof(std::uint32_t);
        std::vector<PSAPI_WORKING_SET_EX_INFORMATION> pages;
        for (std::size_t word = 0; word < words.size(); word += pageWords) pages.push_back({const_cast<std::uint32_t*>(loaded.Words().data() + word), {}});
        require(K32QueryWorkingSetEx(GetCurrentProcess(), pages.data(), static_cast<DWORD>(pages.size() * sizeof(pages.front()))) != 0, "cannot query the working set");
        return static_cast<std::size_t>(std::ranges::count_if(pages, [](const auto& page) { return page.VirtualAttributes.Valid != 0; }));
    };
#endif
    {
        const ShaderDiskCache::ReadScope read(loaded);
        require(std::ranges::equal(loaded.Words(), words), "a mapped specialized module has other words");
#ifdef _WIN32
        require(resident() != 0, "the words that were just read are not in the working set");
#endif
    }
#ifdef _WIN32
    require(resident() == 0, "the pages of a mapped module stayed in the working set after they were read");
#endif
    require(std::ranges::equal(loaded.Words(), words), "a mapped specialized module has other words after its pages were released");
}

void verifyMappedBytes() {
    SampleRequest sample;
    const auto key = sample.Key();
    const auto before = ShaderDiskCache::MappedBytes();
    auto persisted = ShaderDiskCache::Persist(key, sampleVariant());
    require(persisted != nullptr && persisted->artifact.spirv.Mapped(), "a persisted entry is not mapped from its cache file");
    const auto size = std::filesystem::file_size(ShaderDiskCache::EntryDirectory() / ShaderDiskCache::EntryName(key));
    require(ShaderDiskCache::MappedBytes() == before + size, "the mapped bytes do not count the persisted entry's file");
    persisted.reset();
    require(ShaderDiskCache::MappedBytes() == before, "the mapped bytes still count a released entry");
}

#ifdef _WIN32
void verifyLongHostPaths() {
    using namespace ShaderRecompiler::ShaderDiskCache;
    auto directory = std::filesystem::temp_directory_path() / ("aps5-cache-long-" + std::to_string(std::random_device{}()));
    require(directory.native().size() < 224, "temporary path is too long for the cache control");
    directory /= std::wstring(224 - directory.native().size(), L'd');
    const auto extended = [](const auto& path) { return std::filesystem::path(L"\\\\?\\" + path.native()); };
    std::filesystem::create_directories(extended(directory));
    setEnvironment("ANYPS5_NO_SHADER_CACHE", "0");
    setPathEnvironment("ANYPS5_SHADER_CACHE_DIR", directory);
    std::vector<std::filesystem::path> files;
    std::filesystem::path entries;
    struct Cleanup {
        const std::filesystem::path& directory;
        const std::vector<std::filesystem::path>& files;
        const std::filesystem::path& entries;
        ~Cleanup() {
            ShaderRecompiler::ShaderDiskCache::Shutdown();
            std::error_code error;
            for (const auto& file : files) std::filesystem::remove(std::filesystem::path(L"\\\\?\\" + file.native()), error);
            if (!entries.empty()) std::filesystem::remove(std::filesystem::path(L"\\\\?\\" + entries.native()), error);
            std::filesystem::remove(std::filesystem::path(L"\\\\?\\" + directory.native()), error);
        }
    } cleanup{directory, files, entries};
    SampleRequest sample;
    const auto key = sample.Key();
    const auto variant = sampleVariant();
    entries = ShaderDiskCache::EntryDirectory();
    files.push_back(entries / EntryName(key));
    files.push_back(entries / "last-used");
    require(files.front().native().size() >= MAX_PATH, "the cache persistence control did not cross MAX_PATH");
    const auto persisted = ShaderDiskCache::Persist(key, variant);
    std::vector<std::byte> published;
    require(ReadWholeFile(files.front(), published) && published == EncodeEntry(key, variant),
            "the long-path cache entry was not correctly published before mapping");
    require(persisted != nullptr, "a long-path cache entry was not persisted and mapped");
    MEMORY_BASIC_INFORMATION region{};
    require(VirtualQuery(persisted->artifact.spirv.MappedBytes().data(), &region, sizeof(region)) == sizeof(region) && region.Type == MEM_MAPPED,
            "long-path persisted SPIR-V is not mapped");
    requireSameVariant(variant, *persisted, "long-path persist round trip");
    CompiledVariant loaded;
    require(ShaderDiskCache::Load(key, loaded), "a long-path persisted cache entry did not load");
    requireSameVariant(variant, loaded, "long-path load round trip");
    const std::vector<std::byte> specializedKey{std::byte{0x6c}, std::byte{0x6f}, std::byte{0x6e}, std::byte{0x67}};
    const std::vector<std::uint32_t> specializedWords{0x07230203u, 0x00010600u, 0u, 16u, 0u, 0x00020011u, 1u};
    files.push_back(entries / EntryName(StoredSpecializedKey(specializedKey)));
    ShaderDiskCache::StoreSpecialized(specializedKey, specializedWords);
    ShaderDiskCache::Flush();
    SharedSpirv specializedLoaded;
    bool pending = true;
    require(ShaderDiskCache::LoadSpecialized(specializedKey, specializedLoaded, &pending, specializedWords.size()) && !pending && specializedLoaded == specializedWords,
            "a long-path specialized entry of the size its module needs did not load from disk");
    const auto packPath = directory / (std::wstring(75, L'p') + L".pack");
    files.push_back(packPath);
    require(WriteFileAtomically(packPath, packBytes({{key, EncodeEntry(key, variant)}})), "cannot publish the long-path cache pack");
    CachePack pack(packPath);
    require(pack.Valid(), "a long-path cache pack was rejected: " + pack.Error());
    PackLoadTimings timings;
    CompiledVariant decoded;
    require(pack.Load(key, decoded, timings) == LoadStatus::Loaded, "a long-path cache pack entry did not load");
    requireSameVariant(variant, decoded, "long-path cache pack round trip");
    std::cout << "long-path shader cache persistence and pack tests passed\n";
}
#endif

struct ComputeRequest {
    std::vector<std::uint32_t> code{0xe0700000u, 0x80000000u, 0xbf810000u};
    std::array<std::uint32_t, 4> userData{0x10000000u, 0x00000000u, 0x40u, 0x00027facu};
    std::array<std::uint32_t, 4> capabilities{1u, 11u, 5347u, 4448u};
    std::array<std::string_view, 2> extensions{"SPV_KHR_physical_storage_buffer", "SPV_KHR_8bit_storage"};
    RecompileRequest request{};

    explicit ComputeRequest(bool useCache) {
        request.shader = {ShaderStage::Compute, 0x20000u, code, 0, {}};
        request.context.waveSize = 64;
        request.context.userDataBaseRegister = 0;
        request.context.userData = userData;
        request.context.compute = ShaderComputeStageInfo{{64u, 1u, 1u}, 0u, {false, false, false}, false, 1u};
        request.target.vulkanVersion = 0x00401000u;
        request.target.spirvVersion = 0x00010300u;
        request.target.subgroupSize = 32;
        request.target.supportedCapabilities = capabilities;
        request.target.supportedExtensions = extensions;
        request.target.bdaAbiVersion = ShaderRecompiler::BdaAbi::Version;
        request.layout.pushConstantSizeBytes = 128;
        request.useCache = useCache;
    }
};

int runLoadingProcess() {
    ComputeRequest cached(true);
    const auto loaded = Recompile(cached.request);
    const auto totals = ShaderDiskCache::Totals();
    require(totals.hits == 1 && totals.misses == 0 && totals.loadFailures == 0, "the second process did not load the stored variant (hits " + std::to_string(totals.hits) + ", misses " + std::to_string(totals.misses) + ")");
    ComputeRequest fresh(false);
    const auto compiled = Recompile(fresh.request);
    requireSameResult(compiled, loaded, "loaded against compiled");
    require(!loaded.spirv.empty(), "the loaded SPIR-V is empty");
    std::cout << "second process loaded " << loaded.spirv.size() << " SPIR-V words from the disk cache\n";
    return 0;
}

void verifyAcrossProcesses(const std::filesystem::path& self) {
    ComputeRequest request(true);
    const auto before = ShaderDiskCache::Totals();
    const auto compiled = Recompile(request.request);
    ShaderDiskCache::Flush();
    const auto after = ShaderDiskCache::Totals();
    require(after.misses == before.misses + 1 && after.writes == before.writes + 1, "the first compile was not looked up and stored");
    require(!compiled.spirv.empty(), "the compile produced no SPIR-V");
    require(RunSelf(self, "--load") == 0, "the loading process failed");
}

void verifySpecializedSwitchesNeutral(const std::filesystem::path& self) {
    for (const std::string name : {"APS5_KEEP_SPECIALIZED_MIB", "APS5_NO_MAPPED_SPECIALIZED"}) {
        setEnvironment(name.c_str(), "64");
        const auto status = RunSelf(self, "--load");
        clearEnvironment(name.c_str());
        require(status == 0, "changing " + name + " invalidated the disk cache");
    }
}

struct ClockRequest {
    std::vector<std::uint32_t> code{0xf4900100u, 0x00000000u, 0xbf8cc07fu, 0x7e020204u, 0xe0700000u, 0x80000100u, 0xf800180fu, 0x01010101u, 0xbf810000u};
    std::array<std::uint32_t, 4> userData{0x10000000u, 0x00000000u, 0x40u, 0x00027facu};
    std::array<std::uint32_t, 4> capabilities{1u, 11u, 5347u, 4448u};
    std::array<std::string_view, 2> extensions{"SPV_KHR_physical_storage_buffer", "SPV_KHR_8bit_storage"};
    RecompileRequest request{};

    explicit ClockRequest(std::uint32_t stride = 0) {
        userData[1] = stride << 16u;
        ShaderPixelStageInfo pixel{};
        pixel.inputAddr = PixelInputBit(PixelInput::PerspectiveCenter);
        pixel.hasPerspectiveCenterVgpr = true;
        pixel.targetOutputMode[0] = 9u;
        pixel.targetExportMapping.fill(0xe4u);
        request.shader = {ShaderStage::Fragment, 0x30000u, code, 0, {}};
        request.context.waveSize = 64;
        request.context.userDataBaseRegister = 0;
        request.context.userData = userData;
        request.context.pixel = pixel;
        request.target.vulkanVersion = 0x00401000u;
        request.target.spirvVersion = 0x00010300u;
        request.target.subgroupSize = 32;
        request.target.supportedCapabilities = capabilities;
        request.target.supportedExtensions = extensions;
        request.target.bdaAbiVersion = ShaderRecompiler::BdaAbi::Version;
        request.layout.pushConstantSizeBytes = 128;
    }
};

std::string emissionFailure(const RecompileRequest& request) {
    try {
        static_cast<void>(PrepareShader(request));
    } catch (const std::runtime_error& error) {
        const std::string message = error.what();
        require(message.find("reads the shader clock, which needs the device's VK_KHR_shader_clock") != std::string::npos, "unexpected failure: " + message.substr(0, message.find("RecompileRequest:")));
        return message;
    }
    throw std::runtime_error("a shader clock read compiled without VK_KHR_shader_clock");
}

std::uint64_t diskMisses() {
    return ShaderDiskCache::Totals().misses;
}

void verifyEmissionFailureMemo() {
    const auto before = ShaderDiskCache::Totals();
    ClockRequest clock;
    const auto first = emissionFailure(clock.request);
    require(diskMisses() == before.misses + 1, "the first compile was not looked up");
    require(emissionFailure(clock.request) == first, "the second compile failed with another message");
    require(diskMisses() == before.misses + 1, "the second compile looked up and emitted the program again");

    ClockRequest layout;
    layout.request.layout = {0, 0, 16, 112};
    static_cast<void>(emissionFailure(layout.request));
    require(diskMisses() == before.misses + 2, "another binding layout reused the failure");
    ClockRequest stride(16);
    static_cast<void>(emissionFailure(stride.request));
    require(diskMisses() == before.misses + 2, "a runtime buffer stride change repeated static preparation");
    ClockRequest relocated;
    relocated.request.shader.codeAddress += 0x1000u;
    static_cast<void>(emissionFailure(relocated.request));
    require(diskMisses() == before.misses + 3, "a relocated copy reused the failure");
    require(emissionFailure(clock.request) == first && diskMisses() == before.misses + 3, "the other requests replaced the failure");

    ClockRequest concurrent;
    concurrent.request.layout.pushConstantSizeBytes = 64;
    std::array<std::future<std::string>, 4> failures;
    for (auto& future : failures) future = std::async(std::launch::async, [&concurrent] { return emissionFailure(concurrent.request); });
    std::vector<std::string> messages;
    for (auto& future : failures) messages.push_back(future.get());
    require(std::all_of(messages.begin(), messages.end(), [&](const std::string& message) { return message == messages.front(); }), "concurrent requests failed with different messages");
    require(diskMisses() == before.misses + 4, "concurrent requests emitted the program " + std::to_string(diskMisses() - before.misses - 3) + " times");

    ShaderDiskCache::Flush();
    require(ShaderDiskCache::Totals().writes == before.writes, "an emission failure was stored in the disk cache");
}

int runWithoutFailureMemo() {
    ClockRequest clock;
    const auto first = emissionFailure(clock.request);
    require(emissionFailure(clock.request) == first, "the second compile failed with another message");
    require(diskMisses() == 2, "APS5_NO_FAILURE_MEMO=1 did not emit the program again (" + std::to_string(diskMisses()) + " lookups)");
    std::cout << "APS5_NO_FAILURE_MEMO=1 emitted the failing program twice\n";
    return 0;
}

void verifyFailureMemoSwitch(const std::filesystem::path& self) {
    setEnvironment("APS5_NO_FAILURE_MEMO", "1");
    require(RunSelf(self, "--no-failure-memo") == 0, "the process with APS5_NO_FAILURE_MEMO=1 failed");
}

void verifyMaterializeDoesNotDecompress() {
    ScopedZstdEnabled zstdGuard(true);
    ScopedMaterializedSpirvBudget budgetGuard(0u);
    ComputeRequest plain(true);
    plain.code = {0xbf810000u};
    plain.request.shader.code = plain.code;
    plain.request.shader.codeAddress = 0x28000u;
    plain.request.layout.pushConstantSizeBytes = 0u;
    const auto plainHandle = PrepareShader(plain.request);
    const auto& plainArtifact = GetPreparedArtifact(*plainHandle);
    require(plainArtifact.spirv.Compressed() && !plainArtifact.spirv.Materialized(), "prepared plain compute shader was not stored compressed and unmaterialized");
    ShaderDiskCache::SetMaterializedSpirvBudget(std::uint64_t{16} << 20u);
    RequestMemoryView plainMemory(plain.request.context.memory);
    const auto plainCapture = CaptureResources(plain.request, plainMemory.MakeRuntime(plain.request.context.userData, plain.request.shader.codeAddress), *plainHandle);
    const auto plainMaterialized = MaterializeShader(plain.request, *plainCapture, *plainHandle);
    require(!plainArtifact.spirv.Materialized() && !plainMaterialized->spirv.Materialized() && ShaderDiskCache::MaterializedSpirvBytes() == 0u, "materializing an unspecialized cached shader decompressed its SPIR-V before pipeline creation");
    ComputeRequest plainFresh(false);
    plainFresh.code = plain.code;
    plainFresh.request.shader.code = plainFresh.code;
    plainFresh.request.shader.codeAddress = 0x28000u;
    plainFresh.request.layout.pushConstantSizeBytes = 0u;
    require(std::ranges::equal(plainMaterialized->spirv.Words(), Recompile(plainFresh.request).spirv.Words()), "materialized cached shader SPIR-V differs from a fresh compile");

    ShaderDiskCache::SetMaterializedSpirvBudget(0u);
    ComputeRequest specialized(true);
    specialized.request.shader.codeAddress = 0x28400u;
    const auto specializedHandle = PrepareShader(specialized.request);
    const auto& specializedArtifact = GetPreparedArtifact(*specializedHandle);
    require(specializedArtifact.spirv.Compressed() && !specializedArtifact.spirv.Materialized(), "prepared specialized compute shader was not stored compressed and unmaterialized");
    RequestMemoryView specializedMemory(specialized.request.context.memory);
    const auto firstCapture = CaptureResources(specialized.request, specializedMemory.MakeRuntime(specialized.request.context.userData, specialized.request.shader.codeAddress), *specializedHandle);
    const auto firstResult = MaterializeShader(specialized.request, *firstCapture, *specializedHandle);
    ShaderDiskCache::Flush();
    ShaderDiskCache::SetMaterializedSpirvBudget(0u);
    ShaderDiskCache::SetMaterializedSpirvBudget(std::uint64_t{16} << 20u);
    require(!specializedArtifact.spirv.Materialized() && ShaderDiskCache::MaterializedSpirvBytes() == 0u, "clearing the materialized budget did not evict the base shader");
    specialized.userData[0] += 0x10000u;
    const auto secondCapture = CaptureResources(specialized.request, specializedMemory.MakeRuntime(specialized.request.context.userData, specialized.request.shader.codeAddress), *specializedHandle);
    const auto secondResult = MaterializeShader(specialized.request, *secondCapture, *specializedHandle);
    require(!specializedArtifact.spirv.Materialized() && ShaderDiskCache::MaterializedSpirvBytes() == 0u, "materializing a cached specialized shader decompressed its base SPIR-V");
    require(std::ranges::equal(secondResult->spirv.Words(), firstResult->spirv.Words()), "cached specialized shader SPIR-V changed across materializations");
    ShaderDiskCache::SetMaterializedSpirvBudget(0u);
}

std::string computeEntryName() {
    ComputeRequest request(false);
    std::vector<std::byte> key;
    ShaderDiskCache::BuildKey(request.request, 32u, key);
    return ShaderDiskCache::EntryName(key);
}

void verifyTraceSwitchKeepsKey(const std::filesystem::path& self) {
    clearEnvironment("APS5_TRACE_SPECIALIZATION_VARIANTS");
    const auto expected = computeEntryName();
    setEnvironment("APS5_TRACE_SPECIALIZATION_VARIANTS", "1");
    const auto command = "--entry-name " + expected;
    const auto status = RunSelf(self, command.c_str());
    clearEnvironment("APS5_TRACE_SPECIALIZATION_VARIANTS");
    require(status == 0, "APS5_TRACE_SPECIALIZATION_VARIANTS=1 changed the shader disk-cache key");
}

void verifySpecializationConstantNames() {
    using namespace PipelineSpecialization;
    require(SpecializationConstantName(MeshLayerCount) == "mesh-layer-count", "the mesh layer count constant was not named");
    require(SpecializationConstantName(StorePages) == "store-pages", "the store-pages constant was traced as " + SpecializationConstantName(StorePages));
    require(SpecializationConstantName(GatherImageShapeBase + 1u) == "gather-image-shape[1]", "a gather image shape constant was not named");
    require(SpecializationConstantName(StorageReadBase + 1u) == "storage-read[1]", "a storage read constant was traced as " + SpecializationConstantName(StorageReadBase + 1u));
    require(SpecializationConstantName(ScaleUnnormalizedBase + 1u) == "scale-unnormalized[1]", "a scaled unnormalized sampler constant was traced as " + SpecializationConstantName(ScaleUnnormalizedBase + 1u));
    require(SpecializationConstantName(VolumeFilterBase + 1u) == "volume-filter[1]", "a volume filter constant was traced as " + SpecializationConstantName(VolumeFilterBase + 1u));
    require(SpecializationConstantName(NormalizedImageBase) == "normalized-image[0]", "a normalized image constant was not named");
    require(SpecializationConstantName(D16TowardZeroBase + 2u) == "d16-toward-zero[2]", "a D16 toward-zero constant was traced as " + SpecializationConstantName(D16TowardZeroBase + 2u));
    require(SpecializationConstantName(PackedStoreSwizzleModeBase) == "packed-store-swizzle-mode[0]", "a packed store swizzle mode constant was traced as " + SpecializationConstantName(PackedStoreSwizzleModeBase));
    require(SpecializationConstantName(PackedStoreSwizzleModeBase + 3u) == "packed-store-swizzle-mode[3]", "a packed store swizzle mode constant was traced as " + SpecializationConstantName(PackedStoreSwizzleModeBase + 3u));
    require(SpecializationConstantName(HalfBorderUnnormalizedBase - 1u) == "gather-lod-bias[" + std::to_string(HalfBorderUnnormalizedBase - 1u - GatherLodBiasBase) + "]", "the last gather LOD bias constant was traced as " + SpecializationConstantName(HalfBorderUnnormalizedBase - 1u));
    require(SpecializationConstantName(HalfBorderUnnormalizedBase + 1u) == "half-border-unnormalized[1]", "a half-border unnormalized constant was traced as " + SpecializationConstantName(HalfBorderUnnormalizedBase + 1u));
    require(SpecializationConstantName(UnnormalizedScaledBase - 1u) == "half-border-unnormalized[" + std::to_string(UnnormalizedScaledBase - 1u - HalfBorderUnnormalizedBase) + "]", "the last half-border unnormalized constant was traced as " + SpecializationConstantName(UnnormalizedScaledBase - 1u));
    require(SpecializationConstantName(UnnormalizedScaledBase + 1u) == "unnormalized-scaled[1]", "an unnormalized scaled constant was traced as " + SpecializationConstantName(UnnormalizedScaledBase + 1u));
    require(SpecializationConstantName(PackedGatherClampBase - 1u) == "unnormalized-scaled[" + std::to_string(PackedGatherClampBase - 1u - UnnormalizedScaledBase) + "]", "the last scaled unnormalized constant was traced as " + SpecializationConstantName(PackedGatherClampBase - 1u));
    require(SpecializationConstantName(PackedGatherClampBase + 1u) == "packed-gather-clamp[1]", "a packed gather clamp constant was traced as " + SpecializationConstantName(PackedGatherClampBase + 1u));
    require(SpecializationConstantName(PackedGatherClampBase + ShaderInfo::MaxSamplers - 1u) == "packed-gather-clamp[" + std::to_string(ShaderInfo::MaxSamplers - 1u) + "]", "the last packed gather clamp constant was traced as " + SpecializationConstantName(PackedGatherClampBase + ShaderInfo::MaxSamplers - 1u));
    require(SpecializationConstantName(RectListCullNan) == "rect-list-cull-nan", "the rectangle list NaN cull constant was traced as " + SpecializationConstantName(RectListCullNan));
    require(SpecializationConstantName(SampleCounterBase + 1u) == "sample-counter[1]", "a sample counter constant was traced as " + SpecializationConstantName(SampleCounterBase + 1u));
    require(SpecializationConstantName(CubeFaceLimitBase + 1u) == "cube-face-limit[1]", "a cube face limit constant was traced as " + SpecializationConstantName(CubeFaceLimitBase + 1u));
    require(SpecializationConstantName(DescriptorQueryBase + 1u) == "descriptor-query[1]", "a descriptor query constant was traced as " + SpecializationConstantName(DescriptorQueryBase + 1u));
    require(SpecializationConstantName(PointRoundCoordBase + 1u) == "point-round-coord[1]", "a point round coordinate constant was traced as " + SpecializationConstantName(PointRoundCoordBase + 1u));
    require(SpecializationConstantName(CompareReferenceFormatBase) == "compare-reference-format[0]", "a compare reference format constant was traced as " + SpecializationConstantName(CompareReferenceFormatBase));
    require(SpecializationConstantName(CompareReferenceFormatBase + 2u) == "compare-reference-format[2]", "a compare reference format constant was traced as " + SpecializationConstantName(CompareReferenceFormatBase + 2u));
    require(SpecializationConstantName(CompareReferenceFormatBase - 1u) == "d16-toward-zero[" + std::to_string(CompareReferenceFormatBase - 1u - D16TowardZeroBase) + "]", "the last D16 toward-zero constant was traced as " + SpecializationConstantName(CompareReferenceFormatBase - 1u));
}

void verifyPartialDwordTail() {
    ComputeRequest request(true);
    const auto original = request.userData;
    request.userData[2] = (original[2] & ~3u) | 1u;
    const auto oneTailByte = Recompile(request.request);
    request.userData[2] = (original[2] & ~3u) | 2u;
    const auto twoTailBytes = Recompile(request.request);
    require(oneTailByte.spirv.Words().data() == twoTailBytes.spirv.Words().data() && oneTailByte.PipelineVariantId() == twoTailBytes.PipelineVariantId(), "byte buffers whose partial last dword holds a different number of bytes made different specialized modules");
}

void verifyInvocationIsolation() {
    ComputeRequest request(true);
    const auto first = Recompile(request.request);
    request.userData[0] += 0x10000u;
    const auto second = Recompile(request.request);
    require(first.variantId != 0 && first.variantId == second.variantId, "a buffer address change did not reuse the artifact");
    require(second.cacheHit, "the second invocation missed the compiled cache");
    requireSameArtifact(first, second, "invocations sharing an artifact");
    require(first.spirv.Words().data() == second.spirv.Words().data(), "invocations duplicated SPIR-V storage");
    require(!sameBindings(first.bindings, second.bindings) || first.pushConstants != second.pushConstants, "the second invocation reused stale resource data");
    request.userData[0] -= 0x10000u;
    const auto restored = Recompile(request.request);
    requireSameResult(first, restored, "restored invocation");
    const auto original = request.userData;
    const std::array<std::array<std::uint32_t, 4>, 10> descriptors{{
        {original[0] + 0x20000u, original[1], original[2], original[3]},
        {original[0] + 1u, original[1], original[2], original[3]},
        {original[0] + 2u, original[1], original[2], original[3]},
        {original[0] + 3u, original[1], original[2], original[3]},
        {original[0], original[1] | 1u, original[2], original[3]},
        {original[0], original[1], original[2] / 2u, original[3]},
        {original[0], original[1] | (16u << 16u), original[2], original[3]},
        {original[0], original[1], original[2], 0x31004688u},
        {original[0], original[1] | 0x80100000u, original[2], original[3] | 0x00600000u},
        {0u, 0u, 0u, 0u}
    }};
    for (const auto& descriptor : descriptors) {
        request.userData = descriptor;
        const auto changed = Recompile(request.request);
        require(changed.cacheHit && first.variantId == changed.variantId, "buffer metadata changed the compiled variant");
        if ((descriptor[0] & 3u) == (original[0] & 3u) && (descriptor[1] & 0xffff0000u) == (original[1] & 0xffff0000u) && descriptor[3] == original[3] && (descriptor[0] != 0u || (descriptor[1] & 0xffffu) != 0u)) {
            require(first.spirv.Words().data() == changed.spirv.Words().data() && first.PipelineVariantId() == changed.PipelineVariantId(), "buffer address or size rebuilt the specialized module");
        }
        ComputeRequest fresh(false);
        fresh.userData = descriptor;
        requireSameResult(Recompile(fresh.request), changed, "reused binding plan against fresh compilation");
        const auto repeated = Recompile(request.request);
        require(changed.spirv.Words().data() == repeated.spirv.Words().data() && changed.PipelineVariantId() == repeated.PipelineVariantId(), "buffer specialization did not reuse its module");
    }
    request.userData = original;
    request.userData[3] |= 0x40000000u;
    bool rejected = false;
    try { static_cast<void>(Recompile(request.request)); }
    catch (const std::runtime_error&) { rejected = true; }
    require(rejected, "an unsupported buffer descriptor type was accepted");
}

void verifyBufferAlignmentSpecialization() {
    ComputeRequest request(true);
    request.request.context.waveSize = 32u;
    request.request.context.compute->numThreads = {32u, 1u, 1u};
    request.userData[3] = 0x31027facu;
    static_cast<void>(PrepareShader(request.request));
    const auto misses = diskMisses();
    const auto aligned = Recompile(request.request);
    const auto countAtomics = [](const RecompileResult& result) {
        const auto words = result.spirv.Words();
        std::size_t atomics = 0;
        for (std::size_t cursor = 5; cursor < words.size();) {
            const auto count = words[cursor] >> 16u;
            require(count != 0u && count <= words.size() - cursor, "invalid specialized buffer instruction");
            if ((words[cursor] & 0xffffu) == spv::OpAtomicCompareExchange) ++atomics;
            cursor += count;
        }
        return atomics;
    };
    require(countAtomics(aligned) == 0u, "aligned DWORD store retained unaligned atomic updates");
    for (std::uint32_t offset = 1; offset < 4u; ++offset) {
        request.userData[0] = 0x10000000u + offset;
        const auto unaligned = Recompile(request.request);
        require(unaligned.variantId == aligned.variantId && diskMisses() == misses, "base alignment repeated static shader preparation");
        require(countAtomics(unaligned) == 0u, "unaligned DWORD store kept unaligned atomic updates");
        require(unaligned.spirv.Words().data() == aligned.spirv.Words().data(), "unaligned raw DWORD store specialized the module");
        request.userData[0] += 0x10000u;
        const auto relocated = Recompile(request.request);
        require(unaligned.spirv.Words().data() == relocated.spirv.Words().data(), "relocation with unchanged alignment rebuilt the buffer specialization");
    }
    request.userData[0] = 0x10000000u;
    const auto restored = Recompile(request.request);
    require(restored.spirv.Words().data() == aligned.spirv.Words().data(), "unaligned buffers replaced the aligned specialization");
}

void verifySharedResultBindingsKey() {
    const auto& switches = ShaderDiskCache::Generated::RecompilerSwitches;
    require(std::ranges::find(switches, std::string_view("APS5_NO_SHARED_RESULT_BINDINGS")) != switches.end(), "APS5_NO_SHARED_RESULT_BINDINGS is not one of the recompiler switches");
    const auto environment = [](const char* name) -> const char* { return std::string_view(name) == "APS5_NO_SHARED_RESULT_BINDINGS" ? "1" : nullptr; };
    require(ShaderDiskCache::SwitchKey(environment).empty(), "APS5_NO_SHARED_RESULT_BINDINGS entered the shader cache key");
}

void verifyRuntimeDescriptorFields() {
    const bool runtime = PipelineSpecialization::RuntimeDescriptorFields(true);
    const auto& switches = ShaderDiskCache::Generated::RecompilerSwitches;
    require(std::ranges::find(switches, std::string_view(PipelineSpecialization::RuntimeDescriptorFieldsSwitch)) != switches.end(), "APS5_RUNTIME_DESCRIPTOR_FIELDS is not one of the recompiler switches in the shader cache key");
    const auto environment = [](const char* value) {
        return [value](const char* name) -> const char* { return std::string_view(name) == PipelineSpecialization::RuntimeDescriptorFieldsSwitch ? value : nullptr; };
    };
    const auto enabledKey = ShaderDiskCache::SwitchKey(environment("1"));
    require(!enabledKey.empty() && ShaderDiskCache::SwitchKey(environment("yes")) == enabledKey, "two enabling values of APS5_RUNTIME_DESCRIPTOR_FIELDS gave different shader cache keys");
    require(ShaderDiskCache::SwitchKey(environment("0")).empty() && ShaderDiskCache::SwitchKey(environment("")).empty() && ShaderDiskCache::SwitchKey(environment(nullptr)).empty(), "APS5_RUNTIME_DESCRIPTOR_FIELDS set to 0 or to nothing entered the shader cache key");
    require(PipelineSpecialization::SwitchValueOn("1") && PipelineSpecialization::SwitchValueOn("yes") && !PipelineSpecialization::SwitchValueOn("0") && !PipelineSpecialization::SwitchValueOn("") && !PipelineSpecialization::SwitchValueOn(nullptr), "a switch value other than a non-empty value that is not 0 turned a switch on");
    const auto journal = ShaderDiskCache::PipelineJournalName();
    const bool keyedJournal = runtime || PipelineSpecialization::RuntimeGraphicsFields(false);
    require(keyedJournal ? journal.starts_with("pipelines-") && journal.ends_with(".journal") && journal != "pipelines.journal" : journal == "pipelines.journal", "the pipeline journal name is " + journal + ", which does not follow the run-time field switches");
    constexpr std::uint32_t Wide = 1u << 20u;
    IrBindingLayout storageTable{};
    storageTable.descriptors = {{static_cast<DescriptorBindingKind>(FirstStorageImageBinding), std::vector<std::uint32_t>(28u)}, {DescriptorBindingKind::ImageStorageTable, {}}};
    DescriptorTargetLimits storageLimits{Wide, Wide, Wide, 32u, Wide, Wide, Wide, Wide, Wide, Wide, 8u, Wide};
    require(!FitsDescriptorLimits(storageTable, storageLimits), "28 direct storage images and an 8-slot storage image table fit a per-stage limit of 32 storage images");
    storageTable.descriptors[0].resources.resize(24u);
    require(FitsDescriptorLimits(storageTable, storageLimits), "24 direct storage images and an 8-slot storage image table did not fit a per-stage limit of 32 storage images");
    storageLimits.setStorageImages = 31u;
    require(!FitsDescriptorLimits(storageTable, storageLimits), "24 direct storage images and an 8-slot storage image table fit a descriptor set limit of 31 storage images");
    require(DriverStorageBufferCount(false, false, false, false) == 0u && DriverStorageBufferCount(true, false, false, false) == 1u && DriverStorageBufferCount(false, true, false, false) == 2u && DriverStorageBufferCount(true, true, false, false) == 2u && DriverStorageBufferCount(false, false, true, false) == 3u && DriverStorageBufferCount(true, true, true, true) == 4u, "the storage buffers the driver attaches for LDS in device memory, the scratch pool, split state and the bindless heap are not counted as the driver binds them");
    IrBindingLayout guestBuffers{};
    guestBuffers.descriptors = {{DescriptorBindingKind::Buffers, {0u, 1u, 2u}}, {DescriptorBindingKind::ShaderData, {}}};
    const DescriptorTargetLimits fourBuffers{Wide, 4u, Wide, Wide, Wide, Wide, Wide, Wide, Wide, Wide, Wide, Wide};
    require(FitsDescriptorLimits(guestBuffers, fourBuffers), "three guest buffers and a shader data buffer did not fit a per-stage limit of 4 storage buffers");
    require(!FitsDescriptorLimits(guestBuffers, fourBuffers, DriverStorageBufferCount(true, false, false, false)), "three guest buffers, a shader data buffer and the buffer of LDS in device memory fit a per-stage limit of 4 storage buffers");
    auto fourResources = DescriptorTargetLimits{4u, Wide, Wide, Wide, Wide, Wide, Wide, Wide, Wide, Wide, Wide, Wide};
    require(!FitsDescriptorLimits(guestBuffers, fourResources, 1u), "three guest buffers, a shader data buffer and a driver storage buffer fit a per-stage limit of 4 resources");
    fourResources.stageResources = 5u;
    require(FitsDescriptorLimits(guestBuffers, fourResources, 1u), "three guest buffers, a shader data buffer and a driver storage buffer did not fit a per-stage limit of 5 resources");
    IrBindingLayout specializedViews{};
    specializedViews.descriptors = {{static_cast<DescriptorBindingKind>(FirstImageBinding), {0u}}};
    IrBindingLayout runtimeViews{};
    runtimeViews.descriptors = {{static_cast<DescriptorBindingKind>(FirstImageBinding), {0u}}, {static_cast<DescriptorBindingKind>(FirstImageBinding + 2u), {0u}}, {static_cast<DescriptorBindingKind>(FirstImageBinding + 4u), {0u}}};
    DescriptorTargetLimits heapLimits{Wide, Wide, Wide, Wide, Wide, Wide, Wide, Wide, Wide, Wide, Wide, Wide, 16u, Wide - 1u, 16u, 4u * Wide, Wide, Wide, Wide, Wide, Wide, Wide, Wide, Wide};
    const auto heapBuffers = DriverStorageBufferCount(false, false, false, true);
    require(FitsDescriptorLimits(specializedViews, heapLimits, heapBuffers, true), "one direct sampled image fit no bindless heap that leaves one sampled image of the update-after-bind limit");
    require(!FitsDescriptorLimits(runtimeViews, heapLimits, heapBuffers, true), "three direct sampled image views fit beside a bindless heap that leaves one sampled image of the update-after-bind limit");
    require(FitsDescriptorLimits(runtimeViews, heapLimits, DriverStorageBufferCount(false, false, false, false)), "three direct sampled image views did not fit without the bindless heap");
    heapLimits.heapSampledImages = Wide - 3u;
    require(FitsDescriptorLimits(runtimeViews, heapLimits, heapBuffers, true), "three direct sampled image views did not fit beside a bindless heap that leaves three sampled images of the update-after-bind limit");
    heapLimits.afterBindSetSamplers = 16u;
    IrBindingLayout directSampler{};
    directSampler.descriptors = {{DescriptorBindingKind::Samplers, {0u}}};
    require(!FitsDescriptorLimits(directSampler, heapLimits, heapBuffers, true), "a direct sampler fit beside a bindless heap that holds every sampler of the update-after-bind set limit");
    heapLimits.afterBindSetSamplers = Wide;
    heapLimits.heapStorageImages = Wide;
    heapLimits.afterBindStageResources = 2u * Wide;
    require(!FitsDescriptorLimits(runtimeViews, heapLimits, heapBuffers, true), "three direct sampled image views and the bindless heap's header fit an update-after-bind resource limit that only the heap's images reach");
    const std::vector<std::uint32_t> code{0x7e500300u, 0x7e520280u, 0x34020084u, 0xe00c1000u, 0x80040201u, 0xf0001f08u, 0x00020a28u, 0xbf8c0000u, 0x34280085u, 0xe0781000u, 0x80000214u, 0xe0781010u, 0x80000a14u, 0xbf810000u};
    const std::array<std::uint32_t, 8> image{0x00200000u, (20u << 20u) | (3u << 30u), 15u, 0xfacu | (9u << 28u), 0u, 0u, 0u, 0u};
    ComputeRequest request(false);
    request.request.shader.code = code;
    request.request.context.waveSize = 32u;
    request.request.context.compute->numThreads = {32u, 1u, 1u};
    std::vector<std::uint32_t> userData(20, 0u);
    const auto compile = [&](const std::array<std::uint32_t, 4>& v, const std::array<std::uint32_t, 8>& t, std::optional<DescriptorTargetLimits> limits) {
        std::fill(userData.begin(), userData.end(), 0u);
        const std::array<std::uint32_t, 4> output{0x10000000u, 0u, 0x400u, 0x31016facu};
        std::copy(output.begin(), output.end(), userData.begin());
        std::copy(t.begin(), t.end(), userData.begin() + 8);
        std::copy(v.begin(), v.end(), userData.begin() + 16);
        request.request.context.userData = userData;
        request.request.target.descriptorLimits = limits;
        return Recompile(request.request);
    };
    const auto build = [&](const std::array<std::uint32_t, 4>& v, const std::array<std::uint32_t, 8>& t) {
        return compile(v, t, std::nullopt).spirv.Copy();
    };
    const auto stateA = build({}, image);
    const auto stateB = build({}, {});
    if (!runtime) {
        require(stateA != stateB, "the two descriptor states shared one module with specialized descriptor fields");
        return;
    }
    require(stateB == stateA, "with run-time descriptor fields, a null T# built a different module from a bound T#");
    const auto stray = SpannedUnreachableOutsideSpecializedSwitch(stateA);
    require(!stray.has_value(), "with run-time descriptor fields, a direct image mode switch keeps an OpUnreachable the spanned-wave verifier refuses: " + stray.value_or(""));
    const auto runtimeLayout = compile({}, image, std::nullopt);
    require(runtimeLayout.runtimeImageCount != 0u, "with run-time descriptor fields, a direct image did not get run-time image metadata");
    const DescriptorTargetLimits wide{Wide, Wide, Wide, Wide, Wide, Wide, Wide, Wide, Wide};
    require(compile({}, image, wide).runtimeImageCount != 0u, "with run-time descriptor fields, a device whose limits hold the run-time layout fell back to specialized heaps");
    std::map<DescriptorKind, std::uint32_t> heaps;
    for (const auto& binding : runtimeLayout.bindings) heaps[binding.kind] += binding.count;
    const auto kind = heaps[DescriptorKind::StorageImage] >= 2u ? DescriptorKind::StorageImage : DescriptorKind::SampledImage;
    require(heaps[kind] >= 2u, "the run-time layout holds fewer than two image descriptors of one kind");
    auto narrow = wide;
    (kind == DescriptorKind::StorageImage ? narrow.stageStorageImages : narrow.stageSampledImages) = heaps[kind] - 1u;
    const auto fallback = compile({}, image, narrow);
    require(fallback.runtimeImageCount == 0u, "with run-time descriptor fields, a device whose per-stage image limit is below the run-time layout kept it");
    std::uint32_t specialized = 0u;
    for (const auto& binding : fallback.bindings) specialized += binding.kind == kind ? binding.count : 0u;
    require(specialized < heaps[kind], "the specialized fallback holds as many image descriptors as the run-time layout");
    auto buffers = wide;
    buffers.stageStorageBuffers = heaps[DescriptorKind::StorageBuffer];
    require(buffers.stageStorageBuffers != 0u && compile({}, image, buffers).runtimeImageCount != 0u, "with run-time descriptor fields, a device whose per-stage storage buffer limit equals the run-time layout's storage buffers fell back to specialized heaps");
    request.request.context.compute->ldsSizeDwords = 64u;
    require(compile({}, image, buffers).runtimeImageCount == 0u, "with run-time descriptor fields, a program with LDS in device memory kept a run-time layout that leaves no storage buffer for its LDS under the device's per-stage limit");
    buffers.stageStorageBuffers += 1u;
    require(compile({}, image, buffers).runtimeImageCount != 0u, "with run-time descriptor fields, a program with LDS in device memory fell back although the device's per-stage limit holds its LDS buffer");
    request.request.context.compute->ldsSizeDwords = 0u;
    const std::vector<std::uint32_t> resinfo{0x34060084u, 0x7e020280u, 0xf0380f08u, 0x00010a01u, 0xbf8c3f70u, 0xe0781000u, 0x80000a03u, 0xbf810000u};
    const std::array<std::uint32_t, 8> singleSample{0x00200000u, (22u << 20u) | (3u << 30u), 1u | (7u << 14u), 0xfacu | (9u << 28u), 0u, 0u, 0u, 0u};
    request.request.shader.code = resinfo;
    std::fill(userData.begin(), userData.end(), 0u);
    const std::array<std::uint32_t, 4> resinfoOutput{0x10000000u, 0u, 0x200u, 0x31016facu};
    std::copy(resinfoOutput.begin(), resinfoOutput.end(), userData.begin());
    std::copy(singleSample.begin(), singleSample.end(), userData.begin() + 4);
    request.request.context.userData = userData;
    const auto queried = [&](std::uint64_t missing) {
        auto limits = wide;
        limits.missingPlaceholderHeaps = missing;
        request.request.target.descriptorLimits = limits;
        return Recompile(request.request);
    };
    constexpr auto heapCount = static_cast<std::uint32_t>(RuntimeAbi::Binding::Count);
    const auto imageHeaps = [](const RecompileResult& result, bool multisampledOnly) {
        std::uint64_t heaps = 0;
        for (const auto& binding : result.bindings) {
            const auto heap = binding.binding % heapCount;
            if (heap < FirstImageBinding || heap >= FirstImageBinding + RuntimeAbi::ImageBindingCount) continue;
            const auto dimension = (heap - FirstImageBinding) % 7u;
            if (!multisampledOnly || dimension == 4u || dimension == 5u) heaps |= std::uint64_t{1} << (heap - FirstImageBinding);
        }
        return heaps;
    };
    const auto everyPlaceholder = queried(0u);
    const auto multisampled = imageHeaps(everyPlaceholder, true);
    require(everyPlaceholder.runtimeImageCount != 0u && multisampled != 0u, "with run-time descriptor fields, an image_get_resinfo of a single-sample 2D image kept no multisampled image view");
    const auto unrelated = queried(~imageHeaps(everyPlaceholder, false));
    require(unrelated.runtimeImageCount != 0u, "with run-time descriptor fields, a device without placeholders for heaps the run-time layout does not hold fell back to specialized heaps");
    const auto withoutMultisampled = queried(multisampled);
    require(withoutMultisampled.runtimeImageCount == 0u && imageHeaps(withoutMultisampled, true) == 0u, "with run-time descriptor fields, a device that can fill no inactive multisampled image view kept a run-time layout holding one");
}

struct GraphicsFieldsRequest {
    std::vector<std::uint32_t> code;
    std::vector<std::uint32_t> userData;
    std::vector<std::uint32_t> capabilities{1u, 11u, 5347u, 4448u, static_cast<std::uint32_t>(spv::CapabilityClipDistance)};
    std::array<std::string_view, 2> extensions{"SPV_KHR_physical_storage_buffer", "SPV_KHR_8bit_storage"};
    RecompileRequest request{};

    GraphicsFieldsRequest(ShaderStage stage, std::vector<std::uint32_t> program) : code(std::move(program)), userData(16, 0u) {
        request.shader = {stage, stage == ShaderStage::Fragment ? 0x50000u : 0x60000u, code, 0, {}};
        request.context.waveSize = 64;
        request.context.userDataBaseRegister = 0;
        if (stage == ShaderStage::Fragment) {
            ShaderPixelStageInfo pixel{};
            pixel.inputAddr = PixelInputBit(PixelInput::PerspectiveCenter);
            pixel.hasPerspectiveCenterVgpr = true;
            pixel.targetOutputMode[0] = 9u;
            pixel.targetExportMapping.fill(0xe4u);
            request.context.pixel = pixel;
        } else {
            request.context.vertex.emplace();
        }
        request.target.vulkanVersion = 0x00401000u;
        request.target.spirvVersion = 0x00010300u;
        request.target.subgroupSize = 32;
        request.target.supportedCapabilities = capabilities;
        request.target.supportedExtensions = extensions;
        request.target.bdaAbiVersion = ShaderRecompiler::BdaAbi::Version;
        request.layout.pushConstantSizeBytes = 128;
        request.useCache = false;
    }

    RecompileResult Compile(std::span<const std::uint32_t> words, std::optional<DescriptorTargetLimits> limits = std::nullopt, std::uint32_t pushBytes = 128u) {
        std::fill(userData.begin(), userData.end(), 0u);
        std::copy(words.begin(), words.end(), userData.begin());
        request.context.userData = userData;
        request.target.descriptorLimits = limits;
        request.layout.pushConstantSizeBytes = pushBytes;
        return Recompile(request);
    }
};

std::array<std::uint32_t, 8> TextureWords(std::uint32_t dstSel) {
    return {0x00200000u, (56u << 20u) | (3u << 30u), 0u | (3u << 14u), dstSel | (9u << 28u), 0u, 0u, 0u, 0u};
}

std::vector<std::uint32_t> PixelSampleWords(std::uint32_t dstSel, bool bound) {
    std::vector<std::uint32_t> words(16, 0u);
    if (bound) {
        const std::array<std::uint32_t, 8> texture{0x00200000u, (56u << 20u) | (3u << 30u), 0u | (3u << 14u), dstSel | (9u << 28u), 0u, 0u, 0u, 0u};
        std::copy(texture.begin(), texture.end(), words.begin() + 4);
    }
    const std::array<std::uint32_t, 4> sampler{0x92u, 0u, 0u, 0u};
    std::copy(sampler.begin(), sampler.end(), words.begin() + 12);
    return words;
}

std::vector<std::uint32_t> VertexFetchWords(std::uint32_t stride, std::uint32_t format, bool offset) {
    std::vector<std::uint32_t> words(16, 0u);
    const std::array<std::uint32_t, 4> position{0x00300000u, stride << 16u, 3u, 0xfacu | (format << 12u) | (1u << 28u)};
    std::copy(position.begin(), position.end(), words.begin());
    if (offset) {
        const std::array<std::uint32_t, 4> shift{0x00400000u, 4u << 16u, 3u, 0xfacu | (22u << 12u) | (1u << 28u)};
        std::copy(shift.begin(), shift.end(), words.begin() + 4);
    }
    return words;
}

struct ModuleFacts {
    std::set<std::uint32_t> specIds;
    std::uint32_t atomics = 0;
    std::uint32_t dataStores = 0;
    std::uint32_t dataSelects = 0;
};

constexpr std::uint32_t AtomicData = 0x11110000u;

ModuleFacts FactsOf(std::span<const std::uint32_t> spirv) {
    ModuleFacts facts;
    std::set<std::uint32_t> data;
    std::set<std::uint32_t> never;
    std::set<std::uint32_t> skipped;
    bool reachable = true;
    for (std::size_t cursor = 5; cursor < spirv.size();) {
        const auto count = spirv[cursor] >> 16u;
        require(count != 0u && count <= spirv.size() - cursor, "invalid instruction in an image atomic module");
        const auto op = spirv[cursor] & 0xffffu;
        if (op == spv::OpDecorate && count >= 4u && spirv[cursor + 2u] == spv::DecorationSpecId) facts.specIds.insert(spirv[cursor + 3u]);
        if (op == spv::OpConstantFalse) never.insert(spirv[cursor + 2u]);
        if (op == spv::OpLogicalAnd && (never.contains(spirv[cursor + 3u]) || never.contains(spirv[cursor + 4u]))) never.insert(spirv[cursor + 2u]);
        if (op == spv::OpBranchConditional && never.contains(spirv[cursor + 1u]) && spirv[cursor + 2u] != spirv[cursor + 3u]) skipped.insert(spirv[cursor + 2u]);
        if (op == spv::OpLabel) reachable = !skipped.contains(spirv[cursor + 1u]);
        if (op == spv::OpAtomicIAdd && reachable) ++facts.atomics;
        if (op == spv::OpConstant && spirv[cursor + 3u] == AtomicData) data.insert(spirv[cursor + 2u]);
        if (op == spv::OpPhi && data.contains(spirv[cursor + 3u])) data.insert(spirv[cursor + 2u]);
        if (op == spv::OpSelect && data.contains(spirv[cursor + 4u])) ++facts.dataSelects;
        if (op == spv::OpStore && data.contains(spirv[cursor + 2u])) ++facts.dataStores;
        cursor += count;
    }
    return facts;
}

constexpr std::uint32_t AtomicImageFormat = 20u;

std::array<std::uint32_t, 8> AtomicImageWords(std::uint32_t type) {
    return {0x00200000u, (AtomicImageFormat << 20u) | (3u << 30u), 3u << 14u, 0xfacu | (type << 28u), 0u, 0u, 0u, 0u};
}

void verifyIgnoredAtomicPlan() {
    constexpr auto constant = PipelineSpecialization::ImageComponentBase + 1u;
    ShaderInfo info{};
    info.images.resize(2);
    info.images[0].resourceClass = ImageResourceClass::Sampled;
    info.images[0].read = true;
    info.images[1].resourceClass = ImageResourceClass::Storage;
    info.images[1].read = info.images[1].written = info.images[1].atomic = true;
    for (const auto& image : info.images) info.runtimeImageModes.push_back(ResourceMaterializer::SharedRuntimeImageModes(image));
    ResourceSnapshot snapshot{};
    snapshot.images.resize(2);
    const auto plan = [&](IrShaderStage stage, std::uint32_t states, const std::array<std::uint32_t, 8>& atomic) {
        for (auto& image : snapshot.images) image.dwordCount = 8u;
        std::ranges::copy(atomic, snapshot.images[1].dwords.begin());
        IrBindingLayout layout{};
        layout.sampledImageStateCount = states;
        const std::array<std::uint8_t, 8> exports{};
        return DescriptorBindingBuilder{}.Prepare(layout, info, stage, snapshot, stage == IrShaderStage::Pixel ? std::span<const std::uint8_t>(exports) : std::span<const std::uint8_t>());
    };
    const auto written = [&](const DescriptorBindingPlan& result) -> std::optional<std::uint32_t> {
        const auto found = std::ranges::find(result.specialization, constant, &PipelineSpecializationConstant::id);
        return found == result.specialization.end() ? std::nullopt : std::optional(found->value);
    };
    const auto partial = plan(IrShaderStage::Pixel, 1u, AtomicImageWords(0u));
    require(partial.sampledImageState.size() == 1u && written(partial) == PipelineSpecialization::ImageAtomicsIgnored, "a plan with run-time state for the first image only did not write the ignored atomic of the second to its specialization constant");
    require(written(plan(IrShaderStage::Pixel, 1u, {})) == 0u, "an all-zero T# was planned as one whose atomics leave vdata unchanged");
    const auto full = plan(IrShaderStage::Compute, 2u, AtomicImageWords(1u));
    require(full.sampledImageState.size() == 2u && (full.sampledImageState[1] >> RuntimeAbi::SampledImageComponentShift) == PipelineSpecialization::ImageAtomicsIgnored && !written(full), "a plan with run-time state for every image did not write the ignored atomic to that state");
}

void verifyPixelImageAtomicState() {
    verifyIgnoredAtomicPlan();
    const bool runtime = PipelineSpecialization::RuntimeGraphicsFields(false);
    constexpr auto constant = PipelineSpecialization::ImageComponentBase + 1u;
    GraphicsFieldsRequest pixel(ShaderStage::Fragment, {0x7e0402f0u, 0x7e0602f0u, 0xf09c0f08u, 0x00610802u, 0x7e080280u, 0x7e0a0280u, 0x7e1802ffu, AtomicData, 0xf0442108u, 0x00040c04u, 0xbf8c3f70u, 0x0610110cu, 0xf800180fu, 0x0b0a0908u, 0xbf810000u});
    pixel.userData.assign(24u, 0u);
    const auto words = [](const std::array<std::uint32_t, 8>& atomic) {
        auto result = PixelSampleWords(0xfacu, true);
        result.resize(24u, 0u);
        std::ranges::copy(atomic, result.begin() + 16);
        return result;
    };
    const auto bound = pixel.Compile(words(AtomicImageWords(9u)));
    const auto zero = pixel.Compile(words({}));
    const auto ignored = pixel.Compile(words(AtomicImageWords(0u)));
    const auto prepared = FactsOf(GetPreparedArtifact(*PrepareShader(pixel.request)).spirv.Words());
    require(prepared.atomics != 0u, "the pixel image atomic program holds no atomic");
    require(prepared.specIds.contains(constant), "a pixel stage does not read the ignored flag of an atomic image without run-time state from the image's specialization constant");
    require(prepared.specIds.contains(PipelineSpecialization::ImageComponentBase) == !runtime, "the sampled image of the pixel image atomic program does not follow APS5_RUNTIME_GRAPHICS_FIELDS");
    require(FactsOf(bound.spirv.Words()).atomics == 1u && FactsOf(zero.spirv.Words()).atomics == 1u, "a pixel atomic through a TYPE 9 or an all-zero T# was removed");
    require(FactsOf(ignored.spirv.Words()).atomics == 0u, "a pixel atomic through a TYPE 0 T# with other words set still runs");
}

void verifyComputeImageAtomicState() {
    const bool runtime = PipelineSpecialization::RuntimeDescriptorFields(true);
    for (const bool sampled : {false, true}) {
        const std::string name = sampled ? "a compute program that also samples an image" : "a compute program with only an atomic image";
        const auto constant = PipelineSpecialization::ImageComponentBase + (sampled ? 1u : 0u);
        ComputeRequest request(false);
        request.code = {0x7e020280u, 0x7e040280u, 0x7e0602ffu, AtomicData};
        if (sampled) request.code.insert(request.code.end(), {0xf09c0f08u, 0x00a40801u});
        request.code.insert(request.code.end(), {0xf0442108u, 0x00020301u, 0xbf8c3f70u, 0xe0700000u, 0x80000300u});
        if (sampled) request.code.insert(request.code.end(), {0xe0700004u, 0x80000800u});
        request.code.push_back(0xbf810000u);
        request.request.shader.code = request.code;
        std::vector<std::uint32_t> userData(24, 0u);
        const auto compile = [&](const std::array<std::uint32_t, 8>& atomic) {
            const std::array<std::uint32_t, 4> output{0x10000000u, 0u, 0x40u, 0x31016facu};
            std::ranges::copy(output, userData.begin());
            std::ranges::copy(atomic, userData.begin() + 8);
            if (sampled) {
                const auto texture = TextureWords(0xfacu);
                std::ranges::copy(texture, userData.begin() + 16);
            }
            request.request.context.userData = userData;
            return Recompile(request.request);
        };
        const auto bound = compile(AtomicImageWords(9u));
        const auto zero = compile({});
        const auto ignored = compile(AtomicImageWords(0u));
        const auto prepared = FactsOf(GetPreparedArtifact(*PrepareShader(request.request)).spirv.Words());
        require((ignored.runtimeImageCount != 0u) == runtime, name + " does not follow APS5_RUNTIME_DESCRIPTOR_FIELDS");
        const auto boundFacts = FactsOf(bound.spirv.Words());
        const auto zeroFacts = FactsOf(zero.spirv.Words());
        const auto ignoredFacts = FactsOf(ignored.spirv.Words());
        require(prepared.atomics != 0u && boundFacts.atomics != 0u && zeroFacts.atomics != 0u, name + " lost its atomic through a TYPE 9 or an all-zero T#");
        require(boundFacts.dataStores == 0u && zeroFacts.dataStores == 0u, name + " stores vdata unchanged after an atomic through a TYPE 9 or an all-zero T#");
        if (!sampled) {
            require(prepared.specIds.contains(constant), name + " does not read the ignored flag from the image's specialization constant");
            require(ignoredFacts.atomics == 0u && ignoredFacts.dataStores != 0u, name + " runs an atomic through a TYPE 0 T# with other words set, or does not return vdata from it");
            continue;
        }
        require(!prepared.specIds.contains(constant), name + " reads the ignored flag from a specialization constant although its state covers every image");
        constexpr auto flag = PipelineSpecialization::ImageAtomicsIgnored << RuntimeAbi::SampledImageComponentShift;
        const auto flagged = [&](const RecompileResult& result) {
            std::vector<std::uint32_t> data(result.pushConstants.size() / sizeof(std::uint32_t));
            if (!data.empty()) std::memcpy(data.data(), result.pushConstants.data(), data.size() * sizeof(std::uint32_t));
            for (const auto& binding : result.bindings) {
                if (binding.role == DescriptorRole::ShaderData) data.insert(data.end(), binding.guestDescriptor.begin(), binding.guestDescriptor.end());
            }
            return std::ranges::count(data, flag | 0xfacu);
        };
        require(flagged(ignored) == 1 && flagged(bound) == 0 && flagged(zero) == 0, name + " does not carry the ignored flag in its image state for the TYPE 0 T# alone");
        require(ignoredFacts.atomics != 0u && ignoredFacts.dataSelects != 0u, name + " does not select vdata by its image state");
        require(!runtime || ignored.Identity() == bound.Identity(), name + " got another identity from a TYPE 0 T# although its state carries the ignored flag");
    }
}

void verifyWrittenFormattedBufferSwitches() {
    constexpr std::string_view Formatted = "APS5_RUNTIME_FORMATTED_BUFFER_FORMAT";
    constexpr std::string_view Written = "APS5_RUNTIME_WRITTEN_FORMATTED_BUFFER_FORMAT";
    const auto environment = [&](const char* written, const char* graphics) {
        return [&, written, graphics](const char* name) -> const char* {
            const std::string_view text(name);
            if (text == Formatted) return "1";
            if (text == Written) return written;
            return text == PipelineSpecialization::RuntimeGraphicsFieldsSwitch ? graphics : nullptr;
        };
    };
    const std::set<std::vector<std::byte>> keys{ShaderDiskCache::SwitchKey(environment(nullptr, nullptr)), ShaderDiskCache::SwitchKey(environment("1", nullptr)), ShaderDiskCache::SwitchKey(environment(nullptr, "1")), ShaderDiskCache::SwitchKey(environment("1", "1"))};
    require(keys.size() == 4u, "the written formatted buffer switch and the run-time graphics field switch do not key the shader cache apart");
    const bool compute = std::getenv(Formatted.data()) != nullptr && std::getenv(Written.data()) != nullptr && std::getenv("APS5_NO_RUNTIME_BUFFER_WORDS") == nullptr && std::getenv("APS5_NO_RUNTIME_BUFFER_FORMAT") == nullptr;
    require(PipelineSpecialization::RuntimeBufferFormat(true, true, true, false) == compute, "the written formatted buffer switches do not decide the run-time format of a written compute buffer");
    require(!PipelineSpecialization::RuntimeBufferFormat(false, true, true, false), "a written formatted buffer of a graphics stage reads its format at run time");
    const std::vector<std::uint32_t> program{0x7e000280u, 0xe0002000u, 0x80000100u, 0xbf8c0000u, 0xe0102000u, 0x80000100u, 0xbf810000u};
    const auto words = [](std::uint32_t format) { return std::array<std::uint32_t, 4>{0x10000000u, 4u << 16u, 0x40u, 0xfacu | (format << 12u) | (1u << 28u)}; };
    const auto dispatch = [&](std::uint32_t format) {
        ComputeRequest request(false);
        const auto userData = words(format);
        request.code = program;
        request.request.shader.code = request.code;
        request.request.context.userData = userData;
        return Recompile(request.request);
    };
    const auto first = dispatch(20u);
    const auto second = dispatch(22u);
    require(!first.spirv.empty() && (first.Identity() == second.Identity()) == compute, compute ? "with the written formatted buffer switches, another format gave a compute program that stores to the buffer another identity" : "without the written formatted buffer switches, a compute program that stores to a formatted buffer kept its identity across formats");
    GraphicsFieldsRequest pixel(ShaderStage::Fragment, program);
    require(pixel.Compile(words(20u)).Identity() != pixel.Compile(words(22u)).Identity(), "a pixel program that stores to a formatted buffer kept its identity across formats");
}

void verifyRuntimeGraphicsFields() {
    const bool runtime = PipelineSpecialization::RuntimeGraphicsFields(false);
    require(!PipelineSpecialization::RuntimeGraphicsFields(true), "APS5_RUNTIME_GRAPHICS_FIELDS turned run-time fields on for a compute stage");
    const auto& switches = ShaderDiskCache::Generated::RecompilerSwitches;
    require(std::ranges::find(switches, std::string_view(PipelineSpecialization::RuntimeGraphicsFieldsSwitch)) != switches.end(), "APS5_RUNTIME_GRAPHICS_FIELDS is not one of the recompiler switches in the shader cache key");
    const auto environment = [](const char* graphics, const char* compute) {
        return [graphics, compute](const char* name) -> const char* {
            if (std::string_view(name) == PipelineSpecialization::RuntimeGraphicsFieldsSwitch) return graphics;
            return std::string_view(name) == PipelineSpecialization::RuntimeDescriptorFieldsSwitch ? compute : nullptr;
        };
    };
    const auto graphicsKey = ShaderDiskCache::SwitchKey(environment("1", nullptr));
    require(!graphicsKey.empty() && ShaderDiskCache::SwitchKey(environment("yes", nullptr)) == graphicsKey, "two enabling values of APS5_RUNTIME_GRAPHICS_FIELDS gave different shader cache keys");
    require(ShaderDiskCache::SwitchKey(environment("0", nullptr)).empty() && ShaderDiskCache::SwitchKey(environment("", nullptr)).empty(), "APS5_RUNTIME_GRAPHICS_FIELDS set to 0 or to nothing entered the shader cache key");
    const auto computeKey = ShaderDiskCache::SwitchKey(environment(nullptr, "1"));
    const auto bothKey = ShaderDiskCache::SwitchKey(environment("1", "1"));
    require(computeKey != graphicsKey && bothKey != graphicsKey && bothKey != computeKey, "the run-time graphics and compute field switches do not key the shader cache apart");
    const auto journal = ShaderDiskCache::PipelineJournalName();
    const bool keyedJournal = runtime || PipelineSpecialization::RuntimeDescriptorFields(true);
    require(keyedJournal ? journal.starts_with("pipelines-") && journal != "pipelines.journal" : journal == "pipelines.journal", "the pipeline journal name is " + journal + ", which does not follow the run-time field switches");
    GraphicsFieldsRequest pixel(ShaderStage::Fragment, {0x7e0402f0u, 0x7e0602f0u, 0xf09c0f08u, 0x00610802u, 0xbf8c3f70u, 0xf800180fu, 0x0b0a0908u, 0xbf810000u});
    const std::array<std::pair<std::uint32_t, bool>, 4> textures{{{0xfacu, true}, {0x977u, true}, {0x204u, true}, {0u, false}}};
    std::vector<RecompileResult> sampled;
    for (const auto& [dstSel, bound] : textures) sampled.push_back(pixel.Compile(PixelSampleWords(dstSel, bound)));
    for (const auto& result : sampled) require(!result.spirv.empty(), "a sampling pixel program did not compile");
    if (runtime) {
        for (std::size_t index = 1; index < sampled.size(); ++index) require(sampled[index].Identity() == sampled[0].Identity(), "with run-time graphics fields, T# state " + std::to_string(index) + " (another DST_SEL, constant components or a null T#) gave the pixel stage another identity");
    } else {
        require(sampled[2].Identity() != sampled[0].Identity() && sampled[3].Identity() != sampled[2].Identity(), "without run-time graphics fields, a T# with constant components kept the identity of a T# without them or of a null T#");
    }

    GraphicsFieldsRequest vertex(ShaderStage::Vertex, {0xe00c2000u, 0x80000105u, 0xe0002000u, 0x80010605u, 0xbf8c3f70u, 0x06020d01u, 0xf80008cfu, 0x04030201u, 0xbf810000u});
    const std::array<std::tuple<std::uint32_t, std::uint32_t, bool>, 4> fetches{{{16u, 77u, false}, {16u, 77u, true}, {32u, 77u, false}, {12u, 74u, true}}};
    std::vector<RecompileResult> fetched;
    for (const auto& [stride, format, offset] : fetches) fetched.push_back(vertex.Compile(VertexFetchWords(stride, format, offset)));
    for (const auto& result : fetched) require(!result.spirv.empty(), "a vertex fetch program did not compile");
    for (std::size_t index = 1; index < fetched.size() && PipelineSpecialization::RuntimeGraphicsFormats(false) == runtime; ++index) {
        const bool same = fetched[index].Identity() == fetched[0].Identity();
        require(same == runtime, (runtime ? "with run-time graphics fields, V# state " : "without run-time graphics fields, V# state ") + std::to_string(index) + " (a bound offset, another stride or another format) " + (runtime ? "gave the vertex stage another identity" : "kept the vertex stage's identity"));
    }

    require(ShaderDiskCache::SwitchKey(environment("stride", nullptr)) != graphicsKey && !ShaderDiskCache::SwitchKey(environment("stride", nullptr)).empty(), "APS5_RUNTIME_GRAPHICS_FIELDS=stride did not key the shader cache apart from =1");
    const auto normalized = [](const char* value) { const char* result = PipelineSpecialization::RuntimeGraphicsFieldsValue(value); return result == nullptr ? std::string("off") : std::string(result); };
    require(normalized("stride") == "stride" && normalized("all") == "1" && normalized("1") == "1" && normalized("0") == "off" && normalized(nullptr) == "off", "APS5_RUNTIME_GRAPHICS_FIELDS values do not normalize to stride, 1 and off");
    const bool formats = PipelineSpecialization::RuntimeGraphicsFormats(false);
    const char* configured = PipelineSpecialization::RuntimeGraphicsFieldsValue(std::getenv(PipelineSpecialization::RuntimeGraphicsFieldsSwitch));
    require(formats == (configured != nullptr && std::string_view(configured) == "1"), "APS5_RUNTIME_GRAPHICS_FIELDS=stride left run-time formats on, or =1 turned them off");
    if (runtime && !formats) {
        require(fetched[3].Identity() != fetched[1].Identity() && fetched[2].Identity() == fetched[0].Identity(), "with run-time graphics strides only, a V# with another format kept the vertex identity, or one with another stride changed it");
    }

    GraphicsFieldsRequest twoImages(ShaderStage::Fragment, {0x7e0402f0u, 0x7e0602f0u, 0xf09c0f08u, 0x00610802u, 0x7e080280u, 0x7e0a0280u, 0xf0001f08u, 0x00040c04u, 0xbf8c3f70u, 0x0610110cu, 0xf800180fu, 0x0b0a0908u, 0xbf810000u});
    twoImages.userData.assign(24u, 0u);
    auto twoImageWords = PixelSampleWords(0xfacu, true);
    twoImageWords.resize(24u, 0u);
    const auto loaded = TextureWords(0xfacu);
    std::copy(loaded.begin(), loaded.end(), twoImageWords.begin() + 16);
    const auto bothImages = twoImages.Compile(twoImageWords);
    twoImages.request.graphics = GraphicsCompileContext{0u, {}, std::nullopt, std::nullopt, {}};
    twoImages.request.graphics->specializedImageSelectors = true;
    const auto noState = twoImages.Compile(twoImageWords);
    require(bothImages.pushConstants.size() == noState.pushConstants.size() + (runtime ? sizeof(std::uint32_t) : 0u), "a pixel stage that samples its first image and loads its second kept " + std::to_string((bothImages.pushConstants.size() - noState.pushConstants.size()) / sizeof(std::uint32_t)) + " dwords of sampled image state, expected " + (runtime ? "1" : "0"));

    const std::vector<std::uint32_t> pairCode{0xe00c2000u, 0x80000105u, 0xe00c2000u, 0x80010605u, 0xbf8c3f70u, 0x06020d01u, 0xf80008cfu, 0x04030201u, 0xbf810000u};
    GraphicsFieldsRequest pair(ShaderStage::Vertex, pairCode);
    auto pairWords = VertexFetchWords(16u, 77u, false);
    std::copy_n(VertexFetchWords(16u, 77u, false).begin(), 4, pairWords.begin() + 4);
    const auto perBuffer = pair.Compile(pairWords).spirv.Words().size();
    pair.capabilities.push_back(static_cast<std::uint32_t>(spv::CapabilityStorageBufferArrayDynamicIndexing));
    pair.request.target.supportedCapabilities = pair.capabilities;
    const auto sharedFetch = pair.Compile(pairWords).spirv.Words().size();
    require(runtime && formats ? sharedFetch + 2000u < perBuffer : sharedFetch == perBuffer, "a vertex stage with two run-time formatted xyzw fetches has " + std::to_string(sharedFetch) + " SPIR-V words with dynamic storage buffer indexing and " + std::to_string(perBuffer) + " without, which " + (runtime && formats ? "does not share one fetch function" : "changed a module that keeps no run-time format"));
}

void verifyStaticReadBound() {
    const auto bounds = [](std::uint32_t offsetWord) {
        ComputeRequest request(false);
        request.code = {0xf4200202u, offsetWord, 0xbf8cc07fu, 0x7e000208u, 0xe0700000u, 0x80000000u, 0xbf810000u};
        const std::array<std::uint32_t, 10> userData{0x10000000u, 0u, 0x40u, 0x00027facu, 0x20000000u, 0u, 0x100000u, 0x00027facu, 0u, 8u};
        request.request.shader.code = request.code;
        request.request.context.userData = userData;
        const auto result = Recompile(request.request);
        const auto found = std::ranges::find_if(result.bindings, [](const DescriptorBinding& binding) { return binding.role == DescriptorRole::GuestBuffers; });
        require(found != result.bindings.end() && found->bufferWritten.size() == 2u && found->bufferReadBound.size() == 2u, "the scalar read program did not bind its two buffers");
        const auto read = found->bufferWritten[0] ? 1u : 0u;
        require(!found->bufferWritten[read] && found->bufferWritten[1u - read] && found->bufferReadBound[1u - read] == 0u, "the stored buffer of the scalar read program has a read bound");
        return found->bufferReadBound[read];
    };
    require(bounds(0xfa000040u) == 0x44u, "a buffer read by one scalar load at offset 0x40 is not bounded at 0x44");
    require(bounds(0x12000040u) == 0u, "a buffer read by a scalar load at a register offset is bounded");
}

void verifyBindingPlanSelection() {
    ShaderInfo info{};
    info.buffers.resize(2);
    info.buffers[0].atomic = true;
    info.buffers[0].staticReadExtent = 16u;
    info.buffers[1].read = true;
    info.buffers[1].staticReadExtent = 68u;
    CompiledBindingLayout compiled{};
    compiled.layout.descriptors = {{DescriptorBindingKind::Buffers, {0, 1}}, {DescriptorBindingKind::FlattenedSrt, {}}, {DescriptorBindingKind::ShaderData, {}}, {DescriptorBindingKind::Gds, {}}};
    compiled.layout.userDataRegisters = {0};
    compiled.layout.memoryOffsetDword = 1;
    ResourceSnapshot snapshot{};
    snapshot.buffers.resize(2);
    for (auto& buffer : snapshot.buffers) {
        buffer.dwordCount = 4u;
        buffer.dwords = {0x10000000u, 0u, 64u, 0x31016facu};
    }
    snapshot.userData = {17u};
    snapshot.flattenedSrt = {23u};
    const DescriptorBindingBuilder builder;
    const auto plan = builder.Prepare(compiled.layout, info, IrShaderStage::Compute, snapshot);
    BindingAllocationResult full;
    builder.Populate(full, compiled, plan, 0u, snapshot, {});
    require(full.bindings.size() == 4u, "binding plan lost a descriptor before module selection");
    require(full.bindings[0].bufferAtomic == std::vector<bool>{true, false} && full.bindings[0].bufferWritten == std::vector<bool>{true, false} && full.bindings[0].bufferRead == std::vector<bool>{false, true}, "binding plan lost buffer access metadata");
    require(full.bindings[0].bufferReadBound == std::vector<std::uint32_t>{0u, 68u}, "binding plan did not bound a read-only buffer by its static reads, or bounded an atomic one");
    {
        auto dynamic = info;
        dynamic.buffers[1].dynamicAccess = true;
        BindingAllocationResult unbounded;
        builder.Populate(unbounded, compiled, builder.Prepare(compiled.layout, dynamic, IrShaderStage::Compute, snapshot), 0u, snapshot, {});
        require(unbounded.bindings[0].bufferReadBound == std::vector<std::uint32_t>{0u, 0u}, "binding plan bounded a buffer that has a read at a run-time offset");
        auto written = info;
        written.buffers[1].written = true;
        BindingAllocationResult stored;
        builder.Populate(stored, compiled, builder.Prepare(compiled.layout, written, IrShaderStage::Compute, snapshot), 0u, snapshot, {});
        require(stored.bindings[0].bufferReadBound == std::vector<std::uint32_t>{0u, 0u}, "binding plan bounded a buffer the shader stores to");
    }
    const std::array liveBindings{full.bindings[0].binding, full.bindings[0].binding, full.bindings[3].binding};
    const auto selected = builder.Select(plan, liveBindings);
    snapshot.userData.clear();
    snapshot.flattenedSrt.clear();
    snapshot.buffers[0].dwords[0] += 0x10000u;
    snapshot.buffers[1].dwords[2] = 128u;
    BindingAllocationResult populated;
    builder.Populate(populated, compiled, selected, 0u, snapshot, {});
    require(populated.bindings.size() == 2u && populated.pushConstants.empty(), "module selection retained an unused descriptor");
    auto expected = full.bindings[0];
    expected.guestDescriptor[0] += 0x10000u;
    expected.guestDescriptor[6] = 128u;
    require(sameBinding(expected, populated.bindings[0]) && sameBinding(full.bindings[3], populated.bindings[1]), "selected plan changed binding order or reused stale buffer data");
    bool rejected = false;
    try { static_cast<void>(builder.Select(plan, std::array{UINT32_MAX})); }
    catch (const std::runtime_error&) { rejected = true; }
    require(rejected, "module selection accepted an unknown binding");
    snapshot.buffers[0].dwordCount = 3u;
    rejected = false;
    try { builder.Populate(populated, compiled, selected, 0u, snapshot, {}); }
    catch (const std::runtime_error&) { rejected = true; }
    require(rejected, "selected plan accepted an invalid live buffer descriptor");
    snapshot.buffers[0].dwordCount = 4u;
    const auto rejectsAlignment = [&](const char* diagnostic) {
        try { static_cast<void>(builder.Prepare(compiled.layout, info, IrShaderStage::Compute, snapshot)); }
        catch (const std::runtime_error& error) {
            require(std::string_view(error.what()).find(diagnostic) != std::string_view::npos, "alignment check returned an unrelated failure");
            return;
        }
        throw std::runtime_error("binding plan accepted an unsupported buffer alignment");
    };
    snapshot.buffers[0].dwords[0] |= 2u;
    const auto atomicPlan = builder.Prepare(compiled.layout, info, IrShaderStage::Compute, snapshot);
    if (PipelineSpecialization::RuntimeBufferAlignment(true, false)) require(std::ranges::none_of(atomicPlan.specialization, [](const PipelineSpecializationConstant& constant) { return constant.id == PipelineSpecialization::BufferBase + 2u || constant.id == PipelineSpecialization::BufferBase + 3u; }), "a buffer atomic V# whose misalignment is read at run time still has it as a constant");
    else require(std::ranges::any_of(atomicPlan.specialization, [](const PipelineSpecializationConstant& constant) { return constant.id == PipelineSpecialization::BufferBase + 3u && constant.value == 2u; }), "a buffer atomic V# off a DWORD boundary did not record its misalignment");
    snapshot.buffers[0].dwords[0] &= ~3u;
    info.buffers[1].typedAlignment = 2u;
    snapshot.buffers[1].dwords[0] |= 2u;
    static_cast<void>(builder.Prepare(compiled.layout, info, IrShaderStage::Compute, snapshot));
    snapshot.buffers[1].dwords[0] |= 1u;
    rejectsAlignment("base is not aligned to its element");
    info.buffers[1].typedAlignment = 1u;
    info.buffers[1].descriptorFormatted = true;
    snapshot.buffers[1].dwords[3] = 0x3100bfacu;
    rejectsAlignment("base is not aligned to its element");
    snapshot.buffers[1].dwords[0] &= ~1u;
    static_cast<void>(builder.Prepare(compiled.layout, info, IrShaderStage::Compute, snapshot));
    snapshot.buffers[1].dwords[3] = 0x31014facu;
    rejectsAlignment("base is not aligned to its element");
    info.buffers[1].ignoresPrevious = true;
    snapshot.buffers[1].dwords[3] = 0x80014facu;
    bool ldsRejected = false;
    try { static_cast<void>(builder.Prepare(compiled.layout, info, IrShaderStage::Compute, snapshot)); }
    catch (const std::runtime_error& error) {
        require(std::string_view(error.what()).find("buffer descriptor uses an unsupported type") != std::string_view::npos, "an LDS-target load through a discarded V# failed for another reason");
        ldsRejected = true;
    }
    require(ldsRejected, "an LDS-target load accepted a type-2 buffer descriptor");
    snapshot.buffers[1].dwords[0] &= ~3u;
    snapshot.buffers[1].dwords[3] = 0xf1014facu;
    static_cast<void>(builder.Prepare(compiled.layout, info, IrShaderStage::Compute, snapshot));
    info.buffers[1].ignoresPrevious = false;
    snapshot.buffers[1].dwords[3] = 0x31014facu;
}

void verifyVertexTypeSpecialization() {
    CompiledShaderArtifact artifact;
    artifact.vertexInputs = {{0, 4, 0, 1}, {1, 4, 0, 1}};
    artifact.spirv = std::vector<std::uint32_t>{
        spv::MagicNumber, 0x00010000u, 0, 28, 0,
        (2u << 16u) | spv::OpCapability, spv::CapabilityShader,
        (3u << 16u) | spv::OpMemoryModel, spv::AddressingModelLogical, spv::MemoryModelGLSL450,
        (7u << 16u) | spv::OpEntryPoint, spv::ExecutionModelVertex, 20, 0x6e69616du, 0, 10, 11,
        (4u << 16u) | spv::OpDecorate, 10, spv::DecorationLocation, 0,
        (4u << 16u) | spv::OpDecorate, 11, spv::DecorationLocation, 1,
        (2u << 16u) | spv::OpTypeVoid, 1,
        (3u << 16u) | spv::OpTypeFloat, 2, 32,
        (4u << 16u) | spv::OpTypeInt, 3, 32, 0,
        (4u << 16u) | spv::OpTypeVector, 4, 2, 4,
        (4u << 16u) | spv::OpTypePointer, 5, spv::StorageClassInput, 4,
        (4u << 16u) | spv::OpTypePointer, 6, spv::StorageClassInput, 2,
        (3u << 16u) | spv::OpTypeFunction, 7, 1,
        (4u << 16u) | spv::OpConstant, 3, 8, 0,
        (4u << 16u) | spv::OpVariable, 5, 10, spv::StorageClassInput,
        (4u << 16u) | spv::OpVariable, 5, 11, spv::StorageClassInput,
        (5u << 16u) | spv::OpFunction, 1, 20, spv::FunctionControlMaskNone, 7,
        (2u << 16u) | spv::OpLabel, 21,
        (5u << 16u) | spv::OpAccessChain, 6, 22, 10, 8,
        (4u << 16u) | spv::OpLoad, 2, 23, 22,
        (4u << 16u) | spv::OpBitcast, 3, 24, 23,
        (5u << 16u) | spv::OpAccessChain, 6, 25, 11, 8,
        (4u << 16u) | spv::OpLoad, 2, 26, 25,
        (4u << 16u) | spv::OpBitcast, 3, 27, 26,
        (1u << 16u) | spv::OpReturn,
        (1u << 16u) | spv::OpFunctionEnd
    };
    PrepareVertexInputSpecialization(artifact);
    const auto original = artifact.spirv.Words();
    for (std::uint32_t first = 0; first < 3u; ++first) {
        for (std::uint32_t second = 0; second < 3u; ++second) {
            const std::array classes{first, second};
            const auto specialized = SpecializeVertexInputTypes(artifact, classes);
            const auto& words = specialized.Words();
            std::map<std::uint32_t, std::uint32_t> scalarKinds;
            std::uint32_t checked = 0;
            for (std::size_t cursor = 5; cursor < words.size(); cursor += words[cursor] >> 16u) {
                const auto op = static_cast<spv::Op>(words[cursor] & 0xffffu);
                if (op == spv::OpTypeFloat) scalarKinds.emplace(words[cursor + 1u], 0u);
                if (op == spv::OpTypeInt) scalarKinds.emplace(words[cursor + 1u], words[cursor + 3u] != 0u ? 1u : 2u);
                if (op == spv::OpLoad) {
                    const auto attribute = words[cursor + 2u] == 23u ? 0u : 1u;
                    require(scalarKinds.at(words[cursor + 1u]) == classes[attribute], "vertex input loaded the wrong numeric type");
                    ++checked;
                }
                if (op == spv::OpBitcast || op == spv::OpCopyObject) {
                    const auto attribute = words[cursor + 2u] == 24u ? 0u : 1u;
                    require(op == (classes[attribute] == 2u ? spv::OpCopyObject : spv::OpBitcast), "vertex input did not preserve raw component bits");
                    ++checked;
                }
            }
            require(checked == 4u, "vertex specialization lost attribute loads");
            require(std::ranges::equal(artifact.spirv.Words(), original), "vertex specialization mutated the shared template");
        }
    }
    auto invalid = artifact;
    invalid.vertexInputPatches.front().word = static_cast<std::uint32_t>(original.size());
    bool rejected = false;
    try { static_cast<void>(SpecializeVertexInputTypes(invalid, std::array{0u, 0u})); }
    catch (const std::runtime_error&) { rejected = true; }
    require(rejected, "out-of-range vertex type patch was accepted");
}

void verifyBuiltinSpecialization() {
    std::vector<std::uint32_t> words{spv::MagicNumber, 0x00010300u, 0u, 40u, 0u};
    const auto emit = [&](spv::Op op, std::initializer_list<std::uint32_t> operands) {
        words.push_back((static_cast<std::uint32_t>(operands.size() + 1u) << 16u) | op);
        words.insert(words.end(), operands);
    };
    emit(spv::OpCapability, {spv::CapabilityShader});
    emit(spv::OpMemoryModel, {spv::AddressingModelLogical, spv::MemoryModelGLSL450});
    emit(spv::OpEntryPoint, {spv::ExecutionModelGLCompute, 10u, 0x6e69616du, 0u});
    emit(spv::OpExecutionMode, {10u, spv::ExecutionModeLocalSize, 1u, 1u, 1u});
    emit(spv::OpTypeVoid, {1u});
    emit(spv::OpTypeBool, {2u});
    emit(spv::OpTypeInt, {3u, 32u, 0u});
    emit(spv::OpTypeVector, {4u, 3u, 4u});
    emit(spv::OpTypeFunction, {5u, 1u});
    emit(spv::OpConstant, {3u, 6u, 0u});
    emit(spv::OpConstant, {3u, 7u, 1u});
    emit(spv::OpConstant, {3u, 8u, 2u});
    emit(spv::OpConstant, {3u, 9u, 3u});
    emit(spv::OpConstantComposite, {4u, 30u, 6u, 7u, 8u, 9u});
    emit(spv::OpTypePointer, {32u, spv::StorageClassPrivate, 4u});
    emit(spv::OpVariable, {32u, 31u, spv::StorageClassPrivate});
    emit(spv::OpTypePointer, {33u, spv::StorageClassPrivate, 3u});
    emit(spv::OpVariable, {33u, 34u, spv::StorageClassPrivate});
    emit(spv::OpFunction, {1u, 10u, spv::FunctionControlMaskNone, 5u});
    emit(spv::OpLabel, {11u});
    emit(spv::OpBitFieldUExtract, {3u, 12u, 9u, 7u, 7u});
    emit(spv::OpSelectionMerge, {16u, spv::SelectionControlMaskNone});
    emit(spv::OpSwitch, {12u, 15u, 1u, 14u});
    emit(spv::OpLabel, {14u});
    emit(spv::OpBranch, {16u});
    emit(spv::OpLabel, {15u});
    emit(spv::OpIAdd, {3u, 17u, 8u, 9u});
    emit(spv::OpBranch, {16u});
    emit(spv::OpLabel, {16u});
    emit(spv::OpPhi, {3u, 18u, 7u, 14u, 17u, 15u});
    emit(spv::OpStore, {34u, 18u});
    emit(spv::OpIEqual, {2u, 19u, 18u, 7u});
    emit(spv::OpSelectionMerge, {22u, spv::SelectionControlMaskNone});
    emit(spv::OpBranchConditional, {19u, 20u, 21u});
    emit(spv::OpLabel, {20u});
    emit(spv::OpVectorExtractDynamic, {3u, 23u, 30u, 6u});
    emit(spv::OpVectorExtractDynamic, {3u, 24u, 30u, 7u});
    emit(spv::OpVectorExtractDynamic, {3u, 25u, 30u, 8u});
    emit(spv::OpVectorExtractDynamic, {3u, 26u, 30u, 9u});
    emit(spv::OpCompositeConstruct, {4u, 27u, 23u, 24u, 25u, 26u});
    emit(spv::OpStore, {31u, 27u});
    emit(spv::OpBranch, {22u});
    emit(spv::OpLabel, {21u});
    emit(spv::OpUnreachable, {});
    emit(spv::OpLabel, {22u});
    emit(spv::OpReturn, {});
    emit(spv::OpFunctionEnd, {});
    const auto specialized = SpecializeSpirv(words);
    bool identity = false;
    std::uint32_t phiValue = 0u;
    for (std::size_t cursor = 5; cursor < specialized.size();) {
        const auto count = specialized[cursor] >> 16u;
        require(count != 0u && count <= specialized.size() - cursor, "builtin specialization produced a truncated instruction");
        const auto op = static_cast<spv::Op>(specialized[cursor] & 0xffffu);
        require(op != spv::OpSwitch && op != spv::OpBranchConditional && op != spv::OpPhi && op != spv::OpVectorExtractDynamic, "builtin specialization retained constant control flow or dynamic exports");
        if (op == spv::OpStore && specialized[cursor + 1u] == 31u) identity = specialized[cursor + 2u] == 30u;
        if (op == spv::OpStore && specialized[cursor + 1u] == 34u) phiValue = specialized[cursor + 2u];
        cursor += count;
    }
    bool correctPhi = false;
    for (std::size_t cursor = 5; cursor < specialized.size(); cursor += specialized[cursor] >> 16u) {
        if ((specialized[cursor] & 0xffffu) == spv::OpConstant && specialized[cursor + 2u] == phiValue) correctPhi = specialized[cursor + 3u] == 1u;
    }
    require(identity && correctPhi, "builtin specialization selected the wrong export or phi value");
    require(SpecializeSpirv(specialized) == specialized, "builtin specialization is not stable");
}

void verifySpecializationLiveness() {
    std::vector<std::uint32_t> words{spv::MagicNumber, 0x00010300u, 0u, 64u, 0u};
    const auto emit = [&](spv::Op op, std::initializer_list<std::uint32_t> operands) {
        words.push_back((static_cast<std::uint32_t>(operands.size() + 1u) << 16u) | op);
        words.insert(words.end(), operands);
    };
    emit(spv::OpCapability, {spv::CapabilityShader});
    emit(spv::OpMemoryModel, {spv::AddressingModelLogical, spv::MemoryModelGLSL450});
    emit(spv::OpEntryPoint, {spv::ExecutionModelGLCompute, 10u, 0x6e69616du, 0u});
    emit(spv::OpExecutionMode, {10u, spv::ExecutionModeLocalSize, 1u, 1u, 1u});
    emit(spv::OpDecorate, {27u, spv::DecorationRelaxedPrecision});
    emit(spv::OpTypeVoid, {1u});
    emit(spv::OpTypeInt, {3u, 32u, 0u});
    emit(spv::OpTypePointer, {4u, spv::StorageClassPrivate, 3u});
    emit(spv::OpTypeFunction, {5u, 1u});
    emit(spv::OpConstant, {3u, 6u, 0u});
    emit(spv::OpConstant, {3u, 7u, 1u});
    emit(spv::OpTypeStruct, {24u, 3u, 3u, 3u, 3u, 3u, 3u, 3u, 3u, 3u, 3u, 3u, 3u, 3u, 3u, 3u, 3u});
    emit(spv::OpConstantComposite, {24u, 25u, 7u, 7u, 7u, 7u, 7u, 7u, 7u, 7u, 7u, 7u, 7u, 7u, 7u, 7u, 7u, 7u});
    emit(spv::OpVariable, {4u, 8u, spv::StorageClassPrivate, 6u});
    emit(spv::OpFunction, {1u, 10u, spv::FunctionControlMaskNone, 5u});
    emit(spv::OpLabel, {11u});
    emit(spv::OpLoad, {3u, 12u, 8u});
    emit(spv::OpIMul, {3u, 13u, 12u, 7u});
    emit(spv::OpIAdd, {3u, 14u, 13u, 12u});
    emit(spv::OpCopyObject, {3u, 15u, 12u});
    emit(spv::OpCopyObject, {3u, 16u, 15u});
    emit(spv::OpIAdd, {3u, 17u, 16u, 7u});
    emit(spv::OpStore, {8u, 17u});
    emit(spv::OpLoad, {3u, 18u, 8u, spv::MemoryAccessVolatileMask});
    emit(spv::OpFunctionCall, {1u, 20u, 30u});
    emit(spv::OpCompositeExtract, {3u, 26u, 25u, 15u});
    emit(spv::OpStore, {8u, 26u});
    emit(spv::OpCopyObject, {3u, 27u, 12u});
    emit(spv::OpStore, {8u, 27u});
    emit(spv::OpLoad, {3u, 28u, 8u});
    emit(spv::OpReturn, {});
    emit(spv::OpFunctionEnd, {});
    emit(spv::OpFunction, {1u, 30u, spv::FunctionControlMaskNone, 5u});
    emit(spv::OpLabel, {31u});
    emit(spv::OpReturn, {});
    emit(spv::OpFunctionEnd, {});
    const auto specialized = SpecializeSpirv(words);
    std::map<std::uint32_t, std::vector<std::uint32_t>> results;
    std::size_t stores = 0;
    for (std::size_t cursor = 5; cursor < specialized.size();) {
        const auto count = specialized[cursor] >> 16u;
        const auto op = static_cast<spv::Op>(specialized[cursor] & 0xffffu);
        require(count != 0u && count <= specialized.size() - cursor, "dead computation removal truncated an instruction");
        if (op == spv::OpLoad || op == spv::OpCopyObject || op == spv::OpIAdd || op == spv::OpIMul || op == spv::OpCompositeExtract || op == spv::OpFunctionCall) results.emplace(specialized[cursor + 2u], std::vector<std::uint32_t>(specialized.begin() + cursor, specialized.begin() + cursor + count));
        if (op == spv::OpStore) ++stores;
        cursor += count;
    }
    for (const auto id : {13u, 14u, 15u, 16u, 28u}) require(!results.contains(id), "specialization retained a dead computation or copy chain");
    require(results.at(17u).at(3) == 12u, "copy propagation lost the live source");
    require(results.at(26u).at(4) == 15u, "copy propagation rewrote a literal as an ID");
    require(results.contains(18u) && results.contains(20u) && results.contains(27u) && stores == 3u, "specialization removed an effect or decorated copy");
    require(SpecializeSpirv(specialized) == specialized, "dead computation removal is not stable");
}

constexpr std::uint64_t PlanSrtAddress = 0x7f0000010000ull;
constexpr std::uint64_t PlanTableAddress = 0x7f0000020000ull;
constexpr std::uint64_t PlanMaterialAddress = 0x7f0000030000ull;
constexpr std::uint64_t PlanPayloadAddress = 0x7f0000040000ull;
constexpr std::uint64_t PlanPointerAddress = 0x7f0000048000ull;
constexpr std::uint64_t PlanOutputAddress = 0x7f0000050000ull;
constexpr std::uint64_t PlanTextureAddress = 0x7f0000060000ull;
constexpr std::uint64_t PlanUnmappedAddress = 0x7f00000f0000ull;

struct PlanFixture {
    std::string name;
    ShaderStage stage = ShaderStage::Compute;
    std::uint64_t codeAddress = 0;
    std::uint32_t waveSize = 64;
    bool groupId = false;
    std::vector<std::uint32_t> code;
    std::vector<std::uint32_t> userData;
    std::vector<std::pair<std::uint64_t, std::vector<std::uint32_t>>> regions;
    std::optional<ShaderPixelStageInfo> pixel;
    std::vector<MemoryRegion> memory;

    RecompileRequest Request(bool useCache) {
        static constexpr std::array<std::uint32_t, 7> capabilities{spv::CapabilityShader, spv::CapabilityImageGatherExtended, spv::CapabilitySampledImageArrayDynamicIndexing, spv::CapabilityInt64, spv::CapabilityPhysicalStorageBufferAddresses, spv::CapabilityStorageBuffer8BitAccess, spv::CapabilityClipDistance};
        static constexpr std::array<std::string_view, 2> extensions{"SPV_KHR_physical_storage_buffer", "SPV_KHR_8bit_storage"};
        memory.clear();
        for (const auto& [address, words] : regions) memory.push_back({address, std::as_bytes(std::span(words))});
        RecompileRequest request{};
        request.shader = {stage, codeAddress, code, 0, {}};
        request.context.waveSize = waveSize;
        request.context.userDataBaseRegister = 0;
        request.context.userData = userData;
        if (stage == ShaderStage::Compute) request.context.compute = ShaderComputeStageInfo{{waveSize, 1u, 1u}, 0u, {groupId, false, false}, false, 1u};
        request.context.pixel = pixel;
        request.context.memory = memory;
        request.target.vulkanVersion = 0x00401000u;
        request.target.spirvVersion = 0x00010300u;
        request.target.subgroupSize = 32;
        request.target.supportedCapabilities = capabilities;
        request.target.supportedExtensions = extensions;
        request.target.bdaAbiVersion = ShaderRecompiler::BdaAbi::Version;
        request.layout.pushConstantSizeBytes = 128;
        request.useCache = useCache;
        return request;
    }
};

std::vector<std::uint32_t> imageWords(std::uint64_t base) {
    return {static_cast<std::uint32_t>(base >> 8u), static_cast<std::uint32_t>((base >> 40u) & 0xffu) | (56u << 20u) | (3u << 30u), 3u << 14u, 0xfacu | (9u << 28u), 0u, 0u, 0u, 0u};
}

std::vector<std::uint32_t> bufferWords(std::uint64_t base, std::uint32_t stride, std::uint32_t records, std::uint32_t format = 0xfacu) {
    return {static_cast<std::uint32_t>(base), static_cast<std::uint32_t>((base >> 32u) & 0xffffu) | (stride << 16u), records, format};
}

void place(std::vector<std::uint32_t>& words, std::size_t offset, const std::vector<std::uint32_t>& values) {
    std::copy(values.begin(), values.end(), words.begin() + static_cast<std::ptrdiff_t>(offset));
}

std::vector<PlanFixture> planFixtures() {
    std::vector<PlanFixture> fixtures;
    const std::vector<std::uint32_t> srtPointer{static_cast<std::uint32_t>(PlanSrtAddress), static_cast<std::uint32_t>(PlanSrtAddress >> 32u)};
    const auto add = [&](std::string name, std::uint32_t waveSize, std::vector<std::uint32_t> code, std::vector<std::uint32_t> userData, std::vector<std::pair<std::uint64_t, std::vector<std::uint32_t>>> regions) {
        PlanFixture fixture;
        fixture.name = std::move(name);
        fixture.codeAddress = 0x100000u + static_cast<std::uint64_t>(fixtures.size()) * 0x1000u;
        fixture.waveSize = waveSize;
        fixture.code = std::move(code);
        fixture.userData = std::move(userData);
        fixture.regions = std::move(regions);
        fixtures.push_back(std::move(fixture));
    };
    add("user data buffer", 64, {0xe0700000u, 0x80000000u, 0xbf810000u}, bufferWords(PlanOutputAddress, 0u, 0x40u, 0x00027facu), {});

    std::vector<std::uint32_t> guarded(32, 0u);
    place(guarded, 0, imageWords(PlanTextureAddress));
    place(guarded, 16, bufferWords(PlanOutputAddress, 0u, 16u));
    guarded[20] = 1u;
    add("guarded image", 32, {0xf4000400u, 0xfa000050u, 0xf4080500u, 0xfa000020u, 0xf4080600u, 0xfa000040u, 0xbf8cc07fu, 0xbf068010u, 0xbf850006u, 0xf40c0200u, 0xfa000000u, 0xbf8cc07fu, 0xf09c0f08u, 0x00a20000u, 0xbf8c3f70u, 0xe0700000u, 0x80060000u, 0xbf810000u}, srtPointer, {{PlanSrtAddress, guarded}});
    add("guarded image stores", 32, {0xf4000400u, 0xfa000050u, 0xbf8cc07fu, 0xbf068010u, 0xbf850006u, 0xf40c0100u, 0xfa000000u, 0xbf8cc07fu, 0xf0200f08u, 0x00010004u, 0xbf820005u, 0xf40c0100u, 0xfa000000u, 0xbf8cc07fu, 0xf0200f10u, 0x00010004u, 0xbf810000u}, srtPointer, {{PlanSrtAddress, guarded}});

    std::vector<std::uint32_t> heap(32, 0u);
    place(heap, 0, imageWords(PlanTextureAddress));
    place(heap, 8, imageWords(PlanTextureAddress + 0x100u));
    place(heap, 24, imageWords(PlanTextureAddress));
    const std::vector<std::uint32_t> materials{0u, 1u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 3u, 0u, 0u};
    std::vector<std::uint32_t> tables(16, 0u);
    place(tables, 0, bufferWords(PlanTableAddress, 32u, 4u));
    place(tables, 8, bufferWords(PlanMaterialAddress, 16u, 3u));
    place(tables, 12, bufferWords(PlanOutputAddress, 0u, 16u));
    add("bindless material table", 64, {0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080300u, 0xfa000020u, 0xf4080700u, 0xfa000030u, 0x7e200500u, 0x93109010u, 0xf4200406u, 0x20000004u, 0x8f108510u, 0xf42c0502u, 0x20000000u, 0xf09c0f08u, 0x00450000u, 0xe0700000u, 0x80070000u, 0xbf810000u}, srtPointer, {{PlanSrtAddress, tables}, {PlanTableAddress, heap}, {PlanMaterialAddress, materials}});
    add("bindless whole table", 64, {0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080300u, 0xfa000020u, 0xf4080700u, 0xfa000030u, 0x7e200500u, 0x8f108510u, 0xf42c0502u, 0x20000000u, 0xf09c0f08u, 0x00450000u, 0xe0700000u, 0x80070000u, 0xbf810000u}, srtPointer, {{PlanSrtAddress, tables}, {PlanTableAddress, heap}, {PlanMaterialAddress, materials}});
    add("bindless sample in a loop latch", 64, {0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080300u, 0xfa000020u, 0xf4080700u, 0xfa000030u, 0x7e200500u, 0x8f108510u, 0xf42c0502u, 0x20000000u, 0xbea80380u, 0xf09c0f08u, 0x00450000u, 0x80288128u, 0xbf0a8428u, 0xbf85fffbu, 0xe0700000u, 0x80070000u, 0xbf810000u}, srtPointer, {{PlanSrtAddress, tables}, {PlanTableAddress, heap}, {PlanMaterialAddress, materials}});
    auto keyed = tables;
    keyed.resize(20u, 0u);
    keyed[16] = 3u;
    add("bindless selected record", 64, {0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080300u, 0xfa000020u, 0xf4080700u, 0xfa000030u, 0xf4000400u, 0xfa000040u, 0x8f108510u, 0xf42c0502u, 0x20000000u, 0xf09c0f08u, 0x00450000u, 0xe0700000u, 0x80070000u, 0xbf810000u}, srtPointer, {{PlanSrtAddress, keyed}, {PlanTableAddress, heap}, {PlanMaterialAddress, materials}});

    std::vector<std::uint32_t> phis(32, 0u);
    place(phis, 0, imageWords(PlanTextureAddress));
    place(phis, 12, {0x49u, 0u, 0x00500000u, 0u});
    place(phis, 16, bufferWords(PlanOutputAddress, 0u, 16u));
    phis[20] = 1u;
    place(phis, 24, imageWords(PlanTextureAddress + 0x100u));
    add("descriptor phi sampler", 32, {0xf40c0200u, 0xfa000000u, 0xf4000400u, 0xfa000050u, 0xbf8cc07fu, 0xbf068010u, 0xbf850003u, 0xf4080500u, 0xfa000020u, 0xbf820002u, 0xf4080500u, 0xfa000030u, 0xf4080600u, 0xfa000040u, 0xbf8cc07fu, 0xf09c0f08u, 0x00a20000u, 0xbf8c3f70u, 0xe0700000u, 0x80060000u, 0xbf810000u}, srtPointer, {{PlanSrtAddress, phis}});
    add("descriptor phi image", 32, {0xf4000400u, 0xfa000050u, 0xf4080500u, 0xfa000020u, 0xbf8cc07fu, 0xbf068010u, 0xbf850003u, 0xf40c0200u, 0xfa000000u, 0xbf820002u, 0xf40c0200u, 0xfa000060u, 0xf4080600u, 0xfa000040u, 0xbf8cc07fu, 0xf09c0f08u, 0x00a20000u, 0xbf8c3f70u, 0xe0700000u, 0x80060000u, 0xbf810000u}, srtPointer, {{PlanSrtAddress, phis}});
    add("descriptor phi loop", 32, {0xf4080500u, 0xfa000020u, 0xf4080600u, 0xfa000040u, 0xf40c0200u, 0xfa000000u, 0xbe910380u, 0xbf8cc07fu, 0xf09c0f08u, 0x00a20000u, 0xbf8c3f70u, 0xe0700000u, 0x80060000u, 0xbf068011u, 0xbf850003u, 0xf40c0200u, 0xfa000000u, 0xbf820002u, 0xf40c0200u, 0xfa000060u, 0xbf8cc07fu, 0x80118111u, 0xbf0a8211u, 0xbf85fff0u, 0xbf810000u}, srtPointer, {{PlanSrtAddress, phis}});
    add("descriptor phi in sequence", 32, {0xf4000400u, 0xfa000050u, 0xbf8cc07fu, 0xbf068010u, 0xbf850003u, 0xf40c0200u, 0xfa000000u, 0xbf820002u, 0xf40c0200u, 0xfa000060u, 0xbf068010u, 0xbf850003u, 0xf4080500u, 0xfa000020u, 0xbf820002u, 0xf4080500u, 0xfa000030u, 0xf4080600u, 0xfa000040u, 0xbf8cc07fu, 0xf09c0f08u, 0x00a20000u, 0xbf8c3f70u, 0xe0700000u, 0x80060000u, 0xbf810000u}, srtPointer, {{PlanSrtAddress, phis}});

    std::vector<std::uint32_t> root(16, 0u);
    place(root, 0, bufferWords(PlanOutputAddress, 0u, 256u, 0x30027facu));
    root[4] = 1u;
    root[6] = static_cast<std::uint32_t>(PlanPayloadAddress);
    root[7] = static_cast<std::uint32_t>(PlanPayloadAddress >> 32u);
    const std::vector<std::uint32_t> payload{0x3f800000u};
    add("guarded nested read", 64, {0xf4080100u, 0xfa000000u, 0xf4000200u, 0xfa000010u, 0xf4040280u, 0xfa000018u, 0xbe8c03ffu, 0x11111111u, 0xbf8cc07fu, 0xbf068008u, 0xbf850003u, 0xf4000305u, 0xfa000000u, 0xbf8cc07fu, 0x7e02020cu, 0x34040082u, 0xe0701000u, 0x80010102u, 0xbf810000u}, srtPointer, {{PlanSrtAddress, root}, {PlanPayloadAddress, payload}});
    auto chained = root;
    chained[6] = static_cast<std::uint32_t>(PlanPointerAddress);
    chained[7] = static_cast<std::uint32_t>(PlanPointerAddress >> 32u);
    add("guarded pointer chain", 64, {0xf4080100u, 0xfa000000u, 0xf4000200u, 0xfa000010u, 0xf4040280u, 0xfa000018u, 0xbe8c03ffu, 0x11111111u, 0xbf8cc07fu, 0xbf068008u, 0xbf850006u, 0xf4040385u, 0xfa000000u, 0xbf8cc07fu, 0xf4000307u, 0xfa000000u, 0xbf8cc07fu, 0x7e02020cu, 0x34040082u, 0xe0701000u, 0x80010102u, 0xbf810000u}, srtPointer, {{PlanSrtAddress, chained}, {PlanPayloadAddress, payload}, {PlanPointerAddress, {static_cast<std::uint32_t>(PlanPayloadAddress), static_cast<std::uint32_t>(PlanPayloadAddress >> 32u)}}});
    add("descriptor through a pointer", 64, {0xf4040280u, 0xfa000018u, 0xbf8cc07fu, 0xf4080105u, 0xfa000000u, 0xbf8cc07fu, 0x34040082u, 0xe0701000u, 0x80010002u, 0xbf810000u}, srtPointer, {{PlanSrtAddress, chained}, {PlanPointerAddress, bufferWords(PlanOutputAddress, 0u, 256u, 0x30027facu)}});
    add("descriptor invariant phi", 32, {0xf4000400u, 0xfa000050u, 0xf4080500u, 0xfa000020u, 0xbf8cc07fu, 0xbf068010u, 0xbf850003u, 0xf40c0200u, 0xfa000000u, 0xbf820002u, 0xf40c0200u, 0xfa000000u, 0xf4080600u, 0xfa000040u, 0xbf8cc07fu, 0xf09c0f08u, 0x00a20000u, 0xbf8c3f70u, 0xe0700000u, 0x80060000u, 0xbf810000u}, srtPointer, {{PlanSrtAddress, phis}});

    std::vector<std::uint32_t> palette(0x50u + 257u * 8u, 0u);
    place(palette, 0, bufferWords(PlanMaterialAddress, 0u, 32u));
    place(palette, 4, bufferWords(PlanOutputAddress, 0u, 16u));
    palette[12] = static_cast<std::uint32_t>(PlanSrtAddress + 0x140u);
    palette[13] = static_cast<std::uint32_t>((PlanSrtAddress + 0x140u) >> 32u);
    place(palette, 0x10u, imageWords(PlanTextureAddress));
    place(palette, 0x18u, imageWords(PlanTextureAddress + 0x100u));
    add("pointer image table", 64, {0xf4080200u, 0xfa000000u, 0xf4080700u, 0xfa000010u, 0xf4080800u, 0xfa000020u, 0x7e200500u, 0x8f108210u, 0xf4200444u, 0x20000000u, 0x8711ff11u, 0x000000ffu, 0x8f128511u, 0xf40c0900u, 0x24000040u, 0xf09c0f08u, 0x01090000u, 0xe0700000u, 0x80070000u, 0xbf810000u}, srtPointer, {{PlanSrtAddress, palette}, {PlanMaterialAddress, {0u, 1u, 0u, 1u, 0u, 0u, 0u, 0u}}});

    add("descriptor phi deferred sampler", 32, {0xf40c0200u, 0xfa000000u, 0xf4000400u, 0xfa000050u, 0xbf8cc07fu, 0xbf068010u, 0xbf850003u, 0xf4080500u, 0xfa000020u, 0xbf820002u, 0xf4080500u, 0x20000000u, 0xf4080600u, 0xfa000040u, 0xbf8cc07fu, 0xf09c0f08u, 0x00a20000u, 0xbf8c3f70u, 0xe0700000u, 0x80060000u, 0xbf810000u}, srtPointer, {{PlanSrtAddress, guarded}});
    std::vector<std::uint32_t> nestedSrt(16u, 0u);
    place(nestedSrt, 0u, bufferWords(PlanTableAddress, 16u, 4u));
    place(nestedSrt, 4u, bufferWords(PlanMaterialAddress, 0u, 32u));
    place(nestedSrt, 8u, bufferWords(PlanOutputAddress, 0u, 4096u));
    std::vector<std::uint32_t> parents(16u, 0u);
    place(parents, 2u, {static_cast<std::uint32_t>(PlanPointerAddress), static_cast<std::uint32_t>(PlanPointerAddress >> 32u)});
    place(parents, 6u, {static_cast<std::uint32_t>(PlanPointerAddress + 256u), static_cast<std::uint32_t>(PlanPointerAddress >> 32u)});
    std::vector<std::uint32_t> nestedBuffers(128u, 0u);
    place(nestedBuffers, 40u, bufferWords(PlanPayloadAddress, 64u, 1u));
    place(nestedBuffers, 104u, bufferWords(PlanPayloadAddress + 64u, 64u, 1u));
    std::vector<std::uint32_t> nestedImages(32u, 0u);
    place(nestedImages, 0u, imageWords(PlanTextureAddress));
    place(nestedImages, 8u, imageWords(PlanTextureAddress + 256u));
    place(nestedImages, 16u, imageWords(PlanTextureAddress + 256u));
    place(nestedImages, 24u, imageWords(PlanTextureAddress + 512u));
    std::vector<std::uint32_t> nestedCode{0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u,
    0x8f108302u, 0xf4200444u, 0x20000000u, 0xf4200504u, 0x20000004u, 0x8f128411u, 0x8f148514u,
    0xf4240b02u, 0x24000008u, 0xf4080616u, 0xfa0000a0u, 0xf42c090cu, 0x28000000u,
    0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u, 0x7e0402ffu, 0x3e000000u, 0xf09c0f08u,
    0x01090401u, 0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,};
    nestedCode.insert(nestedCode.begin() + 13u, 0x87118311u);
    nestedCode.insert(nestedCode.begin() + 15u, 0x87148114u);
    add("nested pointer image table", 64u, std::move(nestedCode), srtPointer, {{PlanSrtAddress, nestedSrt}, {PlanTableAddress, parents}, {PlanPointerAddress, nestedBuffers}, {PlanPayloadAddress, nestedImages}, {PlanMaterialAddress, {0u, 0u, 0u, 1u, 1u, 0u, 1u, 1u}}});
    fixtures.back().groupId = true;
    std::vector<std::uint32_t> samplerSrt(20u, 0u);
    std::copy(nestedSrt.begin(), nestedSrt.end(), samplerSrt.begin());
    place(samplerSrt, 12u, imageWords(PlanTextureAddress));
    const std::vector<std::uint32_t> pointClamp{0x92u, 0x400000u, 0u, 0u};
    const std::vector<std::uint32_t> pointWrap{0u, 0x400000u, 1u << 24u, 0u};
    std::vector<std::uint32_t> nestedSamplers(32u, 0u);
    place(nestedSamplers, 0u, pointWrap);
    place(nestedSamplers, 4u, pointClamp);
    place(nestedSamplers, 16u, pointClamp);
    place(nestedSamplers, 20u, pointWrap);
    std::vector<std::uint32_t> samplerCode{0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf40c0900u, 0xfa000030u,
    0x8f108302u, 0xf4200444u, 0x20000000u, 0xf4200504u, 0x20000004u, 0x8f128411u, 0x8f148414u,
    0xf4240b02u, 0x24000008u, 0xf4080616u, 0xfa0000a0u, 0xf428080cu, 0x28000000u,
    0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u, 0x060202f2u, 0x7e0402ffu, 0x3e000000u, 0xf09c0f08u,
    0x01090401u, 0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,};
    samplerCode.insert(samplerCode.begin() + 13u, 0x87118311u);
    samplerCode.insert(samplerCode.begin() + 15u, 0x87148114u);
    add("nested pointer sampler table", 64u, std::move(samplerCode), srtPointer, {{PlanSrtAddress, samplerSrt}, {PlanTableAddress, parents}, {PlanPointerAddress, nestedBuffers}, {PlanPayloadAddress, nestedSamplers}, {PlanMaterialAddress, {0u, 0u, 0u, 1u, 1u, 0u, 1u, 1u}}});
    fixtures.back().groupId = true;
    std::vector<std::uint32_t> pointees(128u, 0u);
    place(pointees, 8u, pointWrap);
    place(pointees, 72u, pointClamp);
    std::vector<std::uint32_t> pointerCode{0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf40c0900u, 0xfa000030u,
    0x8f108302u, 0xf4200444u, 0x20000000u, 0x8f128411u, 0xf4240b02u, 0x24000008u, 0xf4080816u, 0xfa000020u,
    0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u, 0x060202f2u, 0x7e0402ffu, 0x3e000000u, 0xf09c0f08u,
    0x01090401u, 0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,};
    pointerCode.insert(pointerCode.begin() + 14u, {0xbf068011u, 0xbf840002u, 0xbeac03ffu, 0x000000eau});
    add("pointer phi sampler table", 64u, std::move(pointerCode), srtPointer, {{PlanSrtAddress, samplerSrt}, {PlanTableAddress, parents}, {PlanPointerAddress, pointees}, {PlanMaterialAddress, {1u, 0u, 0u, 0u, 1u, 0u, 0u, 0u}}});
    fixtures.back().groupId = true;

    PlanFixture fragment;
    fragment.name = "fragment parameters";
    fragment.stage = ShaderStage::Fragment;
    fragment.codeAddress = 0x100000u + static_cast<std::uint64_t>(fixtures.size()) * 0x1000u;
    fragment.code = {0xc8100000u, 0xc8110001u, 0xc8140402u, 0xc8150403u, 0xf800180fu, 0x05040504u, 0xbf810000u};
    ShaderPixelStageInfo pixel{};
    pixel.interpolatorCount = 2u;
    pixel.interpolatorSettings[1] = 1u;
    pixel.wave32 = true;
    pixel.inputAddr = PixelInputBit(PixelInput::PerspectiveCenter) | PixelInputBit(PixelInput::LinearCenter);
    pixel.hasPerspectiveCenterVgpr = true;
    pixel.noPerspective = true;
    pixel.targetOutputMode[0] = 9u;
    pixel.targetExportMapping[0] = 0xe4u;
    fragment.pixel = pixel;
    fixtures.push_back(std::move(fragment));
    return fixtures;
}

IrResourcePlan handBuiltPlan(bool completeDescriptors = false) {
    IrResourcePlan plan;
    plan.valueStorage.Reserve(64);
    std::uint32_t ids = 0;
    const auto make = [&](IrOpcode opcode, IrType type) -> IrValue& {
        return *plan.valueStorage.Create(opcode, type, ids++);
    };
    const auto constant = [&](std::uint32_t value) -> IrValue& {
        auto& immediate = make(IrOpcode::Void, IrType::U32);
        immediate.SetImmediateU32(value);
        return immediate;
    };
    auto& resource = make(IrOpcode::GetSrtResource, IrType::SrtResource);
    const auto readConst = [&](std::uint32_t slot) -> IrValue& {
        auto& read = make(IrOpcode::ReadConst, IrType::U32);
        read.AddArgument(&resource);
        read.AddArgument(&constant(slot));
        return read;
    };
    const auto userData = [&](std::uint32_t index) -> IrValue& {
        auto& reg = make(IrOpcode::Void, IrType::ScalarReg);
        reg.SetRegister({RegisterBank::Scalar, index});
        auto& read = make(IrOpcode::GetUserData, IrType::U32);
        read.AddArgument(&reg);
        return read;
    };
    auto& handle = make(IrOpcode::CompositeConstructU64, IrType::U64);
    handle.AddArgument(&userData(0));
    handle.AddArgument(&userData(1));
    auto& pointer = make(IrOpcode::LoadAddressU32, IrType::U32);
    pointer.AddArgument(&handle);
    pointer.AddArgument(&constant(8));
    plan.blockStorage.push_back(std::make_unique<IrBlock>(3u));
    plan.blockStorage.push_back(std::make_unique<IrBlock>(7u));
    auto& phi = make(IrOpcode::Phi, IrType::U32);
    phi.AddPhiOperand(plan.blockStorage[0].get(), &readConst(0));
    phi.AddPhiOperand(plan.blockStorage[1].get(), &constant(0));
    auto& condition = make(IrOpcode::Void, IrType::Bool);
    condition.SetImmediateU64(1u);
    condition.SetFlags(std::uint64_t{0x1234u});
    plan.stage = IrShaderStage::Compute;
    plan.shaderHash = 0x123456789abcull;
    plan.userDataBase = 2u;
    plan.userDataCount = 4u;
    plan.srgbDecodeFormats = 5u;
    MemoryInfo memory;
    memory.kind = ResourceKind::Image;
    memory.resource = 1u;
    memory.dmask = 0xfu;
    memory.imageDimension = RdnaImageDimension::Dim2D;
    memory.gpuDescriptor = true;
    memory.flushDenormals = true;
    MemoryInfo every;
    every.kind = ResourceKind::Buffer;
    every.resource = 2u;
    every.sampler = 3u;
    every.offset = 0x14u;
    every.secondaryOffset = 0x28u;
    every.dmask = 0x5u;
    every.dataDwords = 3u;
    every.dataBits = 16u;
    every.componentIndex = 1u;
    every.componentCount = 2u;
    every.dataFormat = 10u;
    every.numberFormat = 7u;
    every.imageSampleFlags = 0x21u;
    every.imageDimension = RdnaImageDimension::Dim3D;
    every.imageAddressComponents = 3u;
    every.addressIsFull = true;
    every.dataSigned = true;
    every.typed = true;
    every.formatted = true;
    every.d16 = true;
    every.imageHasMip = true;
    every.imageR128 = true;
    every.imagePacked = true;
    every.imageByElements = 2u;
    every.idxen = true;
    every.offen = true;
    every.planningOnly = true;
    every.coherent = true;
    every.gpuDescriptor = true;
    every.flushDenormals = true;
    plan.memoryInfo = {memory, every, MemoryInfo{}};
    DescriptorSource buffer;
    buffer.dwordCount = 4u;
    buffer.dwords = {&readConst(1), &readConst(2), &phi, &pointer};
    DescriptorSource table;
    table.dwordCount = 8u;
    table.dwords[0] = &readConst(3);
    table.tableColumn = TableColumn{2u, 32u, 16u, 4u, 8u, 0xffu, false, true, false, {KeyDomain{3u, 4u, 16u, false}, KeyDomain{2u, 8u, 4u, true}}, false};
    table.tableColumn->selected = true;
    table.tableColumn->selection = 2u;
    table.tableColumn->pointerHops = {PointerHop{0u, 0x10u}, PointerHop{8u, 0x20u}};
    DescriptorSource heap;
    heap.dwordCount = 4u;
    heap.dwords[1] = &readConst(6);
    DescriptorSource material;
    material.dwordCount = 4u;
    material.dwords[2] = &readConst(7);
    auto& wide = make(IrOpcode::Void, IrType::U64);
    wide.SetImmediateU64(0x8000000000000001ull);
    material.dwords[3] = &wide;
    plan.descriptorSources = {buffer, table, heap, material};
    if (completeDescriptors) {
        auto& zero = constant(0u);
        for (auto& source : plan.descriptorSources) {
            for (std::uint32_t index = 0; index < source.dwordCount; ++index) {
                if (source.dwords[index] == nullptr) source.dwords[index] = &zero;
            }
        }
    }
    plan.controlFlow = {{&condition, {1u, 2u}, {0u}, {}, {1u}}, {nullptr, {2u}, {3u}, {0u}, {0u, 1u}}, {nullptr, {}, {}, {}, {}}};
    plan.materializationSources = {0u, 2u};
    plan.srtReads = {{&readConst(4), 2u}, {&pointer, 1u}};
    plan.guardedSrtSlots = {1u};
    plan.srtGuardOffset = 6u;
    plan.cleanFlatSlots = {0u, 1u};
    plan.pureFlatSlots = {1u, 0u};
    plan.requiresSpecializationMemory = true;
    plan.srtPlanComplete = true;
    plan.resourceTrackingComplete = true;
    plan.info.buffers = {BufferResource{}, BufferResource{2u, 0x40u, 0x100u, 0u, true, true, true, false, true, true, 0x7u, true, 4u, true, 0x44u}};
    ImageResource image{};
    image.source = 1u;
    image.resourceClass = ImageResourceClass::Sampled;
    image.dimension = RdnaImageDimension::Dim2D;
    plan.info.images = {image};
    ResourceMaterializer::PrepareImageModes(plan.info);
    plan.uniformFill.fill = {UniformFillKind::Buffer, 1u, {4u, 8u, 12u}, 2u, 0x3f800000u};
    auto& fillValue = readConst(5);
    plan.uniformFill.values = {&fillValue, &fillValue, nullptr, nullptr};
    return plan;
}

std::vector<std::byte> encodedPlan(const IrResourcePlan& plan) {
    std::vector<std::byte> bytes;
    require(ShaderDiskCache::EncodePlan(plan, bytes), "a self-contained plan does not encode");
    return bytes;
}

bool samePlan(const IrResourcePlan& left, const IrResourcePlan& right) {
    if (encodedPlan(left) != encodedPlan(right)) return false;
    if (left.stage != right.stage || left.shaderHash != right.shaderHash || left.userDataBase != right.userDataBase || left.userDataCount != right.userDataCount || left.srgbDecodeFormats != right.srgbDecodeFormats) return false;
    if (left.memoryInfo != right.memoryInfo || left.descriptorSources.size() != right.descriptorSources.size() || left.controlFlow.size() != right.controlFlow.size() || left.srtReads.size() != right.srtReads.size()) return false;
    for (std::size_t index = 0; index < left.descriptorSources.size(); ++index) {
        const auto& a = left.descriptorSources[index];
        const auto& b = right.descriptorSources[index];
        if (a.dwordCount != b.dwordCount || a.tableColumn != b.tableColumn || a.requiredBlocks != b.requiredBlocks || (a.tableColumn.has_value() && (a.tableColumn->keyDomains != b.tableColumn->keyDomains || a.tableColumn->unkeyed != b.tableColumn->unkeyed || a.tableColumn->maxKey != b.tableColumn->maxKey))) return false;
    }
    for (std::size_t index = 0; index < left.controlFlow.size(); ++index) {
        const auto& a = left.controlFlow[index];
        const auto& b = right.controlFlow[index];
        if (a.successors != b.successors || a.sources != b.sources || a.images != b.images || a.flatSlots != b.flatSlots) return false;
    }
    for (std::size_t index = 0; index < left.srtReads.size(); ++index) {
        if (left.srtReads[index].flatOffset != right.srtReads[index].flatOffset) return false;
    }
    return left.materializationSources == right.materializationSources && left.guardedSrtSlots == right.guardedSrtSlots && left.srtGuardOffset == right.srtGuardOffset && left.cleanFlatSlots == right.cleanFlatSlots && left.pureFlatSlots == right.pureFlatSlots &&
           left.requiresSpecializationMemory == right.requiresSpecializationMemory && left.srtPlanComplete == right.srtPlanComplete && left.resourceTrackingComplete == right.resourceTrackingComplete && left.info == right.info && left.uniformFill.fill == right.uniformFill.fill;
}

struct MaterializedPlan {
    bool ok = false;
    std::string error;
    ResourceSnapshot snapshot;
    SrtReadTrace trace;
    std::size_t leaf = 0;
};

MaterializedPlan materializePlan(const IrResourcePlan& plan, SrtRuntime runtime) {
    MaterializedPlan outcome;
    runtime.readTrace = &outcome.trace;
    try {
        ResourceMaterializer{}.Materialize(plan, runtime, outcome.snapshot);
        outcome.ok = true;
    } catch (const std::exception& error) {
        outcome.error = error.what();
    }
    if (!plan.compact.values.empty()) {
        outcome.leaf = static_cast<std::size_t>(std::find_if(plan.compact.values.begin(), plan.compact.values.end(), [&](const auto& value) { return static_cast<const void*>(&value) == outcome.trace.leaf; }) - plan.compact.values.begin());
    } else {
        outcome.leaf = static_cast<std::size_t>(std::find_if(plan.valueStorage.begin(), plan.valueStorage.end(), [&](const auto& value) { return static_cast<const void*>(&value) == outcome.trace.leaf; }) - plan.valueStorage.begin());
    }
    return outcome;
}

bool sameMaterialization(const MaterializedPlan& left, const MaterializedPlan& right) {
    const auto& a = left.snapshot;
    const auto& b = right.snapshot;
    return left.ok == right.ok && left.error == right.error && a.buffers == b.buffers && a.images == b.images && a.samplers == b.samplers && a.flattenedSrt == b.flattenedSrt && a.userData == b.userData && a.uniformFill == b.uniformFill && a.srtPoison == b.srtPoison && a.nullRootReads == b.nullRootReads && a.tables == b.tables &&
           left.leaf == right.leaf && left.trace.leafSlot == right.trace.leafSlot && left.trace.leaves == right.trace.leaves && left.trace.otherReads == right.trace.otherReads;
}

void mutateWords(std::vector<std::uint32_t>& words, std::mt19937& random) {
    static constexpr std::array<std::uint64_t, 8> addresses{PlanSrtAddress, PlanTableAddress, PlanMaterialAddress, PlanPayloadAddress, PlanPointerAddress, PlanOutputAddress, PlanTextureAddress, PlanUnmappedAddress};
    for (auto& word : words) {
        switch (random() % 16u) {
        case 0: word = static_cast<std::uint32_t>(random()); break;
        case 1: word = 0u; break;
        case 2: {
            const auto address = addresses[random() % addresses.size()] + (random() % 8u) * 4u;
            word = random() % 2u == 0u ? static_cast<std::uint32_t>(address) : static_cast<std::uint32_t>(address >> 32u);
            break;
        }
        case 3: word ^= 1u << (random() % 32u); break;
        default: break;
        }
    }
}

void verifyNestedResolutionReuse(const IrResourcePlan& plan, const ResourceSnapshot& snapshot) {
    auto info = plan.info;
    ResourceMaterializer::PrepareImageModes(info);
    constexpr std::uint64_t MemoKey = 0x6e6573746564u;
    const auto first = ResourceMaterializer::ResolveImageTablesShared(info, snapshot, MemoKey);
    const auto same = ResourceMaterializer::ResolveImageTablesShared(info, snapshot, MemoKey);
    if (std::getenv("APS5_NO_TABLE_RESOLUTION_REUSE") == nullptr) require(first == same, "nested table resolution: an unchanged snapshot was not shared");
    auto changed = snapshot;
    auto codes = changed.tables.nested.at(0).codes.Copy();
    require(!codes.empty(), "nested table resolution: the child fixture is empty");
    codes[0] = ImageTableAbi::PoisonCode(ImageTableAbi::OutsideDomainPoison);
    changed.tables.nested[0].codes = SharedValues<std::uint32_t>(std::move(codes));
    const auto child = ResourceMaterializer::ResolveImageTablesShared(info, changed, MemoKey);
    const auto freshChild = ResourceMaterializer::ResolveImageTables(info, changed);
    require(child->map == freshChild.map && child->map != first->map, "nested table resolution: changing only a child reused the old map");
    changed = snapshot;
    auto pointers = changed.tables.tables.at(0).pointers.Copy();
    require(!pointers.empty(), "nested table resolution: the pointer fixture is empty");
    pointers[0] += 0x120u;
    changed.tables.tables[0].pointers = SharedValues<std::uint64_t>(std::move(pointers));
    const auto pointer = ResourceMaterializer::ResolveImageTablesShared(info, changed, MemoKey);
    const auto freshPointer = ResourceMaterializer::ResolveImageTables(info, changed);
    require(pointer->map == freshPointer.map && pointer->map != first->map, "nested table resolution: changing only a pointer reused the old map");
}

std::size_t verifyRoundTripRuntimes(const IrResourcePlan& plan, const IrResourcePlan& decoded, const PlanFixture& fixture, std::uint32_t seed, const std::string& what) {
    std::mt19937 random(seed);
    std::size_t succeeded = 0;
    for (std::uint32_t run = 0; run < 1000u; ++run) {
        auto userData = fixture.userData;
        auto regions = fixture.regions;
        if (userData.size() < plan.userDataCount) userData.resize(plan.userDataCount, 0u);
        if (run != 0u) {
            mutateWords(userData, random);
            for (auto& region : regions) mutateWords(region.second, random);
        }
        std::vector<MemoryRegion> memory;
        for (const auto& [address, words] : regions) memory.push_back({address, std::as_bytes(std::span(words))});
        RequestMemoryView view(memory);
        const auto runtime = view.MakeRuntime(userData, fixture.codeAddress);
        const auto original = materializePlan(plan, runtime);
        const auto loaded = materializePlan(decoded, runtime);
        require(sameMaterialization(original, loaded), what + ": runtime " + std::to_string(run) + " materialized differently from the decoded plan (" + original.error + " / " + loaded.error + ")");
        if (run == 0u && original.ok && !original.snapshot.tables.nested.empty()) verifyNestedResolutionReuse(plan, original.snapshot);
        if (original.ok) ++succeeded;
    }
    return succeeded;
}

void verifyPlanEntryDamage(const std::vector<std::byte>& key, const IrResourcePlan& plan, const std::string& what) {
    const auto file = ShaderDiskCache::EncodePlanEntry(key, plan);
    require(!file.empty(), what + ": the plan entry was not encoded");
    IrResourcePlan decoded;
    require(ShaderDiskCache::DecodePlanEntry(file, key, decoded) == ShaderDiskCache::LoadStatus::Loaded && encodedPlan(decoded) == encodedPlan(plan), what + ": the plan entry does not decode to the plan");
    for (std::size_t size = 0; size < file.size(); size += size < 512 ? 1 : 37) {
        IrResourcePlan partial;
        require(ShaderDiskCache::DecodePlanEntry(std::span(file).first(size), key, partial) == ShaderDiskCache::LoadStatus::Rejected, what + ": a plan entry truncated to " + std::to_string(size) + " bytes is not rejected");
    }
    for (std::size_t offset = 0; offset < file.size(); offset += offset < 512 ? 1 : 29) {
        for (const auto bit : {std::byte{0x01}, std::byte{0x80}}) {
            auto damaged = file;
            damaged[offset] ^= bit;
            IrResourcePlan partial;
            require(ShaderDiskCache::DecodePlanEntry(damaged, key, partial) == ShaderDiskCache::LoadStatus::Rejected, what + ": a plan entry with byte " + std::to_string(offset) + " flipped is not rejected");
        }
    }
    auto longer = file;
    longer.push_back(std::byte{0});
    require(ShaderDiskCache::DecodePlanEntry(longer, key, decoded) == ShaderDiskCache::LoadStatus::Loaded, what + ": a plan entry with unused bytes after its payload does not load");
    auto otherKey = key;
    otherKey.back() ^= std::byte{1};
    require(ShaderDiskCache::DecodePlanEntry(file, otherKey, decoded) == ShaderDiskCache::LoadStatus::KeyMismatch, what + ": a plan entry for another key loads");
    auto previousFormat = file;
    restampHeaderField(previousFormat, key, HeaderFormatOffset, static_cast<std::uint32_t>(ShaderDiskCache::FormatVersion - 1u));
    require(ShaderDiskCache::DecodePlanEntry(previousFormat, key, decoded) == ShaderDiskCache::LoadStatus::Stale, what + ": a plan entry of the previous format is not a miss");
    auto otherSource = file;
    restampHeaderField(otherSource, key, HeaderSourceVersionOffset, ShaderDiskCache::SourceVersion() ^ 1u);
    require(ShaderDiskCache::DecodePlanEntry(otherSource, key, decoded) == ShaderDiskCache::LoadStatus::Rejected, what + ": a plan entry of another source version loads");
    CompiledVariant variant;
    require(ShaderDiskCache::DecodeEntry(file, key, variant) == ShaderDiskCache::LoadStatus::Rejected, what + ": a plan entry decodes as a compiled variant");
}

void verifyPlanPayloadDamage(const IrResourcePlan& plan, const std::string& what) {
    const auto bytes = encodedPlan(plan);
    for (std::size_t size = 0; size < bytes.size(); ++size) {
        IrResourcePlan partial;
        require(!ShaderDiskCache::DecodePlan(std::span(bytes).first(size), partial), what + ": a plan truncated to " + std::to_string(size) + " bytes decodes");
    }
    std::size_t rejected = 0;
    for (std::size_t offset = 0; offset < bytes.size(); ++offset) {
        for (const auto bit : {std::byte{0x01}, std::byte{0x40}}) {
            auto damaged = bytes;
            damaged[offset] ^= bit;
            IrResourcePlan decoded;
            if (!ShaderDiskCache::DecodePlan(damaged, decoded)) {
                ++rejected;
                continue;
            }
            std::vector<std::byte> again;
            require(ShaderDiskCache::EncodePlan(decoded, again), what + ": a plan accepted with byte " + std::to_string(offset) + " flipped is not self-contained");
        }
    }
    require(rejected != 0u, what + ": no damaged plan was rejected");
}

void verifyArgumentDeltaBounds() {
    const auto encodeSecond = [](bool linked) {
        IrResourcePlan plan;
        plan.valueStorage.Reserve(2);
        auto& first = *plan.valueStorage.Create(IrOpcode::Void, IrType::U32, 0u);
        auto& second = *plan.valueStorage.Create(IrOpcode::Void, IrType::U32, 1u);
        second.AddArgument(linked ? &first : nullptr);
        return encodedPlan(plan);
    };
    const auto linked = encodeSecond(true);
    const auto unlinked = encodeSecond(false);
    require(linked.size() == unlinked.size(), "the linked and unlinked argument plans differ in size");
    std::size_t offset = linked.size();
    for (std::size_t index = 0; index < linked.size(); ++index) {
        if (linked[index] == unlinked[index]) continue;
        require(offset == linked.size() && linked[index] == std::byte{2} && unlinked[index] == std::byte{0}, "the argument code of the second record is not where the plan layout puts it");
        offset = index;
    }
    require(offset != linked.size(), "the linked and unlinked argument plans encode the same bytes");
    IrResourcePlan decoded;
    require(ShaderDiskCache::DecodePlan(linked, decoded), "the two-value plan with one argument does not decode");
    const auto withCode = [&](const std::vector<std::byte>& code) {
        auto bytes = std::vector<std::byte>(linked.begin(), linked.begin() + static_cast<std::ptrdiff_t>(offset));
        bytes.insert(bytes.end(), code.begin(), code.end());
        bytes.insert(bytes.end(), linked.begin() + static_cast<std::ptrdiff_t>(offset) + 1, linked.end());
        return bytes;
    };
    IrResourcePlan rejected;
    std::vector<std::byte> maximal(9, std::byte{0xff});
    maximal.push_back(std::byte{0x01});
    require(!ShaderDiskCache::DecodePlan(withCode(maximal), rejected), "an argument code of 2^64-1 (delta INT64_MAX) from the second record decodes");
    require(!ShaderDiskCache::DecodePlan(withCode({std::byte{4}}), rejected), "an argument before the first record decodes");
    require(!ShaderDiskCache::DecodePlan(withCode({std::byte{3}}), rejected), "an argument past the last record decodes");
}

void verifyMalformedPlans() {
    const auto rejects = [](const std::string& what, const std::function<void(IrResourcePlan&)>& damage) {
        auto plan = handBuiltPlan();
        damage(plan);
        std::vector<std::byte> bytes;
        require(ShaderDiskCache::EncodePlan(plan, bytes), "malformed plan: " + what + " did not encode");
        IrResourcePlan decoded;
        require(!ShaderDiskCache::DecodePlan(bytes, decoded), "malformed plan: " + what + " decodes");
    };
    rejects("a branch with one successor", [](IrResourcePlan& plan) { plan.controlFlow[0].successors.pop_back(); });
    rejects("a successor past the blocks", [](IrResourcePlan& plan) { plan.controlFlow[1].successors[0] = 3u; });
    rejects("a block source past the sources", [](IrResourcePlan& plan) { plan.controlFlow[0].sources[0] = 4u; });
    rejects("a block image past the images", [](IrResourcePlan& plan) { plan.controlFlow[1].images[0] = 1u; });
    rejects("a materialized source past the sources", [](IrResourcePlan& plan) { plan.materializationSources.push_back(4u); });
    rejects("a buffer past the sources", [](IrResourcePlan& plan) { plan.info.buffers[0].source = 4u; });
    rejects("an image past the sources", [](IrResourcePlan& plan) { plan.info.images[0].source = 5u; });
    rejects("a descriptor of nine dwords", [](IrResourcePlan& plan) { plan.descriptorSources[1].dwordCount = 9u; });
    rejects("a uniform fill of five words", [](IrResourcePlan& plan) { plan.uniformFill.fill.words = 5u; });
    rejects("an image table heap past the sources", [](IrResourcePlan& plan) { plan.descriptorSources[1].tableColumn->heapSource = 4u; });
    rejects("an image table key past the sources", [](IrResourcePlan& plan) { plan.descriptorSources[1].tableColumn->keyDomains[1].source = 4u; });
    rejects("a buffer table with eight dwords", [](IrResourcePlan& plan) { plan.descriptorSources[1].tableColumn->buffer = true; });
    rejects("an image table cycle", [](IrResourcePlan& plan) { plan.descriptorSources[1].tableColumn->heapSource = 1u; });
    rejects("an image table parent that is not a buffer", [](IrResourcePlan& plan) { plan.descriptorSources[2].tableColumn = *plan.descriptorSources[1].tableColumn; });
    rejects("an image table selection past the sources", [](IrResourcePlan& plan) { plan.descriptorSources[1].tableColumn->selection = 4u; });
    rejects("a pointer-keyed table that is not indirect", [](IrResourcePlan& plan) { plan.descriptorSources[1].tableColumn->pointerKeyed = true; });
    rejects("a direct pointer chase with a buffer read", [](IrResourcePlan& plan) {
        auto& column = *plan.descriptorSources[1].tableColumn;
        column.indirect = true;
        column.pointerKeyed = true;
        column.pointerChaseDepth = 1u;
        column.pointerChases = {PointerChase{8u, 0x60u, 4u, 0u, 0x64u, {}, true}};
    });
    auto foreign = handBuiltPlan();
    IrValue stray(IrOpcode::Void, IrType::U32, 99u);
    foreign.srtReads[0].value = &stray;
    std::vector<std::byte> bytes;
    require(!ShaderDiskCache::EncodePlan(foreign, bytes), "a plan reading a value it does not own was encoded");
    auto unblocked = handBuiltPlan();
    auto& phi = *unblocked.valueStorage.Create(IrOpcode::Phi, IrType::U32, 100u);
    phi.AddArgument(&unblocked.valueStorage[0]);
    unblocked.srtReads[0].value = &phi;
    bytes.clear();
    require(!ShaderDiskCache::EncodePlan(unblocked, bytes), "a phi without predecessor blocks was encoded");
    verifyArgumentDeltaBounds();
}

void verifySharedPlans() {
    auto fixture = planFixtures().front();
    const auto request = fixture.Request(false);
    const auto plan = GetResourcePlan(request);
    const std::vector<std::byte> first{std::byte{0x5a}, std::byte{0x01}, std::byte{0x02}};
    const std::vector<std::byte> second{std::byte{0x5a}, std::byte{0x01}, std::byte{0x03}};
    for (const auto* key : {&first, &second}) {
        const auto entry = ShaderDiskCache::EncodePlanEntry(*key, *plan);
        require(WriteFileAtomically(ShaderDiskCache::EntryDirectory() / ShaderDiskCache::EntryName(*key), entry), "cannot write the shared plan entries");
    }
    constexpr std::uint64_t address = 0x7000u;
    IrResourcePlan expected;
    require(ShaderDiskCache::DecodePlan(encodedPlan(*plan), expected), "the shared plan fixture does not decode");
    expected.shaderHash = address;
    const auto hits = ShaderDiskCache::Totals().planHits;
    auto a = ShaderDiskCache::LoadSharedPlan(first, address);
    auto b = ShaderDiskCache::LoadSharedPlan(second, address);
    require(a != nullptr && b != nullptr && ShaderDiskCache::Totals().planHits == hits + 2u, "the shared plan entries did not load");
    require(a.get() == b.get(), "two plan entries with the same payload for one shader decoded into separate plans");
    require(samePlan(*a, expected), "a shared plan differs from the stored plan");
    const auto other = ShaderDiskCache::LoadSharedPlan(second, address + 0x100u);
    require(other != nullptr && other.get() != a.get() && other->shaderHash == address + 0x100u && a->shaderHash == address, "a plan of another shader address was shared");
    const std::weak_ptr<const IrResourcePlan> released = a;
    a.reset();
    b.reset();
    require(released.expired(), "the shared plan table kept a plan no source uses");
    const auto again = ShaderDiskCache::LoadSharedPlan(first, address);
    require(again != nullptr && samePlan(*again, expected), "a released shared plan did not load again");
}

void verifyLaneTablePlanModes() {
    std::set<std::vector<std::byte>> encodings;
    for (std::uint32_t flags = 0u; flags < 4u; ++flags) {
        auto plan = handBuiltPlan();
        auto& column = *plan.descriptorSources[1].tableColumn;
        column.laneKey = (flags & 1u) != 0u;
        column.implicitDerivatives = (flags & 2u) != 0u;
        const auto bytes = encodedPlan(plan);
        require(encodings.insert(bytes).second, "image table lane modes share a disk plan encoding");
        IrResourcePlan decoded;
        require(ShaderDiskCache::DecodePlan(bytes, decoded) && samePlan(plan, decoded), "image table lane modes changed in a disk plan round trip");
    }
}

void verifyLegacyIdentityAndNonDensePlans() {
    {
        IrResourcePlan plan;
        plan.denseValueIds = true;
        plan.srtPlanComplete = true;
        plan.resourceTrackingComplete = true;
        plan.valueStorage.Reserve(2u);
        auto* constant = plan.valueStorage.Create(IrOpcode::Void, IrType::U32, 0u);
        constant->SetImmediateU32(42u);
        auto* alias = plan.valueStorage.Create(IrOpcode::Identity, IrType::U32, 1u);
        alias->SetDetachedOperands({constant}, {});
        DescriptorSource source{};
        source.dwordCount = 1u;
        source.dwords[0] = alias;
        plan.descriptorSources.push_back(source);
        const auto bytes = encodedPlan(plan);
        ResourceMaterializer::CompactPlan(plan);
        ResourceMaterializer::DropIrStorage(plan);
        require(plan.compact.values.empty() && plan.valueStorage.Size() == 2u, "an identity-aliased plan dropped IR storage instead of preserving expanded storage");
        require(encodedPlan(plan) == bytes, "an identity-aliased plan changed bytes after CompactPlan");
        IrResourcePlan decoded;
        require(ShaderDiskCache::DecodePlan(bytes, decoded), "an identity-aliased legacy plan failed to decode");
        require(decoded.compact.values.empty() && decoded.valueStorage.Size() == 2u, "an identity-aliased legacy plan did not fall back to expanded IR storage");
        require(encodedPlan(decoded) == bytes, "an identity-aliased legacy plan changed bytes in a round trip");
        DescriptorValue value;
        SrtWalker{}.EvaluateDescriptorSource(decoded, 0u, SrtRuntime{}, value);
        require(value.dwordCount == 1u && value.dwords[0] == 42u, "an identity-aliased legacy plan did not evaluate to its constant");
    }
    {
        IrResourcePlan plan;
        plan.denseValueIds = true;
        plan.srtPlanComplete = true;
        plan.resourceTrackingComplete = true;
        plan.valueStorage.Reserve(3u);
        auto* first = plan.valueStorage.Create(IrOpcode::Void, IrType::U32, 5u);
        first->SetImmediateU32(0x1111u);
        auto* second = plan.valueStorage.Create(IrOpcode::Void, IrType::U32, 9u);
        second->SetImmediateU32(0x2222u);
        auto* sum = plan.valueStorage.Create(IrOpcode::IAdd32, IrType::U32, 17u);
        sum->SetDetachedOperands({first, second}, {});
        DescriptorSource source{};
        source.dwordCount = 2u;
        source.dwords[0] = first;
        source.dwords[1] = sum;
        plan.descriptorSources.push_back(source);
        const auto bytes = encodedPlan(plan);
        IrResourcePlan decoded;
        require(ShaderDiskCache::DecodePlan(bytes, decoded), "a non-dense plan with denseValueIds set failed to decode");
        require(!decoded.denseValueIds && decoded.compact.values.empty() && decoded.valueStorage.Size() == 3u, "a non-dense plan kept denseValueIds or built compact storage");
        DescriptorValue value;
        SrtWalker{}.EvaluateDescriptorSource(decoded, 0u, SrtRuntime{}, value);
        require(value.dwordCount == 2u && value.dwords[0] == 0x1111u && value.dwords[1] == 0x3333u, "a non-dense plan did not evaluate safely through the fallback cache");
    }
}

void verifyPlanRoundTrip() {
    verifyLaneTablePlanModes();
    verifyLegacyIdentityAndNonDensePlans();
    const auto handBuilt = handBuiltPlan();
    const auto handBytes = encodedPlan(handBuilt);
    IrResourcePlan handDecoded;
    require(ShaderDiskCache::DecodePlan(handBytes, handDecoded), "the hand-built plan does not decode");
    require(encodedPlan(handDecoded) == handBytes && handDecoded.valueStorage.Size() == handBuilt.valueStorage.Size() && handDecoded.blockStorage.size() == handBuilt.blockStorage.size(), "the hand-built plan changed in a round trip");
    const auto& phi = *handDecoded.descriptorSources[0].dwords[2];
    require(phi.IsPhi() && phi.PhiBlockCount() == 2u && phi.PhiBlock(0)->Id() == 3u && phi.PhiBlock(1)->Id() == 7u && phi.Argument(1)->ImmediateU32() == 0u, "the decoded phi lost its blocks or operands");
    require(handDecoded.uniformFill.values[0] == handDecoded.uniformFill.values[1] && handDecoded.uniformFill.values[0] != nullptr && handDecoded.uniformFill.values[2] == nullptr, "the decoded uniform fill lost its shared or null values");
    require(samePlan(handBuilt, handDecoded), "the decoded hand-built plan differs from the plan in a field or a value");
    auto bufferTable = handBuiltPlan();
    bufferTable.descriptorSources[1].tableColumn->buffer = true;
    bufferTable.descriptorSources[1].tableColumn->dwordCount = 4u;
    const auto bufferBytes = encodedPlan(bufferTable);
    IrResourcePlan bufferDecoded;
    require(bufferBytes != handBytes && ShaderDiskCache::DecodePlan(bufferBytes, bufferDecoded) && samePlan(bufferTable, bufferDecoded), "the nested buffer column changed in a disk-cache round trip");
    auto pointerTable = handBuiltPlan();
    pointerTable.descriptorSources[1].tableColumn->indirect = true;
    pointerTable.descriptorSources[1].tableColumn->pointerKeyed = true;
    const auto pointerBytes = encodedPlan(pointerTable);
    IrResourcePlan pointerDecoded;
    require(pointerBytes != handBytes && ShaderDiskCache::DecodePlan(pointerBytes, pointerDecoded) && samePlan(pointerTable, pointerDecoded) && pointerDecoded.descriptorSources[1].tableColumn->pointerKeyed, "the pointer-keyed column changed in a disk-cache round trip");
    auto chaseTable = handBuiltPlan();
    auto& chaseColumn = *chaseTable.descriptorSources[1].tableColumn;
    chaseColumn.indirect = true;
    chaseColumn.pointerKeyed = true;
    chaseColumn.pointerChaseDepth = 1u;
    chaseColumn.pointerChases = {PointerChase{8u, 16u, 4u, 24u, 40u, {}}};
    const auto chaseBytes = encodedPlan(chaseTable);
    IrResourcePlan chaseDecoded;
    require(chaseBytes != pointerBytes && ShaderDiskCache::DecodePlan(chaseBytes, chaseDecoded) && samePlan(chaseTable, chaseDecoded) && chaseDecoded.descriptorSources[1].tableColumn->pointerChases == chaseColumn.pointerChases, "a pointer chase whose high word has its own immediate changed in a disk-cache round trip");
    auto directTable = handBuiltPlan();
    auto& directColumn = *directTable.descriptorSources[1].tableColumn;
    directColumn.indirect = true;
    directColumn.pointerKeyed = true;
    directColumn.pointerChaseDepth = 1u;
    directColumn.pointerChases = {PointerChase{8u, 0x60u, 0u, 0u, 0x64u, {}, true}};
    const auto directBytes = encodedPlan(directTable);
    IrResourcePlan directDecoded;
    require(directBytes != chaseBytes && ShaderDiskCache::DecodePlan(directBytes, directDecoded) && samePlan(directTable, directDecoded) && directDecoded.descriptorSources[1].tableColumn->pointerChases == directColumn.pointerChases, "a direct pointer chase changed in a disk-cache round trip");
    PlanFixture handFixture;
    handFixture.userData = {static_cast<std::uint32_t>(PlanSrtAddress), static_cast<std::uint32_t>(PlanSrtAddress >> 32u), 0u, 0u};
    std::vector<std::uint32_t> handSrt(16, 0u);
    place(handSrt, 0, bufferWords(PlanOutputAddress, 0u, 16u));
    handFixture.regions = {{PlanSrtAddress, handSrt}, {PlanPayloadAddress, {0x3f800000u}}};
    static_cast<void>(verifyRoundTripRuntimes(handBuilt, handDecoded, handFixture, 7u, "hand-built plan"));
    const auto denseHand = handBuiltPlan(true);
    auto compactHand = handBuiltPlan(true);
    compactHand.denseValueIds = true;
    const auto expandedBytes = encodedPlan(compactHand);
    ResourceMaterializer::CompactPlan(compactHand);
    require(!compactHand.compact.values.empty(), "the dense hand-built plan did not compact");
    require(encodedPlan(compactHand) == expandedBytes, "compact and expanded encoders disagree for Phi, guarded SRT and uniform fill");
    ResourceMaterializer::DropIrStorage(compactHand);
    require(compactHand.valueStorage.Size() == 0u && encodedPlan(compactHand) == expandedBytes, "dropping IR changed the serialized plan");
    IrResourcePlan compactDecoded;
    require(ShaderDiskCache::DecodePlan(expandedBytes, compactDecoded), "the expanded dense fixture did not decode");
    static_cast<void>(verifyRoundTripRuntimes(denseHand, compactHand, handFixture, 7u, "compact hand-built plan"));
    static_cast<void>(verifyRoundTripRuntimes(denseHand, compactDecoded, handFixture, 7u, "decoded dense hand-built plan"));
    verifyPlanPayloadDamage(handBuilt, "hand-built plan");
    verifyMalformedPlans();

    auto fixtures = planFixtures();
    std::vector<std::shared_ptr<const IrResourcePlan>> plans;
    std::size_t index = 0;
    for (auto& fixture : fixtures) {
        auto request = fixture.Request(false);
        const auto plan = GetResourcePlan(request);
        plans.push_back(plan);
        const auto bytes = encodedPlan(*plan);
        IrResourcePlan decoded;
        require(ShaderDiskCache::DecodePlan(bytes, decoded), fixture.name + ": the plan does not decode");
        require(encodedPlan(decoded) == bytes, fixture.name + ": the plan changed in a round trip");
        require(samePlan(*plan, decoded), fixture.name + ": the decoded plan differs from the plan in a field or a value");
        const bool keepIr = std::getenv("APS5_VERIFY_SRT_COMPACT") != nullptr;
        const bool storageOk = keepIr ? (decoded.valueStorage.Size() == plan->valueStorage.Size() && decoded.blockStorage.size() == plan->blockStorage.size() && (plan->compact.values.empty() || decoded.valueStorage.Size() != 0u)) : (decoded.valueStorage.Size() == 0u && decoded.blockStorage.empty());
        require(storageOk && decoded.compact.values.size() == plan->compact.values.size() && decoded.compact.phiBlockIds.size() == plan->compact.phiBlockIds.size(), fixture.name + ": the decoded plan holds another graph");
        const auto succeeded = verifyRoundTripRuntimes(*plan, decoded, fixture, 0x5eedu + static_cast<std::uint32_t>(index), fixture.name);
        require(succeeded != 0u, fixture.name + ": no runtime materialized");
        std::vector<std::byte> key;
        ShaderDiskCache::BuildPlanKey(request, 32u, key);
        if (index % 4u == 0u) verifyPlanEntryDamage(key, *plan, fixture.name);
        std::cout << "plan round trip: " << fixture.name << ", " << plan->compact.values.size() << " values, " << ShaderDiskCache::EncodePlanEntry(key, *plan).size() << " bytes per entry, " << succeeded << " of 1000 runtimes materialized\n";
        ++index;
    }
    auto releaseFixture = fixtures.front();
    releaseFixture.waveSize = 32u;
    auto registeredRequest = releaseFixture.Request(true);
    const auto registeredHandle = PrepareShader(registeredRequest);
    const auto registeredPlan = GetResourcePlan(registeredRequest);
    ShaderDiskCache::Flush();
    ReleaseUndrawnResourcePlan(*registeredHandle);
    const auto beforeReload = ShaderDiskCache::Totals();
    const auto reloadedPlan = GetResourcePlan(registeredRequest);
    require(ShaderDiskCache::Totals().planHits == beforeReload.planHits + 1u, "a released registration plan was not reloaded from the disk cache");
    require(samePlan(*registeredPlan, *reloadedPlan), "a released registration plan changed when reloaded");

    auto reloadFixture = fixtures.front();
    reloadFixture.waveSize = 32u;
    reloadFixture.code.insert(reloadFixture.code.begin(), 0xbf800004u);
    const auto reloadRequest = reloadFixture.Request(true);
    const auto reloadHandle = PrepareShader(reloadRequest);
    static_cast<void>(GetResourcePlan(reloadRequest));
    ShaderDiskCache::Flush();
    std::vector<std::byte> reloadKey;
    ShaderDiskCache::BuildPlanKey(reloadRequest, 32u, reloadKey);
    const auto reloadPath = ShaderDiskCache::EntryDirectory() / ShaderDiskCache::EntryName(reloadKey);
    require(std::filesystem::is_regular_file(reloadPath), "the reload regression plan was not persisted");
    const auto preservedPath = reloadPath.string() + ".reload-preserved";
    std::filesystem::rename(reloadPath, preservedPath);
    ReleaseUndrawnResourcePlan(*reloadHandle);
    static_cast<void>(GetResourcePlan(reloadRequest));
    auto secondLayout = reloadRequest;
    secondLayout.layout.pushConstantSizeBytes = 0u;
    ShaderPreparationContext preparation;
    static_cast<void>(PrepareShader(secondLayout, &preparation));
    require(preparation.ResourcePrograms() == 1u, "a plan reload retained full IR after an artifact for that layout was already available");

    auto relocatedFixture = fixtures.front();
    relocatedFixture.waveSize = 32u;
    relocatedFixture.code.insert(relocatedFixture.code.begin(), 0xbf800005u);
    const auto relocatedRequest = relocatedFixture.Request(true);
    const auto relocatedHandle = PrepareShader(relocatedRequest);
    static_cast<void>(GetResourcePlan(relocatedRequest));
    ShaderDiskCache::Flush();
    std::vector<std::byte> relocatedKey;
    ShaderDiskCache::BuildPlanKey(relocatedRequest, 32u, relocatedKey);
    const auto relocatedPath = ShaderDiskCache::EntryDirectory() / ShaderDiskCache::EntryName(relocatedKey);
    std::filesystem::rename(relocatedPath, relocatedPath.string() + ".reload-preserved");
    ReleaseUndrawnResourcePlan(*relocatedHandle);
    auto drawn = relocatedRequest;
    drawn.layout.pushConstantOffsetBytes = 16u;
    drawn.layout.pushConstantSizeBytes = 112u;
    const auto relocatedInvocation = PreparedShaderInvocation::TryCreate(drawn, relocatedHandle);
    require(relocatedInvocation.has_value(), "the prepared artifact refused a relocated push layout");
    RequestMemoryView drawnMemory(drawn.context.memory);
    static_cast<void>(relocatedInvocation->Materialize(*relocatedInvocation->Capture(drawnMemory.MakeRuntime(drawn.context.userData, drawn.shader.codeAddress))));
    auto relocatedProbe = relocatedRequest;
    relocatedProbe.layout.pushConstantSizeBytes = 0u;
    ShaderPreparationContext relocatedPreparation;
    static_cast<void>(PrepareShader(relocatedProbe, &relocatedPreparation));
    require(relocatedPreparation.ResourcePrograms() == 1u, "a plan reload retained full IR after the prepared artifact served a relocated push layout");

    RequestMemoryView registeredMemory(registeredRequest.context.memory);
    const auto runtimeCapture = CaptureResources(registeredRequest, registeredMemory.MakeRuntime(registeredRequest.context.userData, registeredRequest.shader.codeAddress), *registeredHandle);
    const auto beforeKeep = ShaderDiskCache::Totals();
    ReleaseUndrawnResourcePlan(*registeredHandle);
    require(GetResourcePlan(registeredRequest) == runtimeCapture->plan && ShaderDiskCache::Totals().planHits == beforeKeep.planHits, "a runtime-captured plan was released");
    const auto covers = [&](const std::function<bool(const IrResourcePlan&)>& predicate) {
        return std::any_of(plans.begin(), plans.end(), [&](const std::shared_ptr<const IrResourcePlan>& plan) { return predicate(*plan); });
    };
    require(covers([](const IrResourcePlan& plan) { return std::any_of(plan.descriptorSources.begin(), plan.descriptorSources.end(), [](const DescriptorSource& source) { return source.tableColumn.has_value() && source.tableColumn->keyDomains.empty(); }); }), "no fixture plans a whole image table");
    require(covers([](const IrResourcePlan& plan) { return std::any_of(plan.descriptorSources.begin(), plan.descriptorSources.end(), [](const DescriptorSource& source) { return source.tableColumn.has_value() && !source.tableColumn->keyDomains.empty(); }); }), "no fixture plans an image table with a key domain");
    require(covers([](const IrResourcePlan& plan) { return std::any_of(plan.descriptorSources.begin(), plan.descriptorSources.end(), [](const DescriptorSource& source) { return source.tableColumn.has_value() && source.tableColumn->address; }); }), "no fixture plans an image table through a pointer");
    require(covers([](const IrResourcePlan& plan) { return std::any_of(plan.descriptorSources.begin(), plan.descriptorSources.end(), [](const DescriptorSource& source) { return source.tableColumn.has_value() && source.tableColumn->selected; }); }), "no fixture plans a selected image table record");
    require(covers([](const IrResourcePlan& plan) { return std::any_of(plan.compact.conditions.begin(), plan.compact.conditions.end(), [](std::uint32_t condition) { return condition != CompactResourcePlan::NoValue; }); }), "no fixture plans a control-flow condition");
    require(covers([](const IrResourcePlan& plan) { return std::any_of(plan.compact.values.begin(), plan.compact.values.end(), [](const CompactPlanValue& value) { return value.opcode == IrOpcode::Phi; }); }), "no fixture plans a phi");
    require(covers([](const IrResourcePlan& plan) { return !plan.guardedSrtSlots.empty(); }), "no fixture plans a guarded SRT read");
    require(covers([](const IrResourcePlan& plan) { return std::any_of(plan.pureFlatSlots.begin(), plan.pureFlatSlots.end(), [](std::uint8_t pure) { return pure != 0u; }); }), "no fixture plans a pure flat slot");
}

void verifyPlanBudget() {
    auto base = planFixtures().front();
    base.waveSize = 32u;
    std::vector<PlanFixture> fixtures;
    for (std::uint32_t index = 0; index < 4u; ++index) {
        auto fixture = base;
        fixture.code.insert(fixture.code.begin(), 0xbf800006u + index);
        fixture.codeAddress += 0x1000u * (index + 1u);
        fixtures.push_back(std::move(fixture));
    }
    const auto planOf = [&](std::size_t index) { return GetResourcePlan(fixtures[index].Request(true)); };
    SetResourcePlanBudget(1u);
    SetResourcePlanBudget(0u);
    std::vector<std::uint64_t> sizes;
    std::vector<std::vector<std::byte>> encoded;
    for (std::size_t index = 0; index < fixtures.size(); ++index) {
        const auto before = ResourcePlanTotals();
        const auto plan = planOf(index);
        const auto after = ResourcePlanTotals();
        const bool keepIr = std::getenv("APS5_VERIFY_SRT_COMPACT") != nullptr;
        const bool storageOk = keepIr ? (plan->compact.values.empty() || plan->valueStorage.Size() != 0u) : (plan->valueStorage.Size() == 0u && plan->blockStorage.empty());
        require(after.heldPlans == before.heldPlans + 1u && storageOk && after.heldBytes > before.heldBytes + plan->compact.values.size() * sizeof(CompactPlanValue), "plan budget: a loaded plan was not accounted with its compact values");
        sizes.push_back(after.heldBytes - before.heldBytes);
        encoded.push_back(encodedPlan(*plan));
    }
    ShaderDiskCache::Flush();
    static_cast<void>(planOf(0));
    const auto beforeTrim = ResourcePlanTotals();
    const auto budget = ((beforeTrim.heldBytes - sizes[1] - sizes[2] + std::min(sizes[1], sizes[2]) / 2u) / 3u + 1u) * 4u;
    SetResourcePlanBudget(budget);
    const auto afterTrim = ResourcePlanTotals();
    require(afterTrim.evictions == beforeTrim.evictions + 2u && afterTrim.heldBytes == beforeTrim.heldBytes - sizes[1] - sizes[2] && afterTrim.heldBytes <= budget / 4u * 3u, "plan budget: the trim did not drop exactly the two least recently used plans down to three quarters of the budget");
    const auto residentDisk = ShaderDiskCache::Totals();
    static_cast<void>(planOf(3));
    static_cast<void>(planOf(0));
    require(ShaderDiskCache::Totals().planHits == residentDisk.planHits && ResourcePlanTotals().reloads == afterTrim.reloads, "plan budget: a recently used plan was evicted");
    const auto beforeReload = ShaderDiskCache::Totals();
    const auto reloaded = planOf(1);
    const auto afterReload = ShaderDiskCache::Totals();
    require(afterReload.planHits == beforeReload.planHits + 1u && afterReload.planMisses == beforeReload.planMisses && afterReload.planWrites == beforeReload.planWrites, "plan budget: an evicted plan did not reload as a disk cache hit without a new write");
    require(ResourcePlanTotals().reloads == afterTrim.reloads + 1u && encodedPlan(*reloaded) == encoded[1], "plan budget: the reloaded plan differs from the evicted one");
    SetResourcePlanBudget(0u);
    static_cast<void>(planOf(2));
    static_cast<void>(planOf(3));
    const auto owned = planOf(0);
    const auto beforeOwned = ResourcePlanTotals();
    SetResourcePlanBudget(1u);
    const auto afterOwned = ResourcePlanTotals();
    require(afterOwned.evictions >= beforeOwned.evictions + 2u && afterOwned.heldPlans >= 2u, "plan budget: a budget of one byte did not evict the unowned plans or evicted the owned ones");
    const auto beforeOwnedHits = ShaderDiskCache::Totals().planHits;
    require(planOf(0) == owned && planOf(1) == reloaded && ShaderDiskCache::Totals().planHits == beforeOwnedHits, "plan budget: a plan with another owner was evicted");
    SetResourcePlanBudget(0u);
    auto preparedFixture = base;
    preparedFixture.code.insert(preparedFixture.code.begin(), 0xbf80000au);
    preparedFixture.codeAddress += 0x10000u;
    const auto preparedRequest = preparedFixture.Request(true);
    const auto preparedHandle = PrepareShader(preparedRequest);
    auto drawn = preparedRequest;
    drawn.layout.pushConstantOffsetBytes = 16u;
    drawn.layout.pushConstantSizeBytes = 112u;
    const auto invocation = PreparedShaderInvocation::TryCreate(drawn, preparedHandle);
    require(invocation.has_value(), "plan budget: the prepared artifact refused a relocated push layout");
    RequestMemoryView drawnMemory(drawn.context.memory);
    static_cast<void>(invocation->Capture(drawnMemory.MakeRuntime(drawn.context.userData, drawn.shader.codeAddress)));
    ShaderDiskCache::Flush();
    const auto beforePreparedTrim = ResourcePlanTotals();
    SetResourcePlanBudget(1u);
    require(ResourcePlanTotals().evictions > beforePreparedTrim.evictions, "plan budget: the captured plan of a prepared shader was not evicted");
    const auto beforePrepared = ShaderDiskCache::Totals();
    static_cast<void>(invocation->Capture(drawnMemory.MakeRuntime(drawn.context.userData, drawn.shader.codeAddress)));
    const auto afterPrepared = ShaderDiskCache::Totals();
    require(afterPrepared.planHits == beforePrepared.planHits + 1u && afterPrepared.planMisses == beforePrepared.planMisses && afterPrepared.planWrites == beforePrepared.planWrites && afterPrepared.misses == beforePrepared.misses && afterPrepared.writes == beforePrepared.writes && ResourcePlanTotals().reloads == beforePreparedTrim.reloads + 1u, "plan budget: a prepared shader's evicted plan did not reload from its own disk cache entry");
    SetResourcePlanBudget(0u);
}

void verifySharedPlanBudget() {
    auto base = planFixtures().front();
    base.waveSize = 32u;
    base.codeAddress += 0x30000u;
    std::vector<PlanFixture> fixtures;
    for (std::uint32_t index = 0; index < 2u; ++index) {
        auto fixture = base;
        fixture.code.insert(fixture.code.begin(), 0xbf800001u + index);
        fixtures.push_back(std::move(fixture));
    }
    const auto planOf = [&](std::size_t index) { return GetResourcePlan(fixtures[index].Request(true)); };
    SetResourcePlanBudget(0u);
    const auto encoded = encodedPlan(*planOf(0));
    require(encodedPlan(*planOf(1)) == encoded, "shared plan budget: the two sources did not build the same plan");
    ShaderDiskCache::Flush();
    SetResourcePlanBudget(1u);
    SetResourcePlanBudget(0u);
    auto first = planOf(0);
    auto second = planOf(1);
    require(first == second, "shared plan budget: the two sources did not receive one shared plan from the disk cache");
    const auto heldHits = ShaderDiskCache::Totals().planHits;
    SetResourcePlanBudget(1u);
    require(planOf(0) == first && planOf(1) == first && ShaderDiskCache::Totals().planHits == heldHits, "shared plan budget: a shared plan that a caller holds was evicted");
    SetResourcePlanBudget(0u);
    first.reset();
    second.reset();
    const auto beforeTrim = ResourcePlanTotals();
    SetResourcePlanBudget(1u);
    const auto afterTrim = ResourcePlanTotals();
    require(afterTrim.evictions == beforeTrim.evictions + 2u && afterTrim.heldPlans + 2u == beforeTrim.heldPlans, "shared plan budget: a plan shared by two idle sources was not evicted from both");
    SetResourcePlanBudget(0u);
    const auto beforeReload = ShaderDiskCache::Totals();
    const auto reloadedFirst = planOf(0);
    const auto reloadedSecond = planOf(1);
    const auto afterReload = ShaderDiskCache::Totals();
    require(afterReload.planHits == beforeReload.planHits + 2u && afterReload.planMisses == beforeReload.planMisses && afterReload.planWrites == beforeReload.planWrites && ResourcePlanTotals().reloads == afterTrim.reloads + 2u, "shared plan budget: the evicted shared plan did not reload from the disk cache without a miss or a write");
    require(reloadedFirst == reloadedSecond && encodedPlan(*reloadedFirst) == encoded, "shared plan budget: the reloaded sources do not share the plan they held before");
}

void verifyQueuedPlanWrite() {
    auto fixture = planFixtures().front();
    fixture.waveSize = 32u;
    fixture.code.insert(fixture.code.begin(), 0xbf800003u);
    fixture.codeAddress += 0x40000u;
    SetResourcePlanBudget(0u);
    ShaderDiskCache::Flush();
    const auto filler = GetResourcePlan(planFixtures().front().Request(true));
    constexpr std::uint32_t fillers = 4096u;
    const auto writesBefore = ShaderDiskCache::Totals().planWrites;
    for (std::uint32_t index = 0; index < fillers; ++index) ShaderDiskCache::StorePlan(std::vector<std::byte>(16u, std::byte{0x5a}), filler);
    static_cast<void>(GetResourcePlan(fixture.Request(true)));
    const auto beforeTrim = ResourcePlanTotals();
    SetResourcePlanBudget(1u);
    const auto trimmed = ShaderDiskCache::Totals();
    require(trimmed.planWrites < writesBefore + fillers + 1u, "queued plan write: the writer emptied its queue before the trim, so the plan's write was not pending");
    auto held = GetResourcePlan(fixture.Request(true));
    require(ShaderDiskCache::Totals().planMisses == trimmed.planMisses && ResourcePlanTotals().reloads == beforeTrim.reloads, "queued plan write: a plan whose disk write was still queued was evicted and missed on its next use");
    SetResourcePlanBudget(0u);
    held.reset();
    ShaderDiskCache::Flush();
    SetResourcePlanBudget(1u);
    SetResourcePlanBudget(0u);
    const auto beforeReload = ShaderDiskCache::Totals();
    static_cast<void>(GetResourcePlan(fixture.Request(true)));
    const auto afterReload = ShaderDiskCache::Totals();
    require(afterReload.planHits == beforeReload.planHits + 1u && afterReload.planMisses == beforeReload.planMisses && afterReload.planWrites == beforeReload.planWrites, "queued plan write: the plan evicted after its write finished did not reload as a disk cache hit");
}

void verifyPlanReport() {
    auto fixture = planFixtures().front();
    fixture.waveSize = 32u;
    fixture.code.insert(fixture.code.begin(), 0xbf800004u);
    fixture.codeAddress += 0x50000u;
    SetResourcePlanBudget(0u);
    static_cast<void>(GetResourcePlan(fixture.Request(true)));
    ShaderDiskCache::Flush();
    static_cast<void>(TakeResourcePlanInterval());
    const auto before = ResourcePlanTotals();
    ResourcePlanInterval overlapping;
    std::future<void> next;
    SetResourcePlanReportHook([&] {
        SetResourcePlanBudget(1u);
        SetResourcePlanBudget(0u);
        static_cast<void>(GetResourcePlan(fixture.Request(true)));
        next = std::async(std::launch::async, [&] { overlapping = TakeResourcePlanInterval(); });
        static_cast<void>(next.wait_for(std::chrono::milliseconds(250)));
    });
    const auto delayed = TakeResourcePlanInterval();
    next.get();
    const auto after = ResourcePlanTotals();
    const auto evicted = after.evictions - before.evictions;
    const auto reloaded = after.reloads - before.reloads;
    require(evicted != 0u && reloaded == 1u, "plan report: the delayed reporter's hook did not evict and reload a plan");
    require(delayed.evictions <= evicted && overlapping.evictions <= evicted && delayed.evictions + overlapping.evictions == evicted && delayed.reloads <= reloaded && overlapping.reloads <= reloaded && delayed.reloads + overlapping.reloads == reloaded, "plan report: a reporter delayed past the next interval counted it twice or underflowed");
    const auto later = TakeResourcePlanInterval();
    require(later.evictions == 0u && later.reloads == 0u, "plan report: the interval after two overlapping reporters is not empty");
}

void verifyPlanKey() {
    auto fixtures = planFixtures();
    auto& fixture = fixtures[1];
    const auto planKey = [&](const std::function<void(RecompileRequest&)>& change, std::uint32_t hostSubgroupSize = 32u) {
        auto request = fixture.Request(true);
        change(request);
        std::vector<std::byte> key;
        ShaderDiskCache::BuildPlanKey(request, hostSubgroupSize, key);
        return key;
    };
    const auto key = planKey([](RecompileRequest&) {});
    require(planKey([](RecompileRequest&) {}) == key, "the plan key is not deterministic");
    std::vector<std::byte> variantKey;
    ShaderDiskCache::BuildKey(fixture.Request(true), 32u, variantKey);
    require(variantKey != key && ShaderDiskCache::EntryName(variantKey) != ShaderDiskCache::EntryName(key), "the plan and the compiled variant share an entry");
    require(planKey([](RecompileRequest& request) { request.layout = {1u, 4u, 16u, 64u}; }) == key, "the binding layout changed the plan key");
    require(planKey([](RecompileRequest& request) { request.shader.codeAddress += 0x1000u; request.context.memory = {}; }) == key, "the code address or the memory changed the plan key");
    auto userData = fixture.userData;
    userData[0] ^= 0x100u;
    require(planKey([&](RecompileRequest& request) { request.context.userData = userData; }) == key, "user data values changed the plan key");
    const auto original = fixture.code;
    for (std::size_t word = 0; word < original.size(); ++word) {
        for (std::uint32_t bit = 0; bit < 32u; ++bit) {
            fixture.code = original;
            fixture.code[word] ^= 1u << bit;
            require(planKey([](RecompileRequest&) {}) != key, "the plan key ignores code word " + std::to_string(word) + " bit " + std::to_string(bit));
        }
    }
    fixture.code = original;
    fixture.code.push_back(0xbf810000u);
    require(planKey([](RecompileRequest&) {}) != key, "the plan key ignores an appended code word");
    fixture.code = original;
    require(planKey([](RecompileRequest&) {}, 64u) != key, "the plan key ignores the host subgroup size");
    require(planKey([](RecompileRequest& request) { request.target.subgroupSize = 64u; }) != key, "the plan key ignores the target");
    require(planKey([](RecompileRequest& request) { request.target.srgbDecodeFormats = 2u; }) != key, "the plan key ignores the sRGB formats decoded in the shader");
    require(planKey([](RecompileRequest& request) { request.context.waveSize = 64u; request.context.compute->numThreads[0] = 64u; }) != key, "the plan key ignores the wave size");
    require(planKey([](RecompileRequest& request) { request.context.floatMode = ShaderFloatMode{0xc0u, true, false, false}; }) != key, "the plan key ignores the float mode");
}

void appendWords(std::vector<std::byte>& out, std::span<const std::uint32_t> words) {
    const auto count = static_cast<std::uint64_t>(words.size());
    const auto countBytes = std::as_bytes(std::span(&count, 1));
    out.insert(out.end(), countBytes.begin(), countBytes.end());
    const auto bytes = std::as_bytes(words);
    out.insert(out.end(), bytes.begin(), bytes.end());
}

void appendSnapshot(std::vector<std::byte>& out, const ResourceCapture& capture) {
    const auto& snapshot = capture.snapshot;
    for (const auto* values : {&snapshot.buffers, &snapshot.images, &snapshot.samplers}) {
        std::vector<std::uint32_t> words;
        for (const auto& value : *values) {
            words.push_back(value.dwordCount);
            words.insert(words.end(), value.dwords.begin(), value.dwords.end());
        }
        appendWords(out, words);
    }
    appendWords(out, snapshot.flattenedSrt);
    appendWords(out, snapshot.userData);
    const auto& fill = snapshot.uniformFill;
    appendWords(out, std::vector<std::uint32_t>{static_cast<std::uint32_t>(fill.kind), fill.resource, fill.groupStride[0], fill.groupStride[1], fill.groupStride[2], fill.words, fill.value, snapshot.nullRootReads});
    std::vector<std::uint32_t> poison;
    for (const auto& entry : snapshot.srtPoison) poison.insert(poison.end(), {entry.slot, entry.pc, static_cast<std::uint32_t>(entry.address), static_cast<std::uint32_t>(entry.address >> 32u)});
    appendWords(out, poison);
    std::vector<std::uint32_t> leaves{capture.readTrace.leafSlot};
    for (const auto& [slot, address] : capture.readTrace.leaves) leaves.insert(leaves.end(), {slot, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u)});
    appendWords(out, leaves);
    std::vector<std::uint32_t> reads;
    for (const auto address : capture.readTrace.otherReads) reads.insert(reads.end(), {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u)});
    appendWords(out, reads);
}

std::vector<std::vector<std::byte>> preparedOutputs(std::vector<PlanFixture>& fixtures, std::vector<std::shared_ptr<const IrResourcePlan>>* plans = nullptr) {
    std::vector<std::vector<std::byte>> outputs;
    for (auto& fixture : fixtures) {
        const auto request = fixture.Request(true);
        const auto handle = PrepareShader(request);
        RequestMemoryView view(request.context.memory);
        const auto capture = CaptureResources(request, view.MakeRuntime(request.context.userData, request.shader.codeAddress), *handle);
        const auto result = MaterializeShader(request, *capture, *handle);
        std::vector<std::byte> bytes;
        appendWords(bytes, GetPreparedArtifact(*handle).spirv.Words());
        ShaderDiskCache::EncodeResult(*result, bytes);
        appendSnapshot(bytes, *capture);
        require(ShaderDiskCache::EncodePlan(*capture->plan, bytes), fixture.name + ": the captured plan does not encode");
        if (plans != nullptr) plans->push_back(capture->plan);
        outputs.push_back(std::move(bytes));
    }
    return outputs;
}

std::filesystem::path planOutputPath(std::size_t index) {
    return ShaderCacheDirectory() / "plan-outputs" / ("fixture-" + std::to_string(index) + ".bin");
}

std::filesystem::path planEntryPath(PlanFixture& fixture) {
    std::vector<std::byte> key;
    ShaderDiskCache::BuildPlanKey(fixture.Request(true), 32u, key);
    return ShaderDiskCache::EntryDirectory() / ShaderDiskCache::EntryName(key);
}

int runPlanLoadingProcess(std::string_view mode) {
    if (mode == "--load-plan-switch") setEnvironment("APS5_TRACE_IMAGE_TABLE", "1");
    if (mode == "--load-plan-zstd-off") setEnvironment("APS5_NO_SHADER_CACHE_ZSTD", "1");
    if (mode == "--load-plan-off") setEnvironment("APS5_NO_PERF_DISK_PLANS", "1");
    if (mode == "--load-plan-reuse-off") {
        setEnvironment("APS5_NO_TABLE_SNAPSHOT_REUSE", "1");
        setEnvironment("APS5_NO_TABLE_RESOLUTION_REUSE", "1");
    }
    auto fixtures = planFixtures();
    const auto count = fixtures.size();
    std::vector<std::shared_ptr<const IrResourcePlan>> plans;
    const auto outputs = preparedOutputs(fixtures, &plans);
    ShaderDiskCache::Flush();
    const auto totals = ShaderDiskCache::Totals();
    const auto builds = FrontEndBuilds();
    const auto counts = " (front end builds " + std::to_string(builds) + ", plan hits " + std::to_string(totals.planHits) + ", plan misses " + std::to_string(totals.planMisses) + ", plan load failures " + std::to_string(totals.planLoadFailures) + ", variant hits " + std::to_string(totals.hits) + ", variant misses " + std::to_string(totals.misses) + ")";
    if (mode == "--load-plan-switch") {
        require(builds == count && totals.planHits == 0u && totals.planMisses == count && totals.misses == count, "another switch value reused stored plans or variants" + counts);
        std::cout << "a process with another switch value rebuilt all " << count << " plans\n";
        return 0;
    }
    if (mode == "--load-plan" || mode == "--load-plan-zstd-off") {
        require(builds == 0u && totals.planHits == count && totals.planMisses == 0u && totals.planLoadFailures == 0u && totals.hits == count && totals.misses == 0u, "the second process ran the front end" + counts);
    } else if (mode == "--load-plan-reuse-off") {
        require(builds == 0u && totals.planHits == count && totals.planMisses == 0u && totals.planLoadFailures == 0u && totals.hits == count && totals.misses == 0u, "turning the image table reuse off changed the stored plan or variant keys" + counts);
    } else if (mode == "--load-plan-off") {
        require(builds == count && totals.planHits == 0u && totals.planMisses == 0u && totals.planWrites == 0u && totals.hits == count && totals.misses == 0u, "APS5_NO_PERF_DISK_PLANS=1 used the stored plans or missed the stored variants" + counts);
    } else {
        require(builds == 1u && totals.planHits == count - 1u && totals.planLoadFailures == 1u && totals.planWrites == 1u && totals.hits == count && totals.misses == 0u, "the damaged plan was not rejected and rebuilt alone" + counts);
    }
    for (std::size_t index = 0; index < count; ++index) {
        std::vector<std::byte> expected;
        require(ReadWholeFile(planOutputPath(index), expected), "cannot read the first process's output for " + fixtures[index].name);
        require(outputs[index] == expected, fixtures[index].name + ": the SPIR-V, bindings, push constants, snapshot or plan differ from the first process");
    }
    if (mode == "--load-plan") {
        auto changed = planFixtures();
        auto& fixture = changed.front();
        fixture.code.insert(fixture.code.end() - 1, 0xbf800000u);
        const auto request = fixture.Request(true);
        static_cast<void>(PrepareShader(request));
        const auto after = ShaderDiskCache::Totals();
        require(FrontEndBuilds() == 1u && after.planHits == count && after.planMisses == 1u, "a changed code word reused a stored plan");
        std::cout << "second process prepared " << count << " shaders from stored plans without running the front end\n";
    } else if (mode == "--load-plan-reuse-off") {
        std::cout << "with the image table reuse off, a process loaded all " << count << " stored plans and variants with the same output\n";
    } else if (mode == "--load-plan-off") {
        std::cout << "APS5_NO_PERF_DISK_PLANS=1 ran the front end for all " << count << " shaders with the same output\n";
    } else {
        std::cout << "a damaged plan entry was rejected, rebuilt and stored again with the same output\n";
    }
    for (std::size_t index = 0; index < count; ++index) {
        const auto fresh = GetResourcePlan(fixtures[index].Request(false));
        require(samePlan(*plans[index], *fresh), fixtures[index].name + ": the plan this process used differs from the plan its front end builds");
    }
    ShaderDiskCache::Flush();
    return 0;
}

void verifyPlanAcrossProcesses(const std::filesystem::path& self) {
    auto fixtures = planFixtures();
    const auto builds = FrontEndBuilds();
    const auto before = ShaderDiskCache::Totals();
    const auto outputs = preparedOutputs(fixtures);
    ShaderDiskCache::Flush();
    const auto after = ShaderDiskCache::Totals();
    require(FrontEndBuilds() - builds == fixtures.size() && after.planMisses - before.planMisses == fixtures.size() && after.planWrites - before.planWrites == fixtures.size(), "the first process did not build and store every plan");
    std::filesystem::create_directories(planOutputPath(0).parent_path());
    for (std::size_t index = 0; index < outputs.size(); ++index) require(WriteFileAtomically(planOutputPath(index), outputs[index]), "cannot write the first process's output");
    auto refused = fixtures[1];
    refused.codeAddress = 0x200000u;
    refused.code = {0xf40c0200u};
    bool threw = false;
    try {
        static_cast<void>(PrepareShader(refused.Request(true)));
    } catch (const std::runtime_error&) {
        threw = true;
    }
    ShaderDiskCache::Flush();
    require(threw && ShaderDiskCache::Totals().planWrites == after.planWrites && !std::filesystem::exists(planEntryPath(refused)), "a plan the front end refused was stored");
    std::uintmax_t planBytes = 0;
    for (auto& fixture : fixtures) planBytes += std::filesystem::file_size(planEntryPath(fixture));
    std::cout << fixtures.size() << " plan entries, " << planBytes / fixtures.size() << " bytes per entry on average\n";
    const auto run = [&](const char* mode) {
        require(RunSelf(self, mode) == 0, std::string("the process ") + mode + " failed");
    };
    run("--load-plan-zstd-off");
    run("--load-plan");
    run("--load-plan-off");
    run("--load-plan-reuse-off");
    std::vector<std::byte> entry;
    const auto damaged = planEntryPath(fixtures.front());
    require(ReadWholeFile(damaged, entry), "cannot read a stored plan entry");
    entry[entry.size() / 2] ^= std::byte{0x20};
    require(WriteFileAtomically(damaged, entry), "cannot damage a stored plan entry");
    run("--load-plan-corrupt");
    std::vector<std::byte> rewritten;
    std::vector<std::byte> key;
    ShaderDiskCache::BuildPlanKey(fixtures.front().Request(true), 32u, key);
    IrResourcePlan plan;
    require(ReadWholeFile(damaged, rewritten) && ShaderDiskCache::DecodePlanEntry(rewritten, key, plan) == ShaderDiskCache::LoadStatus::Loaded, "the rebuilt plan was not stored again");
    run("--load-plan-switch");
}

void restampFormat(std::vector<std::byte>& file, std::span<const std::byte> key, std::uint32_t format) {
    std::memcpy(file.data() + HeaderFormatOffset, &format, sizeof(format));
    resealHeader(file, key);
}

void scramblePayload(std::vector<std::byte>& file, std::span<const std::byte> key) {
    std::uint64_t fixedBytes = 0;
    std::memcpy(&fixedBytes, file.data() + HeaderFixedBytesOffset, sizeof(fixedBytes));
    const auto payload = (entryFixedOffset(key.size()) + static_cast<std::size_t>(fixedBytes) + 7u) / 8u * 8u;
    for (auto index = payload; index < file.size(); ++index) file[index] = static_cast<std::byte>(index * 37u + 11u);
}

void restampFrontVersion(std::vector<std::byte>& file, std::span<const std::byte> key, std::uint64_t frontVersion) {
    require(file.size() >= HeaderBytes + key.size(), "the entry is shorter than its header and key");
    std::memcpy(file.data() + HeaderFrontVersionOffset, &frontVersion, sizeof(frontVersion));
    resealHeader(file, key);
}

void damageFixedWord(std::vector<std::byte>& file, std::span<const std::byte> key, bool refreshHash) {
    file[entryFixedOffset(key.size()) + entryFixedBytes(file) - 1u] ^= std::byte{1};
    if (refreshHash) resealFixed(file, key);
}

void verifyFrontEndVersions() {
    using namespace ShaderRecompiler::ShaderDiskCache;
    require(SourceVersion() == SourceVersionFor(Generated::FinalStepVersion, NanSpeculation(), ExactF32Arithmetic()), "the folder version is not derived from the final step's version alone");
    require(SourceVersionFor(Generated::FinalStepVersion ^ 1u, NanSpeculation(), ExactF32Arithmetic()) != SourceVersion(), "a final step version change keeps the folder");
    require(EntryDirectory().filename().string() == [] { char text[17]; std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(SourceVersion())); return std::string(text); }(), "the entry folder is not named by the final step's version");
    require(FrontVersion() == Generated::FrontVersion && BuildVersion() != SourceVersion() && BuildVersion() != FrontVersion(), "the front-end and journal versions are not distinct from the folder version");

    SampleRequest sample;
    const auto key = sample.Key();
    auto variant = sampleVariant();
    variant.finalStepInput = {0x1111u, 0x2222u};
    const auto current = EncodeEntry(key, variant);
    CompiledVariant decoded;
    require(DecodeEntry(current, key, decoded) == LoadStatus::Loaded && decoded.finalStepInput == variant.finalStepInput, "an entry does not keep its final step input");
    const auto older = EncodeEntry(key, variant, FrontVersion() ^ 0x5au);
    CompiledVariant stale;
    require(DecodeEntry(older, key, stale) == LoadStatus::Stale, "an entry from another front end is not stale");
    require(stale.finalStepInput == variant.finalStepInput && stale.artifact.spirv == variant.artifact.spirv, "a stale entry does not offer its final SPIR-V and input");
    auto restamped = current;
    restampFrontVersion(restamped, key, FrontVersion() ^ 0x5au);
    require(DecodeEntry(restamped, key, stale) == LoadStatus::Stale, "restamping the front-end version does not make an entry stale");
    auto forged = current;
    const auto other = FrontVersion() ^ 0x5au;
    std::memcpy(forged.data() + HeaderFrontVersionOffset, &other, sizeof(other));
    require(DecodeEntry(forged, key, stale) == LoadStatus::Rejected, "an entry whose front-end version was damaged is not rejected");
    auto resealed = older;
    damageFixedWord(resealed, key, true);
    require(DecodeEntry(resealed, key, stale) == LoadStatus::Rejected, "a stale entry whose words do not match its seal is offered for reuse");
    auto damagedFixed = older;
    damageFixedWord(damagedFixed, key, false);
    require(DecodeEntry(damagedFixed, key, stale) == LoadStatus::Rejected, "a stale entry with a damaged fixed part is offered for reuse");
    auto truncatedFixed = older;
    truncatedFixed.resize(entryFixedOffset(key.size()) + 20u);
    require(DecodeEntry(truncatedFixed, key, stale) == LoadStatus::Rejected, "a stale entry cut inside its fixed part is offered for reuse");
    auto otherLayout = older;
    restampHeaderField(otherLayout, key, HeaderLayoutOffset, static_cast<std::uint32_t>(EntryLayoutVersion + 1u));
    require(DecodeEntry(otherLayout, key, stale) == LoadStatus::Rejected, "an entry of another fixed layout is read");
    auto beforeSplit = current;
    restampHeaderField(beforeSplit, key, HeaderMagicOffset, static_cast<std::uint32_t>(0x43535041u));
    require(DecodeEntry(beforeSplit, key, stale) == LoadStatus::Rejected, "an entry with the magic of the format before the split is read");
    const auto otherFormat = EncodeEntryAt(key, variant, FrontVersion(), FormatVersion - 1u);
    require(DecodeEntry(otherFormat, key, stale) == LoadStatus::Stale && stale.finalStepInput == variant.finalStepInput && stale.artifact.spirv == variant.artifact.spirv, "an entry of another metadata format does not offer its final SPIR-V and input");
    auto unreadable = otherFormat;
    scramblePayload(unreadable, key);
    require(DecodeEntry(unreadable, key, stale) == LoadStatus::Stale && stale.artifact.spirv == variant.artifact.spirv, "an entry of another metadata format is read past its fixed part");
    auto otherFormatDamaged = otherFormat;
    damageFixedWord(otherFormatDamaged, key, false);
    require(DecodeEntry(otherFormatDamaged, key, stale) == LoadStatus::Rejected, "an entry of another metadata format with a damaged fixed part is offered for reuse");
    auto otherFormatResealed = otherFormat;
    damageFixedWord(otherFormatResealed, key, true);
    require(DecodeEntry(otherFormatResealed, key, stale) == LoadStatus::Rejected, "an entry of another metadata format whose words do not match its seal is offered for reuse");
    auto formatForged = current;
    const auto previousFormat = FormatVersion - 1u;
    std::memcpy(formatForged.data() + HeaderFormatOffset, &previousFormat, sizeof(previousFormat));
    require(DecodeEntry(formatForged, key, stale) == LoadStatus::Rejected, "an entry whose metadata format was damaged is not rejected");

    auto fixture = planFixtures().front();
    fixture.code.insert(fixture.code.begin(), 0xbf800001u);
    std::vector<std::byte> planKey;
    BuildPlanKey(fixture.Request(true), 32u, planKey);
    planKey.push_back(std::byte{0x7e});
    const auto plan = GetResourcePlan(fixture.Request(true));
    const auto planEntry = EncodePlanEntry(planKey, *plan);
    require(!planEntry.empty(), "an empty plan does not encode");
    IrResourcePlan loadedPlan;
    require(DecodePlanEntry(planEntry, planKey, loadedPlan) == LoadStatus::Loaded, "a current plan entry does not load");
    auto stalePlan = planEntry;
    restampFrontVersion(stalePlan, planKey, FrontVersion() ^ 0x5au);
    require(DecodePlanEntry(stalePlan, planKey, loadedPlan) == LoadStatus::Stale, "a plan entry from another front end is not stale");
    const auto planPath = EntryDirectory() / EntryName(planKey);
    require(WriteFileAtomically(planPath, stalePlan), "cannot write the stale plan entry");
    const auto beforePlan = Totals();
    require(!LoadPlan(planKey, loadedPlan), "a plan entry from another front end loads");
    require(Totals().planMisses == beforePlan.planMisses + 1 && Totals().planLoadFailures == beforePlan.planLoadFailures, "a plan entry from another front end was not a miss");
    auto formatPlan = planEntry;
    restampFormat(formatPlan, planKey, FormatVersion - 1u);
    require(DecodePlanEntry(formatPlan, planKey, loadedPlan) == LoadStatus::Stale, "a plan entry of another metadata format is not stale");
    require(WriteFileAtomically(planPath, formatPlan), "cannot write the plan entry of another format");
    require(!LoadPlan(planKey, loadedPlan) && Totals().planMisses == beforePlan.planMisses + 2 && Totals().planLoadFailures == beforePlan.planLoadFailures, "a plan entry of another metadata format was not a miss");

    const std::vector<std::byte> specializedKey{std::byte{0x73}, std::byte{0x70}, std::byte{0x65}, std::byte{0x63}, std::byte{0x7e}};
    const std::vector<std::uint32_t> specializedWords{0x07230203u, 0x00010600u, 0u, 16u, 0u, 0x00020011u, 3u};
    StoreSpecialized(specializedKey, specializedWords);
    Flush();
    SharedSpirv loadedWords;
    require(LoadSpecialized(specializedKey, loadedWords) && loadedWords == specializedWords, "the specialized fixture does not load");
    loadedWords = SharedSpirv{};
    const auto fullKey = StoredSpecializedKey(specializedKey);
    const auto specializedPath = EntryDirectory() / EntryName(fullKey);
    std::vector<std::byte> specializedFile;
    require(ReadWholeFile(specializedPath, specializedFile), "cannot read the specialized fixture back");
    restampFrontVersion(specializedFile, fullKey, FrontVersion() ^ 0x5au);
    require(WriteFileAtomically(specializedPath, specializedFile), "cannot write the stale specialized entry");
    const auto beforeSpecialized = Totals();
    require(!LoadSpecialized(specializedKey, loadedWords), "a specialized module from another front end loads");
    require(Totals().specializedLoadFailures == beforeSpecialized.specializedLoadFailures, "a specialized module from another front end was rejected");
    SpirvContentHash storedInput;
    require(FindSpecialized(specializedKey, loadedWords, storedInput) == LoadStatus::Stale && loadedWords == specializedWords, "a specialized module from another front end does not offer its words");
    loadedWords = SharedSpirv{};
    StoreSpecialized(specializedKey, specializedWords, {0x77u, 0x88u});
    Flush();
    require(ReadWholeFile(specializedPath, specializedFile), "cannot read the specialized entry with an input hash back");
    restampFrontVersion(specializedFile, fullKey, FrontVersion() ^ 0x5au);
    require(WriteFileAtomically(specializedPath, specializedFile), "cannot write the specialized entry with an input hash");
    require(FindSpecialized(specializedKey, loadedWords, storedInput) == LoadStatus::Stale && storedInput == SpirvContentHash{0x77u, 0x88u} && loadedWords == specializedWords, "a stale specialized module does not offer its input hash");
    loadedWords = SharedSpirv{};
    auto formatSpecialized = specializedFile;
    restampFrontVersion(formatSpecialized, fullKey, FrontVersion());
    restampFormat(formatSpecialized, fullKey, FormatVersion - 1u);
    require(WriteFileAtomically(specializedPath, formatSpecialized), "cannot write the specialized entry of another format");
    require(FindSpecialized(specializedKey, loadedWords, storedInput) == LoadStatus::Stale && storedInput == SpirvContentHash{0x77u, 0x88u} && loadedWords == specializedWords, "a specialized module of another metadata format is not offered for reuse");
    loadedWords = SharedSpirv{};
    damageFixedWord(specializedFile, fullKey, true);
    require(WriteFileAtomically(specializedPath, specializedFile), "cannot write the damaged specialized entry");
    require(FindSpecialized(specializedKey, loadedWords, storedInput) == LoadStatus::Rejected, "a stale specialized module whose words do not match its seal is offered");
}

class ScopedEnvironment {
public:
    ScopedEnvironment(const char* name, const char* value) : name(name) {
        if (const char* old = std::getenv(name)) previous = old;
        if (value != nullptr) setEnvironment(name, value);
        else clearEnvironment(name);
    }
    ScopedEnvironment(const ScopedEnvironment&) = delete;
    ScopedEnvironment& operator=(const ScopedEnvironment&) = delete;
    ~ScopedEnvironment() {
        if (previous) setEnvironment(name, *previous);
        else clearEnvironment(name);
    }

private:
    const char* name;
    std::optional<std::string> previous;
};

std::vector<std::byte> computeDiskKey() {
    ComputeRequest request(true);
    std::vector<std::byte> key;
    ShaderDiskCache::BuildKey(request.request, 32u, key);
    return key;
}

CompiledVariant currentEntry(const std::vector<std::byte>& key) {
    const auto path = ShaderDiskCache::EntryDirectory() / ShaderDiskCache::EntryName(key);
    std::vector<std::byte> file;
    require(ReadWholeFile(path, file), "the variant entry is not at " + path.string());
    CompiledVariant variant;
    require(ShaderDiskCache::DecodeEntry(file, key, variant) == ShaderDiskCache::LoadStatus::Loaded, "the variant entry is not current");
    variant.artifact.spirv = variant.artifact.spirv.Copy();
    require(variant.finalStepInput != SpirvContentHash{}, "the compiled variant did not record its final step input");
    return variant;
}

CompiledVariant currentComputeEntry() {
    return currentEntry(computeDiskKey());
}

void writeOlderComputeEntry(const CompiledVariant& variant, bool olderFormat = false) {
    const auto key = computeDiskKey();
    auto file = olderFormat ? ShaderDiskCache::EncodeEntryAt(key, variant, ShaderDiskCache::FrontVersion(), ShaderDiskCache::FormatVersion - 1u) : ShaderDiskCache::EncodeEntry(key, variant, ShaderDiskCache::FrontVersion() ^ 0x5au);
    if (olderFormat) scramblePayload(file, key);
    require(WriteFileAtomically(ShaderDiskCache::EntryDirectory() / ShaderDiskCache::EntryName(key), file), "cannot write the compute entry of an older front end or format");
}

SharedSpirv staleComputeWords() {
    const auto key = computeDiskKey();
    std::vector<std::byte> file;
    require(ReadWholeFile(ShaderDiskCache::EntryDirectory() / ShaderDiskCache::EntryName(key), file), "the stale compute entry is missing");
    CompiledVariant variant;
    require(ShaderDiskCache::DecodeEntry(file, key, variant) == ShaderDiskCache::LoadStatus::Stale, "the compute entry is not from another front end");
    return SharedSpirv(variant.artifact.spirv.Copy());
}

int runFrontEndProcess(std::string_view mode) {
    const auto expected = staleComputeWords();
    ComputeRequest cached(true);
    const auto loaded = Recompile(cached.request);
    ShaderDiskCache::Flush();
    const auto totals = ShaderDiskCache::Totals();
    const auto counts = "hits " + std::to_string(totals.hits) + ", misses " + std::to_string(totals.misses) + ", reused " + std::to_string(totals.frontReused) + ", rebuilt " + std::to_string(totals.frontRebuilt) + ", specialized hits " + std::to_string(totals.specializedHits) + ", misses " + std::to_string(totals.specializedMisses) + ", reused " + std::to_string(totals.specializedReused) + ", rebuilt " + std::to_string(totals.specializedRebuilt) + ", checks " + std::to_string(totals.reuseChecks) + ", mismatches " + std::to_string(totals.reuseMismatches);
    require(totals.hits == 0 && totals.misses == 0 && totals.loadFailures == 0, std::string(mode) + ": the stale entry was not looked up as stale (" + counts + ")");
    ComputeRequest fresh(false);
    const auto compiled = Recompile(fresh.request);
    if (mode == "--front-end-unchecked") {
        require(totals.frontReused == 1 && totals.frontRebuilt == 0 && totals.reuseChecks == 0, std::string(mode) + ": " + counts);
        require(std::ranges::equal(currentComputeEntry().artifact.spirv.Words(), expected.Words()), std::string(mode) + ": the kept final SPIR-V is not the cached one");
        std::cout << "a matching input keeps the cached final SPIR-V even when it is wrong; only APS5_VERIFY_SHADER_REUSE finds that\n";
        return 0;
    }
    requireSameResult(compiled, loaded, "reused against compiled");
    require(std::ranges::equal(loaded.spirv.Words(), compiled.spirv.Words()), std::string(mode) + ": the final SPIR-V is not byte-identical to a fresh compile");
    if (mode == "--front-end-reuse") require(totals.frontReused == 1 && totals.frontRebuilt == 0 && totals.reuseChecks == 0, std::string(mode) + ": " + counts);
    if (mode == "--front-end-checked") require(totals.frontReused == 1 && totals.frontRebuilt == 0 && totals.reuseChecks == 1 && totals.reuseMismatches == 0, std::string(mode) + ": " + counts);
    if (mode == "--front-end-rebuild") require(totals.frontReused == 0 && totals.frontRebuilt == 1 && totals.reuseChecks == 0, std::string(mode) + ": " + counts);
    if (mode == "--front-end-verify") require(totals.frontReused == 0 && totals.frontRebuilt == 1 && totals.reuseChecks == 1 && totals.reuseMismatches == 1, std::string(mode) + ": " + counts);
    const auto rewritten = currentComputeEntry();
    require(std::ranges::equal(rewritten.artifact.spirv.Words(), expected.Words()) == (mode != "--front-end-verify"), std::string(mode) + ": the rewritten entry does not hold the expected final SPIR-V");
    std::cout << mode << ": " << counts << "\n";
    return 0;
}

struct EmbeddedVertexRequest {
    std::vector<std::uint32_t> code{0xbe822100u, 0xf80008cfu, 0x0b0a0908u, 0xbf810000u};
    std::array<std::uint32_t, 4> userData{0x10000000u, 1u, 0u, 0u};
    std::array<std::uint32_t, 5> capabilities{spv::CapabilityShader, spv::CapabilityInt64, spv::CapabilityPhysicalStorageBufferAddresses, spv::CapabilityStorageBuffer8BitAccess, spv::CapabilityClipDistance};
    std::array<std::string_view, 2> extensions{"SPV_KHR_physical_storage_buffer", "SPV_KHR_8bit_storage"};
    RecompileRequest request{};

    EmbeddedVertexRequest() {
        request.shader = {ShaderStage::Vertex, 0x30000u, code, 0, {}};
        request.context.waveSize = 64;
        request.context.userData = userData;
        auto& vertex = request.context.vertex.emplace();
        vertex.resourcesNum = 1u;
        vertex.resources[0].fields = {0x10000u, 16u << 16u, 64u, (22u << 12u) | 0xfacu};
        vertex.resourcesDst[0] = {8u, 4u, 0u, 0u};
        vertex.fetchAttribReg = 8;
        vertex.fetchBufferReg = 10;
        vertex.fetchEmbedded = true;
        request.target.vulkanVersion = 0x00401000u;
        request.target.spirvVersion = 0x00010300u;
        request.target.subgroupSize = 32;
        request.target.supportedCapabilities = capabilities;
        request.target.supportedExtensions = extensions;
        request.target.bdaAbiVersion = ShaderRecompiler::BdaAbi::Version;
        request.layout.pushConstantSizeBytes = 128;
        request.useCache = true;
    }
};

struct ReuseCase {
    std::string_view name;
    bool vertex;
    bool preparation;
};

constexpr std::array ReuseCases{ReuseCase{"vertex", true, false}, ReuseCase{"vertex-prepared", true, true}, ReuseCase{"compute-prepared", false, true}};

template<typename TVisit>
auto visitReuseRequest(const ReuseCase& reuse, const TVisit& visit) {
    if (reuse.vertex) return visit(EmbeddedVertexRequest{}.request);
    return visit(ComputeRequest(true).request);
}

std::vector<std::byte> reuseKey(const ReuseCase& reuse) {
    return visitReuseRequest(reuse, [](const RecompileRequest& request) {
        std::vector<std::byte> key;
        ShaderDiskCache::BuildKey(request, 32u, key);
        return key;
    });
}

std::vector<std::uint32_t> prepareReuseCase(const ReuseCase& reuse) {
    return visitReuseRequest(reuse, [&](const RecompileRequest& request) {
        ShaderPreparationContext preparation;
        const auto handle = PrepareShader(request, reuse.preparation ? &preparation : nullptr);
        const auto& artifact = GetPreparedArtifact(*handle);
        require(!artifact.vertexInputs.empty() == reuse.vertex, std::string(reuse.name) + ": the fixture does not take the embedded vertex step only for the vertex shader");
        return artifact.spirv.Copy();
    });
}

int runReuseCaseProcess(std::string_view argument) {
    argument.remove_prefix(std::string_view("--reuse-case-").size());
    const bool rebuild = argument.ends_with("-rebuild");
    if (rebuild) argument.remove_suffix(std::string_view("-rebuild").size());
    const auto reuse = std::ranges::find(ReuseCases, argument, &ReuseCase::name);
    require(reuse != ReuseCases.end(), "unknown reuse case " + std::string(argument));
    const auto words = prepareReuseCase(*reuse);
    ShaderDiskCache::Flush();
    const auto totals = ShaderDiskCache::Totals();
    const auto counts = std::string(argument) + ": reused " + std::to_string(totals.frontReused) + ", rebuilt " + std::to_string(totals.frontRebuilt) + ", checks " + std::to_string(totals.reuseChecks) + ", mismatches " + std::to_string(totals.reuseMismatches);
    require(totals.hits == 0 && totals.frontReused == (rebuild ? 0u : 1u) && totals.frontRebuilt == (rebuild ? 1u : 0u) && totals.reuseChecks == (rebuild ? 0u : 1u) && totals.reuseMismatches == 0, counts);
    require(std::ranges::equal(currentEntry(reuseKey(*reuse)).artifact.spirv.Words(), words), counts + ": the entry written back holds other words");
    std::cout << counts << "\n";
    return 0;
}

void verifyReuseCases(const std::filesystem::path& self) {
    ScopedEnvironment checks("APS5_VERIFY_SHADER_REUSE", "1");
    for (const auto& reuse : ReuseCases) {
        const auto key = reuseKey(reuse);
        const auto path = ShaderDiskCache::EntryDirectory() / ShaderDiskCache::EntryName(key);
        const auto words = prepareReuseCase(reuse);
        ShaderDiskCache::Flush();
        const auto original = currentEntry(key);
        require(std::ranges::equal(original.artifact.spirv.Words(), words), std::string(reuse.name) + ": the stored entry holds other words");
        const auto run = [&](const CompiledVariant& entry, const char* suffix) {
            require(WriteFileAtomically(path, ShaderDiskCache::EncodeEntry(key, entry, ShaderDiskCache::FrontVersion() ^ 0x5au)), std::string(reuse.name) + ": cannot write the entry of an older front end");
            const auto mode = "--reuse-case-" + std::string(reuse.name) + suffix;
            require(RunSelf(self, mode.c_str()) == 0, "the process " + mode + " failed");
            require(std::ranges::equal(currentEntry(key).artifact.spirv.Words(), words) && currentEntry(key).finalStepInput == original.finalStepInput, mode + ": the entry written back differs from the original");
        };
        run(original, "");
        auto input = original;
        input.finalStepInput.high ^= 1u;
        run(input, "-rebuild");
    }
}

void verifyReusablePartLayout() {
    using namespace ShaderRecompiler::ShaderDiskCache;
    require(EntryLayoutVersion == 2u && EntryHeaderBytes == 80u, "the entry layout version changed: update this expectation of the reusable part");
    const SpirvContentHash input{0x0123456789abcdefull, 0xfedcba9876543210ull};
    const auto expect = [&](std::span<const std::byte> file, std::size_t keyBytes, std::span<const std::uint32_t> words, bool variant) {
        const auto hash = HashSpirvContent(words);
        std::array<std::uint32_t, 8> sealed{};
        const std::array<std::uint64_t, 4> bound{input.low, input.high, hash.low, hash.high};
        for (std::size_t index = 0; index < bound.size(); ++index) {
            sealed[index * 2u] = static_cast<std::uint32_t>(bound[index]);
            sealed[index * 2u + 1u] = static_cast<std::uint32_t>(bound[index] >> 32u);
        }
        std::vector<std::byte> expected;
        const auto put = [&](const auto& value) {
            const auto bytes = std::as_bytes(std::span(&value, 1));
            expected.insert(expected.end(), bytes.begin(), bytes.end());
        };
        put(input.low);
        put(input.high);
        put(HashSpirvWords(sealed, 0x5eed5ea100000001ull));
        if (variant) {
            put(std::uint32_t{1u});
            put(std::uint32_t{0u});
        }
        put(static_cast<std::uint64_t>(words.size()));
        if (variant) {
            put(hash.low);
            put(hash.high);
            put(static_cast<std::uint64_t>(words.size_bytes()));
        }
        const auto bytes = std::as_bytes(words);
        expected.insert(expected.end(), bytes.begin(), bytes.end());
        require(entryFixedBytes(file) == expected.size() && std::ranges::equal(file.subspan(entryFixedOffset(keyBytes), expected.size()), expected),
                "the reusable part of an entry changed its layout: raise EntryLayoutVersion and update this expectation");
    };
    SampleRequest sample;
    const auto key = sample.Key();
    auto variant = sampleVariant();
    variant.finalStepInput = input;
    variant.atomicLockTable = false;
    {
        ScopedZstdEnabled raw(false);
        expect(EncodeEntry(key, variant), key.size(), variant.artifact.spirv.Words(), true);
    }
    const std::vector<std::byte> specializedKey{std::byte{0x73}, std::byte{0x70}, std::byte{0x65}, std::byte{0x63}, std::byte{0x4c}};
    const std::vector<std::uint32_t> specializedWords{0x07230203u, 0x00010600u, 0u, 16u, 0u, 0x00020011u, 9u};
    StoreSpecialized(specializedKey, specializedWords, input);
    Flush();
    const auto stored = StoredSpecializedKey(specializedKey);
    std::vector<std::byte> file;
    require(ReadWholeFile(EntryDirectory() / EntryName(stored), file), "cannot read the specialized layout entry");
    expect(file, stored.size(), specializedWords, false);
}

void verifyFrontEndReuse(const std::filesystem::path& self) {
#ifdef _WIN32
    if (PosixReplaceUnsupported(ShaderDiskCache::EntryDirectory())) {
        std::fprintf(stderr, "shader disk cache: %s has no POSIX rename (ERROR_INVALID_PARAMETER), so a mapped entry cannot be rewritten as from another front end there; skipping the front-end reuse checks\n", ShaderDiskCache::EntryDirectory().string().c_str());
        return;
    }
#endif
    const auto original = currentComputeEntry();
    const auto run = [&](const char* mode, const CompiledVariant& entry, const char* verify, bool olderFormat = false) {
        writeOlderComputeEntry(entry, olderFormat);
        ScopedEnvironment checks("APS5_VERIFY_SHADER_REUSE", verify != nullptr ? verify : "0");
        require(RunSelf(self, mode) == 0, std::string("the process ") + mode + " failed");
    };
    auto metadata = original;
    metadata.artifact.descriptorFaults += 5u;
    metadata.artifact.windowLaneGuards += 3u;
    metadata.info.shaderHash ^= 0xabcdef00u;
    run("--front-end-reuse", metadata, nullptr);
    run("--front-end-checked", metadata, "1");
    auto input = original;
    input.finalStepInput.low ^= 1u;
    run("--front-end-rebuild", input, nullptr);
    run("--front-end-reuse", original, nullptr, true);
    run("--front-end-rebuild", input, nullptr, true);
    auto corrupt = original;
    auto words = corrupt.artifact.spirv.Copy();
    words.at(2) ^= 0x5a5au;
    corrupt.artifact.spirv = std::move(words);
    run("--front-end-verify", corrupt, "1");
    CompiledVariant verified;
    require(ShaderDiskCache::Load(computeDiskKey(), verified) && std::ranges::equal(verified.artifact.spirv.Words(), original.artifact.spirv.Words()) && verified.finalStepInput == original.finalStepInput, "the checked mismatch did not replace the entry with the fresh final SPIR-V");
    verified = CompiledVariant{};
    run("--front-end-unchecked", corrupt, nullptr);
    run("--front-end-reuse", original, nullptr);
    CompiledVariant loaded;
    require(ShaderDiskCache::Load(computeDiskKey(), loaded) && std::ranges::equal(loaded.artifact.spirv.Words(), original.artifact.spirv.Words()), "the reused entry was not written back as a plain hit");
    loaded = CompiledVariant{};
    verifyReuseCases(self);
}

std::vector<std::vector<std::byte>> specializedEntryKeys() {
    constexpr std::string_view tag = "specialized-spirv";
    std::vector<std::vector<std::byte>> keys;
    for (const auto& entry : std::filesystem::directory_iterator(ShaderDiskCache::EntryDirectory())) {
        if (entry.path().extension() != ".bin") continue;
        std::vector<std::byte> file;
        if (!ReadWholeFile(entry.path(), file) || file.size() < HeaderBytes) continue;
        std::uint64_t keyBytes = 0;
        std::memcpy(&keyBytes, file.data() + HeaderKeyBytesOffset, sizeof(keyBytes));
        if (keyBytes < tag.size() || keyBytes > file.size() - HeaderBytes) continue;
        if (std::memcmp(file.data() + HeaderBytes, tag.data(), tag.size()) != 0) continue;
        keys.emplace_back(file.begin() + HeaderBytes, file.begin() + HeaderBytes + static_cast<std::ptrdiff_t>(keyBytes));
    }
    return keys;
}

std::vector<std::byte> bareSpecializedKey(const std::vector<std::byte>& stored) {
    const auto suffix = ShaderDiskCache::StoredSpecializedKey({});
    require(stored.size() >= suffix.size() && std::equal(suffix.begin(), suffix.end(), stored.end() - static_cast<std::ptrdiff_t>(suffix.size())), "a specialized entry's key does not end with this run's switches");
    return {stored.begin(), stored.end() - static_cast<std::ptrdiff_t>(suffix.size())};
}

void writeOlderSpecialized(const std::vector<std::byte>& key, std::vector<std::uint32_t> words, SpirvContentHash input) {
    ShaderDiskCache::StoreSpecialized(key, std::move(words), input);
    ShaderDiskCache::Flush();
    const auto stored = ShaderDiskCache::StoredSpecializedKey(key);
    const auto path = ShaderDiskCache::EntryDirectory() / ShaderDiskCache::EntryName(stored);
    std::vector<std::byte> file;
    require(ReadWholeFile(path, file), "cannot read the specialized entry back");
    restampFrontVersion(file, stored, ShaderDiskCache::FrontVersion() ^ 0x5au);
    require(WriteFileAtomically(path, file), "cannot write the specialized entry of an older front end");
}

std::filesystem::path specializedReferencePath() {
    return ShaderDiskCache::EntryDirectory().parent_path() / "specialized-reference.words";
}

int runSpecializedProcess(std::string_view mode) {
    ComputeRequest cached(true);
    const auto loaded = Recompile(cached.request);
    ShaderDiskCache::Flush();
    if (mode == "--specialized-module-seed") return 0;
    if (mode == "--specialized-module-reference") {
        require(WriteFileAtomically(specializedReferencePath(), std::as_bytes(std::span<const std::uint32_t>(loaded.spirv.Words()))), "cannot write the specialized reference");
        return 0;
    }
    const auto totals = ShaderDiskCache::Totals();
    const auto counts = "variant hits " + std::to_string(totals.hits) + ", specialized hits " + std::to_string(totals.specializedHits) + ", misses " + std::to_string(totals.specializedMisses) + ", load failures " + std::to_string(totals.specializedLoadFailures) + ", reused " + std::to_string(totals.specializedReused) + ", rebuilt " + std::to_string(totals.specializedRebuilt) + ", checks " + std::to_string(totals.reuseChecks) + ", mismatches " + std::to_string(totals.reuseMismatches);
    require(totals.hits == 1 && totals.misses == 0, std::string(mode) + ": the variant was not a plain hit (" + counts + ")");
    std::vector<std::byte> reference;
    require(ReadWholeFile(specializedReferencePath(), reference), "the specialized reference is missing");
    require(reference.size() == loaded.spirv.Words().size_bytes() && std::memcmp(reference.data(), loaded.spirv.Words().data(), reference.size()) == 0, std::string(mode) + ": the specialized SPIR-V is not byte-identical to a build without the specialized cache");
    ComputeRequest fresh(false);
    const auto compiled = Recompile(fresh.request);
    requireSameResult(compiled, loaded, "specialized reuse against compiled");
    const auto lookups = totals.specializedHits + totals.specializedMisses + totals.specializedLoadFailures + totals.specializedReused + totals.specializedRebuilt;
    if (mode == "--specialized-module-reuse") require(totals.specializedReused >= 1 && totals.specializedRebuilt == 0 && totals.reuseChecks == 0, std::string(mode) + ": " + counts);
    if (mode == "--specialized-module-rebuild") require(totals.specializedReused == 0 && totals.specializedRebuilt >= 1, std::string(mode) + ": " + counts);
    if (mode == "--specialized-module-verify") require(totals.specializedReused == 0 && totals.specializedRebuilt >= 1 && totals.reuseMismatches >= 1 && totals.reuseChecks == totals.reuseMismatches, std::string(mode) + ": " + counts);
    if (mode == "--specialized-module-bypass") require(lookups == 0, std::string(mode) + ": " + counts);
    std::cout << mode << ": " << counts << "\n";
    return 0;
}

void verifySpecializedReuse(const std::filesystem::path& self) {
    const auto run = [&](const char* mode, const char* name, const char* value) {
        ScopedEnvironment verify("APS5_VERIFY_SHADER_REUSE", "0");
        ScopedEnvironment bypass("APS5_NO_SPECIALIZED_CACHE", nullptr);
        std::optional<ScopedEnvironment> extra;
        if (name != nullptr) extra.emplace(name, value);
        require(RunSelf(self, mode) == 0, std::string("the process ") + mode + " failed");
    };
    for (const auto& key : specializedEntryKeys()) {
        std::error_code error;
        std::filesystem::remove(ShaderDiskCache::EntryDirectory() / ShaderDiskCache::EntryName(key), error);
    }
    run("--specialized-module-reference", "APS5_NO_SPECIALIZED_CACHE", "1");
    require(specializedEntryKeys().empty(), "the reference build without the specialized cache wrote a specialized module");
    run("--specialized-module-seed", nullptr, nullptr);
    const auto keys = specializedEntryKeys();
    require(!keys.empty(), "the compute request left no specialized module in the cache");
    struct Original {
        std::vector<std::byte> key;
        std::vector<std::uint32_t> words;
        SpirvContentHash input;
    };
    std::vector<Original> originals;
    for (const auto& key : keys) {
        Original original{bareSpecializedKey(key), {}, {}};
        SharedSpirv words;
        require(ShaderDiskCache::FindSpecialized(original.key, words, original.input) == ShaderDiskCache::LoadStatus::Loaded && original.input != SpirvContentHash{}, "a specialized module did not record its final step input");
        original.words = words.Copy();
        originals.push_back(std::move(original));
    }
    const auto requireRepaired = [&](const char* what) {
        for (const auto& original : originals) {
            SharedSpirv words;
            SpirvContentHash input;
            require(ShaderDiskCache::FindSpecialized(original.key, words, input) == ShaderDiskCache::LoadStatus::Loaded && words == original.words && input == original.input, std::string(what) + ": a specialized module was not left as a plain hit with its original words");
        }
    };
    for (const auto& original : originals) writeOlderSpecialized(original.key, original.words, original.input);
    run("--specialized-module-reuse", nullptr, nullptr);
    requireRepaired("reuse");
    for (const auto& original : originals) writeOlderSpecialized(original.key, original.words, {original.input.low ^ 1u, original.input.high});
    run("--specialized-module-rebuild", nullptr, nullptr);
    requireRepaired("rebuild");
    for (const auto& original : originals) {
        auto words = original.words;
        words.at(2) ^= 0x5a5au;
        writeOlderSpecialized(original.key, std::move(words), original.input);
    }
    run("--specialized-module-verify", "APS5_VERIFY_SHADER_REUSE", "1");
    requireRepaired("checked mismatch");
    run("--specialized-module-bypass", "APS5_NO_SPECIALIZED_CACHE", "1");
}

std::vector<std::byte> fixedRegion(const std::vector<std::byte>& file, std::size_t keyBytes) {
    std::uint64_t fixedBytes = 0;
    std::memcpy(&fixedBytes, file.data() + HeaderFixedBytesOffset, sizeof(fixedBytes));
    const auto offset = entryFixedOffset(keyBytes);
    return {file.begin() + static_cast<std::ptrdiff_t>(offset), file.begin() + static_cast<std::ptrdiff_t>(offset + fixedBytes)};
}

std::vector<std::byte> readEntry(const std::filesystem::path& path) {
    std::vector<std::byte> file;
    require(ReadWholeFile(path, file), "cannot read " + path.string());
    return file;
}

void verifyEntryRefresh() {
    using namespace ShaderRecompiler::ShaderDiskCache;
    SampleRequest sample;
    sample.code[1] ^= 0x13579bdfu;
    const auto key = sample.Key();
    const auto path = EntryDirectory() / EntryName(key);
    auto variant = sampleVariant();
    variant.finalStepInput = {0x3141u, 0x5926u};
    const auto older = EncodeEntry(key, variant, FrontVersion() ^ 0x5au);
    const auto oldFixed = fixedRegion(older, key.size());

    require(WriteFileAtomically(path, older), "cannot write the stale entry");
    auto before = Totals();
    {
        const auto refreshed = Refresh(key, variant);
        require(refreshed != nullptr, "an entry with unchanged metadata was not refreshed in place");
        require(refreshed->artifact.spirv.Mapped(), "a refreshed entry does not report its SPIR-V as mapped");
    }
    auto after = Totals();
    auto file = readEntry(path);
    CompiledVariant decoded;
    require(file.size() == older.size() && fixedRegion(file, key.size()) == oldFixed && std::equal(file.begin() + HeaderBytes, file.end(), older.begin() + HeaderBytes), "a refresh with unchanged metadata changed more than the header");
    require(after.bytesWritten - before.bytesWritten == HeaderBytes && after.refreshes == before.refreshes + 1 && after.writes == before.writes, "a refresh with unchanged metadata wrote more than the header");
    require(DecodeEntry(file, key, decoded) == LoadStatus::Loaded, "a refreshed entry is not a plain hit");
    requireSameVariant(variant, decoded, "refresh with unchanged metadata");

    auto changed = variant;
    changed.artifact.descriptorFaults += 1u;
    const auto fixedEnd = entryFixedOffset(key.size()) + oldFixed.size();
    const auto payloadOffset = (fixedEnd + 7u) / 8u * 8u;
    const auto changedPayload = EncodeEntry(key, changed).size() - payloadOffset;
    require(WriteFileAtomically(path, older), "cannot write the stale entry for changed metadata");
    before = Totals();
    require(Refresh(key, changed) != nullptr, "an entry with changed metadata was not refreshed in place");
    after = Totals();
    file = readEntry(path);
    require(fixedRegion(file, key.size()) == oldFixed && after.bytesWritten - before.bytesWritten == HeaderBytes + changedPayload, "a refresh with changed metadata wrote more than the header and the metadata");
    require(DecodeEntry(file, key, decoded) == LoadStatus::Loaded, "an entry refreshed with changed metadata is not a plain hit");
    requireSameVariant(changed, decoded, "refresh with changed metadata");

    auto longer = variant;
    longer.artifact.parameterExports.insert(longer.artifact.parameterExports.end(), {11u, 12u, 13u, 14u, 15u, 16u});
    require(WriteFileAtomically(path, older), "cannot write the stale entry for longer metadata");
    require(Refresh(key, longer) != nullptr, "an entry with longer metadata was not refreshed in place");
    file = readEntry(path);
    require(file.size() > older.size() && fixedRegion(file, key.size()) == oldFixed && DecodeEntry(file, key, decoded) == LoadStatus::Loaded, "an entry refreshed with longer metadata is wrong");
    requireSameVariant(longer, decoded, "refresh with longer metadata");

    auto otherWords = variant;
    auto words = otherWords.artifact.spirv.Copy();
    words.at(4) ^= 1u;
    otherWords.artifact.spirv = std::move(words);
    const auto otherFile = EncodeEntry(key, otherWords, FrontVersion() ^ 0x5au);
    require(WriteFileAtomically(path, otherFile), "cannot write the entry with other words");
    require(Refresh(key, variant) == nullptr && readEntry(path) == otherFile, "a refresh patched an entry whose final SPIR-V is not the reused one");

    const auto sameFormat = EncodeEntryAt(key, variant, FrontVersion(), FormatVersion - 1u);
    require(WriteFileAtomically(path, sameFormat), "cannot write the entry of another metadata format");
    before = Totals();
    require(Refresh(key, variant) != nullptr, "an entry of another metadata format with the same metadata was not refreshed in place");
    after = Totals();
    file = readEntry(path);
    require(fixedRegion(file, key.size()) == oldFixed && after.bytesWritten - before.bytesWritten == HeaderBytes && DecodeEntry(file, key, decoded) == LoadStatus::Loaded, "a refresh across a format change with the same metadata wrote more than the header");
    requireSameVariant(variant, decoded, "refresh across a format change");

    auto olderFormat = sameFormat;
    scramblePayload(olderFormat, key);
    require(WriteFileAtomically(path, olderFormat), "cannot write the entry of another metadata format with other metadata");
    before = Totals();
    require(Refresh(key, variant) != nullptr, "an entry of another metadata format with other metadata was not refreshed in place");
    after = Totals();
    file = readEntry(path);
    require(fixedRegion(file, key.size()) == oldFixed && after.bytesWritten - before.bytesWritten == HeaderBytes + (EncodeEntry(key, variant).size() - payloadOffset), "a refresh across a format change rewrote the final SPIR-V or wrote more than the header and metadata");
    require(DecodeEntry(file, key, decoded) == LoadStatus::Loaded, "an entry refreshed across a format change with other metadata is not a plain hit");
    requireSameVariant(variant, decoded, "refresh across a format change with other metadata");

    auto damaged = older;
    damaged[fixedEnd - 2u] ^= std::byte{0x10};
    require(WriteFileAtomically(path, damaged), "cannot write the entry with damaged words");
    require(Refresh(key, variant) == nullptr && readEntry(path) == damaged, "a refresh patched an entry whose final SPIR-V was damaged on disk");

    auto first = variant;
    first.artifact.descriptorFaults += 2u;
    auto second = variant;
    second.artifact.descriptorFaults += 3u;
    require(WriteFileAtomically(path, older), "cannot write the stale entry two runs refresh");
    bool interleaved = false;
    std::shared_ptr<const CompiledVariant> secondRefresh;
    SetRefreshProbe([&](const std::filesystem::path&) {
        if (std::exchange(interleaved, true)) return;
        secondRefresh = Refresh(key, second);
    });
    const auto firstRefresh = Refresh(key, first);
    SetRefreshProbe({});
    require(interleaved && secondRefresh != nullptr, "the second run did not refresh the entry between the first run's metadata and header writes");
    CompiledVariant stale;
    file = readEntry(path);
    require(DecodeEntry(file, key, stale) == LoadStatus::Stale && stale.artifact.spirv == variant.artifact.spirv && stale.finalStepInput == variant.finalStepInput, "an entry left with one run's header over another run's metadata is not offered as stale with its words");
    secondRefresh.reset();
    require(firstRefresh == nullptr, "the run whose header ended over the other run's metadata reported a plain hit");
    require(Persist(key, first) != nullptr && DecodeEntry(readEntry(path), key, decoded) == LoadStatus::Loaded, "the run that saw the mixed entry did not write it whole");
    requireSameVariant(first, decoded, "whole write after two refreshes");

    const auto current = EncodeEntry(key, changed);
    require(current.size() == older.size(), "the changed metadata is not the same length");
    auto oldHeaderNewPayload = older;
    std::copy(current.begin() + static_cast<std::ptrdiff_t>(payloadOffset), current.end(), oldHeaderNewPayload.begin() + static_cast<std::ptrdiff_t>(payloadOffset));
    require(DecodeEntry(oldHeaderNewPayload, key, stale) == LoadStatus::Stale && stale.artifact.spirv == variant.artifact.spirv, "an entry whose header write was lost is not offered as stale with its words");
    auto newHeaderOldPayload = current;
    std::copy(older.begin() + static_cast<std::ptrdiff_t>(payloadOffset), older.end(), newHeaderOldPayload.begin() + static_cast<std::ptrdiff_t>(payloadOffset));
    require(DecodeEntry(newHeaderOldPayload, key, stale) == LoadStatus::Stale && stale.artifact.spirv == variant.artifact.spirv, "an entry whose header does not match its metadata is not offered as stale with its words");
    auto newHeaderBrokenWords = newHeaderOldPayload;
    newHeaderBrokenWords[fixedEnd - 2u] ^= std::byte{0x10};
    require(DecodeEntry(newHeaderBrokenWords, key, stale) == LoadStatus::Rejected, "an entry whose metadata and words both disagree with its header is offered for reuse");
    for (std::size_t split = 4; split < HeaderBytes; split += 4) {
        auto torn = older;
        std::copy(current.begin(), current.begin() + static_cast<std::ptrdiff_t>(split), torn.begin());
        auto tornNewPayload = current;
        std::copy(older.begin() + static_cast<std::ptrdiff_t>(split), older.begin() + HeaderBytes, tornNewPayload.begin() + static_cast<std::ptrdiff_t>(split));
        for (const auto* candidate : {&torn, &tornNewPayload}) {
            const auto status = DecodeEntry(*candidate, key, stale);
            require(status == LoadStatus::Rejected || (status == LoadStatus::Stale && stale.artifact.spirv == variant.artifact.spirv), "a header torn at byte " + std::to_string(split) + " is accepted as current");
        }
    }

    const auto longerOlder = EncodeEntry(key, longer, FrontVersion() ^ 0x5au);
    const auto longerFixed = fixedRegion(longerOlder, key.size());
    require(WriteFileAtomically(path, longerOlder), "cannot write the longer stale entry");
    CompiledVariant held;
    require(Find(key, held) == LoadStatus::Stale, "the longer stale entry is not stale");
    const auto heldWords = held.artifact.spirv.Copy();
    const auto shorterPayload = EncodeEntry(key, variant).size() - payloadOffset;
    before = Totals();
    require(Refresh(key, variant) != nullptr, "a refresh with shorter metadata under a mapping was not done in place");
    after = Totals();
    auto slack = readEntry(path);
    require(slack.size() == longerOlder.size() && fixedRegion(slack, key.size()) == longerFixed && after.bytesWritten - before.bytesWritten == HeaderBytes + shorterPayload, "a refresh with shorter metadata changed the file length or the final SPIR-V");
    require(DecodeEntry(slack, key, decoded) == LoadStatus::Loaded, "an entry refreshed with shorter metadata is not a plain hit");
    requireSameVariant(variant, decoded, "refresh with shorter metadata");
    require(std::ranges::equal(held.artifact.spirv.Words(), heldWords), "a refresh changed the words of an open mapping");
    held = CompiledVariant{};
    auto garbage = slack;
    for (auto index = payloadOffset + shorterPayload; index < garbage.size(); ++index) garbage[index] = static_cast<std::byte>(index * 29u + 3u);
    require(DecodeEntry(garbage, key, decoded) == LoadStatus::Loaded, "an entry with garbage after its metadata does not load");
    auto longest = variant;
    longest.artifact.parameterExports.insert(longest.artifact.parameterExports.end(), 24u, 7u);
    restampFrontVersion(slack, key, FrontVersion() ^ 0x5au);
    require(WriteFileAtomically(path, slack), "cannot write the stale entry with slack");
    require(Refresh(key, longest) != nullptr, "a refresh with longer metadata over slack was not done in place");
    auto grown = readEntry(path);
    require(grown.size() == std::max(slack.size(), EncodeEntry(key, longest).size()) && fixedRegion(grown, key.size()) == longerFixed && DecodeEntry(grown, key, decoded) == LoadStatus::Loaded, "a refresh over slack shrank the file, rewrote the final SPIR-V or does not load");
    requireSameVariant(longest, decoded, "refresh over slack");
    require(Persist(key, variant) != nullptr && readEntry(path).size() == EncodeEntry(key, variant).size(), "a whole write did not remove the slack");

    bool replacesOpenEntries = true;
#ifdef _WIN32
    if (PosixReplaceUnsupported(path.parent_path())) {
        std::fprintf(stderr, "shader disk cache: %s has no POSIX rename (ERROR_INVALID_PARAMETER), so an entry cannot be replaced while a refresh patches it; skipping those cases\n", path.parent_path().string().c_str());
        replacesOpenEntries = false;
    }
#endif
    if (replacesOpenEntries) {
        require(WriteFileAtomically(path, older), "cannot write the stale entry to be replaced");
        auto replacement = variant;
        replacement.artifact.descriptorFaults += 7u;
        const auto replacementFile = EncodeEntry(key, replacement);
        SetRefreshProbe([&](const std::filesystem::path& patched) { require(WriteFileAtomically(patched, replacementFile), "cannot replace the entry during its refresh"); });
        const auto raced = Refresh(key, variant);
        SetRefreshProbe({});
        require(raced == nullptr && readEntry(path) == replacementFile, "a refresh of an entry replaced while it was patched reported success");
    }

    const std::vector<std::byte> specializedKey{std::byte{0x73}, std::byte{0x70}, std::byte{0x65}, std::byte{0x63}, std::byte{0x52}};
    const std::vector<std::uint32_t> specializedWords{0x07230203u, 0x00010600u, 0u, 16u, 0u, 0x00020011u, 5u};
    StoreSpecialized(specializedKey, specializedWords, {0x99u, 0xaau});
    Flush();
    const auto specializedPath = EntryDirectory() / EntryName(StoredSpecializedKey(specializedKey));
    auto specializedFile = readEntry(specializedPath);
    restampFrontVersion(specializedFile, StoredSpecializedKey(specializedKey), FrontVersion() ^ 0x5au);
    require(WriteFileAtomically(specializedPath, specializedFile), "cannot write the stale specialized entry");
    SharedSpirv offered;
    SpirvContentHash offeredInput;
    require(FindSpecialized(specializedKey, offered, offeredInput) == LoadStatus::Stale && offered.Mapped(), "a stale specialized module was copied instead of mapped from its entry");
    before = Totals();
    require(RefreshSpecialized(specializedKey, offered.Words(), {0x99u, 0xaau}), "a reused specialized module was not refreshed in place");
    after = Totals();
    require(offered == specializedWords, "refreshing the entry of a live specialized module changed its words");
    offered = SharedSpirv{};
    const auto refreshedSpecialized = readEntry(specializedPath);
    require(after.bytesWritten - before.bytesWritten == HeaderBytes && std::equal(refreshedSpecialized.begin() + HeaderBytes, refreshedSpecialized.end(), specializedFile.begin() + HeaderBytes), "a specialized refresh wrote more than the header");
    SharedSpirv loadedWords;
    require(LoadSpecialized(specializedKey, loadedWords) && loadedWords == specializedWords, "a refreshed specialized module is not a plain hit");
    loadedWords = SharedSpirv{};

    auto damagedSpecialized = specializedFile;
    damagedSpecialized[entryFixedOffset(StoredSpecializedKey(specializedKey).size()) + 4u * sizeof(std::uint64_t) + sizeof(std::uint32_t)] ^= std::byte{0x10};
    require(WriteFileAtomically(specializedPath, damagedSpecialized), "cannot write the specialized entry with damaged words");
    require(!RefreshSpecialized(specializedKey, specializedWords, {0x99u, 0xaau}) && readEntry(specializedPath) == damagedSpecialized, "a specialized refresh patched the header over words damaged on disk");

    if (!replacesOpenEntries) return;
    auto otherSpecializedWords = specializedWords;
    otherSpecializedWords.back() = 6u;
    StoreSpecialized(specializedKey, otherSpecializedWords, {0x99u, 0xabu});
    Flush();
    const auto replacementSpecialized = readEntry(specializedPath);
    require(WriteFileAtomically(specializedPath, specializedFile), "cannot write the stale specialized entry to be replaced");
    SetRefreshProbe([&](const std::filesystem::path& patched) { require(WriteFileAtomically(patched, replacementSpecialized), "cannot replace the specialized entry during its refresh"); });
    const bool racedSpecialized = RefreshSpecialized(specializedKey, specializedWords, {0x99u, 0xaau});
    SetRefreshProbe({});
    require(!racedSpecialized && readEntry(specializedPath) == replacementSpecialized, "a specialized refresh of an entry replaced while it was patched reported success");
}

void verifyCachedDepthFormats(const SpirvTarget& target, const ShaderComputeStageInfo& compute, bool warm) {
    constexpr std::array code{0x34020087u, 0xe0301000u, 0x80000201u, 0xe0301004u, 0x80000301u, 0xe0301018u, 0x80000801u, 0xbf8c3f70u,
                              0x7e280308u, 0x7e2a0302u, 0x7e2c0303u, 0xf0bc0108u, 0x00610c14u, 0xbf8c3f70u, 0xe0701020u, 0x80000c01u, 0xbf810000u};
    const auto before = ShaderDiskCache::Totals();
    for (const auto pushBytes : {128u, 0u}) {
        std::shared_ptr<const SourceHandle> handle;
        PipelineIdentity first;
        const auto sequence = warm ? std::array{22u, 7u, 22u} : std::array{7u, 22u, 7u};
        for (const auto format : sequence) {
            const std::array<std::uint32_t, 16> user{0x100000u, 0, 4096u, 0x31016facu, 0x2000u,
                (format << 20u) | (3u << 30u), 3u | (15u << 14u), 0x90000facu, 0, 0, 0, 0, 2u << 12u, 0xfffu << 12u, 1u << 26u, 0};
            RecompileRequest request{{ShaderStage::Compute, 0x9000u, code, 0, {}},
                {32u, 0u, user, compute, std::nullopt, std::nullopt, {}}, target, {0, 0, 0, pushBytes}};
            if (!handle) handle = PrepareShader(request);
            const auto invocation = PreparedShaderInvocation::TryCreate(request, handle);
            require(invocation.has_value(), "cached depth request lost its prepared handle");
            SrtRuntime runtime;
            runtime.userData = user;
            runtime.shaderBase = request.shader.codeAddress;
            const auto result = invocation->Materialize(*invocation->Capture(runtime));
            if (first.Empty()) first = result->Identity();
            require(!first.Empty() && first == result->Identity(), "depth format changed the cached pipeline identity");
            std::uint32_t packed = 0;
            if (pushBytes) {
                const auto& data = result->pushConstants;
                require(!data.empty() && data.size() == result->shaderDataDwords * sizeof(packed), "missing depth push data");
                std::memcpy(&packed, data.data() + data.size() - sizeof(packed), sizeof(packed));
            } else {
                const auto data = std::ranges::find(result->bindings, DescriptorRole::ShaderData, &DescriptorBinding::role);
                require(data != result->bindings.end() && result->pushConstants.empty() && !data->guestDescriptor.empty(), "missing depth storage data");
                packed = data->guestDescriptor.back();
            }
            require(packed == (0xfacu | (format << RuntimeAbi::SampledImageFormatShift)), "cached dispatch reused another depth comparison format");
        }
    }
    ShaderDiskCache::Flush();
    const auto after = ShaderDiskCache::Totals();
    if (warm) require(after.planHits > before.planHits && after.hits >= before.hits + 2 && after.misses == before.misses, "cache reload missed depth variants");
    std::cout << "depth format cache: warm=" << warm << " hits=" << after.hits - before.hits << " misses=" << after.misses - before.misses << '\n';
}

void verifyCachedImageComponents(bool warm) {
    constexpr std::array code{0x7e3c02ffu, 0x3fa00000u, 0x7e3e02ffu, 0x3f000000u, 0xf0800808u,
                              0x00610a1eu, 0x34060082u, 0xe0701000u, 0x80000a03u, 0xbf810000u};
    constexpr std::array caps{1u, 11u, 43u, 44u, 45u, 46u, 49u, 50u, 55u, 56u, 61u, 62u, 63u, 64u, 65u, 66u, 67u, 68u, 5302u, 5307u, 4448u, 5347u};
    constexpr std::array<std::string_view, 3> extensions{"SPV_KHR_physical_storage_buffer", "SPV_KHR_8bit_storage", "SPV_EXT_descriptor_indexing"};
    const SpirvTarget target{0x00402000u, 0x00010400u, 32u, 1u, caps, extensions, false, {1024, 1024, 64}, 1024, 65536};
    const ShaderComputeStageInfo compute{{32u, 1u, 1u}, 0u, {false, false, false}, false, 1u};
    for (const auto pushBytes : {128u, 0u}) {
        std::shared_ptr<const SourceHandle> handle;
        PipelineIdentity first;
        std::vector<std::uint32_t> firstWords;
        for (const auto selector : {7u, 1u, 0u, 4u, 1u, 7u}) {
            const auto swizzle = 0x1acu | (selector << 9);
            const std::array<std::uint32_t, 16> user{0x100000u, 0, 256, 0x31016facu, 0x2000u,
                (56u << 20) | (3u << 30), 7u, 0x90000000u | swizzle, 0, 0, 0, 0, 0x92u};
            RecompileRequest request{{ShaderStage::Compute, 0x8000u, code, 0, {}},
                {32u, 0u, user, compute, std::nullopt, std::nullopt, {}}, target, {0, 0, 0, pushBytes}};
            if (!handle) handle = PrepareShader(request);
            const auto invocation = PreparedShaderInvocation::TryCreate(request, handle);
            require(invocation.has_value(), "cached image request lost its prepared handle");
            SrtRuntime runtime;
            runtime.userData = user;
            runtime.shaderBase = request.shader.codeAddress;
            const auto result = invocation->Materialize(*invocation->Capture(runtime));
            const auto module = result->spirv.Words();
            if (firstWords.empty()) {
                first = result->Identity();
                firstWords.assign(module.begin(), module.end());
                auto changed = *result;
                constexpr std::size_t generatorWord = 2;
                changed.spirv[generatorWord] ^= 1u;
                require(changed.Identity() != first, "equal-sized distinct module contents shared an identity");
                changed = *result;
                changed.specialization.push_back({0xcafeu, 1u});
                require(changed.Identity() != first, "retained specialization did not affect identity");
            }
            require(!first.Empty() && result->Identity() == first && std::ranges::equal(firstWords, module),
                    "image selector changed module content or pipeline identity");
            std::vector<std::uint32_t> words(result->pushConstants.size() / sizeof(std::uint32_t));
            if (pushBytes) {
                require(result->pushConstants.size() == words.size() * sizeof(std::uint32_t) && !words.empty(), "missing push data");
                std::memcpy(words.data(), result->pushConstants.data(), result->pushConstants.size());
            } else {
                const auto data = std::ranges::find(result->bindings, DescriptorRole::ShaderData, &DescriptorBinding::role);
                require(data != result->bindings.end() && words.empty(), "missing storage data");
                words.assign(data->guestDescriptor.begin(), data->guestDescriptor.end());
            }
            const auto expected = swizzle | ((selector == 1 ? 192u : selector == 0 ? 64u : 0u) << 12);
            const auto runtimeImages = PipelineSpecialization::RuntimeDescriptorFields(true) ? 1u : 0u;
            const auto component = 17u + runtimeImages * static_cast<std::uint32_t>(sizeof(RuntimeAbi::ResourceMetadata) / sizeof(std::uint32_t));
            require(result->runtimeImageCount == runtimeImages && result->shaderDataDwords == component + 1u && words.size() == component + 1u && words.at(component) == expected,
                    "cached dispatch lost its image component word after the user data and runtime image metadata");
        }
        std::cout << "pushBytes=" << pushBytes << " identity=" << first.low << "/" << first.high << '\n';
    }
    ShaderDiskCache::Flush();
    const auto counts = ShaderDiskCache::Totals();
    std::cout << "planHits=" << counts.planHits << " variantHits=" << counts.hits << " variantMisses=" << counts.misses << '\n';
    if (warm) require(counts.planHits && counts.hits >= 2 && counts.misses == 0, "warm component test missed disk entries");
    verifyCachedDepthFormats(target, compute, warm);
}

void verifyDefaultDirectory(const std::filesystem::path& self) {
    setEnvironment("ANYPS5_SHADER_CACHE_DIR", "");
    setEnvironment("ANYPS5_NO_SHADER_CACHE", "1");
    require(ShaderRecompiler::ShaderCacheDirectory().empty(), "ANYPS5_NO_SHADER_CACHE=1 did not disable the cache");
    setEnvironment("ANYPS5_NO_SHADER_CACHE", "0");
    const auto directory = ShaderRecompiler::ShaderCacheDirectory();
    require(directory.filename() == "shader_cache", "the default cache directory is not named shader_cache");
    std::error_code error;
    require(std::filesystem::equivalent(directory.parent_path(), std::filesystem::absolute(self).parent_path(), error) && !error, "the default cache directory is not beside the executable");
}

}

void verifyNanSpeculationKey() {
    NanSpeculationConfig base;
    base.enabled = true;
    const auto version = [](const NanSpeculationConfig& config) { return ShaderDiskCache::SourceVersionFor(config, true); };
    NanSpeculationConfig computeMinimum = base;
    computeMinimum.stageMinimum[0] = 128u;
    NanSpeculationConfig vertexMinimum = base;
    vertexMinimum.stageMinimum[1] = 64u;
    require(version(computeMinimum) != version(vertexMinimum), "a compute minimum of 128 and a vertex minimum of 64 share a cache version");
    require(version(computeMinimum) != version(base) && version(vertexMinimum) != version(base), "a stage minimum does not change the cache version");
    NanSpeculationConfig density = base;
    density.minimumFastOps = 4u;
    NanSpeculationConfig fastOps = base;
    fastOps.minimumDensityPercent = 4u;
    require(version(density) != version(fastOps), "a minimum fast-op count and a minimum density share a cache version");
    NanSpeculationConfig narrow = base;
    narrow.maximumVectorInstructions = 128u;
    NanSpeculationConfig floor = base;
    floor.minimumVectorInstructions = 128u;
    floor.stageMinimum.fill(128u);
    require(version(narrow) != version(floor), "a lower and an upper region bound share a cache version");
    NanSpeculationConfig off;
    require(ShaderDiskCache::SourceVersionFor(off, true) != version(base), "enabling speculation does not change the cache version");
}

void verifyNarrowSignedSpecialization() {
    std::vector<std::uint32_t> words{spv::MagicNumber, 0x00010300u, 0u, 23u, 0u};
    const auto emit = [&](spv::Op opcode, std::initializer_list<std::uint32_t> operands) {
        words.push_back((static_cast<std::uint32_t>(operands.size() + 1u) << 16u) | opcode);
        words.insert(words.end(), operands);
    };
    emit(spv::OpCapability, {spv::CapabilityShader});
    emit(spv::OpCapability, {spv::CapabilityInt16});
    emit(spv::OpMemoryModel, {spv::AddressingModelLogical, spv::MemoryModelGLSL450});
    emit(spv::OpEntryPoint, {spv::ExecutionModelGLCompute, 11u, 0x6e69616du, 0u});
    emit(spv::OpExecutionMode, {11u, spv::ExecutionModeLocalSize, 1u, 1u, 1u});
    emit(spv::OpTypeVoid, {1u});
    emit(spv::OpTypeFunction, {2u, 1u});
    emit(spv::OpTypeInt, {3u, 16u, 1u});
    emit(spv::OpTypeBool, {4u});
    emit(spv::OpTypePointer, {5u, spv::StorageClassPrivate, 3u});
    emit(spv::OpConstant, {3u, 6u, 0u});
    emit(spv::OpConstant, {3u, 7u, 1u});
    emit(spv::OpConstant, {3u, 9u, 7u});
    emit(spv::OpConstant, {3u, 10u, 9u});
    emit(spv::OpVariable, {5u, 12u, spv::StorageClassPrivate, 6u});
    emit(spv::OpFunction, {1u, 11u, spv::FunctionControlMaskNone, 2u});
    emit(spv::OpLabel, {13u});
    emit(spv::OpLoad, {3u, 14u, 12u});
    emit(spv::OpIMul, {3u, 15u, 14u, 6u});
    emit(spv::OpISub, {3u, 16u, 15u, 7u});
    emit(spv::OpIAdd, {3u, 19u, 16u, 7u});
    emit(spv::OpIEqual, {4u, 17u, 19u, 6u});
    emit(spv::OpSelect, {3u, 18u, 17u, 9u, 10u});
    emit(spv::OpStore, {12u, 18u});
    emit(spv::OpStore, {12u, 16u});
    emit(spv::OpReturn, {});
    emit(spv::OpFunctionEnd, {});

    const auto specialized = SpecializeSpirv(words);
    std::map<std::uint32_t, std::uint32_t> constants;
    std::vector<std::uint32_t> stores;
    for (std::size_t cursor = 5u; cursor < specialized.size();) {
        const auto count = specialized[cursor] >> 16u;
        require(count != 0u && count <= specialized.size() - cursor, "narrow signed specialization truncated an instruction");
        const auto op = static_cast<spv::Op>(specialized[cursor] & 0xffffu);
        if (op == spv::OpConstant) constants.emplace(specialized[cursor + 2u], specialized[cursor + 3u]);
        if (op == spv::OpStore) stores.push_back(constants.at(specialized[cursor + 2u]));
        cursor += count;
    }
    require(stores == std::vector<std::uint32_t>{7u, 0xffffffffu}, "narrow signed specialization changed the selected value or literal encoding");
}

int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string_view(argv[1]) == "--runtime-graphics-fields") {
            verifyWrittenFormattedBufferSwitches();
            verifyRuntimeGraphicsFields();
            verifyPixelImageAtomicState();
            verifyNarrowSignedSpecialization();
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--housekeeping-safety") {
            const auto directory = ShaderDiskCache::EntryDirectory();
            require(!directory.empty(), "the housekeeping fixture cache is disabled");
            ShaderDiskCache::Shutdown();
            require(ShaderDiskCache::Writers() == 0, "the housekeeping writer did not stop");
            std::cout << "housekeeping version " << directory.filename().string() << '\n';
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--prebuilt-pack-ownership") {
            const auto directory = std::filesystem::temp_directory_path() / ("aps5-pack-ownership-" + std::to_string(std::random_device{}()));
            std::filesystem::create_directories(directory);
            verifyPrebuiltPackOwnership(directory);
            verifyPrebuiltDynamicOffsets(directory);
            std::filesystem::remove_all(directory);
            return 0;
        }
        if (argc == 2 && (std::string_view(argv[1]) == "--seed-image-components" || std::string_view(argv[1]) == "--load-image-components")) {
            verifyCachedImageComponents(std::string_view(argv[1]) == "--load-image-components");
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--runtime-descriptor-fields") {
            require(PipelineSpecialization::RuntimeDescriptorFields(true), "the runtime descriptor fields test requires APS5_RUNTIME_DESCRIPTOR_FIELDS");
            verifyRuntimeDescriptorFields();
            verifyComputeImageAtomicState();
            std::cout << "runtime descriptor fields tests passed\n";
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--resource-plan-codec") {
            verifyResultRoundTrip();
            verifyEntryRoundTrip();
            verifyPlanRoundTrip();
            std::cout << "resource plan codec tests passed\n";
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--artifact-codec") {
            verifyResultRoundTrip();
            verifyEntryRoundTrip();
            std::cout << "artifact codec tests passed\n";
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--zstd-codec") {
            verifyZstdRoundTrip();
            verifyZstdConcurrent();
            verifyMaterializedLruRecency();
            verifyLeaseLifetime();
            std::cout << "zstd codec tests passed\n";
            return 0;
        }
#ifdef _WIN32
        if (argc == 2 && std::string_view(argv[1]) == "--host-stderr") {
            verifyHostStandardError();
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--long-host-paths") {
            verifyLongHostPaths();
            return 0;
        }
#endif
        if (argc == 3 && (std::string_view(argv[1]) == "--seed-prebuilt-discovery" || std::string_view(argv[1]) == "--verify-prebuilt-discovery")) {
            verifyPrebuiltDiscovery(argv[2], std::string_view(argv[1]) == "--seed-prebuilt-discovery");
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--large-file") return runLargeFileWrite();
        if (argc == 2 && std::string_view(argv[1]) == "--load") return runLoadingProcess();
        if (argc == 2 && std::string_view(argv[1]).starts_with("--front-end-")) return runFrontEndProcess(argv[1]);
        if (argc == 2 && std::string_view(argv[1]).starts_with("--reuse-case-")) return runReuseCaseProcess(argv[1]);
        if (argc == 2 && std::string_view(argv[1]).starts_with("--specialized-module-")) return runSpecializedProcess(argv[1]);
        if (argc == 2 && std::string_view(argv[1]) == "--load-prebuilt") return runPrebuiltLoadingProcess();
        if (argc == 2 && std::string_view(argv[1]) == "--no-failure-memo") return runWithoutFailureMemo();
        if (argc == 3 && std::string_view(argv[1]) == "--specialized-switch") return runSwitchedSpecialized(argv[2]);
        if (argc == 2 && std::string_view(argv[1]).starts_with("--load-plan")) return runPlanLoadingProcess(argv[1]);
        if (argc == 3 && std::string_view(argv[1]) == "--entry-name") return computeEntryName() == argv[2] ? 0 : 1;
        verifyTraceSwitchKeepsKey(ArgumentPath(argv, 0));
        verifySpecializationConstantNames();
        const auto directory = std::filesystem::temp_directory_path() / ("aps5-shader-disk-cache-test-" + std::to_string(std::random_device{}()));
        std::filesystem::remove_all(directory);
        verifyDefaultDirectory(ArgumentPath(argv, 0));
        setEnvironment("ANYPS5_NO_SHADER_CACHE", "0");
        setPathEnvironment("ANYPS5_SHADER_CACHE_DIR", directory);
        clearEnvironment("APS5_KEEP_SPECIALIZED_MIB");
        clearEnvironment("APS5_NO_MAPPED_SPECIALIZED");
        verifyNanSpeculationKey();
        verifySharedResultBindingsKey();
        verifyAtomicReplacement(directory);
        verifyResultRoundTrip();
        verifyElementFlags();
        verifyEntryRoundTrip();
        verifyZstdRoundTrip();
        verifyZstdConcurrent();
        verifyMaterializedLruRecency();
        verifyLeaseLifetime();
        verifyPrebuiltPack(directory / "packs");
        verifyArtifactStorageIsolation();
        verifyHashBytes();
        verifyKeySensitivity();
        verifyMeshBarycentricRequestSerialization();
        verifyFloatModeSerialization();
        verifyPlanRoundTrip();
        verifyPlanKey();
        verifySharedPlans();
        verifyStore();
        verifyOversizedLiftedOffsetsMiss();
        verifyOversizedStore();
        verifySpecializedStore();
        verifySpecializedSwitch(argv[0]);
        verifyPersist();
        verifyReleaseMapped();
        verifyHeapOwnerIsNotMapped();
        verifyReadScope();
        verifyMappedBytes();
        require(RunSelf(ArgumentPath(argv, 0), "--seed-image-components") == 0, "could not seed the image component cache");
        require(RunSelf(ArgumentPath(argv, 0), "--load-image-components") == 0, "could not reuse the image component cache");
        verifyAcrossProcesses(ArgumentPath(argv, 0));
        verifyFrontEndVersions();
        verifyReusablePartLayout();
        verifyFrontEndReuse(ArgumentPath(argv, 0));
        verifySpecializedReuse(ArgumentPath(argv, 0));
        verifyEntryRefresh();
        verifySpecializedSwitchesNeutral(ArgumentPath(argv, 0));
        verifyPrebuiltAcrossProcesses(ArgumentPath(argv, 0), directory);
        verifyPlanAcrossProcesses(ArgumentPath(argv, 0));
        verifyEmissionFailureMemo();
        verifyFailureMemoSwitch(ArgumentPath(argv, 0));
        verifyMaterializeDoesNotDecompress();
        verifyPartialDwordTail();
        verifyInvocationIsolation();
        verifyBufferAlignmentSpecialization();
        verifyRuntimeDescriptorFields();
        verifyComputeImageAtomicState();
        verifyBindingPlanSelection();
        verifyStaticReadBound();
        verifyVertexTypeSpecialization();
        verifyBuiltinSpecialization();
        verifySpecializationLiveness();
        verifyPlanBudget();
        verifySharedPlanBudget();
        verifyQueuedPlanWrite();
        verifyPlanReport();
        {
            struct GcnRestore {
                bool previous;
                ~GcnRestore() { ShaderRecompiler::SetGcnGuestShaders(previous); }
            } restore{ShaderRecompiler::GcnGuestShaders()};
            ShaderRecompiler::SetGcnGuestShaders(false);
            ComputeRequest gcn(false);
            gcn.code = {0xc7400000u, 0xbf810000u};
            gcn.request.shader.code = gcn.code;
            gcn.request.shader.codeAddress = 0x51540u;
            gcn.request.useCache = true;
            gcn.request.gcnGuestShaders = true;
            const auto plan = ShaderRecompiler::GetResourcePlan(gcn.request);
            require(plan != nullptr, "per-request GCN GetResourcePlan returned null");
            const auto source = ShaderRecompiler::ResolveSource(gcn.request);
            require(source != nullptr, "per-request GCN ResolveSource returned null");
            const auto recompiled = ShaderRecompiler::Recompile(gcn.request);
            require(!recompiled.spirv.empty(), "per-request GCN Recompile returned empty SPIR-V");
            require(!ShaderRecompiler::GcnGuestShaders(), "per-request GCN calls altered global GCN decoding mode");
            ShaderRecompiler::ShaderPreparationContext preparation;
            const auto firstFrontend = preparation.AcquireFrontend(gcn.request);
            auto rdna = gcn;
            rdna.request.gcnGuestShaders = false;
            bool rdnaRejected = false;
            try {
                static_cast<void>(preparation.AcquireFrontend(rdna.request));
            } catch (const std::exception&) {
                rdnaRejected = true;
            }
            require(rdnaRejected, "AcquireFrontend reused a GCN frontend for an RDNA request with the same code");
            auto sameEnd = ComputeRequest(false);
            sameEnd.code = {0xbf810000u};
            sameEnd.request.shader.code = sameEnd.code;
            sameEnd.request.gcnGuestShaders = true;
            const auto endGcn = preparation.AcquireFrontend(sameEnd.request);
            sameEnd.request.gcnGuestShaders = false;
            const auto endRdna = preparation.AcquireFrontend(sameEnd.request);
            require(endGcn != endRdna, "AcquireFrontend reused a frontend across GCN modes");
            ShaderRecompiler::SetGcnGuestShaders(true);
            auto explicitRdna = ComputeRequest(false);
            explicitRdna.code = {0xbf810000u};
            explicitRdna.request.shader.code = explicitRdna.code;
            explicitRdna.request.shader.codeAddress = 0x51544u;
            explicitRdna.request.useCache = true;
            explicitRdna.request.gcnGuestShaders = false;
            const auto rdnaHandle = ShaderRecompiler::PrepareShader(explicitRdna.request);
            const auto rdnaInvocation = ShaderRecompiler::PreparedShaderInvocation::TryCreate(explicitRdna.request, rdnaHandle);
            require(rdnaInvocation.has_value(), "PreparedShaderInvocation rejected explicit RDNA handle");
            ShaderRecompiler::RequestMemoryView emptyView({});
            const auto runtime = emptyView.MakeRuntime(explicitRdna.request.context.userData, explicitRdna.request.shader.codeAddress);
            const auto rdnaCapture = rdnaInvocation->Capture(runtime);
            require(!rdnaInvocation->Materialize(*rdnaCapture)->spirv.empty(), "PreparedShaderInvocation::Materialize failed for explicit RDNA");
            require(!ShaderRecompiler::MaterializeShader(explicitRdna.request, *rdnaCapture, *rdnaHandle)->spirv.empty(), "MaterializeShader failed for explicit RDNA");
            static_cast<void>(ShaderRecompiler::RegistrationResult(explicitRdna.request, *rdnaHandle));
            ShaderRecompiler::SetGcnGuestShaders(false);
            auto unsetMode = ComputeRequest(false);
            unsetMode.code = {0xbf810000u};
            unsetMode.request.shader.code = unsetMode.code;
            unsetMode.request.shader.codeAddress = 0x51548u;
            unsetMode.request.useCache = true;
            const auto unsetHandle = ShaderRecompiler::PrepareShader(unsetMode.request);
            const auto unsetInvocation = ShaderRecompiler::PreparedShaderInvocation::TryCreate(unsetMode.request, unsetHandle);
            require(unsetInvocation.has_value(), "PreparedShaderInvocation rejected unset-mode handle");
            ShaderRecompiler::SetGcnGuestShaders(true);
            const auto unsetCapture = unsetInvocation->Capture(runtime);
            require(!unsetInvocation->Materialize(*unsetCapture)->spirv.empty(), "PreparedShaderInvocation failed after global GCN mode changed");
            require(ShaderRecompiler::GcnGuestShaders(), "pinned PreparedShaderInvocation modified global GCN mode");
        }
        ShaderRecompiler::ShaderDiskCache::Flush();
        removeCacheDirectory(directory);
        std::cout << "shader disk cache tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
