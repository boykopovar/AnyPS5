#include "prx/libSceAgcDriver/Graphics/include/ShaderRequestJournal.hpp"
#include "CacheKey.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "ShaderCacheDirectory.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>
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
#include <unistd.h>
#endif

namespace {

class ExclusiveTestLock {
public:
    explicit ExclusiveTestLock(const std::filesystem::path& path) {
#ifdef _WIN32
        handle = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE) return;
        OVERLAPPED overlapped{};
        if (!LockFileEx(handle, LOCKFILE_EXCLUSIVE_LOCK, 0, 1, 0, &overlapped)) {
            CloseHandle(handle);
            handle = INVALID_HANDLE_VALUE;
        }
#else
        descriptor = ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
        if (descriptor >= 0 && ::flock(descriptor, LOCK_EX) != 0) {
            ::close(descriptor);
            descriptor = -1;
        }
#endif
    }

    ~ExclusiveTestLock() {
        Release();
    }

    ExclusiveTestLock(const ExclusiveTestLock&) = delete;
    ExclusiveTestLock& operator=(const ExclusiveTestLock&) = delete;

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

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void SetEnvPath(const char* name, const std::filesystem::path& value) {
#ifdef _WIN32
    std::wstring wideName(name, name + std::strlen(name));
    Require(_wputenv_s(wideName.c_str(), value.c_str()) == 0, "cannot set environment path");
#else
    Require(setenv(name, value.c_str(), 1) == 0, "cannot set environment path");
#endif
}

void SetEnvAscii(const char* name, const char* value) {
#ifdef _WIN32
    Require(_putenv_s(name, value) == 0, "cannot set environment");
#else
    Require(setenv(name, value, 1) == 0, "cannot set environment");
#endif
}

struct TempDir {
    std::filesystem::path path;
    explicit TempDir(const char* prefix) {
        const auto base = std::filesystem::temp_directory_path();
        for (unsigned attempt = 0; attempt < 1000u; ++attempt) {
            const auto candidate = base / (std::string(prefix) + "_" + std::to_string(attempt) + "_" + std::to_string(std::rand()));
            std::error_code error;
            if (std::filesystem::create_directories(candidate, error) && !error) {
                path = candidate;
                return;
            }
        }
        throw std::runtime_error("cannot create temporary directory");
    }
    ~TempDir() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

struct FileHeaderRaw {
    std::uint32_t magic;
    std::uint32_t format;
    std::uint32_t flags;
    std::uint32_t reserved;
    std::uint64_t reserved64[2];
};

struct RecordHeaderRaw {
    std::uint32_t kind;
    std::uint32_t reserved;
    std::uint64_t payloadBytes;
    std::uint64_t payloadHash;
};

void WriteRawJournal(const std::filesystem::path& path, const FileHeaderRaw& header, const std::vector<std::pair<std::uint32_t, std::vector<std::byte>>>& records) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    Require(out.is_open(), "cannot open raw journal for writing");
    out.write(reinterpret_cast<const char*>(&header), sizeof(header));
    for (const auto& [kind, payload] : records) {
        const RecordHeaderRaw rec{kind, 0u, payload.size(), ShaderRecompiler::HashBytes(payload)};
        out.write(reinterpret_cast<const char*>(&rec), sizeof(rec));
        if (!payload.empty()) out.write(reinterpret_cast<const char*>(payload.data()), static_cast<std::streamsize>(payload.size()));
        const auto pad = (8u - (payload.size() % 8u)) % 8u;
        const std::array<char, 8> zeros{};
        if (pad != 0u) out.write(zeros.data(), static_cast<std::streamsize>(pad));
    }
    out.flush();
    Require(!out.fail(), "failed writing raw journal");
}

void AppendBytes(std::vector<std::byte>& out, const void* data, std::size_t bytes) {
    const auto offset = out.size();
    out.resize(offset + bytes);
    std::memcpy(out.data() + offset, data, bytes);
}

template<typename TValue>
void AppendValue(std::vector<std::byte>& out, const TValue& value) {
    AppendBytes(out, &value, sizeof(value));
}

void TestAllStageRoundtrip(const std::filesystem::path& dir) {
    using namespace AgcDriver::Graphics;
    using namespace ShaderRecompiler;

    const auto path = dir / "roundtrip.journal";
    ShaderRequestJournalWriter writer(path, 64ull << 20u);

    const std::vector<std::uint32_t> csCode{0xbf810000u, 0xbf800000u, 0xbf810000u};
    const std::vector<std::uint32_t> csUserData(12u, 0x55u);
    const std::vector<std::uint32_t> csFallbacks{12u, 44u, 88u};
    const std::vector<std::uint32_t> csSplitState{1u, 3u, 7u, 15u};
    const std::vector<std::uint32_t> csLiftedOffsets{0u, 8u};
    RecompileRequest csReq{};
    csReq.shader = {ShaderStage::Compute, 0x10001000ull, csCode, 0u, {}};
    csReq.context.waveSize = 32u;
    csReq.context.userDataBaseRegister = 0u;
    csReq.context.userData = csUserData;
    csReq.context.compute = ShaderComputeStageInfo{
        {8u, 4u, 2u}, 1024u, {true, true, false}, true, 2u, {1u, 1u, 1u}, 64u, 12u, 3u};
    csReq.context.floatMode = ShaderFloatMode{0xf0u, true, false, true};
    csReq.context.linkedCallFallbacks = csFallbacks;
    csReq.context.splitState = csSplitState;
    csReq.context.liftedOffsets = csLiftedOffsets;
    csReq.context.convertedSamples = true;
    csReq.context.layerRowSamples = true;
    csReq.layout = {0u, 0u, 0u, 128u};
    Require(writer.Record(csReq), "compute request was not recorded");

    const std::vector<std::uint32_t> psCode{0xbf810000u, 0x7e000280u, 0xbf810000u};
    const std::vector<std::uint32_t> psUserData(8u, 0u);
    ShaderPixelStageInfo pixel{};
    pixel.interpolatorCount = 4u;
    pixel.interpolatorSettings[0] = 0x00000400u;
    pixel.interpolatorSettings[1] = 0x00000123u;
    pixel.interpolatorSettings[2] = 0x00680004u;
    pixel.interpolatorSettings[3] = 0x00000302u;
    pixel.wave32 = true;
    pixel.inputAddr = PixelInputBit(PixelInput::PerspectiveCenter) | PixelInputBit(PixelInput::PositionX);
    pixel.hasPerspectiveCenterVgpr = true;
    pixel.perspectiveCentroid = true;
    pixel.posX = true;
    pixel.posY = true;
    pixel.posZ = false;
    pixel.posW = true;
    pixel.frontFace = true;
    pixel.frontFaceAllBits = false;
    pixel.ancillary = true;
    pixel.sampleShading = true;
    pixel.noPerspective = false;
    pixel.linearCentroid = true;
    pixel.pixelKillEnable = true;
    pixel.depthExportEnable = true;
    pixel.depthExportMin = 0.25f;
    pixel.depthExportMax = 0.75f;
    pixel.sampleMaskExportEnable = true;
    pixel.earlyZ = true;
    pixel.executeOnNoop = false;
    pixel.conservativeZExport = ConservativeZExport::GreaterThanZ;
    pixel.orderedPixelShader = true;
    pixel.targetOutputMode = {4u, 9u, 0u, 0u, 0u, 0u, 0u, 0u};
    pixel.targetExportMapping = {0xe4u, 0xe4u, 0xe4u, 0xe4u, 0xe4u, 0xe4u, 0xe4u, 0xe4u};
    pixel.targetExportPacking[0] = ColorExportPacking::Float11_11_10;
    pixel.targetExportPacking[1] = ColorExportPacking::UnormTruncated5_5_5_1;
    pixel.dualSourceBlend = true;
    pixel.alphaToCoverage = true;
    pixel.stencilRefExportEnable = true;
    pixel.stencilOperationValueExport = true;
    pixel.rasterPrimitive = RasterPrimitive::Rectangle;
    pixel.layerExported = true;
    pixel.ditheredAlphaToCoverage = true;
    pixel.ditheredAlphaSamples = 4u;
    pixel.singleSampleDither = SingleSampleDither::Rounded18701;
    pixel.quadPixelMask = 0xau;
    pixel.quadSampleMask = {0x1111u, 0x2222u, 0x3333u, 0x4444u};
    pixel.reversedBlend = 0x00010203u;
    pixel.iteratesSamples = true;
    pixel.positionLocation = PixelPositionLocation::Centroid;
    pixel.sampleLocations[0] = 0x23u;
    pixel.sampleLocations[31] = 0x7fu;
    TargetMerge merge{};
    merge.target = 1u;
    merge.mask = 0xfu;
    merge.samples = 4u;
    merge.packing = ColorExportPacking::Unorm10_11_11;
    merge.blendControl = 0xdeadbeefu;
    merge.layered = true;
    merge.firstSlice = 2u;
    merge.lastSlice = 6u;
    merge.descriptor = {1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u};
    merge.depthStencilWrites = true;
    merge.depthStencilTests = true;
    merge.blend.enabled = true;
    merge.blend.snorm = true;
    merge.blend.colorSource = 1u;
    merge.blend.colorDestination = 2u;
    merge.blend.colorOperation = 3u;
    merge.blend.alphaSource = 4u;
    merge.blend.alphaDestination = 5u;
    merge.blend.alphaOperation = 6u;
    merge.blend.writeMask = 0xfu;
    merge.blend.constants = {10u, 20u, 30u, 40u};
    pixel.targetMerges.push_back(merge);
    pixel.sampleOrder = {3u, 2u, 1u, 0u};

    RecompileRequest psReq{};
    psReq.shader = {ShaderStage::Fragment, 0x20002000ull, psCode, 0u, {}};
    psReq.context.waveSize = 32u;
    psReq.context.userDataBaseRegister = 0u;
    psReq.context.userData = psUserData;
    psReq.context.pixel = pixel;
    psReq.layout = {0u, 0u, 128u, 128u};
    GraphicsCompileContext psGraphics{};
    psGraphics.firstUserSgpr = 0u;
    psGraphics.emulateBarycentrics = true;
    psGraphics.specializedImageSelectors = true;
    psReq.graphics = psGraphics;
    Require(writer.Record(psReq), "pixel request was not recorded");

    const std::vector<std::uint32_t> vsCode{0xbf810000u, 0x00000001u, 0xbf810000u};
    ShaderVertexStageInfo vertex{};
    vertex.resourcesNum = 2u;
    vertex.resources[0].fields = {11u, 22u, 33u, 44u};
    vertex.resources[1].fields = {55u, 66u, 77u, 88u};
    vertex.resourcesDst[0] = {0, 4, 0, 1u};
    vertex.resourcesDst[1] = {4, 2, 1, 2u};
    vertex.fetchAttribReg = 6u;
    vertex.fetchBufferReg = 12u;
    vertex.fetchEmbedded = true;
    vertex.paClVsOutCntl = 0x105u;
    vertex.depthRemapMode = 2u;
    vertex.pointList = true;
    vertex.pointSize = 3.5f;
    vertex.pointSizeMin = 1.0f;
    vertex.pointSizeMax = 64.0f;

    RecompileRequest vsReq{};
    vsReq.shader = {ShaderStage::Vertex, 0x30003000ull, vsCode, 0u, {}};
    vsReq.context.waveSize = 64u;
    vsReq.context.userDataBaseRegister = 8u;
    vsReq.context.userData = psUserData;
    vsReq.context.vertex = vertex;
    vsReq.layout = {0u, 0u, 0u, 104u};
    GraphicsCompileContext vsGraphics{};
    vsGraphics.firstUserSgpr = 8u;
    vsReq.graphics = vsGraphics;
    Require(writer.Record(vsReq), "vertex request was not recorded");

    std::vector<std::uint32_t> meshCode(512u, 0xbf800000u);
    meshCode.back() = 0xbf810000u;
    RecompileRequest meshReq{};
    meshReq.shader = {ShaderStage::Mesh, 0x40004000ull, meshCode, 0u, {}};
    meshReq.context.waveSize = 32u;
    meshReq.context.userDataBaseRegister = 0u;
    meshReq.context.userData = psUserData;
    meshReq.layout = {0u, 0u, 0u, 104u};
    GraphicsCompileContext meshGraphics{};
    meshGraphics.firstUserSgpr = 0u;
    meshGraphics.mesh = MeshConfiguration{4u, 64u, 128u, 128u, 64u, 64u, 2048u, 1u, 16u, 3u};
    meshGraphics.meshBarycentrics = MeshBarycentricLayout{
        BarycentricEmulation{true, true, false, true},
        {
            FragmentParameter{0u, 1u, true, false, true, true, false, true},
            FragmentParameter{2u, 3u, false, true, false, false, true, false},
        }};
    meshReq.graphics = meshGraphics;
    Require(writer.Record(meshReq), "mesh request was not recorded");

    const std::vector<std::uint32_t> tessCode{0xbf810000u, 0xbf800000u, 0xbf800000u, 0xbf810000u};
    RecompileRequest tessReq{};
    tessReq.gcnGuestShaders = true;
    tessReq.shader = {ShaderStage::TessellationControl, 0x50005000ull, tessCode, 0u, {}};
    tessReq.context.waveSize = 64u;
    tessReq.context.userDataBaseRegister = 0u;
    tessReq.context.userData = psUserData;
    tessReq.layout = {0u, 0u, 0u, 120u};
    GraphicsCompileContext tessGraphics{};
    tessGraphics.firstUserSgpr = 0u;
    tessGraphics.tessellation = TessellationConfiguration{3u, 4u, 1u, 2u, 3u, 128u, 32u, true, 16u, true, true, true};
    tessGraphics.draw.indexCount = 300u;
    tessGraphics.draw.instanceCount = 4u;
    tessReq.graphics = tessGraphics;
    Require(writer.Record(tessReq), "tessellation request was not recorded");

    meshReq.graphics->mesh->verticesPerPrimitive = 2u;
    Require(writer.Record(meshReq), "mesh vertex count variant was not recorded");

    vsReq.context.vertex->instanceStepRate = 3u;
    Require(writer.Record(vsReq), "vertex instance step rate variant was not recorded");
    meshReq.graphics->meshLayerLocation = 5u;
    Require(writer.Record(meshReq), "mesh layer location variant was not recorded");

    const std::array<std::uint32_t, TessellationConstantWords> tessConstants{11u, 22u, 33u, 44u, 55u, 66u, 77u, 88u, 99u};
    tessReq.graphics->tessellationConstants = tessConstants;
    Require(writer.Record(tessReq), "tessellation constants variant was not recorded");

    RecompileRequest geometryReq{};
    geometryReq.gcnGuestShaders = true;
    geometryReq.shader = {ShaderStage::Geometry, 0x60006000ull, tessCode, 0u, {}};
    geometryReq.context.waveSize = 64u;
    geometryReq.context.userData = psUserData;
    geometryReq.layout = {0u, 0u, 0u, 128u};
    GraphicsCompileContext geometryGraphics{};
    geometryGraphics.geometry = GeometryConfiguration{1u, 2u, 4u, 3u, 6u, 8u, {
        GeometryCopyExport{12u, 15u, 8u, {0u, 1u, 2u, 0x3f800000u}, false},
        GeometryCopyExport{32u, 3u, 0u, {4u, 5u, 6u, 7u}, true},
    }};
    geometryReq.graphics = geometryGraphics;
    Require(writer.Record(geometryReq), "geometry request was not recorded");
    geometryReq.graphics->geometry->exports[1].values[3] = 9u;
    Require(writer.Record(geometryReq), "geometry copy export variant was not recorded");
    geometryReq.graphics->geometry->exports.resize(37u);
    Require(!writer.Record(geometryReq), "a geometry request with too many copy exports was recorded");

    Require(IsShaderRequestJournalFile(path), "journal magic not detected");
    std::vector<JournaledShaderRequest> loaded;
    ShaderRequestJournalLoadStats stats{};
    Require(LoadShaderRequestJournal(path, loaded, &stats), "roundtrip journal failed to load");
    Require(stats.headerValid, "roundtrip header not valid");
    Require(stats.codeRecords == 5u, "unexpected code record count");
    Require(stats.requestRecords == 11u, "unexpected request record count");
    Require(stats.droppedRecords == 0u, "unexpected dropped records");
    Require(loaded.size() == 11u, "unexpected loaded request count");

    const auto& cs = loaded[0];
    Require(cs.stage == ShaderStage::Compute && !cs.gcnGuestShaders && cs.codeAddress == 0x10001000ull, "compute header mismatch");
    Require(*cs.code == csCode && cs.waveSize == 32u && cs.userDataCount == 12u, "compute basic fields mismatch");
    Require(cs.compute.has_value() && cs.compute->numThreads == std::array<std::uint32_t, 3>{8u, 4u, 2u} && cs.compute->ldsSizeDwords == 1024u && cs.compute->partialThreads == std::array<std::uint32_t, 3>{1u, 1u, 1u} && cs.compute->scratchDwords == 64u && cs.compute->granulatedVgprCount == 12u && cs.compute->sharedVgprBlocks == 3u, "compute stage info mismatch");
    Require(cs.floatMode.has_value() && *cs.floatMode == *csReq.context.floatMode, "floatMode mismatch");
    Require(cs.linkedCallFallbacks == csFallbacks && cs.splitState == csSplitState, "fallback/splitState mismatch");
    Require(cs.convertedSamples && cs.layerRowSamples, "sample flags mismatch");
    Require(cs.liftedOffsets == csLiftedOffsets, "compute lifted offsets mismatch");

    const auto& ps = loaded[1];
    Require(ps.stage == ShaderStage::Fragment && ps.pixel.has_value(), "pixel stage missing");
    Require(ps.pixel->interpolatorCount == 4u && ps.pixel->interpolatorSettings[2] == 0x00680004u && ps.pixel->interpolatorSettings[4] == 0u, "pixel interpolators mismatch");
    Require(std::bit_cast<std::uint32_t>(ps.pixel->depthExportMin) == std::bit_cast<std::uint32_t>(0.25f), "pixel depthExportMin mismatch");
    Require(ps.pixel->conservativeZExport == ConservativeZExport::GreaterThanZ && ps.pixel->rasterPrimitive == RasterPrimitive::Rectangle && ps.pixel->singleSampleDither == SingleSampleDither::Rounded18701 && ps.pixel->positionLocation == PixelPositionLocation::Centroid, "pixel enums mismatch");
    Require(ps.pixel->targetExportPacking[0] == ColorExportPacking::Float11_11_10 && ps.pixel->targetExportPacking[1] == ColorExportPacking::UnormTruncated5_5_5_1, "pixel packing mismatch");
    Require(ps.pixel->targetMerges.size() == 1u && ps.pixel->targetMerges[0] == merge, "pixel targetMerges mismatch");
    Require(ps.pixel->sampleOrder == std::array<std::uint32_t, 4>{3u, 2u, 1u, 0u}, "pixel sampleOrder mismatch");
    Require(ps.graphics.has_value() && ps.graphics->emulateBarycentrics, "pixel emulateBarycentrics mismatch");
    Require(ps.graphics->specializedImageSelectors, "pixel specialized image selectors mismatch");

    const auto& vs = loaded[2];
    Require(vs.stage == ShaderStage::Vertex && vs.vertex.has_value(), "vertex stage missing");
    Require(vs.vertex->resourcesNum == 2u && vs.vertex->resources[1].fields == std::array<std::uint32_t, 4>{55u, 66u, 77u, 88u}, "vertex resources mismatch");
    Require(vs.vertex->resourcesDst[1].registerStart == 4 && vs.vertex->resourcesDst[1].fetchIndex == 2u, "vertex destination mismatch");
    Require(vs.vertex->paClVsOutCntl == 0x105u && vs.vertex->depthRemapMode == 2u && vs.vertex->pointList && std::bit_cast<std::uint32_t>(vs.vertex->pointSize) == std::bit_cast<std::uint32_t>(3.5f), "vertex scalar fields mismatch");
    Require(vs.graphics.has_value() && vs.graphics->firstUserSgpr == 8u, "vertex graphics firstUserSgpr mismatch");
    Require(!vs.graphics->specializedImageSelectors && vs.liftedOffsets.empty(), "absent request flags mismatch");
    Require(vs.vertex->instanceStepRate == 1u, "absent instance step rate mismatch");
    const auto& stepped = loaded[6];
    Require(stepped.vertex && stepped.vertex->instanceStepRate == 3u && stepped.requestId != vs.requestId, "vertex instance step rate mismatch");
    Require(stepped.codeId == vs.codeId && stepped.vertex->resourcesNum == 2u && stepped.graphics && stepped.graphics->firstUserSgpr == 8u, "vertex instance step rate variant fields mismatch");

    const auto& mesh = loaded[3];
    Require(mesh.stage == ShaderStage::Mesh && *mesh.code == meshCode, "mesh code mismatch");
    Require(mesh.graphics.has_value() && mesh.graphics->mesh.has_value() && mesh.graphics->mesh->esgsItemSize == 16u && mesh.graphics->mesh->outputPrimitiveSize == 3u, "mesh config mismatch");
    Require(mesh.graphics->meshBarycentrics.has_value() && *mesh.graphics->meshBarycentrics == *meshGraphics.meshBarycentrics, "mesh barycentrics mismatch");

    Require(mesh.graphics->mesh->verticesPerPrimitive == 0u, "legacy mesh vertex count mismatch");
    const auto& variant = loaded[5];
    Require(variant.graphics && variant.graphics->mesh && variant.graphics->mesh->verticesPerPrimitive == 2u, "mesh vertex count mismatch");
    Require(mesh.graphics->meshLayerLocation == BarycentricEmulationLayout::NoLocation && variant.graphics->meshLayerLocation == BarycentricEmulationLayout::NoLocation, "absent mesh layer location mismatch");
    const auto& layered = loaded[7];
    Require(layered.graphics && layered.graphics->meshLayerLocation == 5u && layered.requestId != variant.requestId, "mesh layer location mismatch");
    Require(layered.graphics->mesh && layered.graphics->mesh->verticesPerPrimitive == 2u && layered.graphics->meshBarycentrics == meshGraphics.meshBarycentrics, "mesh layer location variant fields mismatch");

    const auto& tess = loaded[4];
    Require(tess.stage == ShaderStage::TessellationControl && tess.gcnGuestShaders, "tessellation GCN flag mismatch");
    Require(tess.graphics.has_value() && tess.graphics->tessellation.has_value(), "tessellation config missing");
    Require(tess.graphics->tessellation->breakAtInstance && tess.graphics->tessellation->instancePatches == 16u && tess.graphics->tessellation->drawParameters && tess.graphics->tessellation->mergedHull && tess.graphics->tessellation->onChip, "tessellation fields mismatch");
    Require(tess.graphics->drawIndexCount == 300u && tess.graphics->drawInstanceCount == 4u, "tessellation draw counts mismatch");
    Require(!tess.graphics->tessellationConstants, "absent tessellation constants mismatch");
    const auto& constants = loaded[8];
    Require(constants.graphics && constants.graphics->tessellation && constants.graphics->tessellation->onChip && constants.graphics->tessellationConstants == tessConstants && constants.requestId != tess.requestId, "tessellation constants mismatch");
    Require(!tess.graphics->geometry && !constants.graphics->geometry, "absent geometry configuration mismatch");
    const auto& geometry = loaded[9];
    Require(geometry.stage == ShaderStage::Geometry && geometry.gcnGuestShaders && geometry.graphics && geometry.graphics->geometry == geometryGraphics.geometry, "geometry configuration mismatch");
    const auto& copied = loaded[10];
    Require(copied.graphics && copied.graphics->geometry && copied.graphics->geometry->exports.size() == 2u && copied.graphics->geometry->exports[1].values[3] == 9u && copied.graphics->geometry->exports[1].done && copied.requestId != geometry.requestId, "geometry copy export mismatch");
}

void TestDedupAndTornTail(const std::filesystem::path& dir) {
    using namespace AgcDriver::Graphics;
    using namespace ShaderRecompiler;

    const auto path = dir / "dedup_tail.journal";
    const std::vector<std::uint32_t> sharedCode{0xbf810000u, 0xbf800000u, 0xbf800000u, 0xbf810000u};
    const std::vector<std::uint32_t> otherCode{0xbf810000u, 0x00000002u};

    RecompileRequest reqA{};
    reqA.shader = {ShaderStage::Compute, 0x1000u, sharedCode, 0u, {}};
    reqA.context.waveSize = 64u;
    reqA.context.compute = ShaderComputeStageInfo{{64u, 1u, 1u}, 0u, {}, false, 1u, {}};
    reqA.layout = {0u, 0u, 0u, 128u};

    RecompileRequest reqADup = reqA;

    RecompileRequest reqB = reqA;
    reqB.context.compute->partialThreads = {1u, 1u, 1u};

    RecompileRequest reqC{};
    reqC.shader = {ShaderStage::Compute, 0x2000u, otherCode, 0u, {}};
    reqC.context.waveSize = 32u;
    reqC.context.compute = ShaderComputeStageInfo{{32u, 1u, 1u}, 0u, {}, false, 1u, {}};
    reqC.layout = {0u, 0u, 0u, 128u};

    {
        ShaderRequestJournalWriter writer(path, 16ull << 20u);
        Require(writer.Record(reqA), "first request should record");
        Require(!writer.Record(reqADup), "identical request should deduplicate");
        Require(writer.Record(reqB), "second variant sharing code should record");
        const auto totals = writer.Totals();
        Require(totals.recordedCodes == 1u, "shared code should be recorded once");
        Require(totals.recordedRequests == 2u, "two unique requests should be recorded");
        Require(totals.duplicateRequests == 1u, "duplicate request count mismatch");
    }

    {
        std::vector<JournaledShaderRequest> loaded;
        ShaderRequestJournalLoadStats stats{};
        Require(LoadShaderRequestJournal(path, loaded, &stats), "dedup journal failed to load");
        Require(loaded.size() == 2u && stats.codeRecords == 1u && stats.droppedRecords == 0u, "dedup load counts mismatch");
        Require(loaded[0].code == loaded[1].code, "loaded requests did not share deduplicated code buffer");
    }

    const auto sizeBeforeTear = std::filesystem::file_size(path);
    {
        std::ofstream append(path, std::ios::binary | std::ios::app);
        const std::array<char, 17> garbage{'t', 'o', 'r', 'n', 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13};
        append.write(garbage.data(), static_cast<std::streamsize>(garbage.size()));
        Require(!append.fail(), "failed injecting torn tail");
    }

    {
        std::vector<JournaledShaderRequest> loaded;
        ShaderRequestJournalLoadStats stats{};
        Require(LoadShaderRequestJournal(path, loaded, &stats), "torn journal should still load valid prefix");
        Require(loaded.size() == 2u && stats.validBytes == sizeBeforeTear && stats.droppedRecords == 1u, "torn tail stats mismatch");
    }

    {
        ShaderRequestJournalWriter writer(path, 16ull << 20u);
        Require(writer.Record(reqC), "recovery append after torn tail failed");
    }

    {
        std::vector<JournaledShaderRequest> loaded;
        ShaderRequestJournalLoadStats stats{};
        Require(LoadShaderRequestJournal(path, loaded, &stats), "recovered journal failed to load");
        Require(loaded.size() == 3u && stats.codeRecords == 2u && stats.droppedRecords == 0u && stats.validBytes == stats.fileBytes, "recovered journal counts mismatch");
    }
}

struct FailResizeGuard {
    bool active = true;
    FailResizeGuard() {
        AgcDriver::Graphics::SetShaderRequestJournalFailResizeForTest(true);
    }
    ~FailResizeGuard() {
        Release();
    }
    FailResizeGuard(const FailResizeGuard&) = delete;
    FailResizeGuard& operator=(const FailResizeGuard&) = delete;
    void Release() {
        if (!active) return;
        AgcDriver::Graphics::SetShaderRequestJournalFailResizeForTest(false);
        active = false;
    }
};

void TestTornTailResizeFailureAndReinitIndexReset(const std::filesystem::path& dir) {
    using namespace AgcDriver::Graphics;
    using namespace ShaderRecompiler;

    const std::vector<std::uint32_t> sharedCode{0xbf810000u, 0xbf800000u, 0x7e000001u, 0xbf810000u};

    RecompileRequest reqA{};
    reqA.shader = {ShaderStage::Compute, 0x3000u, sharedCode, 0u, {}};
    reqA.context.waveSize = 64u;
    reqA.context.compute = ShaderComputeStageInfo{{64u, 1u, 1u}, 0u, {}, false, 1u, {}};
    reqA.layout = {0u, 0u, 0u, 128u};

    RecompileRequest reqB = reqA;
    reqB.context.compute->ldsSizeDwords = 128u;

    RecompileRequest reqC = reqA;
    reqC.context.compute->ldsSizeDwords = 256u;

    const auto resizeFailPath = dir / "resize_fail_tail.journal";
    ShaderRequestJournalWriter writer(resizeFailPath, 16ull << 20u);
    Require(writer.Record(reqA), "initial request before external append should record");

    {
        ShaderRequestJournalWriter secondWriter(resizeFailPath, 16ull << 20u);
        Require(secondWriter.Record(reqB), "second writer append should record");
    }

    const auto validSizeBeforeTear = std::filesystem::file_size(resizeFailPath);
    {
        std::ofstream append(resizeFailPath, std::ios::binary | std::ios::app);
        const std::array<char, 19> garbage{'t', 'o', 'r', 'n', 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
        append.write(garbage.data(), static_cast<std::streamsize>(garbage.size()));
        Require(!append.fail(), "failed injecting torn tail for resize failure test");
    }
    const auto tornSize = std::filesystem::file_size(resizeFailPath);

    {
        FailResizeGuard guard;
        const auto failuresBefore = writer.Totals().writeFailures;
        Require(!writer.Record(reqC), "append must fail when torn-tail resize fails");
        Require(writer.Totals().writeFailures == failuresBefore + 1u, "failed torn-tail resize must increment writeFailures");
        guard.Release();
    }

    Require(std::filesystem::file_size(resizeFailPath) == tornSize, "failed torn-tail resize modified journal file size");
    {
        std::vector<JournaledShaderRequest> loaded;
        ShaderRequestJournalLoadStats stats{};
        Require(LoadShaderRequestJournal(resizeFailPath, loaded, &stats), "journal prefix should remain readable after failed resize");
        Require(loaded.size() == 2u && stats.codeRecords == 1u && stats.validBytes == validSizeBeforeTear && stats.droppedRecords == 1u, "journal prefix altered by failed resize");
    }

    Require(writer.Record(reqC), "retry append after clearing resize failure failed");
    {
        std::vector<JournaledShaderRequest> loaded;
        ShaderRequestJournalLoadStats stats{};
        Require(LoadShaderRequestJournal(resizeFailPath, loaded, &stats), "repaired journal failed to load");
        Require(loaded.size() == 3u && stats.codeRecords == 1u && stats.droppedRecords == 0u && stats.validBytes == stats.fileBytes, "repaired journal counts mismatch");
    }

    const auto reinitPath = dir / "reinit_index.journal";
    ShaderRequestJournalWriter reinitWriter(reinitPath, 16ull << 20u);
    Require(reinitWriter.Record(reqA), "initial request on reinit journal should record");

    WriteRawJournal(reinitPath, FileHeaderRaw{0x12345678u, ShaderRequestJournalFormat, 0u, 0u, {0u, 0u}}, {});
    Require(reinitWriter.Record(reqB), "request sharing old codeId should record after invalid-header replacement");
    Require(reinitWriter.Record(reqA), "previously recorded request should record again after invalid-header replacement");
    {
        std::vector<JournaledShaderRequest> loaded;
        ShaderRequestJournalLoadStats stats{};
        Require(LoadShaderRequestJournal(reinitPath, loaded, &stats), "reinitialized journal failed to load");
        Require(stats.headerValid && stats.codeRecords == 1u && stats.requestRecords == 2u && stats.droppedRecords == 0u, "reinitialized journal did not re-emit shared code record");
        Require(loaded.size() == 2u && *loaded[0].code == sharedCode && loaded[0].code == loaded[1].code, "reinitialized journal code mismatch");
    }

    {
        std::ofstream truncShort(reinitPath, std::ios::binary | std::ios::trunc);
        const std::array<char, 12> shortBytes{'s', 'h', 'o', 'r', 't', 1, 2, 3, 4, 5, 6, 7};
        truncShort.write(shortBytes.data(), static_cast<std::streamsize>(shortBytes.size()));
        Require(!truncShort.fail(), "failed writing short header fixture");
    }
    Require(reinitWriter.Record(reqC), "request sharing old codeId should record after short-file truncation");
    {
        std::vector<JournaledShaderRequest> loaded;
        ShaderRequestJournalLoadStats stats{};
        Require(LoadShaderRequestJournal(reinitPath, loaded, &stats), "short-truncated journal failed to load after reinit");
        Require(stats.headerValid && stats.codeRecords == 1u && stats.requestRecords == 1u && stats.droppedRecords == 0u, "short-truncated reinit journal stats mismatch");
        Require(loaded.size() == 1u && *loaded[0].code == sharedCode, "short-truncated reinit journal code mismatch");
    }
}

void TestAddressSensitiveSuppressionVariants(const std::filesystem::path& dir) {
    using namespace AgcDriver::Graphics;
    using namespace ShaderRecompiler;

    constexpr std::uint64_t UnsuppressedAddr = 0x11110000ull;
    constexpr std::uint64_t SuppressedAddr = 0x22220000ull;
    struct SuppressionGuard {
        std::uint64_t address = 0u;
        bool active = false;
        explicit SuppressionGuard(std::uint64_t target) : address(target), active(SuppressNanSpeculation(target)) {}
        ~SuppressionGuard() {
            if (active) RestoreNanSpeculation(address);
        }
    };
    SuppressionGuard guard(SuppressedAddr);
    Require(!NanSpeculationSuppressed(UnsuppressedAddr), "unsuppressed address was unexpectedly suppressed");
    Require(NanSpeculationSuppressed(SuppressedAddr), "suppressed address was not marked suppressed");

    const std::vector<std::uint32_t> sharedCode{0x06020300u, 0xbf810000u};
    RecompileRequest unsuppressedReq{};
    unsuppressedReq.shader = {ShaderStage::Compute, UnsuppressedAddr, sharedCode, 0u, {}};
    unsuppressedReq.context.waveSize = 64u;
    unsuppressedReq.context.compute = ShaderComputeStageInfo{{64u, 1u, 1u}, 0u, {}, false, 1u, {}};
    unsuppressedReq.layout = {0u, 0u, 0u, 128u};

    RecompileRequest suppressedReq = unsuppressedReq;
    suppressedReq.shader.codeAddress = SuppressedAddr;

    std::vector<std::uint64_t> unsuppressedKey;
    std::vector<std::uint64_t> suppressedKey;
    RecompileCacheKey::Build(unsuppressedReq, unsuppressedKey);
    RecompileCacheKey::Build(suppressedReq, suppressedKey);
    Require(unsuppressedKey != suppressedKey, "cache keys for unsuppressed and suppressed addresses unexpectedly matched");

    const auto path = dir / "address_suppression.journal";
    {
        ShaderRequestJournalWriter writer(path, 16ull << 20u);
        Require(writer.Record(unsuppressedReq), "unsuppressed request should record");
        Require(writer.Record(suppressedReq), "same-code request at distinct suppressed codeAddress should not deduplicate");
        Require(!writer.Record(suppressedReq), "identical request at same suppressed codeAddress should deduplicate");
        const auto totals = writer.Totals();
        Require(totals.recordedCodes == 1u, "shared code across addresses should be recorded once");
        Require(totals.recordedRequests == 2u, "both address-distinct requests should be recorded");
        Require(totals.duplicateRequests == 1u, "duplicate count for repeated suppressed request mismatch");
    }

    std::vector<JournaledShaderRequest> loaded;
    ShaderRequestJournalLoadStats stats{};
    Require(LoadShaderRequestJournal(path, loaded, &stats), "address suppression journal failed to load");
    Require(stats.headerValid && stats.codeRecords == 1u && stats.requestRecords == 2u && stats.droppedRecords == 0u, "address suppression journal stats mismatch");
    Require(loaded.size() == 2u, "expected both address-distinct requests after round-trip");
    Require(loaded[0].requestId != loaded[1].requestId, "distinct codeAddress requests produced identical requestId");
    Require(loaded[0].codeId == loaded[1].codeId && loaded[0].code == loaded[1].code, "address-distinct requests did not share code buffer");
    Require(loaded[0].codeAddress == UnsuppressedAddr && loaded[1].codeAddress == SuppressedAddr, "round-trip codeAddress values mismatch");
    Require(!NanSpeculationSuppressed(loaded[0].codeAddress) && NanSpeculationSuppressed(loaded[1].codeAddress), "suppression states did not survive round-trip");
}

void TestCorruptAndOutOfRangeRejection(const std::filesystem::path& dir) {
    using namespace AgcDriver::Graphics;

    const auto badMagicPath = dir / "bad_magic.journal";
    WriteRawJournal(badMagicPath, FileHeaderRaw{0x12345678u, ShaderRequestJournalFormat, 0u, 0u, {0u, 0u}}, {});
    Require(!IsShaderRequestJournalFile(badMagicPath), "bad magic unexpectedly accepted");
    std::vector<JournaledShaderRequest> loaded;
    ShaderRequestJournalLoadStats stats{};
    Require(!LoadShaderRequestJournal(badMagicPath, loaded, &stats) && !stats.headerValid, "bad magic should fail load");

    const auto olderFormatPath = dir / "older_format.journal";
    WriteRawJournal(olderFormatPath, FileHeaderRaw{ShaderRequestJournalMagic, ShaderRequestJournalFormat - 1u, 0u, 0u, {0u, 0u}}, {});
    Require(IsShaderRequestJournalFile(olderFormatPath), "older format magic not detected");
    Require(!LoadShaderRequestJournal(olderFormatPath, loaded, &stats) && loaded.empty() && !stats.headerValid, "an older journal format should fail load");

    const auto corruptHashPath = dir / "bad_hash.journal";
    {
        const FileHeaderRaw header{ShaderRequestJournalMagic, ShaderRequestJournalFormat, 0u, 0u, {0u, 0u}};
        const std::vector<std::byte> payload(32u, std::byte{0x42});
        std::ofstream out(corruptHashPath, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(&header), sizeof(header));
        const RecordHeaderRaw rec{1u, 0u, payload.size(), 0xdeadbeefcafebabeull};
        out.write(reinterpret_cast<const char*>(&rec), sizeof(rec));
        out.write(reinterpret_cast<const char*>(payload.data()), static_cast<std::streamsize>(payload.size()));
    }
    Require(LoadShaderRequestJournal(corruptHashPath, loaded, &stats) && loaded.empty() && stats.droppedRecords == 1u, "corrupt payload hash was not rejected");

    const auto badEnumsPath = dir / "bad_enums.journal";
    std::vector<std::byte> badCodePayload;
    const std::array<std::uint64_t, 2> fakeCodeId{0x1111ull, 0x2222ull};
    AppendValue(badCodePayload, fakeCodeId[0]);
    AppendValue(badCodePayload, fakeCodeId[1]);
    AppendValue<std::uint32_t>(badCodePayload, 1u);
    AppendValue<std::uint32_t>(badCodePayload, 99u);
    AppendValue<std::uint32_t>(badCodePayload, 0xbf810000u);

    const std::array<std::uint32_t, 1> goodCode{0xbf810000u};
    const auto goodCodeId = ShaderRecompiler::HashBytes<2>(std::as_bytes(std::span<const std::uint32_t>(goodCode)), {0x5eed0001ull, 0x5eed0002ull});
    std::vector<std::byte> goodCodePayload;
    AppendValue(goodCodePayload, goodCodeId[0]);
    AppendValue(goodCodePayload, goodCodeId[1]);
    AppendValue<std::uint32_t>(goodCodePayload, 1u);
    AppendValue<std::uint32_t>(goodCodePayload, 0u);
    AppendValue<std::uint32_t>(goodCodePayload, goodCode[0]);

    const auto makeStageRequestPayload = [](const std::array<std::uint64_t, 2>& codeId, std::uint8_t stage) {
        std::vector<std::byte> canonical;
        AppendValue(canonical, codeId[0]);
        AppendValue(canonical, codeId[1]);
        AppendValue<std::uint64_t>(canonical, 0x1000ull);
        AppendValue<std::uint8_t>(canonical, 0u);
        AppendValue<std::uint8_t>(canonical, stage);
        AppendValue<std::uint32_t>(canonical, 64u);
        AppendValue<std::uint32_t>(canonical, 0u);
        AppendValue<std::uint32_t>(canonical, 0u);
        AppendValue<std::uint32_t>(canonical, 0u);
        AppendValue<std::uint32_t>(canonical, 0u);
        AppendValue<std::uint32_t>(canonical, 0u);
        AppendValue<std::uint32_t>(canonical, 0u);
        AppendValue<std::uint32_t>(canonical, 0u);
        AppendValue<std::uint32_t>(canonical, 0u);
        AppendValue<std::uint32_t>(canonical, 0u);
        const auto reqId = ShaderRecompiler::HashBytes<2>(canonical, {0x5eed0001ull, 0x5eed0002ull});
        std::vector<std::byte> payload;
        AppendValue(payload, reqId[0]);
        AppendValue(payload, reqId[1]);
        payload.insert(payload.end(), canonical.begin(), canonical.end());
        return payload;
    };
    const auto badReqPayload = makeStageRequestPayload(goodCodeId, 99u);
    const auto controlReqPayload = makeStageRequestPayload(goodCodeId, static_cast<std::uint8_t>(ShaderRecompiler::ShaderStage::Compute));

    std::vector<std::byte> badInterpCanonical;
    AppendValue(badInterpCanonical, goodCodeId[0]);
    AppendValue(badInterpCanonical, goodCodeId[1]);
    AppendValue<std::uint64_t>(badInterpCanonical, 0x2000ull);
    AppendValue<std::uint8_t>(badInterpCanonical, 0u);
    AppendValue<std::uint8_t>(badInterpCanonical, static_cast<std::uint8_t>(ShaderRecompiler::ShaderStage::Fragment));
    AppendValue<std::uint32_t>(badInterpCanonical, 64u);
    AppendValue<std::uint32_t>(badInterpCanonical, 0u);
    AppendValue<std::uint32_t>(badInterpCanonical, 0u);
    AppendValue<std::uint32_t>(badInterpCanonical, 0u);
    AppendValue<std::uint32_t>(badInterpCanonical, 0u);
    AppendValue<std::uint32_t>(badInterpCanonical, 0u);
    AppendValue<std::uint32_t>(badInterpCanonical, 128u);
    AppendValue<std::uint32_t>(badInterpCanonical, 1u << 1u);
    AppendValue<std::uint32_t>(badInterpCanonical, 33u);
    const auto badInterpId = ShaderRecompiler::HashBytes<2>(badInterpCanonical, {0x5eed0001ull, 0x5eed0002ull});
    std::vector<std::byte> badInterpPayload;
    AppendValue(badInterpPayload, badInterpId[0]);
    AppendValue(badInterpPayload, badInterpId[1]);
    badInterpPayload.insert(badInterpPayload.end(), badInterpCanonical.begin(), badInterpCanonical.end());

    WriteRawJournal(badEnumsPath, FileHeaderRaw{ShaderRequestJournalMagic, ShaderRequestJournalFormat, 0u, 0u, {0u, 0u}}, {
        {1u, goodCodePayload},
        {1u, badCodePayload},
        {2u, controlReqPayload},
        {2u, badReqPayload},
        {2u, badInterpPayload},
    });
    Require(LoadShaderRequestJournal(badEnumsPath, loaded, &stats), "framed corrupt records should still parse header");
    Require(loaded.size() == 1u && stats.codeRecords == 1u && stats.requestRecords == 1u && stats.droppedRecords == 3u, "control request was not accepted or out-of-range encoding, stage, and interpolator records were not dropped");
    Require(loaded[0].codeId == goodCodeId && loaded[0].stage == ShaderRecompiler::ShaderStage::Compute && loaded[0].codeAddress == 0x1000ull, "control stage request payload mismatch");
}

void TestMaxBytesLimit(const std::filesystem::path& dir) {
    using namespace AgcDriver::Graphics;
    using namespace ShaderRecompiler;

    const auto path = dir / "capped.journal";
    std::vector<std::uint32_t> code1(64u);
    std::vector<std::uint32_t> code2(64u);
    for (std::uint32_t i = 0; i < 64u; ++i) {
        code1[i] = 0x10000000u ^ (i * 0x9e3779b1u);
        code2[i] = 0x20000000u ^ (i * 0x85ebca6bu);
    }

    RecompileRequest req1{};
    req1.shader = {ShaderStage::Compute, 0x1000u, code1, 0u, {}};
    req1.context.waveSize = 64u;
    req1.context.compute = ShaderComputeStageInfo{{64u, 1u, 1u}, 0u, {}, false, 1u, {}};

    RecompileRequest req2 = req1;
    req2.shader.codeAddress = 0x2000u;
    req2.shader.code = code2;

    ShaderRequestJournalWriter writer(path, 640u);
    Require(writer.Record(req1), "first request within cap should succeed");
    Require(!writer.Record(req2), "second request exceeding cap should be refused");
    Require(writer.Totals().capStopped >= 1u, "capStopped counter did not increment");
    Require(std::filesystem::file_size(path) <= 640u, "journal exceeded maxBytes cap");

    std::vector<JournaledShaderRequest> loaded;
    ShaderRequestJournalLoadStats stats{};
    Require(LoadShaderRequestJournal(path, loaded, &stats), "capped journal failed to load");
    Require(loaded.size() == 1u && *loaded[0].code == code1 && stats.droppedRecords == 0u, "capped journal content mismatch");
}

void TestMultiThreadGlobalRecordAndFlush(const std::filesystem::path& cacheRoot) {
    using namespace AgcDriver::Graphics;
    using namespace ShaderRecompiler;

    SetEnvPath("ANYPS5_SHADER_CACHE_DIR", cacheRoot);
    SetEnvAscii("ANYPS5_NO_SHADER_CACHE", "0");
    SetEnvAscii("APS5_SHADER_REQUEST_JOURNAL", "1");
    SetEnvAscii("APS5_SHADER_REQUEST_JOURNAL_MAX_MIB", "64");

    Require(ShaderRequestJournalEnabled(), "global shader request journal did not enable");
    const auto journalPath = ShaderRequestJournalPath();
    Require(journalPath.filename() == "requests.journal", "unexpected global journal filename");

    std::vector<std::vector<std::uint32_t>> codes(8u);
    for (std::uint32_t i = 0; i < 8u; ++i) {
        codes[i] = {0xbf800000u + i, 0x7e000000u + i, 0xbf810000u};
    }

    std::vector<std::thread> threads;
    for (unsigned t = 0; t < 8u; ++t) {
        threads.emplace_back([&, t] {
            for (std::uint32_t variant = 0; variant < 16u; ++variant) {
                const auto codeIdx = variant % 8u;
                const auto lds = (variant / 8u) * 256u + (t % 2u) * 128u;
                RecompileRequest req{};
                req.shader = {ShaderStage::Compute, 0x80000000ull + variant * 0x100ull + (t % 2u) * 0x10ull, codes[codeIdx], 0u, {}};
                req.context.waveSize = 64u;
                req.context.compute = ShaderComputeStageInfo{{64u, 1u, 1u}, lds, {}, false, 1u, {}};
                req.layout = {0u, 0u, 0u, 128u};
                RecordShaderRequest(req);
            }
        });
    }
    for (auto& thread : threads) thread.join();

    FlushShaderRequestJournal();

    std::vector<JournaledShaderRequest> loaded;
    ShaderRequestJournalLoadStats stats{};
    Require(IsShaderRequestJournalFile(journalPath), "global journal magic missing");
    Require(LoadShaderRequestJournal(journalPath, loaded, &stats), "global journal failed to load");
    Require(stats.headerValid && stats.droppedRecords == 0u, "global journal had dropped records");
    Require(stats.codeRecords == 8u, "global journal expected 8 unique codes");
    Require(loaded.size() == 32u, "global journal expected 32 unique requests");

    const auto totals = ShaderRequestJournalTotals();
    Require(totals.recordedCodes == 8u && totals.recordedRequests == 32u && totals.writeFailures == 0u, "global journal counters mismatch");
    Require(totals.duplicateRequests == 96u, "global journal duplicate count mismatch");
}

void TestReadOnlyLoadDoesNotCreateLock(const std::filesystem::path& dir) {
    using namespace AgcDriver::Graphics;
    using namespace ShaderRecompiler;

    const auto srcPath = dir / "ro_src.journal";
    const std::vector<std::uint32_t> code{0xbf810000u, 0xbf800000u};
    RecompileRequest req{};
    req.shader = {ShaderStage::Compute, 0x1000u, code, 0u, {}};
    req.context.waveSize = 64u;
    req.context.compute = ShaderComputeStageInfo{{64u, 1u, 1u}, 0u, {}, false, 1u, {}};
    {
        ShaderRequestJournalWriter writer(srcPath, 16ull << 20u);
        Require(writer.Record(req), "source journal request was not recorded");
    }

    const auto roDir = dir / "ro_load";
    std::filesystem::create_directories(roDir);
    const auto copyPath = roDir / "requests.journal";
    auto copyLockPath = copyPath;
    copyLockPath += ".lock";
    std::filesystem::copy_file(srcPath, copyPath);
    Require(!std::filesystem::exists(copyLockPath), "unexpected pre-existing lock file");

    std::vector<JournaledShaderRequest> loaded;
    ShaderRequestJournalLoadStats stats{};
    Require(LoadShaderRequestJournal(copyPath, loaded, &stats), "read-only journal load failed");
    Require(loaded.size() == 1u && stats.codeRecords == 1u && stats.droppedRecords == 0u, "read-only journal load mismatch");
    Require(!std::filesystem::exists(copyLockPath), "LoadShaderRequestJournal created a lock file beside the journal");
}

void TestRetryAfterFailedAppendAndQueueBudget() {
    using namespace AgcDriver::Graphics;
    using namespace ShaderRecompiler;

    const auto journalPath = ShaderRequestJournalPath();
    auto lockPath = journalPath;
    lockPath += ".lock";

    std::error_code error;
    std::filesystem::remove(lockPath, error);
    Require(std::filesystem::create_directory(lockPath), "failed creating blocking lock directory");

    const auto beforeFail = ShaderRequestJournalTotals();
    const std::vector<std::uint32_t> retryCode{0xbf800000u, 0x7e000009u, 0xbf810000u};
    RecompileRequest retryReq{};
    retryReq.shader = {ShaderStage::Compute, 0x90000000ull, retryCode, 0u, {}};
    retryReq.context.waveSize = 64u;
    retryReq.context.compute = ShaderComputeStageInfo{{64u, 1u, 1u}, 512u, {}, false, 1u, {}};
    retryReq.layout = {0u, 0u, 0u, 128u};
    RecordShaderRequest(retryReq);
    FlushShaderRequestJournal();

    const auto afterFail = ShaderRequestJournalTotals();
    Require(afterFail.writeFailures == beforeFail.writeFailures + 1u, "failed append did not increment writeFailures");
    Require(afterFail.recordedRequests == beforeFail.recordedRequests, "failed append unexpectedly recorded request");
    Require(ShaderRequestJournalInflightCodesForTest() == 0u, "failed append leaked expired inflight code entry");

    Require(std::filesystem::remove(lockPath), "failed removing blocking lock directory");
    RecordShaderRequest(retryReq);
    FlushShaderRequestJournal();

    const auto afterRetry = ShaderRequestJournalTotals();
    Require(afterRetry.recordedRequests == beforeFail.recordedRequests + 1u, "retried request was not recorded after recovery");

    ExclusiveTestLock blocker(lockPath);
    Require(blocker.Held(), "failed acquiring exclusive test lock");
    const auto beforeBudget = ShaderRequestJournalTotals();
    std::vector<std::uint32_t> bigCode(3u * 1024u * 1024u, 0xbf800000u);
    bigCode.back() = 0xbf810000u;
    for (std::uint32_t i = 0u; i < 7u; ++i) {
        bigCode[0] = 0xbf800000u + i;
        RecompileRequest bigReq{};
        bigReq.shader = {ShaderStage::Compute, 0xa0000000ull + i * 0x1000ull, bigCode, 0u, {}};
        bigReq.context.waveSize = 64u;
        bigReq.context.compute = ShaderComputeStageInfo{{64u, 1u, 1u}, 1024u + i, {}, false, 1u, {}};
        bigReq.layout = {0u, 0u, 0u, 128u};
        RecordShaderRequest(bigReq);
    }
    const auto duringBlock = ShaderRequestJournalTotals();
    Require(duringBlock.writeFailures > beforeBudget.writeFailures, "pending capture queue budget did not reject excess captures");

    blocker.Release();
    FlushShaderRequestJournal();

    const auto afterDrain = ShaderRequestJournalTotals();
    Require(afterDrain.recordedRequests < beforeBudget.recordedRequests + 7u, "excess queued requests were unexpectedly recorded");

    bigCode[0] = 0xbf800000u + 6u;
    RecompileRequest retryLast{};
    retryLast.shader = {ShaderStage::Compute, 0xa0000000ull + 6u * 0x1000ull, bigCode, 0u, {}};
    retryLast.context.waveSize = 64u;
    retryLast.context.compute = ShaderComputeStageInfo{{64u, 1u, 1u}, 1030u, {}, false, 1u, {}};
    retryLast.layout = {0u, 0u, 0u, 128u};
    RecordShaderRequest(retryLast);
    FlushShaderRequestJournal();

    const auto afterBudgetRetry = ShaderRequestJournalTotals();
    Require(afterBudgetRetry.recordedRequests == afterDrain.recordedRequests + 1u, "request skipped by queue budget was not retryable after queue drained");

    {
        ExclusiveTestLock sharedBlocker(lockPath);
        Require(sharedBlocker.Held(), "failed acquiring exclusive lock for shared ISA queue budget test");
        const auto beforeShared = ShaderRequestJournalTotals();
        std::vector<std::uint32_t> sharedCode(3u * 1024u * 1024u, 0xbf800000u);
        sharedCode.back() = 0xbf810000u;
        for (std::uint32_t i = 0u; i < 5u; ++i) {
            sharedCode[0] = 0xbf801000u + i;
            RecompileRequest firstVariant{};
            firstVariant.shader = {ShaderStage::Compute, 0xa1000000ull + i * 0x1000ull, sharedCode, 0u, {}};
            firstVariant.context.waveSize = 64u;
            firstVariant.context.compute = ShaderComputeStageInfo{{64u, 1u, 1u}, 1100u + i, {}, false, 1u, {}};
            firstVariant.layout = {0u, 0u, 0u, 128u};
            RecordShaderRequest(firstVariant);

            RecompileRequest secondVariant = firstVariant;
            secondVariant.context.compute->ldsSizeDwords = 1200u + i;
            RecordShaderRequest(secondVariant);
        }
        const auto afterFiveShared = ShaderRequestJournalTotals();
        Require(afterFiveShared.writeFailures == beforeShared.writeFailures, "shared ISA variants unexpectedly exceeded queue budget");

        sharedCode[0] = 0xbf801000u + 5u;
        RecompileRequest sixthCodeReq{};
        sixthCodeReq.shader = {ShaderStage::Compute, 0xa1005000ull, sharedCode, 0u, {}};
        sixthCodeReq.context.waveSize = 64u;
        sixthCodeReq.context.compute = ShaderComputeStageInfo{{64u, 1u, 1u}, 1105u, {}, false, 1u, {}};
        sixthCodeReq.layout = {0u, 0u, 0u, 128u};
        RecordShaderRequest(sixthCodeReq);

        const auto afterSixth = ShaderRequestJournalTotals();
        Require(afterSixth.writeFailures == beforeShared.writeFailures + 1u, "shared ISA buffer was released from queue budget while variant remained queued");

        sharedBlocker.Release();
        FlushShaderRequestJournal();

        const auto afterSharedDrain = ShaderRequestJournalTotals();
        Require(afterSharedDrain.recordedRequests == beforeShared.recordedRequests + 10u, "shared ISA queued variants were not all recorded after drain");
        Require(ShaderRequestJournalInflightCodesForTest() == 0u, "inflight codes map was not cleared after queue drain");
    }
}

void TestReplacementRevalidatesIndex(const std::filesystem::path& dir, bool async) {
    using namespace AgcDriver::Graphics;
    using namespace ShaderRecompiler;

    const std::vector<std::uint32_t> firstCode{0xbf800000u, 0x7e0000a1u, 0xbf810000u};
    const std::vector<std::uint32_t> otherCode{0xbf800000u, 0x7e0000b1u, 0xbf810000u};
    RecompileRequest first{};
    first.shader = {ShaderStage::Compute, 0xc0000000ull, firstCode, 0u, {}};
    first.context.waveSize = 64u;
    first.context.compute = ShaderComputeStageInfo{{64u, 1u, 1u}, 0u, {}, false, 1u, {}};
    first.layout = {0u, 0u, 0u, 128u};
    auto other = first;
    other.shader.code = otherCode;
    other.shader.codeAddress += 0x1000u;
    auto newRequest = first;
    newRequest.context.compute->ldsSizeDwords = 128u;

    const auto path = async ? ShaderRequestJournalPath() : dir / "replace-index.journal";
    ShaderRequestJournalWriter writer(path, 64u << 20u);
    const auto submit = [&](const RecompileRequest& request) {
        if (async) {
            RecordShaderRequest(request);
            FlushShaderRequestJournal();
        } else {
            Require(writer.Record(request), "request was not persisted after replacement");
        }
    };
    submit(first);
    const auto replacementPath = dir / (async ? "async-replacement.journal" : "sync-replacement.journal");
    ShaderRequestJournalWriter replacement(replacementPath, 64u << 20u);
    Require(replacement.Record(other), "could not write replacement journal");
    if (!async) Require(std::filesystem::file_size(path) == std::filesystem::file_size(replacementPath), "replacement must preserve file length");

    const auto replace = [&] {
        auto lockPath = path;
        lockPath += ".lock";
        ExclusiveTestLock lock(lockPath);
        Require(lock.Held(), "cannot hold lock for journal replacement");
        std::filesystem::remove(path);
        std::filesystem::copy_file(replacementPath, path);
    };
    const auto check = [&](std::uint64_t address) {
        std::vector<JournaledShaderRequest> loaded;
        ShaderRequestJournalLoadStats stats{};
        Require(LoadShaderRequestJournal(path, loaded, &stats), "replaced journal failed to load");
        Require(loaded.size() == 2u && stats.codeRecords == 2u && stats.droppedRecords == 0u,
                "replaced journal omitted a request or its code record");
        Require(loaded.back().codeAddress == address && *loaded.back().code == firstCode,
                "replaced journal did not persist the expected code");
    };
    replace();
    submit(first);
    check(first.shader.codeAddress);

    if (!async) {
        std::filesystem::remove(path);
        submit(first);
        Require(std::filesystem::file_size(path) == std::filesystem::file_size(replacementPath), "second replacement must preserve file length");
        replace();
        submit(newRequest);
        check(newRequest.shader.codeAddress);
    }
}

void TestShutdownWithHeldLock(const std::filesystem::path& cacheRoot) {
    using namespace AgcDriver::Graphics;
    using namespace ShaderRecompiler;

    SetEnvPath("ANYPS5_SHADER_CACHE_DIR", cacheRoot);
    SetEnvAscii("ANYPS5_NO_SHADER_CACHE", "0");
    SetEnvAscii("APS5_SHADER_REQUEST_JOURNAL", "1");
    auto lockPath = ShaderRequestJournalPath();
    std::filesystem::create_directories(lockPath.parent_path());
    lockPath += ".lock";
    ExclusiveTestLock blocker(lockPath);
    Require(blocker.Held(), "cannot hold lock throughout journal shutdown");

    const std::vector<std::uint32_t> code{0xbf800000u, 0x7e0000a1u, 0xbf810000u};
    RecompileRequest request{};
    request.shader = {ShaderStage::Compute, 0xc0000000ull, code, 0u, {}};
    request.context.waveSize = 64u;
    request.context.compute = ShaderComputeStageInfo{{64u, 1u, 1u}, 0u, {}, false, 1u, {}};
    request.layout = {0u, 0u, 0u, 128u};
    RecordShaderRequest(request);
    request.context.compute->ldsSizeDwords = 128u;
    RecordShaderRequest(request);

    const auto started = std::chrono::steady_clock::now();
    ShutdownShaderRequestJournal();
    Require(std::chrono::steady_clock::now() - started < std::chrono::seconds(5), "journal shutdown exceeded lock wait deadline");
    const auto totals = ShaderRequestJournalTotals();
    Require(ShaderRequestJournalWorkers() == 0u && totals.recordedRequests == 0u && totals.writeFailures == 2u,
            "shutdown did not account for both unwritten captures");
}

void TestShutdownDrainsAndJoinsWorker() {
    using namespace AgcDriver::Graphics;
    using namespace ShaderRecompiler;

    Require(ShaderRequestJournalWorkers() == 1u, "expected one running shader request journal worker before shutdown");
    const auto journalPath = ShaderRequestJournalPath();
    auto lockPath = journalPath;
    lockPath += ".lock";

    const auto before = ShaderRequestJournalTotals();
    const std::vector<std::uint32_t> shutdownCode1{0xbf800000u, 0x7e000011u, 0xbf810000u};
    const std::vector<std::uint32_t> shutdownCode2{0xbf800000u, 0x7e000012u, 0xbf810000u};

    RecompileRequest req1{};
    req1.shader = {ShaderStage::Compute, 0xb0000000ull, shutdownCode1, 0u, {}};
    req1.context.waveSize = 64u;
    req1.context.compute = ShaderComputeStageInfo{{64u, 1u, 1u}, 2048u, {}, false, 1u, {}};
    req1.layout = {0u, 0u, 0u, 128u};

    RecompileRequest req2{};
    req2.shader = {ShaderStage::Compute, 0xb0001000ull, shutdownCode2, 0u, {}};
    req2.context.waveSize = 64u;
    req2.context.compute = ShaderComputeStageInfo{{64u, 1u, 1u}, 2176u, {}, false, 1u, {}};
    req2.layout = {0u, 0u, 0u, 128u};

    ExclusiveTestLock blocker(lockPath);
    Require(blocker.Held(), "failed acquiring exclusive lock before shutdown drain test");
    RecordShaderRequest(req1);
    RecordShaderRequest(req2);

    std::thread stopper([] {
        ShutdownShaderRequestJournal();
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    blocker.Release();
    stopper.join();

    Require(ShaderRequestJournalWorkers() == 0u, "shader request journal worker did not stop on shutdown");

    const auto afterShutdown = ShaderRequestJournalTotals();
    Require(afterShutdown.recordedRequests == before.recordedRequests + 2u, "shutdown did not drain pending journal requests");

    std::vector<JournaledShaderRequest> loaded;
    ShaderRequestJournalLoadStats stats{};
    Require(LoadShaderRequestJournal(journalPath, loaded, &stats), "journal failed to load after shutdown");
    bool foundReq1 = false;
    bool foundReq2 = false;
    for (const auto& entry : loaded) {
        if (entry.codeAddress == req1.shader.codeAddress) foundReq1 = true;
        if (entry.codeAddress == req2.shader.codeAddress) foundReq2 = true;
    }
    Require(foundReq1 && foundReq2, "drained shutdown requests missing from persisted journal");

    ShutdownShaderRequestJournal();
    FlushShaderRequestJournal();
    Require(ShaderRequestJournalWorkers() == 0u, "repeated shutdown or flush restarted journal worker");

    const std::vector<std::uint32_t> postShutdownCode{0xbf800000u, 0x7e000013u, 0xbf810000u};
    RecompileRequest postReq{};
    postReq.shader = {ShaderStage::Compute, 0xb0002000ull, postShutdownCode, 0u, {}};
    postReq.context.waveSize = 64u;
    postReq.context.compute = ShaderComputeStageInfo{{64u, 1u, 1u}, 2304u, {}, false, 1u, {}};
    postReq.layout = {0u, 0u, 0u, 128u};
    RecordShaderRequest(postReq);
    FlushShaderRequestJournal();
    Require(ShaderRequestJournalWorkers() == 0u, "post-shutdown record restarted journal worker");
    Require(ShaderRequestJournalTotals().recordedRequests == afterShutdown.recordedRequests, "post-shutdown request was unexpectedly recorded");
}

} // namespace

int main(int argc, char** argv) {
    try {
        TempDir root("agc_shader_request_journal_test");
        if (argc == 2 && std::string_view(argv[1]) == "--shutdown-held-lock") {
            TestShutdownWithHeldLock(root.path / "cache");
            return 0;
        }
        TestAllStageRoundtrip(root.path);
        TestDedupAndTornTail(root.path);
        TestTornTailResizeFailureAndReinitIndexReset(root.path);
        TestAddressSensitiveSuppressionVariants(root.path);
        TestCorruptAndOutOfRangeRejection(root.path);
        TestMaxBytesLimit(root.path);
        TestReplacementRevalidatesIndex(root.path, false);
        TestReadOnlyLoadDoesNotCreateLock(root.path);
        Require(AgcDriver::Graphics::ShaderRequestJournalWorkers() == 0u, "shader request journal worker started before initialization");
        TestMultiThreadGlobalRecordAndFlush(root.path / "cache");
        TestRetryAfterFailedAppendAndQueueBudget();
        TestReplacementRevalidatesIndex(root.path, true);
        TestShutdownDrainsAndJoinsWorker();
        std::printf("agc_shader_request_journal_tests: passed\n");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "agc_shader_request_journal_tests: failed: %s\n", error.what());
        return 1;
    }
}
