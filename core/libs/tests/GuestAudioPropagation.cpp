#include "prx/libSceAudioPropagation/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include <cerrno>
#include "prx/libSceAudioPropagation/AudioPropagation.hpp"
#include "prx/libSceAudioPropagation/RenderDsp.hpp"

#include <array>
#include <cmath>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdarg>
#include <algorithm>
#include <iterator>
#include <cstdint>
#include <thread>
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#ifndef _WIN32
#include <sys/mman.h>
#include <sys/resource.h>
#include <unistd.h>
#endif
#include <stdexcept>
#include <typeinfo>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace {

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "AudioPropagation: %s\n", message);
        std::abort();
    }
}

void TestSignedPcmConversionVectorTails() {
    constexpr std::array<std::size_t, 8> counts{0, 1, 7, 8, 9, 15, 16, 17};
    constexpr std::int16_t inputGuard = 12345;
    constexpr float outputGuard = 12345.0f;
    for (const std::size_t count : counts) {
        std::array<std::int16_t, 19> input{};
        input.front() = inputGuard;
        input.back() = inputGuard;
        for (std::size_t index = 0; index < count; ++index) {
            constexpr std::array<std::int16_t, 3> samples{32767, -32768, 0};
            input[index + 1] = samples[index % samples.size()];
        }

        std::array<float, 19> expected{};
        std::array<float, 19> actual{};
        expected.fill(outputGuard);
        actual.fill(outputGuard);
        AudioPropagation::Dsp::convertS16ToF32Scalar(input.data() + 1, expected.data() + 1, count);
        AudioPropagation::Dsp::convertS16ToF32(input.data() + 1, actual.data() + 1, count);
        Require(expected.front() == outputGuard && expected.back() == outputGuard, "scalar PCM conversion output guards");
        Require(actual.front() == outputGuard && actual.back() == outputGuard, "dispatched PCM conversion output guards");
        Require(input.front() == inputGuard && input.back() == inputGuard, "PCM conversion input guards");
        for (std::size_t index = 0; index < count; ++index) {
            Require(actual[index + 1] == expected[index + 1], "dispatched PCM conversion matches scalar");
        }
        if (count != 0) {
            Require(actual[1] == 1.0f, "positive full-scale PCM maps to one");
        }
        if (count > 1) {
            Require(actual[2] < -1.0f, "negative full-scale PCM remains below minus one");
        }

#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
        if (AudioPropagation::Dsp::cpuSupportsAvx2()) {
            std::array<float, 19> vector{};
            vector.fill(outputGuard);
            AudioPropagation::Dsp::convertS16ToF32Avx2(input.data() + 1, vector.data() + 1, count);
            Require(vector.front() == outputGuard && vector.back() == outputGuard, "AVX2 PCM conversion output guards");
            for (std::size_t index = 0; index < count; ++index) {
                Require(vector[index + 1] == expected[index + 1], "AVX2 PCM conversion matches scalar");
            }
        }
#endif
    }
}

template<typename TException, typename TCall>
void RequireThrows(TCall call, const char* message) {
    try {
        call();
    } catch (const TException&) {
        return;
    } catch (...) {
        Require(false, message);
    }
    Require(false, message);
}

template<typename TCall>
void RequireNotImplemented(TCall call, const char* function, const char* message) {
    const std::uint64_t before = NotImplementedCalls_nid_no_patch();
    try {
        call();
    } catch (const std::runtime_error& error) {
        if (typeid(error) == typeid(std::runtime_error) &&
            std::string(error.what()) == std::string(function) + " not implemented" &&
            NotImplementedCalls_nid_no_patch() > before) return;
        Require(false, message);
    }
    Require(false, message);
}

void* Resolve(const char* name) {
#ifdef _WIN32
    const HMODULE module = GetModuleHandleA("libSceAudioPropagation.prx");
    Require(module != nullptr, "library module");
    return reinterpret_cast<void*>(GetProcAddress(module, name));
#else
    return dlsym(RTLD_DEFAULT, name);
#endif
}

AudioPropagationSystemMemory Memory() {
    AudioPropagationSystemMemory memory{};
    memory.desc = {AudioPropagation::SystemMemoryId, AudioPropagation::SystemMemorySize};
    return memory;
}

AudioPropagation::Attribute Attribute(const void* value, std::size_t size) {
    AudioPropagation::Attribute attribute{};
    attribute.id = 0x20000;
    attribute.value = value;
    attribute.valueSize = size;
    return attribute;
}

struct ReportProbe {
    std::uint32_t calls = 0;
    bool fieldsMatch = false;
    int integerArgument = 0;
    const char* stringArgument = nullptr;
    double floatingArgument = 0.0;
};

#ifdef _WIN32
using TestVaList = __builtin_sysv_va_list;
#else
using TestVaList = std::va_list;
#endif

static_assert(sizeof(TestVaList) == sizeof(AudioPropagation::ReportArguments));

TestVaList& ReportArguments(AudioPropagation::ReportInfo* report) {
    return *reinterpret_cast<TestVaList*>(&report->arguments);
}

struct MixedReportProbe {
    std::uint32_t calls = 0;
    int integer = 0;
    double floating = 0.0;
    const char* text = nullptr;
};

void APS5_VABI CaptureMixedReport(const AudioPropagation::ReportInfo* report, void* userData) {
    auto& probe = *static_cast<MixedReportProbe*>(userData);
    auto& arguments = ReportArguments(const_cast<AudioPropagation::ReportInfo*>(report));
    probe.integer = va_arg(arguments, int);
    probe.floating = va_arg(arguments, double);
    probe.text = va_arg(arguments, const char*);
    ++probe.calls;
}

struct FloatingReportProbe {
    std::uint32_t calls = 0;
    std::array<double, 9> values{};
};

void APS5_VABI CaptureFloatingReport(const AudioPropagation::ReportInfo* report, void* userData) {
    auto& probe = *static_cast<FloatingReportProbe*>(userData);
    auto& arguments = ReportArguments(const_cast<AudioPropagation::ReportInfo*>(report));
    for (auto& value : probe.values) value = va_arg(arguments, double);
    ++probe.calls;
}

struct IntegerReportProbe {
    std::uint32_t calls = 0;
    int integer = 0;
    const char* text = nullptr;
};

void APS5_VABI CaptureIntegerReport(const AudioPropagation::ReportInfo* report, void* userData) {
    auto& probe = *static_cast<IntegerReportProbe*>(userData);
    auto& arguments = ReportArguments(const_cast<AudioPropagation::ReportInfo*>(report));
    probe.integer = va_arg(arguments, int);
    probe.text = va_arg(arguments, const char*);
    ++probe.calls;
}

void APS5_VABI CountReport(const AudioPropagation::ReportInfo*, void* userData) {
    ++*static_cast<std::uint32_t*>(userData);
}

void APS5_VABI CaptureReport(const AudioPropagation::ReportInfo* report, void* userData) {
    auto& probe = *static_cast<ReportProbe*>(userData);
    ++probe.calls;
    probe.fieldsMatch = report && report->size == sizeof(*report) && report->handle == 0x1234 &&
        report->category == 0 && report->result == -7 && report->operation == 9 &&
        report->function && std::strcmp(report->function, "sceAudioPropagationTest") == 0 &&
        report->format && std::strcmp(report->format, "%d %s %f") == 0;
    std::memcpy(&probe.integerArgument, report->arguments.overflowArguments, sizeof(probe.integerArgument));
    std::memcpy(&probe.stringArgument, static_cast<const std::byte*>(report->arguments.overflowArguments) + sizeof(std::uint64_t), sizeof(probe.stringArgument));
    std::memcpy(&probe.floatingArgument, static_cast<const std::byte*>(report->arguments.savedRegisters) + 48, sizeof(probe.floatingArgument));
}

struct SelfUnregisterProbe {
    AudioPropagation::ReportRegistration* registration = nullptr;
    std::uint32_t calls = 0;
};

void APS5_VABI SelfUnregisterReport(const AudioPropagation::ReportInfo*, void* userData) {
    auto& probe = *static_cast<SelfUnregisterProbe*>(userData);
    ++probe.calls;
    Require(sceAudioPropagationReportUnregisterHandler(probe.registration) == 0, "report self-unregister failed");
}

struct BlockingReportProbe {
    std::atomic<bool> entered{false};
    std::atomic<bool> release{false};
    std::atomic<std::uint32_t> calls{0};
};

void APS5_VABI BlockingReport(const AudioPropagation::ReportInfo*, void* userData) {
    auto& probe = *static_cast<BlockingReportProbe*>(userData);
    probe.calls.fetch_add(1, std::memory_order_relaxed);
    probe.entered.store(true, std::memory_order_release);
    while (!probe.release.load(std::memory_order_acquire)) std::this_thread::yield();
}


void TestQueryInfo() {
    using namespace AudioPropagation;
    const AudioPropagation::SystemOptions options{{AudioPropagation::SystemOptionsId, AudioPropagation::SystemOptionsSize}, 1, 4, 6, 1, 256, 343.0f, 343.0f, 0, {}};
    auto memory = Memory();
    Require(sceAudioPropagationSystemQueryMemory(&options, &memory) == 0, "query info system memory");
    std::vector<std::uint64_t> arenaStorage((memory.size_cpu_mem + 7) / 8);
    memory.p_cpu_mem = arenaStorage.data();
    AudioPropagationHandle system = 0;
    Require(sceAudioPropagationSystemCreate(&options, &memory, &system) == 0, "query info system create");
    AudioPropagationHandle source = 0;
    Require(sceAudioPropagationSourceCreate(system, &source) == 0, "query info source create");
    AudioPropagationHandle rooms[2]{};
    Require(sceAudioPropagationRoomCreate(system, &rooms[0]) == 0 && sceAudioPropagationRoomCreate(system, &rooms[1]) == 0, "query info rooms");

    std::array<std::uint8_t, MaterialSize> materialA{};
    auto* descriptorA = reinterpret_cast<AudioPropagationStructDescriptor*>(materialA.data());
    descriptorA->id = MaterialId;
    descriptorA->size = MaterialSize;
    materialA[4] = 0x12;
    materialA[5] = 0x34;
    for (std::size_t i = 0; i < 15; ++i) materialA[0x10 + i] = static_cast<std::uint8_t>(0x90 + i);
    materialA[0x1f] = 0xEE;
    for (std::size_t i = 0; i < 28; ++i) materialA[0x20 + i] = static_cast<std::uint8_t>(0xA0 + i);
    materialA[0x3c] = 0x11;
    materialA[0x3d] = 0x22;
    materialA[0x3e] = 0x33;
    materialA[0x3f] = 0x44;
    AudioPropagationHandle materialHandleA = 0;
    Require(sceAudioPropagationSystemRegisterMaterial(system, reinterpret_cast<const AudioPropagationStructDescriptor*>(materialA.data()), &materialHandleA) == 0, "query info material A");
    std::array<std::uint8_t, MaterialSize> materialB{};
    auto* descriptorB = reinterpret_cast<AudioPropagationStructDescriptor*>(materialB.data());
    descriptorB->id = MaterialId;
    descriptorB->size = MaterialSize;
    materialB[0x20] = 0x55;
    AudioPropagationHandle materialHandleB = 0;
    Require(sceAudioPropagationSystemRegisterMaterial(system, reinterpret_cast<const AudioPropagationStructDescriptor*>(materialB.data()), &materialHandleB) == 0, "query info material B");

    std::array<std::uint8_t, 0x58> materialBytes{};
    materialBytes.fill(0xCD);
    auto* materialInfo = reinterpret_cast<MaterialInfo*>(materialBytes.data());
    Require(sceAudioPropagationMaterialQueryInfo(materialHandleA, materialInfo) == 0, "material query info");
    Require(materialInfo->system == system && materialInfo->id == MaterialId && materialInfo->reserved0 == 0 && materialInfo->size == MaterialSize, "material info header");
    Require(std::memcmp(materialInfo->opaque.data(), materialA.data() + 0x10, materialInfo->opaque.size()) == 0, "material info opaque prefix");
    Require(materialInfo->reserved1 == 0, "material info reserved byte");
    Require(std::memcmp(materialInfo->parameters.data(), materialA.data() + 0x20, materialInfo->parameters.size()) == 0, "material info parameters");
    Require(materialInfo->reserved2 == 0 && materialInfo->index == 0, "material info index and reserved tail");
    Require(std::all_of(materialBytes.begin() + 0x4c, materialBytes.end(), [](std::uint8_t byte) { return byte == 0xCD; }), "material info wrote past its size");
    Require(sceAudioPropagationMaterialQueryInfo(materialHandleB, materialInfo) == 0 && materialInfo->index == 1 && materialInfo->parameters[0] == 0x55, "second material info");
    Require(sceAudioPropagationMaterialQueryInfo(0x12345678u, materialInfo) == ErrorInvalidHandle, "material info unknown handle");
    Require(sceAudioPropagationMaterialQueryInfo(materialHandleA, nullptr) == ErrorNullPointer, "material info null output");
    Require(sceAudioPropagationMaterialQueryInfo(0x12345678u, nullptr) == ErrorInvalidHandle, "material info handle precedence");
    errno = 71;
    Require(sceAudioPropagationMaterialQueryInfo(materialHandleA, reinterpret_cast<MaterialInfo*>(0x10)) == ErrorNullPointer && errno == 71, "material info unwritable output");
    Require(sceAudioPropagationSystemUnregisterMaterial(materialHandleA) == 0, "unregister material A");
    Require(sceAudioPropagationMaterialQueryInfo(materialHandleA, materialInfo) == ErrorInvalidHandle, "material info after unregister");
    std::array<std::uint8_t, MaterialSize> materialC{};
    auto* descriptorC = reinterpret_cast<AudioPropagationStructDescriptor*>(materialC.data());
    descriptorC->id = MaterialId;
    descriptorC->size = MaterialSize;
    materialC[0x20] = 0x66;
    AudioPropagationHandle materialHandleC = 0;
    Require(sceAudioPropagationSystemRegisterMaterial(system, reinterpret_cast<const AudioPropagationStructDescriptor*>(materialC.data()), &materialHandleC) == 0, "query info material C");
    Require(sceAudioPropagationMaterialQueryInfo(materialHandleC, materialInfo) == 0 && materialInfo->index == 0 && materialInfo->parameters[0] == 0x66, "material slot reuse in query info");

    const float row0[4]{1.0f, 0.0f, 0.0f, 0.0f};
    const float row1[4]{0.0f, 2.0f, 0.0f, 0.0f};
    const float row2[4]{0.0f, 0.0f, 3.0f, 0.0f};
    const float row3[4]{0.5f, 0.25f, 0.125f, 1.0f};
    PortalParams portalParams{};
    portalParams.desc = {PortalParamsId, PortalParamsSize};
    std::memcpy(portalParams.rows[0], row0, sizeof(row0));
    std::memcpy(portalParams.rows[1], row1, sizeof(row1));
    std::memcpy(portalParams.rows[2], row2, sizeof(row2));
    std::memcpy(portalParams.rows[3], row3, sizeof(row3));
    portalParams.rooms[0] = rooms[0];
    portalParams.rooms[1] = rooms[1];
    AudioPropagationHandle portal = 0;
    Require(sceAudioPropagationPortalCreate(system, &portalParams, &portal) == 0, "query info portal create");
    std::array<std::uint8_t, 0x70> portalBytes{};
    portalBytes.fill(0xCD);
    auto* portalInfo = reinterpret_cast<PortalInfo*>(portalBytes.data());
    Require(sceAudioPropagationPortalQueryInfo(portal, portalInfo, sizeof(PortalInfo)) == 0, "portal query info");
    Require(portalInfo->system == system && portalInfo->rooms[0] == rooms[0] && portalInfo->rooms[1] == rooms[1], "portal info handles");
    Require(std::memcmp(portalInfo->rows[0].data(), row0, sizeof(row0)) == 0 && std::memcmp(portalInfo->rows[1].data(), row3, sizeof(row3)) == 0 &&
            std::memcmp(portalInfo->rows[2].data(), row1, sizeof(row1)) == 0 && std::memcmp(portalInfo->rows[3].data(), row2, sizeof(row2)) == 0,
            "measured portal create stores native row order");
    Require(std::all_of(portalBytes.begin() + 0x58, portalBytes.end(), [](std::uint8_t byte) { return byte == 0xCD; }), "portal info wrote past its size");
    const float setRows[4][4]{{4.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 5.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 6.0f, 0.0f}, {1.0f, 2.0f, 3.0f, 1.0f}};
    std::array<AudioPropagationHandle, 2> swappedRooms{rooms[1], rooms[0]};
    const AudioPropagation::Attribute portalAttrs[] = {
        {0x10000, 0, setRows[0], sizeof(setRows[0]), 0, 0},
        {0x10002, 0, setRows[1], sizeof(setRows[1]), 0, 0},
        {0x10003, 0, setRows[2], sizeof(setRows[2]), 0, 0},
        {0x10004, 0, setRows[3], sizeof(setRows[3]), 0, 0},
        {0x10001, 0, swappedRooms.data(), sizeof(swappedRooms), 0, 0},
    };
    Require(sceAudioPropagationPortalSetAttributes(portal, portalAttrs, 5) == 0, "measured set portal rows for query info");
    Require(sceAudioPropagationPortalQueryInfo(portal, portalInfo, sizeof(PortalInfo)) == 0, "portal query info after set");
    for (std::size_t row = 0; row < 4; ++row) {
        Require(std::memcmp(portalInfo->rows[row].data(), setRows[row], sizeof(setRows[row])) == 0, "measured portal info set row");
    }
    Require(portalInfo->rooms[0] == rooms[1] && portalInfo->rooms[1] == rooms[0], "portal info set rooms");
    Require(sceAudioPropagationPortalQueryInfo(0x12345678u, portalInfo, sizeof(PortalInfo)) == ErrorInvalidHandle, "portal info unknown handle");
    Require(sceAudioPropagationPortalQueryInfo(portal, nullptr, sizeof(PortalInfo)) == ErrorNullPointer, "portal info null output");
    Require(sceAudioPropagationPortalQueryInfo(portal, portalInfo, sizeof(PortalInfo) - 1) == ErrorNullPointer, "portal info small output");
    Require(sceAudioPropagationPortalQueryInfo(0x12345678u, nullptr, 0) == ErrorInvalidHandle, "portal info handle precedence");
    errno = 71;
    Require(sceAudioPropagationPortalQueryInfo(portal, reinterpret_cast<PortalInfo*>(0x10), sizeof(PortalInfo)) == ErrorNullPointer && errno == 71, "portal info unwritable output");

    AudioPropagationHandle paths[2]{};
    Require(sceAudioPropagationSourceGetAudioPath(source, 0, &paths[0]) == 0 && sceAudioPropagationSourceGetAudioPath(source, 1, &paths[1]) == 0, "query info paths");
    std::array<std::uint8_t, 0x100> pathBytes{};
    pathBytes.fill(0xCD);
    auto* pathInfo = reinterpret_cast<AudioPathInfo*>(pathBytes.data());
    Require(sceAudioPropagationAudioPathQueryInfo(paths[0], pathInfo) == 0, "fresh path query info");
    Require(pathInfo->system == system && pathInfo->index == 0 && pathInfo->pointCount == 0 && pathInfo->gain == 0.0f &&
            pathInfo->attenuation == 0.0f && pathInfo->parameter18 == 0.0f && pathInfo->flags == PathInvalid, "fresh path info fields");
    Require(std::all_of(pathBytes.begin() + sizeof(AudioPathInfo), pathBytes.end(), [](std::uint8_t byte) { return byte == 0xCD; }), "fresh path info wrote points");
    Require(sceAudioPropagationAudioPathQueryInfo(paths[1], pathInfo) == 0 && pathInfo->index == 1 && pathInfo->pointCount == 0, "second path index");
    Require(sceAudioPropagationAudioPathQueryInfo(0x12345678u, pathInfo) == ErrorInvalidHandle, "path info unknown handle");
    Require(sceAudioPropagationAudioPathQueryInfo(paths[0], nullptr) == ErrorNullPointer, "path info null output");
    Require(sceAudioPropagationAudioPathQueryInfo(0x12345678u, nullptr) == ErrorInvalidHandle, "path info handle precedence");
    errno = 71;
    Require(sceAudioPropagationAudioPathQueryInfo(paths[0], reinterpret_cast<AudioPathInfo*>(0x10)) == ErrorNullPointer && errno == 71, "path info unwritable output");

    AudioPath path{};
    path.desc = {PathId, sizeof(AudioPath)};
    path.pointCount = 3;
    path.flags = 0;
    for (auto& point : path.points) {
        point.desc = {PathPointId, sizeof(PathPoint)};
        point.material = materialHandleB;
    }
    path.points[0].position[0] = 0.0f; path.points[0].position[1] = 0.0f; path.points[0].position[2] = 0.0f; path.points[0].gain = 0.5f;
    path.points[1].position[0] = 3.0f; path.points[1].position[1] = 4.0f; path.points[1].position[2] = 0.0f; path.points[1].gain = 0.25f; path.points[1].material = materialHandleC;
    path.points[2].position[0] = 3.0f; path.points[2].position[1] = 4.0f; path.points[2].position[2] = 12.0f; path.points[2].gain = 0.125f;
    Require(sceAudioPropagationSourceSetAudioPath(paths[0], &path, 0.8f) == 0, "set measured path for query info");
    pathBytes.fill(0xCD);
    Require(sceAudioPropagationAudioPathQueryInfo(paths[0], pathInfo) == 0, "configured path query info");
    Require(pathInfo->system == system && pathInfo->index == 0 && pathInfo->pointCount == 3 && pathInfo->flags == 0, "configured path header");
    Require(std::fabs(pathInfo->gain - 0.0125f) < 1e-7f, "configured path effective gain");
    Require(std::fabs(pathInfo->attenuation - (1.0f / 17.0f)) < 1e-6f, "configured path attenuation");
    Require(pathInfo->parameter18 == 0.0f, "configured path field 18");
    auto* pointInfos = reinterpret_cast<AudioPathPointInfo*>(pathBytes.data() + sizeof(AudioPathInfo));
    for (std::size_t index = 0; index < 3; ++index) {
        Require(pointInfos[index].position[0] == path.points[index].position[0] &&
                pointInfos[index].position[1] == path.points[index].position[1] &&
                pointInfos[index].position[2] == path.points[index].position[2] &&
                pointInfos[index].position[3] == 0.0f && pointInfos[index].gain == path.points[index].gain, "path point info values");
        const AudioPropagationHandle expectedMaterial = index == 1 ? materialHandleC : DefaultMaterialHandle;
        Require(pointInfos[index].material == expectedMaterial, "path point info material");
        const std::size_t paddingOffset = sizeof(AudioPathInfo) + index * sizeof(AudioPathPointInfo) + offsetof(AudioPathPointInfo, reserved);
        Require(std::all_of(pathBytes.begin() + paddingOffset, pathBytes.begin() + paddingOffset + sizeof(std::uint32_t), [](std::uint8_t byte) { return byte == 0xCD; }),
                "path point info touched padding");
    }
    Require(std::all_of(pathBytes.begin() + sizeof(AudioPathInfo) + 3 * sizeof(AudioPathPointInfo), pathBytes.end(), [](std::uint8_t byte) { return byte == 0xCD; }),
            "path info wrote past its points");

    Require(sceAudioPropagationPortalDestroy(system, portal) == 0, "query info portal destroy");
    Require(sceAudioPropagationPortalQueryInfo(portal, portalInfo, sizeof(PortalInfo)) == ErrorInvalidHandle, "portal info after destroy");
    Require(sceAudioPropagationSystemDestroy(system) == 0, "query info system destroy");
    Require(sceAudioPropagationMaterialQueryInfo(materialHandleB, materialInfo) == ErrorInvalidHandle, "material info after system destroy");
    Require(sceAudioPropagationAudioPathQueryInfo(paths[0], pathInfo) == ErrorInvalidHandle, "path info after system destroy");
}

struct MeasuredPathQuery {
    AudioPropagation::AudioPathInfo info{};
    std::array<AudioPropagation::AudioPathPointInfo, 4> points{};
};

MeasuredPathQuery QueryMeasuredPath(AudioPropagationHandle path) {
    struct Storage {
        AudioPropagation::AudioPathInfo info;
        AudioPropagation::AudioPathPointInfo points[4];
    } storage{};
    std::memset(&storage, 0xCD, sizeof(storage));
    Require(sceAudioPropagationAudioPathQueryInfo(path, &storage.info) == 0, "query measured path");
    MeasuredPathQuery result{};
    result.info = storage.info;
    for (std::size_t index = 0; index < 4; ++index) result.points[index] = storage.points[index];
    return result;
}

AudioPropagation::AudioPath MeasuredThreePointPath(float x0, float x1, float x2, float g0, float g1, float g2, std::uint32_t flags = 0) {
    AudioPropagation::AudioPath path{};
    path.desc = {AudioPropagation::PathId, sizeof(path)};
    path.pointCount = 3;
    path.flags = flags;
    for (auto& point : path.points) {
        point.desc = {AudioPropagation::PathPointId, sizeof(point)};
        point.gain = 1.0f;
    }
    path.points[0].position[0] = x0;
    path.points[1].position[0] = x1;
    path.points[2].position[0] = x2;
    path.points[0].gain = g0;
    path.points[1].gain = g1;
    path.points[2].gain = g2;
    return path;
}

void TestMeasuredContracts() {
    const AudioPropagation::SystemOptions options{{AudioPropagation::SystemOptionsId, AudioPropagation::SystemOptionsSize}, 2, 2, 6, 1, 256, 343.0f, 343.0f, 0, {}};
    auto memory = Memory();
    Require(sceAudioPropagationSystemQueryMemory(&options, &memory) == 0, "measured contracts memory query");
    std::vector<std::uint64_t> arenaStorage((memory.size_cpu_mem + 7) / 8);
    auto* arena = reinterpret_cast<std::uint8_t*>(arenaStorage.data());
    AudioPropagationHandle system = 0;
    auto badMemory = memory;
    badMemory.p_cpu_mem = arena;
    badMemory.size_cpu_mem = memory.size_cpu_mem;
    badMemory.desc.size--;
    Require(sceAudioPropagationSystemCreate(&options, &badMemory, &system) == AudioPropagation::ErrorInvalidDescriptor, "system create bad memory descriptor");
    memory.p_cpu_mem = arena;
    Require(sceAudioPropagationSystemCreate(&options, &memory, &system) == 0, "measured contracts system create");

    AudioPropagationHandle source = 0;
    AudioPropagationHandle otherSource = 0;
    AudioPropagationHandle roomA = 0;
    AudioPropagationHandle roomB = 0;
    Require(sceAudioPropagationSourceCreate(system, &source) == 0 && sceAudioPropagationSourceCreate(system, &otherSource) == 0, "measured sources create");
    Require(sceAudioPropagationRoomCreate(system, &roomA) == 0 && sceAudioPropagationRoomCreate(system, &roomB) == 0, "measured rooms create");

    AudioPropagation::PortalParams portalParams{};
    portalParams.desc = {AudioPropagation::PortalParamsId, AudioPropagation::PortalParamsSize};
    portalParams.rooms[0] = roomA;
    portalParams.rooms[1] = roomB;
    AudioPropagationHandle portal = 0;
    auto badPortalParams = portalParams;
    badPortalParams.desc.id = AudioPropagation::RayId;
    Require(sceAudioPropagationPortalCreate(system, &badPortalParams, &portal) == AudioPropagation::ErrorInvalidDescriptor, "portal create bad descriptor");
    badPortalParams = portalParams;
    badPortalParams.rows[3][0] = -0.5f;
    Require(sceAudioPropagationPortalCreate(system, &badPortalParams, &portal) == AudioPropagation::ErrorInvalidArgument, "portal create negative row3");
    badPortalParams = portalParams;
    badPortalParams.rows[3][1] = std::numeric_limits<float>::quiet_NaN();
    Require(sceAudioPropagationPortalCreate(system, &badPortalParams, &portal) == 0 && portal != 0, "portal create accepts NaN row3");
    Require(sceAudioPropagationPortalDestroy(system, portal) == 0, "measured portal destroy");
    badPortalParams = portalParams;
    badPortalParams.rows[3][3] = -1.0f;
    Require(sceAudioPropagationPortalCreate(system, &badPortalParams, &portal) == 0 && portal != 0, "portal create ignores negative row3 fourth word");
    Require(sceAudioPropagationPortalDestroy(system, portal) == 0, "measured portal fourth word destroy");

    std::uint8_t materialBytes[AudioPropagation::MaterialSize]{};
    auto* material = reinterpret_cast<AudioPropagationStructDescriptor*>(materialBytes);
    *material = {AudioPropagation::MaterialId, AudioPropagation::MaterialSize};
    AudioPropagationHandle materialA = 0;
    AudioPropagationHandle materialB = 0;
    AudioPropagationHandle materialC = 0;
    Require(sceAudioPropagationSystemRegisterMaterial(system, material, &materialA) == 0, "measured material A");
    Require(sceAudioPropagationSystemRegisterMaterial(system, material, &materialB) == 0, "measured material B");
    Require(sceAudioPropagationSystemRegisterMaterial(system, material, &materialC) == AudioPropagation::ErrorLimitReached, "measured material limit");
    Require(sceAudioPropagationSystemUnregisterMaterial(materialA) == 0, "measured material A unregister");
    Require(sceAudioPropagationSystemRegisterMaterial(system, material, &materialC) == 0, "measured material reuse");
    auto materialInfo = AudioPropagation::MaterialInfo{};
    Require(sceAudioPropagationMaterialQueryInfo(materialC, &materialInfo) == 0 && materialInfo.index == 0, "measured material reused slot");
    Require(sceAudioPropagationSystemUnregisterMaterial(0xdeadbeefull) == AudioPropagation::ErrorInvalidHandle, "measured material bad unregister");
    Require(sceAudioPropagationSystemUnregisterMaterial(materialC) == 0, "measured material C unregister");
    Require(sceAudioPropagationSystemUnregisterMaterial(materialC) == AudioPropagation::ErrorInvalidHandle, "measured material unregister twice");

    AudioPropagationHandle path0 = 0;
    AudioPropagationHandle path1 = 0;
    Require(sceAudioPropagationSourceGetAudioPath(source, 0, &path0) == 0 && sceAudioPropagationSourceGetAudioPath(source, 1, &path1) == 0, "measured paths");
    auto basePath = MeasuredThreePointPath(0.0f, 1.0f, 2.0f, 1.0f, 1.0f, 1.0f);
    Require(sceAudioPropagationSourceSetAudioPath(roomA, &basePath, 1.0f) == AudioPropagation::ErrorInvalidHandle, "measured path rejects room handle");
    Require(sceAudioPropagationSourceSetAudioPath(source, &basePath, 1.0f) == AudioPropagation::ErrorInvalidHandle, "measured path rejects source handle");
    Require(sceAudioPropagationSourceSetAudioPath(0, &basePath, 1.0f) == AudioPropagation::ErrorInvalidHandle, "measured path rejects zero handle");
    auto badPath = basePath;
    badPath.pointCount = 2;
    Require(sceAudioPropagationSourceSetAudioPath(path0, &badPath, 1.0f) == AudioPropagation::ErrorInvalidArgument, "measured path pointCount 2");
    badPath.pointCount = 4;
    Require(sceAudioPropagationSourceSetAudioPath(path0, &badPath, 1.0f) == AudioPropagation::ErrorInvalidArgument, "measured path pointCount 4");
    badPath = basePath;
    badPath.points[0].desc.size--;
    Require(sceAudioPropagationSourceSetAudioPath(path0, &badPath, 1.0f) == AudioPropagation::ErrorInvalidDescriptor, "measured path point descriptor");
    badPath = basePath;
    badPath.points[0].desc.id = AudioPropagation::MaterialId;
    badPath.points[0].material = 0xdeadbeefull;
    Require(sceAudioPropagationSourceSetAudioPath(path0, &badPath, 1.0f) == AudioPropagation::ErrorInvalidDescriptor, "measured path descriptor precedes material");
    badPath = basePath;
    badPath.points[0].material = roomA;
    Require(sceAudioPropagationSourceSetAudioPath(path0, &badPath, 1.0f) == AudioPropagation::ErrorInvalidArgument, "measured path bad material");
    badPath = basePath;
    badPath.points[1].position[2] = std::numeric_limits<float>::infinity();
    Require(sceAudioPropagationSourceSetAudioPath(path0, &badPath, 1.0f) == AudioPropagation::ErrorInvalidArgument, "measured path nonfinite position");
    badPath.flags = AudioPropagation::PathInvalid;
    Require(sceAudioPropagationSourceSetAudioPath(path0, &badPath, 1.0f) == AudioPropagation::ErrorInvalidArgument, "measured path validates positions before flags");
    Require(sceAudioPropagationSourceSetAudioPath(path0, &basePath, -0.1f) == AudioPropagation::ErrorInvalidArgument, "measured path gain below zero");
    Require(sceAudioPropagationSourceSetAudioPath(path0, &basePath, 1.1f) == AudioPropagation::ErrorInvalidArgument, "measured path gain above one");
    Require(sceAudioPropagationSourceSetAudioPath(path0, nullptr, 1.0f) == AudioPropagation::ErrorNullPointer, "measured path null data");
    Require(sceAudioPropagationSourceSetAudioPath(path0, &basePath, 1.0f) == 0, "measured path base configuration");
    auto flagsPath = MeasuredThreePointPath(10.0f, 11.0f, 12.0f, 1.0f, 1.0f, 1.0f, AudioPropagation::PathInvalid);
    Require(sceAudioPropagationSourceSetAudioPath(path0, &flagsPath, 0.5f) == 0, "measured path flags one");
    auto queried = QueryMeasuredPath(path0);
    Require(queried.info.flags == AudioPropagation::PathInvalid && std::fabs(queried.info.gain - 0.5f) < 1e-6f &&
            queried.info.pointCount == 3 && queried.points[0].position[0] == 0.0f && queried.points[2].position[0] == 2.0f,
            "measured path flags one early return multiplies gain only");
    auto flag4Path = MeasuredThreePointPath(0.0f, 3.0f, 6.0f, 1.0f, 1.0f, 1.0f, 4);
    Require(sceAudioPropagationSourceSetAudioPath(path0, &flag4Path, 0.25f) == 0, "measured path unknown flag bits");
    queried = QueryMeasuredPath(path0);
    Require(queried.info.flags == 4 && std::fabs(queried.info.gain - 0.25f) < 1e-6f && queried.points[1].position[0] == 3.0f, "measured path accepts extra flag bits");
    auto weirdGains = MeasuredThreePointPath(0.0f, 1.0f, 2.0f, -0.5f, std::numeric_limits<float>::quiet_NaN(), 2.0f);
    weirdGains.points[3].desc = {AudioPropagation::MaterialId, 16};
    Require(sceAudioPropagationSourceSetAudioPath(path1, &weirdGains, 0.5f) == 0, "measured path ignores point gains and fourth point");
    queried = QueryMeasuredPath(path1);
    Require(queried.info.pointCount == 3 && queried.points[0].gain == -0.5f && std::isnan(queried.points[1].gain) &&
            queried.points[2].gain == 2.0f && std::isnan(queried.info.gain), "measured path stores unusual point gains");
    AudioPropagationHandle freshPath = 0;
    Require(sceAudioPropagationSourceGetAudioPath(otherSource, 0, &freshPath) == 0, "measured fresh path handle");
    auto onePoint = MeasuredThreePointPath(0.0f, 1.0f, 2.0f, 1.0f, 1.0f, 1.0f, 0);
    onePoint.pointCount = 1;
    Require(sceAudioPropagationSourceSetAudioPath(freshPath, &onePoint, 1.0f) == AudioPropagation::ErrorInvalidArgument, "measured path pointCount error");
    queried = QueryMeasuredPath(freshPath);
    Require(queried.info.flags == 0 && queried.info.pointCount == 0, "measured path pointCount error writes flags only");

    Require(sceAudioPropagationSourceSetAudioPaths(source, &basePath, 0) == AudioPropagation::ErrorInvalidArgument, "measured plural rejects zero count");
    std::array<AudioPropagation::PathEntry, 2> entries{};
    entries[0] = {{AudioPropagation::PathEntryId, AudioPropagation::PathEntrySize}, path0, &basePath, 1.0f, 0};
    entries[1] = {{AudioPropagation::PathEntryId, AudioPropagation::PathEntrySize}, path1, &basePath, -0.5f, 0};
    Require(sceAudioPropagationSourceSetAudioPaths(source, entries.data(), 2) == AudioPropagation::ErrorInvalidArgument, "measured plural bad gain rejected");
    queried = QueryMeasuredPath(path0);
    Require(queried.points[1].position[0] == 3.0f && queried.info.flags == 4, "measured plural bad gain is atomic");
    entries[1].gain = 1.0f;
    entries[1].data = nullptr;
    Require(sceAudioPropagationSourceSetAudioPaths(source, entries.data(), 2) == AudioPropagation::ErrorNullPointer, "measured plural null data rejected");
    queried = QueryMeasuredPath(path0);
    Require(queried.points[1].position[0] == 3.0f, "measured plural null data is atomic");
    entries[1].data = &basePath;
    auto contentB = MeasuredThreePointPath(20.0f, 21.0f, 22.0f, 0.5f, 0.5f, 0.5f);
    entries[0] = {{AudioPropagation::PathEntryId, AudioPropagation::PathEntrySize}, path0, &contentB, 1.0f, 0};
    entries[1] = {{AudioPropagation::PathEntryId, AudioPropagation::PathEntrySize}, 0xdeadbeefull, &basePath, 1.0f, 0};
    Require(sceAudioPropagationSourceSetAudioPaths(source, entries.data(), 2) == AudioPropagation::ErrorInvalidHandle, "measured plural bad handle rejected");
    queried = QueryMeasuredPath(path0);
    Require(queried.points[0].position[0] == 20.0f && queried.points[2].position[0] == 22.0f, "measured plural applies earlier entry before bad handle");
    auto contentC = MeasuredThreePointPath(30.0f, 31.0f, 32.0f, 0.25f, 0.25f, 0.25f);
    entries[0] = {{AudioPropagation::PathEntryId, AudioPropagation::PathEntrySize}, path0, &contentB, 1.0f, 0};
    entries[1] = {{AudioPropagation::PathEntryId, AudioPropagation::PathEntrySize}, path0, &contentC, 1.0f, 0};
    Require(sceAudioPropagationSourceSetAudioPaths(source, entries.data(), 2) == 0, "measured plural duplicate entries");
    queried = QueryMeasuredPath(path0);
    Require(queried.points[0].position[0] == 30.0f && std::fabs(queried.info.gain - (0.25f * 0.25f * 0.25f)) < 1e-6f, "measured plural last duplicate wins");
    entries[0] = {{AudioPropagation::PathEntryId, AudioPropagation::PathEntrySize}, path1, &contentB, 1.0f, 0};
    badPath = basePath;
    badPath.desc.size = 0x20;
    entries[1] = {{AudioPropagation::PathEntryId, AudioPropagation::PathEntrySize}, path0, &badPath, 1.0f, 0};
    Require(sceAudioPropagationSourceSetAudioPaths(source, entries.data(), 2) == AudioPropagation::ErrorInvalidDescriptor, "measured plural bad data descriptor rejected");
    queried = QueryMeasuredPath(path1);
    Require(queried.points[0].position[0] == 20.0f, "measured plural applies earlier entry before bad data descriptor");
    entries[0] = {{AudioPropagation::PathEntryId, AudioPropagation::PathEntrySize}, path0, &basePath, 1.0f, 0};
    entries[1] = {{AudioPropagation::PathEntryId, AudioPropagation::PathEntrySize}, path1, &basePath, 1.0f, 0};
    entries[0].desc.size = 0x20;
    Require(sceAudioPropagationSourceSetAudioPaths(source, entries.data(), 2) == AudioPropagation::ErrorInvalidDescriptor, "measured plural bad entry descriptor rejected");
    entries[0].desc.size = AudioPropagation::PathEntrySize;
    entries[1].data = &contentB;
    entries[1].path = freshPath;
    Require(sceAudioPropagationSourceSetAudioPaths(source, entries.data(), 2) == 0, "measured plural updates path of another source");
    queried = QueryMeasuredPath(freshPath);
    Require(queried.points[0].position[0] == 20.0f, "measured plural allowed other source path");

    AudioPropagation::Attribute attribute{};
    AudioPropagationHandle badRoomHandle = 0xdeadbeefull;
    attribute = {7, 0, &badRoomHandle, sizeof(badRoomHandle), 0, 0};
    Require(sceAudioPropagationSourceSetAttributes(source, &attribute, 1) == AudioPropagation::ErrorInvalidHandle, "measured attribute 7 bad handle");
    attribute = {7, 0, &source, sizeof(source), 0, 0};
    Require(sceAudioPropagationSourceSetAttributes(source, &attribute, 1) == AudioPropagation::ErrorInvalidHandle, "measured attribute 7 non-room handle");
    attribute = {7, 0, &roomA, sizeof(roomA), 0, 0};
    Require(sceAudioPropagationSourceSetAttributes(source, &attribute, 1) == 0, "measured attribute 7 room");
    AudioPropagationHandle zeroHandle = 0;
    attribute = {7, 0, &zeroHandle, sizeof(zeroHandle), 0, 0};
    Require(sceAudioPropagationSourceSetAttributes(source, &attribute, 1) == 0, "measured attribute 7 zero");
    std::uint32_t sourceFlag[2]{3, 0};
    attribute = {9, 0, sourceFlag, sizeof(sourceFlag), 0, 0};
    Require(sceAudioPropagationSourceSetAttributes(source, &attribute, 1) == AudioPropagation::ErrorInvalidArgument, "measured attribute 9 value 3");
    sourceFlag[0] = 1;
    Require(sceAudioPropagationSourceSetAttributes(source, &attribute, 1) == 0, "measured attribute 9 value 1");
    std::uint32_t id6Value[4]{};
    attribute = {6, 0, id6Value, sizeof(id6Value), 0, 0};
    Require(sceAudioPropagationSourceSetAttributes(source, &attribute, 1) == AudioPropagation::ErrorInvalidArgument, "measured attribute 6 gate");

    std::array<std::uint8_t, 0x6d0> id10Bytes{};
    attribute = {10, 0, id10Bytes.data(), id10Bytes.size(), 0, 0};
    Require(sceAudioPropagationSourceSetAttributes(source, &attribute, 1) == 0, "measured attribute 10 zero");
    attribute.valueSize = 0x6cf;
    Require(sceAudioPropagationSourceSetAttributes(source, &attribute, 1) == AudioPropagation::ErrorInvalidArgument, "measured attribute 10 wrong size");
    attribute.valueSize = id10Bytes.size();
    const auto id10Float = [&](std::size_t offset, float value) {
        std::memcpy(id10Bytes.data() + offset, &value, sizeof(value));
    };
    const auto id10Uint = [&](std::size_t offset, std::uint32_t value) {
        std::memcpy(id10Bytes.data() + offset, &value, sizeof(value));
    };
    id10Float(0x10, std::numeric_limits<float>::quiet_NaN());
    Require(sceAudioPropagationSourceSetAttributes(source, &attribute, 1) == AudioPropagation::ErrorInvalidArgument, "measured attribute 10 NaN");
    id10Float(0x10, 0.0f);
    id10Float(0x20, -1.0f);
    Require(sceAudioPropagationSourceSetAttributes(source, &attribute, 1) == AudioPropagation::ErrorInvalidArgument, "measured attribute 10 negative field");
    id10Float(0x20, 0.0f);
    for (std::uint32_t kind = 0; kind < 16; ++kind) {
        id10Uint(0x28, kind);
        const bool allowed = kind == 0 || kind == 1 || kind == 2 || kind == 4 || kind == 5 || kind == 6 || kind == 8 || kind == 9 || kind == 10;
        const auto expected = allowed ? 0 : AudioPropagation::ErrorInvalidArgument;
        Require(sceAudioPropagationSourceSetAttributes(source, &attribute, 1) == expected, "measured attribute 10 enum");
    }
    id10Uint(0x28, 0);
    std::uint64_t id10Material = 0xdeadbeefull;
    std::memcpy(id10Bytes.data() + 0x30, &id10Material, sizeof(id10Material));
    Require(sceAudioPropagationSourceSetAttributes(source, &attribute, 1) == AudioPropagation::ErrorInvalidArgument, "measured attribute 10 bad material");
    id10Material = materialB;
    std::memcpy(id10Bytes.data() + 0x30, &id10Material, sizeof(id10Material));
    Require(sceAudioPropagationSourceSetAttributes(source, &attribute, 1) == 0, "measured attribute 10 valid material");

    struct VectorValue {
        std::uint8_t reserved[0x10];
        const void* entries;
        std::uint32_t count;
        std::uint32_t reserved1;
    };
    static_assert(sizeof(VectorValue) == 32);
    struct FloatListEntry {
        const float* values;
        std::uint32_t count;
        std::uint32_t reserved;
    };
    static_assert(sizeof(FloatListEntry) == 16);
    struct ElementEntry {
        const void* elements;
        std::uint32_t count;
        std::uint32_t reserved;
    };
    static_assert(sizeof(ElementEntry) == 16);
    struct ElementValue {
        float values[6];
        std::uint32_t type;
    };
    static_assert(sizeof(ElementValue) == 0x1c);
    std::array<float, 36> floatValues{};
    floatValues.fill(1.0f);
    std::array<FloatListEntry, 6> floatEntries{};
    for (auto& entry : floatEntries) entry = {floatValues.data(), 1, 0};
    VectorValue vectorValue{};
    vectorValue.entries = floatEntries.data();
    vectorValue.count = 6;
    attribute = {11, 0, &vectorValue, sizeof(vectorValue), 0, 0};
    Require(sceAudioPropagationSourceSetAttributes(source, &attribute, 1) == AudioPropagation::ErrorInvalidArgument, "measured attribute 11 disabled gate");
    {
        auto flagOptions = options;
        flagOptions.flags = 8;
        auto flagMemory = Memory();
        Require(sceAudioPropagationSystemQueryMemory(&flagOptions, &flagMemory) == 0, "measured flags8 memory query");
        std::vector<std::uint64_t> flagStorage((flagMemory.size_cpu_mem + 7) / 8);
        flagMemory.p_cpu_mem = flagStorage.data();
        AudioPropagationHandle flagSystem = 0;
        AudioPropagationHandle flagSource = 0;
        Require(sceAudioPropagationSystemCreate(&flagOptions, &flagMemory, &flagSystem) == 0 && sceAudioPropagationSourceCreate(flagSystem, &flagSource) == 0, "measured flags8 create");
        Require(sceAudioPropagationSourceSetAttributes(flagSource, &attribute, 1) == 0, "measured attribute 11 base");
        std::uint32_t outerCount = 6;
        for (const std::uint32_t count : {0u, 1u, 2u, 5u, 6u, 7u, 8u}) {
            vectorValue.count = count;
            attribute.value = &vectorValue;
            const auto expected = count == 6 ? 0 : AudioPropagation::ErrorInvalidArgument;
            Require(sceAudioPropagationSourceSetAttributes(flagSource, &attribute, 1) == expected, "measured attribute 11 outer count");
        }
        vectorValue.count = 6;
        for (const std::uint32_t count : {0u, 1u, 2u, 36u, 37u}) {
            floatEntries[0].count = count;
            const auto expected = (count >= 1 && count <= 36) ? 0 : AudioPropagation::ErrorInvalidArgument;
            Require(sceAudioPropagationSourceSetAttributes(flagSource, &attribute, 1) == expected, "measured attribute 11 entry count");
        }
        floatEntries[0].count = 1;
        floatValues[0] = std::numeric_limits<float>::quiet_NaN();
        Require(sceAudioPropagationSourceSetAttributes(flagSource, &attribute, 1) == AudioPropagation::ErrorInvalidArgument, "measured attribute 11 NaN");
        floatValues[0] = 1.0f;
        vectorValue.entries = nullptr;
        Require(sceAudioPropagationSourceSetAttributes(flagSource, &attribute, 1) == AudioPropagation::ErrorNullPointer, "measured attribute 11 null entries");
        vectorValue.entries = floatEntries.data();
        floatEntries[0].values = nullptr;
        Require(sceAudioPropagationSourceSetAttributes(flagSource, &attribute, 1) == AudioPropagation::ErrorNullPointer, "measured attribute 11 null values");
        floatEntries[0].values = floatValues.data();
        Require(sceAudioPropagationSourceSetAttributes(flagSource, &attribute, 1) == 0, "measured attribute 11 restore");
        Require(sceAudioPropagationSystemDestroy(flagSystem) == 0, "measured flags8 destroy");
    }

    std::array<ElementValue, 3> elements{};
    for (auto& element : elements) {
        for (float& value : element.values) value = 1.0f;
        element.values[3] = 1.0f;
        element.type = 0;
    }
    std::array<ElementEntry, 6> elementEntries{};
    for (auto& entry : elementEntries) entry = {elements.data(), 1, 0};
    VectorValue elementValue{};
    elementValue.entries = elementEntries.data();
    elementValue.count = 1;
    attribute = {12, 0, &elementValue, sizeof(elementValue), 0, 0};
    Require(sceAudioPropagationSourceSetAttributes(source, &attribute, 1) == AudioPropagation::ErrorInvalidArgument, "measured attribute 12 disabled gate");
    {
        auto flagOptions = options;
        flagOptions.flags = 16;
        auto flagMemory = Memory();
        Require(sceAudioPropagationSystemQueryMemory(&flagOptions, &flagMemory) == 0, "measured flags16 memory query");
        std::vector<std::uint64_t> flagStorage((flagMemory.size_cpu_mem + 7) / 8);
        flagMemory.p_cpu_mem = flagStorage.data();
        AudioPropagationHandle flagSystem = 0;
        AudioPropagationHandle flagSource = 0;
        Require(sceAudioPropagationSystemCreate(&flagOptions, &flagMemory, &flagSystem) == 0 && sceAudioPropagationSourceCreate(flagSystem, &flagSource) == 0, "measured flags16 create");
        Require(sceAudioPropagationSourceSetAttributes(flagSource, &attribute, 1) == 0, "measured attribute 12 base");
        for (const std::uint32_t count : {0u, 1u, 2u, 3u, 6u, 7u}) {
            elementValue.count = count;
            const auto expected = (count >= 1 && count <= 6) ? 0 : AudioPropagation::ErrorInvalidArgument;
            Require(sceAudioPropagationSourceSetAttributes(flagSource, &attribute, 1) == expected, "measured attribute 12 outer count");
        }
        elementValue.count = 1;
        for (const std::uint32_t count : {0u, 1u, 2u, 3u, 4u}) {
            elementEntries[0].count = count;
            const auto expected = (count >= 1 && count <= 3) ? 0 : AudioPropagation::ErrorInvalidArgument;
            Require(sceAudioPropagationSourceSetAttributes(flagSource, &attribute, 1) == expected, "measured attribute 12 entry count");
        }
        elementEntries[0].count = 1;
        for (std::uint32_t type = 0; type <= 5; ++type) {
            elements[0].type = type;
            const auto expected = type <= 3 ? 0 : AudioPropagation::ErrorInvalidArgument;
            Require(sceAudioPropagationSourceSetAttributes(flagSource, &attribute, 1) == expected, "measured attribute 12 type");
        }
        elements[0].type = 0;
        elements[0].values[3] = 1e-30f;
        Require(sceAudioPropagationSourceSetAttributes(flagSource, &attribute, 1) == 0, "measured attribute 12 tiny field");
        elements[0].values[3] = -0.0f;
        Require(sceAudioPropagationSourceSetAttributes(flagSource, &attribute, 1) == AudioPropagation::ErrorInvalidArgument, "measured attribute 12 negative zero field");
        elements[0].values[3] = std::numeric_limits<float>::quiet_NaN();
        Require(sceAudioPropagationSourceSetAttributes(flagSource, &attribute, 1) == AudioPropagation::ErrorInvalidArgument, "measured attribute 12 NaN field");
        elements[0].values[3] = 1.0f;
        elements[0].values[0] = std::numeric_limits<float>::infinity();
        Require(sceAudioPropagationSourceSetAttributes(flagSource, &attribute, 1) == AudioPropagation::ErrorInvalidArgument, "measured attribute 12 infinite field");
        elements[0].values[0] = 1.0f;
        elementValue.entries = nullptr;
        Require(sceAudioPropagationSourceSetAttributes(flagSource, &attribute, 1) == AudioPropagation::ErrorNullPointer, "measured attribute 12 null entries");
        elementValue.entries = elementEntries.data();
        elementEntries[1].elements = nullptr;
        elementValue.count = 1;
        Require(sceAudioPropagationSourceSetAttributes(flagSource, &attribute, 1) == 0, "measured attribute 12 ignores entry beyond outer count");
        elementValue.count = 2;
        Require(sceAudioPropagationSourceSetAttributes(flagSource, &attribute, 1) == AudioPropagation::ErrorNullPointer, "measured attribute 12 null second elements");
        elementEntries[1].elements = elements.data();
        Require(sceAudioPropagationSourceSetAttributes(flagSource, &attribute, 1) == 0, "measured attribute 12 second entry valid");
        Require(sceAudioPropagationSystemDestroy(flagSystem) == 0, "measured flags16 destroy");
    }

    struct PortalListValue {
        const AudioPropagationHandle* handles;
        std::uint32_t count;
        std::uint8_t enabled;
        std::uint8_t reserved[3];
    };
    static_assert(sizeof(PortalListValue) == 16);
    AudioPropagationHandle portal2 = 0;
    Require(sceAudioPropagationPortalCreate(system, &portalParams, &portal2) == 0, "measured portal for attribute 8");
    AudioPropagationHandle portalList[1]{portal2};
    PortalListValue portalListValue{};
    portalListValue.enabled = 0;
    attribute = {8, 0, &portalListValue, sizeof(portalListValue), 0, 0};
    Require(sceAudioPropagationSourceSetAttributes(source, &attribute, 1) == 0, "measured attribute 8 disabled");
    portalListValue.enabled = 1;
    portalListValue.handles = nullptr;
    portalListValue.count = 1;
    Require(sceAudioPropagationSourceSetAttributes(source, &attribute, 1) == AudioPropagation::ErrorNullPointer, "measured attribute 8 null handles");
    portalListValue.handles = portalList;
    portalListValue.count = 0;
    Require(sceAudioPropagationSourceSetAttributes(source, &attribute, 1) == AudioPropagation::ErrorInvalidArgument, "measured attribute 8 zero count");
    portalListValue.count = 33;
    Require(sceAudioPropagationSourceSetAttributes(source, &attribute, 1) == AudioPropagation::ErrorInvalidArgument, "measured attribute 8 too many portals");
    AudioPropagationHandle badPortalList[1]{0xdeadbeefull};
    portalListValue.handles = badPortalList;
    portalListValue.count = 1;
    Require(sceAudioPropagationSourceSetAttributes(source, &attribute, 1) == AudioPropagation::ErrorInvalidHandle, "measured attribute 8 bad portal");
    portalListValue.handles = portalList;
    Require(sceAudioPropagationSourceSetAttributes(source, &attribute, 1) == 0, "measured attribute 8 enabled portal list");
    Require(sceAudioPropagationPortalDestroy(system, portal2) == 0, "measured portal2 destroy");

    Require(sceAudioPropagationSystemDestroy(system) == 0, "measured contracts system destroy");
}

void TestMeasuredListsAndReset() {
    const AudioPropagation::SystemOptions options{{AudioPropagation::SystemOptionsId, AudioPropagation::SystemOptionsSize}, 2, 2, 6, 1, 256, 343.0f, 343.0f, 0, {}};
    auto memory = Memory();
    Require(sceAudioPropagationSystemQueryMemory(&options, &memory) == 0, "measured lists memory query");
    {
        std::vector<std::uint64_t> gpuArenaStorage((memory.size_cpu_mem + 7) / 8);
        auto gpuMemory = memory;
        gpuMemory.p_cpu_mem = gpuArenaStorage.data();
        gpuMemory.p_gpu_mem = gpuArenaStorage.data();
        gpuMemory.size_gpu_mem = 16;
        AudioPropagationHandle gpuSystem = 0;
        Require(sceAudioPropagationSystemCreate(&options, &gpuMemory, &gpuSystem) == 0 && gpuSystem != 0, "measured flags0 accepts extra gpu pointer");
        Require(sceAudioPropagationSystemDestroy(gpuSystem) == 0, "measured flags0 gpu system destroy");
    }
    std::vector<std::uint64_t> arenaStorage((memory.size_cpu_mem + 7) / 8);
    memory.p_cpu_mem = arenaStorage.data();
    AudioPropagationHandle system = 0;
    Require(sceAudioPropagationSystemCreate(&options, &memory, &system) == 0, "measured lists system create");
    AudioPropagationHandle sentinel = 0x12345678u;
    Require(sceAudioPropagationSourceCreate(0, &sentinel) == AudioPropagation::ErrorInvalidHandle && sentinel == 0x12345678u, "measured source create bad system");
    Require(sceAudioPropagationRoomCreate(0, &sentinel) == AudioPropagation::ErrorInvalidHandle && sentinel == 0x12345678u, "measured room create bad system");
    Require(sceAudioPropagationSourceCreate(system, nullptr) == AudioPropagation::ErrorNullPointer, "measured source null output");
    Require(sceAudioPropagationRoomCreate(system, nullptr) == AudioPropagation::ErrorNullPointer, "measured room null output");
    Require(sceAudioPropagationPortalCreate(system, nullptr, nullptr) == AudioPropagation::ErrorNullPointer, "measured portal null output");
    Require(sceAudioPropagationSystemDestroy(0xdeadbeefull) == AudioPropagation::ErrorInvalidHandle, "measured destroy bad system");
    Require(sceAudioPropagationSystemDestroy(0) == AudioPropagation::ErrorInvalidHandle, "measured destroy zero system");

    std::array<AudioPropagationHandle, 8> list{};
    const auto sourceQuery = [&](AudioPropagationHandle target, AudioPropagationHandle* out, std::size_t size) {
        return libSceAudioPropagationUnknown_fOTrQvqzABM_nid_no_patch(target, out, size);
    };
    const auto materialQuery = [&](AudioPropagationHandle target, AudioPropagationHandle* out, std::size_t size) {
        return libSceAudioPropagationUnknown_TrQMW7ARZXY_nid_no_patch(target, out, size);
    };
    const auto portalQuery = [&](AudioPropagationHandle target, AudioPropagationHandle* out, std::uint32_t count) {
        return libSceAudioPropagationUnknown_mdH4mANi9GI_nid_no_patch(target, out, count);
    };
    const auto roomQuery = [&](AudioPropagationHandle target, AudioPropagationHandle* out, std::uint32_t count) {
        return libSceAudioPropagationUnknown_o0gGIp1vd6A_nid_no_patch(target, out, count);
    };
    Require(sourceQuery(0xdeadbeefull, list.data(), 0x40) == AudioPropagation::ErrorInvalidHandle, "measured source query bad handle");
    Require(sourceQuery(system, nullptr, 0x40) == AudioPropagation::ErrorInvalidHandle, "measured source query null output");
    Require(materialQuery(0xdeadbeefull, list.data(), 0x40) == AudioPropagation::ErrorInvalidHandle, "measured material query bad handle");
    Require(materialQuery(system, nullptr, 0x40) == AudioPropagation::ErrorInvalidHandle, "measured material query null output");
    Require(portalQuery(0xdeadbeefull, list.data(), 4) == AudioPropagation::ErrorInvalidHandle, "measured portal query bad handle");
    Require(roomQuery(0xdeadbeefull, list.data(), 4) == AudioPropagation::ErrorInvalidHandle, "measured room query bad handle");
    list.fill(0xCDCDCDCDCDCDCDCDull);
    Require(sourceQuery(system, list.data(), 0x40) == 0 && list[0] == 0xCDCDCDCDCDCDCDCDull, "measured source query empty");
    Require(materialQuery(system, list.data(), 0x40) == 0 && list[0] == 0xCDCDCDCDCDCDCDCDull, "measured material query empty");
    Require(portalQuery(system, list.data(), 4) == 0 && list[0] == 0xCDCDCDCDCDCDCDCDull, "measured portal query empty");
    Require(roomQuery(system, list.data(), 4) == 0 && list[0] == 0xCDCDCDCDCDCDCDCDull, "measured room query empty");

    AudioPropagationHandle srcA = 0, srcB = 0, srcC = 0;
    Require(sceAudioPropagationSourceCreate(system, &srcA) == 0 && sceAudioPropagationSourceCreate(system, &srcB) == 0, "measured sources create");
    AudioPropagationHandle untouched = 0x12345678u;
    Require(sceAudioPropagationSourceCreate(system, &untouched) == AudioPropagation::ErrorLimitReached && untouched == 0x12345678u, "measured source limit");
    Require(sourceQuery(system, nullptr, 0) == AudioPropagation::ErrorInvalidHandle, "measured source query null count");
    list.fill(0xCDCDCDCDCDCDCDCDull);
    Require(sourceQuery(system, list.data(), 7) == 2 && list[0] == 0xCDCDCDCDCDCDCDCDull, "measured source query short size");
    list.fill(0xCDCDCDCDCDCDCDCDull);
    Require(sourceQuery(system, list.data(), 8) == 2 && list[0] == srcA && list[1] == 0xCDCDCDCDCDCDCDCDull, "measured source query one slot");
    list.fill(0xCDCDCDCDCDCDCDCDull);
    Require(sourceQuery(system, list.data(), 16) == 2 && list[0] == srcA && list[1] == srcB, "measured source query two slots");
    Require(sceAudioPropagationSourceDestroy(system, srcA) == 0, "measured source destroy");
    Require(sceAudioPropagationSourceCreate(system, &srcC) == 0, "measured source slot reuse create");
    Require(sourceQuery(system, list.data(), 16) == 2 && list[0] == srcC && list[1] == srcB, "measured source slot reuse order");
    Require(sceAudioPropagationSourceDestroy(system, srcB) == 0 && sceAudioPropagationSourceDestroy(system, srcC) == 0, "measured source cleanup");
    Require(sourceQuery(system, list.data(), 16) == 0, "measured source query after cleanup");

    std::uint8_t materialBytes[AudioPropagation::MaterialSize]{};
    auto* material = reinterpret_cast<AudioPropagationStructDescriptor*>(materialBytes);
    *material = {AudioPropagation::MaterialId, AudioPropagation::MaterialSize};
    AudioPropagationHandle matA = 0, matB = 0, matC = 0;
    Require(sceAudioPropagationSystemRegisterMaterial(system, material, &matA) == 0 &&
            sceAudioPropagationSystemRegisterMaterial(system, material, &matB) == 0, "measured materials register");
    Require(sceAudioPropagationSystemRegisterMaterial(system, material, &matC) == AudioPropagation::ErrorLimitReached, "measured material list limit");
    Require(materialQuery(system, list.data(), 16) == 2 && list[0] == matA && list[1] == matB, "measured material query order");
    Require(sceAudioPropagationSystemUnregisterMaterial(matA) == 0, "measured material unregister A");
    Require(sceAudioPropagationSystemRegisterMaterial(system, material, &matC) == 0, "measured material slot reuse create");
    Require(materialQuery(system, list.data(), 16) == 2 && list[0] == matC && list[1] == matB, "measured material slot reuse order");
    Require(sceAudioPropagationSystemUnregisterMaterial(matB) == 0 && sceAudioPropagationSystemUnregisterMaterial(matC) == 0, "measured material cleanup");

    AudioPropagationHandle roomA = 0, roomB = 0, roomC = 0;
    Require(sceAudioPropagationRoomCreate(system, &roomA) == 0 && sceAudioPropagationRoomCreate(system, &roomB) == 0, "measured rooms create");
    Require(roomQuery(system, nullptr, 0) == 2, "measured room query null count");
    list.fill(0xCDCDCDCDCDCDCDCDull);
    Require(roomQuery(system, list.data(), 0) == 2 && list[0] == 0xCDCDCDCDCDCDCDCDull, "measured room query zero capacity");
    list.fill(0xCDCDCDCDCDCDCDCDull);
    Require(roomQuery(system, list.data(), 1) == 2 && list[0] == roomA && list[1] == 0xCDCDCDCDCDCDCDCDull, "measured room query one capacity");
    Require(sceAudioPropagationRoomDestroy(system, roomA) == 0, "measured room destroy A");
    Require(sceAudioPropagationRoomCreate(system, &roomC) == 0, "measured room reuse create");
    Require(roomQuery(system, list.data(), 4) == 2 && list[0] == roomC && list[1] == roomB, "measured room reuse order");

    AudioPropagation::PortalParams portalParams{};
    portalParams.desc = {AudioPropagation::PortalParamsId, AudioPropagation::PortalParamsSize};
    portalParams.rooms[0] = roomB;
    portalParams.rooms[1] = roomC;
    AudioPropagationHandle portalA = 0, portalB = 0, portalC = 0;
    Require(sceAudioPropagationPortalCreate(system, &portalParams, &portalA) == 0 &&
            sceAudioPropagationPortalCreate(system, &portalParams, &portalB) == 0, "measured portals create");
    Require(portalQuery(system, nullptr, 0) == 2, "measured portal query null count");
    list.fill(0xCDCDCDCDCDCDCDCDull);
    Require(portalQuery(system, list.data(), 1) == 2 && list[0] == portalA && list[1] == 0xCDCDCDCDCDCDCDCDull, "measured portal query one capacity");
    Require(sceAudioPropagationPortalDestroy(system, portalA) == 0, "measured portal destroy A");
    Require(sceAudioPropagationPortalCreate(system, &portalParams, &portalC) == 0, "measured portal reuse create");
    Require(portalQuery(system, list.data(), 4) == 2 && list[0] == portalC && list[1] == portalB, "measured portal reuse order");
    Require(sceAudioPropagationPortalDestroy(system, portalC) == 0 && sceAudioPropagationPortalDestroy(system, portalB) == 0, "measured portal cleanup");
    std::array<AudioPropagationHandle, 33> portals{};
    for (std::size_t index = 0; index < 32; ++index) {
        Require(sceAudioPropagationPortalCreate(system, &portalParams, &portals[index]) == 0, "measured portal fill");
    }
    Require(sceAudioPropagationPortalCreate(system, &portalParams, &portals[32]) == AudioPropagation::ErrorLimitReached, "measured portal limit");
    Require(portalQuery(system, nullptr, 0) == 32, "measured portal query full count");
    Require(sceAudioPropagationPortalDestroy(system, portals[0]) == 0, "measured portal limit destroy");
    Require(sceAudioPropagationPortalCreate(system, &portalParams, &portals[32]) == 0, "measured portal limit reuse");
    Require(portalQuery(system, list.data(), 4) == 32 && list[0] == portals[32] && list[1] == portals[1], "measured portal full order");

    std::array<AudioPropagationHandle, 31> extraRooms{};
    for (std::size_t index = 0; index < 30; ++index) {
        Require(sceAudioPropagationRoomCreate(system, &extraRooms[index]) == 0, "measured room fill");
    }
    Require(sceAudioPropagationRoomCreate(system, &extraRooms[30]) == AudioPropagation::ErrorLimitReached, "measured room limit");
    Require(roomQuery(system, nullptr, 0) == 32, "measured room query full count");

    std::vector<std::uint8_t> resetBytes(0x6d0);
    std::fill(resetBytes.begin(), resetBytes.end(), std::uint8_t{0xCD});
    AudioPropagation::Attribute resetAttribute{10, 0, resetBytes.data(), resetBytes.size(), 0, 0};
    Require(sceAudioPropagationResetAttributes(&resetAttribute, 1) == 0, "measured reset attribute 10");
    std::vector<std::uint8_t> expectedReset(0x6d0, 0);
    const std::uint32_t resetId = 0x010107da;
    const std::uint64_t resetSize = 0x6d0;
    std::memcpy(expectedReset.data(), &resetId, sizeof(resetId));
    std::memcpy(expectedReset.data() + 8, &resetSize, sizeof(resetSize));
    const float resetOne = 1.0f;
    for (std::size_t entry = 0; entry < 36; ++entry) {
        const std::size_t base = 0x10 + entry * 0x30;
        std::memcpy(expectedReset.data() + base + 0x08, &resetOne, sizeof(resetOne));
        std::memcpy(expectedReset.data() + base + 0x14, &resetOne, sizeof(resetOne));
    }
    Require(resetBytes == expectedReset, "measured reset attribute 10 bytes");
    resetAttribute.valueSize = 0x6cf;
    Require(sceAudioPropagationResetAttributes(&resetAttribute, 1) == AudioPropagation::ErrorInvalidArgument, "measured reset attribute 10 bad size");
    resetAttribute.valueSize = 0x6f0;
    Require(sceAudioPropagationResetAttributes(&resetAttribute, 1) == AudioPropagation::ErrorInvalidArgument, "measured reset attribute 10 oversized");
    resetAttribute.valueSize = 0x6d0;
    resetAttribute.value = nullptr;
    Require(sceAudioPropagationResetAttributes(&resetAttribute, 1) == AudioPropagation::ErrorNullPointer, "measured reset attribute 10 null value");

    const std::uint32_t invalidFlag[2]{0, 0};
    AudioPropagation::Attribute invalidAttribute{9, 0, invalidFlag, sizeof(invalidFlag), 0, 0};
    AudioPropagationHandle liveSource = 0;
    Require(sceAudioPropagationSourceCreate(system, &liveSource) == 0, "measured live source for invalid targets");
    sentinel = 0x12345678u;
    Require(sceAudioPropagationSourceCreate(liveSource, &sentinel) == AudioPropagation::ErrorInvalidHandle && sentinel == 0x12345678u, "measured source create non-system");
    sentinel = 0x12345678u;
    Require(sceAudioPropagationRoomCreate(liveSource, &sentinel) == AudioPropagation::ErrorInvalidHandle && sentinel == 0x12345678u, "measured room create non-system");
    sentinel = 0x12345678u;
    Require(sceAudioPropagationPortalCreate(liveSource, &portalParams, &sentinel) == AudioPropagation::ErrorInvalidHandle && sentinel == 0x12345678u, "measured portal create non-system");
    sentinel = 0x12345678u;
    Require(sceAudioPropagationSystemRegisterMaterial(liveSource, material, &sentinel) == AudioPropagation::ErrorInvalidHandle && sentinel == 0x12345678u, "measured material register non-system");
    Require(sceAudioPropagationSystemSetAttributes(liveSource, &invalidAttribute, 1) == AudioPropagation::ErrorInvalidHandle, "measured system attributes non-system");
    Require(sceAudioPropagationSourceSetAttributes(liveSource, &invalidAttribute, 1) == 0, "measured source attributes count one");
    const AudioPropagationHandle livePortal = portals[1];
    Require(sceAudioPropagationSourceSetAttributes(livePortal, &invalidAttribute, 1) == AudioPropagation::ErrorInvalidHandle, "measured source attributes wrong kind");
    Require(sceAudioPropagationPortalSetAttributes(livePortal, &invalidAttribute, 1) == 0, "measured portal attributes count one");
    Require(sceAudioPropagationPortalSetAttributes(liveSource, &invalidAttribute, 1) == AudioPropagation::ErrorInvalidHandle, "measured portal attributes wrong kind");
    Require(sceAudioPropagationSystemSetAttributes(system, nullptr, 0) == AudioPropagation::ErrorNullPointer, "measured system attributes null zero");
    Require(sceAudioPropagationSystemSetAttributes(system, &invalidAttribute, 0) == AudioPropagation::ErrorInvalidArgument, "measured system attributes zero count");
    Require(sceAudioPropagationSourceSetAttributes(liveSource, nullptr, 0) == AudioPropagation::ErrorNullPointer, "measured source attributes null zero");
    Require(sceAudioPropagationSourceSetAttributes(liveSource, &invalidAttribute, 0) == AudioPropagation::ErrorInvalidArgument, "measured source attributes zero count");
    Require(sceAudioPropagationPortalSetAttributes(livePortal, nullptr, 0) == AudioPropagation::ErrorNullPointer, "measured portal attributes null zero");
    Require(sceAudioPropagationPortalSetAttributes(livePortal, &invalidAttribute, 0) == AudioPropagation::ErrorInvalidArgument, "measured portal attributes zero count");
    AudioPropagationHandle path = 0;
    Require(sceAudioPropagationSourceGetAudioPath(liveSource, 0, &path) == 0, "measured path for output test");
    Require(sceAudioPropagationPathGetNumPoints(path, nullptr) == AudioPropagation::ErrorNullPointer, "measured path points null output");
    Require(sceAudioPropagationPathGetNumPoints(0xdeadbeefull, nullptr) == AudioPropagation::ErrorInvalidHandle, "measured path points bad handle precedence");
    Require(sceAudioPropagationSourceGetAudioPath(liveSource, 99, &path) == AudioPropagation::ErrorInvalidArgument, "measured path bad index");
    uint32_t count = 0x1234u;
    Require(sceAudioPropagationPathGetNumPoints(liveSource, &count) == AudioPropagation::ErrorInvalidHandle && count == 0x1234u, "measured path points wrong kind");
    Require(sceAudioPropagationRoomDestroy(system, liveSource) == AudioPropagation::ErrorInvalidHandle, "measured destroy wrong kind");
    Require(sceAudioPropagationSourceDestroy(system + 16, liveSource) == AudioPropagation::ErrorInvalidHandle, "measured destroy wrong system");

    Require(sceAudioPropagationSystemDestroy(system) == 0, "measured lists system destroy");
}

void TestMeasuredGpuContracts() {
    AudioPropagation::SystemOptions options{{AudioPropagation::SystemOptionsId, AudioPropagation::SystemOptionsSize}, 1, 1, 6, 1, 512, 343.0f, 343.0f, 1, {}};
    auto memory = Memory();
    Require(sceAudioPropagationSystemQueryMemory(&options, &memory) == 0 && memory.size_cpu_mem == 272096 && memory.size_gpu_mem == 917504, "measured GPU query sizes");
    std::vector<std::uint64_t> cpuStorage((memory.size_cpu_mem + 7) / 8);
    std::vector<std::uint64_t> gpuStorage((memory.size_gpu_mem + 7) / 8);
    AudioPropagationHandle system = 0;
    auto attempt = [&](AudioPropagationSystemMemory candidate) {
        return sceAudioPropagationSystemCreate(&options, &candidate, &system);
    };
    auto candidate = memory;
    candidate.p_cpu_mem = nullptr; candidate.size_cpu_mem = memory.size_cpu_mem; candidate.p_gpu_mem = nullptr; candidate.size_gpu_mem = memory.size_gpu_mem;
    Require(attempt(candidate) == AudioPropagation::ErrorNullPointer, "measured GPU create null cpu memory");
    candidate = memory;
    candidate.p_cpu_mem = cpuStorage.data(); candidate.size_cpu_mem = 0; candidate.p_gpu_mem = nullptr; candidate.size_gpu_mem = memory.size_gpu_mem;
    Require(attempt(candidate) == AudioPropagation::ErrorInvalidArgument, "measured GPU create zero cpu size");
    candidate = memory;
    candidate.p_cpu_mem = cpuStorage.data(); candidate.size_cpu_mem = memory.size_cpu_mem; candidate.p_gpu_mem = nullptr; candidate.size_gpu_mem = 0;
    Require(attempt(candidate) == AudioPropagation::ErrorInvalidArgument, "measured GPU create zero gpu size");
    candidate = memory;
    candidate.p_cpu_mem = cpuStorage.data(); candidate.size_cpu_mem = memory.size_cpu_mem; candidate.p_gpu_mem = nullptr; candidate.size_gpu_mem = memory.size_gpu_mem;
    Require(attempt(candidate) == AudioPropagation::ErrorNullPointer, "measured GPU create null gpu pointer");
    candidate = memory;
    candidate.p_cpu_mem = cpuStorage.data(); candidate.size_cpu_mem = memory.size_cpu_mem; candidate.p_gpu_mem = gpuStorage.data(); candidate.size_gpu_mem = 16;
    Require(attempt(candidate) == AudioPropagation::ErrorInsufficientMemory, "measured GPU create short gpu memory");
    candidate = memory;
    candidate.p_cpu_mem = cpuStorage.data(); candidate.size_cpu_mem = 16; candidate.p_gpu_mem = gpuStorage.data(); candidate.size_gpu_mem = memory.size_gpu_mem;
    Require(attempt(candidate) == AudioPropagation::ErrorInsufficientMemory, "measured GPU create short cpu memory");
    candidate = memory;
    candidate.p_cpu_mem = cpuStorage.data(); candidate.size_cpu_mem = memory.size_cpu_mem; candidate.p_gpu_mem = cpuStorage.data(); candidate.size_gpu_mem = memory.size_gpu_mem;
    RequireNotImplemented([&] { (void)attempt(candidate); }, "sceAudioPropagationSystemCreate", "measured GPU create did not report the GPU mode as unimplemented");
    auto nonGpu = options;
    nonGpu.flags = 0; nonGpu.frameSamples = 256;
    auto nonGpuMemory = Memory();
    Require(sceAudioPropagationSystemQueryMemory(&nonGpu, &nonGpuMemory) == 0, "measured non-GPU query");
    auto zeroCpu = nonGpuMemory;
    zeroCpu.p_cpu_mem = cpuStorage.data(); zeroCpu.size_cpu_mem = 0;
    Require(sceAudioPropagationSystemCreate(&nonGpu, &zeroCpu, &system) == AudioPropagation::ErrorInvalidArgument, "measured non-GPU create zero cpu size");
}

void TestMeasuredRenderContracts() {
    const auto create = [](std::uint32_t flags, std::vector<std::uint64_t>& storage, AudioPropagationHandle& system, AudioPropagationHandle& source) {
        AudioPropagation::SystemOptions options{{AudioPropagation::SystemOptionsId, AudioPropagation::SystemOptionsSize}, 2, 1, 6, 1, 256, 343.0f, 343.0f, flags, {}};
        auto memory = Memory();
        Require(sceAudioPropagationSystemQueryMemory(&options, &memory) == 0, "measured render flag query");
        storage.assign((memory.size_cpu_mem + 7) / 8, 0);
        memory.p_cpu_mem = storage.data();
        Require(sceAudioPropagationSystemCreate(&options, &memory, &system) == 0 && sceAudioPropagationSourceCreate(system, &source) == 0, "measured render flag create");
    };
    std::vector<std::uint64_t> storage;
    std::vector<std::uint8_t> output(256 * 144);
    const auto resetOutput = [&] { std::fill(output.begin(), output.end(), std::uint8_t{0xA5}); };
    const auto untouched = [&] { return std::all_of(output.begin(), output.end(), [](std::uint8_t v) { return v == 0xA5; }); };

    AudioPropagationHandle system = 0, source = 0;
    create(2, storage, system, source);
    {
        resetOutput();
        AudioPropagation::RenderInfo info{{AudioPropagation::RenderInfoId, AudioPropagation::RenderInfoSize}, source, reinterpret_cast<float*>(output.data()), 256 * 100, 6, 99};
        Require(sceAudioPropagationSourceRender(system, &info, 1) == 0 && info.channelCount == 0 && untouched(), "measured flags2 format6 render");
        resetOutput();
        info = AudioPropagation::RenderInfo{{AudioPropagation::RenderInfoId, AudioPropagation::RenderInfoSize}, source, reinterpret_cast<float*>(output.data()), 256 * 144, 7, 99};
        Require(sceAudioPropagationSourceRender(system, &info, 1) == 0 && info.channelCount == 0 && untouched(), "measured flags2 format7 render");
        info.outputSize = 256 * 100 - 1; info.format = 6;
        Require(sceAudioPropagationSourceRender(system, &info, 1) == AudioPropagation::ErrorInsufficientMemory, "measured flags2 format6 short output");
        info.outputSize = 256 * 100 + 4; info.format = 6; info.channelCount = 99;
        Require(sceAudioPropagationSourceRender(system, &info, 1) == 0 && info.channelCount == 0, "measured flags2 format6 extra bytes");
        info = AudioPropagation::RenderInfo{{AudioPropagation::RenderInfoId, AudioPropagation::RenderInfoSize}, source, reinterpret_cast<float*>(output.data()), 256 * 7 * 4, 8, 7};
        Require(sceAudioPropagationSourceRender(system, &info, 1) == 0 && info.channelCount == 0, "measured flags2 format8 clears channel count");
        Require(sceAudioPropagationSystemDestroy(system) == 0, "measured flags2 destroy");
    }

    create(8, storage, system, source);
    {
        resetOutput();
        AudioPropagation::RenderInfo info{{AudioPropagation::RenderInfoId, AudioPropagation::RenderInfoSize}, source, reinterpret_cast<float*>(output.data()), 256 * 7 * 4, 8, 7};
        Require(sceAudioPropagationSourceRender(system, &info, 1) == 0 && info.channelCount == 7 && untouched(), "measured flags8 format8 keeps channel count");
        resetOutput();
        info = AudioPropagation::RenderInfo{{AudioPropagation::RenderInfoId, AudioPropagation::RenderInfoSize}, source, reinterpret_cast<float*>(output.data()), 256 * 5 * 4, 9, 5};
        Require(sceAudioPropagationSourceRender(system, &info, 1) == 0 && info.channelCount == 5 && untouched(), "measured flags8 format9 keeps channel count");
        info = AudioPropagation::RenderInfo{{AudioPropagation::RenderInfoId, AudioPropagation::RenderInfoSize}, source, reinterpret_cast<float*>(output.data()), 256 * 7 * 4, 8, 0};
        Require(sceAudioPropagationSourceRender(system, &info, 1) == AudioPropagation::ErrorInvalidArgument, "measured format8 zero channel count");
        info = AudioPropagation::RenderInfo{{AudioPropagation::RenderInfoId, AudioPropagation::RenderInfoSize}, source, reinterpret_cast<float*>(output.data()), 256 * 37 * 4, 8, 37};
        Require(sceAudioPropagationSourceRender(system, &info, 1) == AudioPropagation::ErrorInvalidArgument && info.channelCount == 37, "measured format8 oversized channel count");
        info = AudioPropagation::RenderInfo{{AudioPropagation::RenderInfoId, AudioPropagation::RenderInfoSize}, source, reinterpret_cast<float*>(output.data()), 256 * 7 * 4 - 1, 8, 7};
        Require(sceAudioPropagationSourceRender(system, &info, 1) == AudioPropagation::ErrorInsufficientMemory && info.channelCount == 7, "measured format8 short output");
        info = AudioPropagation::RenderInfo{{AudioPropagation::RenderInfoId, AudioPropagation::RenderInfoSize}, source, reinterpret_cast<float*>(output.data()), 256 * 16, 0, 99};
        Require(sceAudioPropagationSourceRender(system, &info, 1) == 0 && info.channelCount == 0, "measured flags8 format0 clears channel count");
        Require(sceAudioPropagationSourceRender(system + 16, nullptr, 1) == AudioPropagation::ErrorInvalidHandle, "measured render system error precedence");
        AudioPropagation::RenderInfo pair[2]{
            {AudioPropagation::RenderInfoId, AudioPropagation::RenderInfoSize, source, reinterpret_cast<float*>(output.data()), 256 * 16, 0, 99},
            {AudioPropagation::RenderInfoId, AudioPropagation::RenderInfoSize, source, reinterpret_cast<float*>(output.data()), 256 * 16, 0, 88},
        };
        pair[1].desc.id = AudioPropagation::RayId;
        Require(sceAudioPropagationSourceRender(system, pair, 2) == AudioPropagation::ErrorInvalidDescriptor && pair[0].channelCount == 0 && pair[1].channelCount == 88, "measured sequential render stops at failing entry");
        Require(sceAudioPropagationSystemDestroy(system) == 0, "measured flags8 destroy");
    }
}

void TestMeasuredRenderExpanded() {
    struct Rig {
        AudioPropagationHandle system = 0, source = 0, material = 0, path = 0;
        std::vector<std::uint64_t> storage;
        std::vector<float> pcm;
        std::uint32_t frame = 1024;
        std::uint32_t flags = 0;
        std::uint32_t pathCapacity = 6;
    };
    const auto bytesPerFrame = [](std::uint32_t format, std::uint32_t channels) -> std::uint32_t {
        switch (format) {
        case 0: return 16;
        case 1: return 36;
        case 2: return 64;
        case 4:
        case 5: return 32;
        case 6: return 100;
        case 7: return 144;
        case 8:
        case 9: return channels * 4;
        default: return 0;
        }
    };
    const auto makeRig = [&](Rig& rig, std::uint32_t frame, std::uint32_t flags, std::uint32_t order = 1, std::array<float, 6> absorption = {}) {
        rig.frame = frame;
        rig.flags = flags;
        rig.pathCapacity = order == 1 ? 6 : 36;
        AudioPropagation::SystemOptions options{{AudioPropagation::SystemOptionsId, AudioPropagation::SystemOptionsSize}, 1, 1, 6, order, frame, 343.0f, 150.0f, flags, {}};
        auto memory = Memory();
        Require(sceAudioPropagationSystemQueryMemory(&options, &memory) == 0, "expanded render query");
        rig.storage.assign((memory.size_cpu_mem + 7) / 8, 0);
        memory.p_cpu_mem = rig.storage.data();
        Require(sceAudioPropagationSystemCreate(&options, &memory, &rig.system) == 0, "expanded render system create");
        std::uint8_t record[AudioPropagation::MaterialSize]{};
        *reinterpret_cast<AudioPropagationStructDescriptor*>(record) = {AudioPropagation::MaterialId, AudioPropagation::MaterialSize};
        std::memcpy(record + 32, absorption.data(), absorption.size() * sizeof(float));
        Require(sceAudioPropagationSystemRegisterMaterial(rig.system, reinterpret_cast<const AudioPropagationStructDescriptor*>(record), &rig.material) == 0, "expanded render material");
        Require(sceAudioPropagationSourceCreate(rig.system, &rig.source) == 0, "expanded render source");
        Require(sceAudioPropagationSourceGetAudioPath(rig.source, 0, &rig.path) == 0, "expanded render path handle");
        AudioPropagation::AudioPath path{};
        path.desc = {AudioPropagation::PathId, sizeof(path)};
        for (auto& point : path.points) {
            point.desc = {AudioPropagation::PathPointId, sizeof(point)};
            point.gain = 1.0f;
        }
        path.points[0].position[0] = 10.0f;
        path.points[1].position[0] = 5.0f;
        path.points[1].position[1] = 5.0f;
        path.points[1].material = rig.material;
        path.pointCount = 3;
        Require(sceAudioPropagationSourceSetAudioPath(rig.path, &path, 1.0f) == 0, "expanded render set path");
        rig.pcm.assign(frame, 0.0f);
    };
    const auto destroyRig = [](Rig& rig) {
        Require(sceAudioPropagationSystemDestroy(rig.system) == 0, "expanded render destroy");
    };
    struct FrameResult {
        std::vector<float> out;
        std::uint32_t channels = 0;
        std::int32_t result = 0;
    };
    const auto renderFrame = [&](Rig& rig, std::uint32_t format, std::uint32_t inputChannels, bool impulse, bool sentinel = false) {
        std::fill(rig.pcm.begin(), rig.pcm.end(), 0.0f);
        if (impulse) rig.pcm[0] = 1.0f;
        float position[4]{};
        struct { const void* data; std::uint32_t size, type, reserved[2]; } pcm{rig.pcm.data(), rig.frame * 4, 0, {}};
        AudioPropagation::Attribute attrs[2]{
            {0, 0, position, 16, 0, 0},
            {4, 0, &pcm, 24, 0, 0},
        };
        Require(sceAudioPropagationSourceSetAttributes(rig.source, attrs, 2) == 0, "expanded render attributes");
        const std::uint32_t bytes = bytesPerFrame(format, inputChannels) * rig.frame;
        FrameResult result;
        result.out.assign((bytes + 3) / 4, 0.0f);
        if (sentinel) std::memset(result.out.data(), 0xA5, bytes);
        AudioPropagation::RenderInfo info{{AudioPropagation::RenderInfoId, AudioPropagation::RenderInfoSize}, rig.source, result.out.data(), bytes, format, inputChannels};
        result.result = sceAudioPropagationSourceRender(rig.system, &info, 1);
        result.channels = info.channelCount;
        return result;
    };
    const auto within = [](float actual, float expected, float tolerance = 2e-5f) {
        return std::fabs(actual - expected) <= tolerance;
    };
    constexpr float base0 = 0.0531813689f;
    constexpr float base1 = 0.00427106069f;

    {
        Rig rig;
        makeRig(rig, 1024, 0);
        FrameResult last;
        for (int frameIndex = 0; frameIndex < 3; ++frameIndex) last = renderFrame(rig, 0, 7, frameIndex == 0);
        Require(last.result == 0 && last.channels == 0, "expanded format0 render");
        Require(within(last.out[187], base0) && within(last.out[188], base1) &&
                within(last.out[1024 + 187], -0.0376049094f) && within(last.out[1024 + 187], base0 * -0.70710678f, 1e-5f) &&
                within(last.out[2048 + 187], 0.0376049094f),
                "expanded format0 measured ambisonic response");
        destroyRig(rig);
    }
    {
        struct FormatCase { std::uint32_t format, channels, flags, extraChannel; float value; };
        const FormatCase cases[] = {
            {1, 0, 0, 5, -0.0460564196f}, {1, 0, 0, 6, 0.0132953469f}, {1, 0, 0, 8, -0.0230282098f},
            {2, 0, 0, 9, 0.0148646468f}, {2, 0, 0, 11, -0.0345423222f}, {2, 0, 0, 12, -0.00940122176f}, {2, 0, 0, 14, -0.0364108011f},
            {6, 0, 2, 17, 0.0278092083f}, {6, 0, 2, 19, -0.0105109066f}, {6, 0, 2, 20, -0.0216049291f}, {6, 0, 2, 22, -0.0371616222f}, {6, 0, 2, 24, 0.00983204134f},
            {7, 0, 2, 25, -0.00659553381f}, {7, 0, 2, 27, 0.0344121419f}, {7, 0, 2, 29, 0.0136540355f}, {7, 0, 2, 30, -0.0199776087f}, {7, 0, 2, 32, -0.0240834896f}, {7, 0, 2, 34, 0.0208569095f},
        };
        for (const auto& item : cases) {
            Rig rig;
            makeRig(rig, 1024, item.flags);
            FrameResult last;
            for (int frameIndex = 0; frameIndex < 3; ++frameIndex) last = renderFrame(rig, item.format, item.channels, frameIndex == 0);
            const std::uint32_t count = bytesPerFrame(item.format, 0) / 4;
            Require(last.result == 0 && last.channels == 0, "expanded format render");
            Require(within(last.out[item.extraChannel * 1024 + 187], item.value), "expanded measured ambisonic channel");
            Require(within(last.out[187], base0) && (count >= 4 || within(last.out[187], base0, 2e-5f)), "expanded planar base channel");
            destroyRig(rig);
        }
    }
    {
        Rig rig;
        makeRig(rig, 1024, 0);
        FrameResult last;
        for (int frameIndex = 0; frameIndex < 3; ++frameIndex) last = renderFrame(rig, 4, 0, frameIndex == 0);
        Require(last.result == 0 && last.channels == 0, "expanded format4 render");
        Require(within(last.out[187 * 8 + 1], 0.0230745245f) && within(last.out[187 * 8 + 5], 0.0479147583f) &&
                within(last.out[188 * 8 + 1], 0.00185314333f) && within(last.out[188 * 8 + 5], 0.00384809286f),
                "expanded format4 measured panning");
        destroyRig(rig);
    }
    {
        Rig rig;
        makeRig(rig, 1024, 0);
        FrameResult last;
        for (int frameIndex = 0; frameIndex < 3; ++frameIndex) last = renderFrame(rig, 5, 0, frameIndex == 0);
        Require(last.result == 0 && last.channels == 0, "expanded format5 render");
        Require(within(last.out[187 * 8 + 1], 0.0230745245f) && within(last.out[187 * 8 + 7], 0.0479147583f) &&
                within(last.out[188 * 8 + 1], 0.00185314333f) && within(last.out[188 * 8 + 7], 0.00384809286f),
                "expanded format5 measured permutation");
        destroyRig(rig);
    }
    {
        Rig rig;
        makeRig(rig, 1024, 8);
        FrameResult last;
        for (int frameIndex = 0; frameIndex < 3; ++frameIndex) last = renderFrame(rig, 8, 7, frameIndex == 0);
        Require(last.result == 0 && last.channels == 7, "expanded flags8 format8 channels");
        Require(within(last.out[187 * 7 + 0], base0) && within(last.out[187 * 7 + 6], -0.0265906844f) &&
                within(last.out[188 * 7 + 0], base1) && within(last.out[188 * 7 + 6], -0.00213553035f),
                "expanded flags8 format8 default coefficients");
        destroyRig(rig);
    }
    {
        Rig rig;
        makeRig(rig, 1024, 8);
        FrameResult last;
        for (int frameIndex = 0; frameIndex < 3; ++frameIndex) last = renderFrame(rig, 9, 2, frameIndex == 0);
        Require(last.result == 0 && last.channels == 2, "expanded flags8 format9 channels");
        Require(within(last.out[187], base0) && within(last.out[188], base1) && last.out[1024 + 187] == 0.0f,
                "expanded flags8 format9 default coefficients");
        destroyRig(rig);
    }
    {
        Rig rig;
        makeRig(rig, 1024, 0);
        FrameResult last;
        for (int frameIndex = 0; frameIndex < 3; ++frameIndex) last = renderFrame(rig, 8, 2, frameIndex == 0, true);
        Require(last.result == 0 && last.channels == 0, "expanded flags0 format8 channel count");
        Require(std::all_of(last.out.begin(), last.out.end(), [](float value) { return std::bit_cast<std::uint32_t>(value) == 0xA5A5A5A5u; }),
                "expanded flags0 format8 leaves output untouched");
        destroyRig(rig);
    }

    for (const std::uint32_t frame : {256u, 512u, 2048u, 4096u}) {
        Rig rig;
        makeRig(rig, frame, 0);
        const int runs = static_cast<int>(2235 / frame) + 2;
        FrameResult target;
        int targetFrame = -1;
        for (int frameIndex = 0; frameIndex < runs; ++frameIndex) {
            FrameResult result = renderFrame(rig, 0, 7, frameIndex == 0);
            Require(result.result == 0 && result.channels == 0, "expanded frameSamples render");
            if (2235 >= frameIndex * static_cast<int>(frame) && 2235 < (frameIndex + 1) * static_cast<int>(frame)) {
                target = result;
                targetFrame = frameIndex;
            }
        }
        Require(targetFrame >= 0, "expanded frameSamples impulse frame found");
        const std::uint32_t local = 2235u - static_cast<std::uint32_t>(targetFrame) * frame;
        if (frame == 4096) {
            const float ramp0 = 2235.0f / 4096.0f;
            const float ramp1 = 2236.0f / 4096.0f;
            Require(within(target.out[local], base0 * ramp0, 2e-5f) && within(target.out[local + 1], base1 * ramp1, 2e-5f),
                    "expanded frame4096 first-frame path ramp");
        } else {
            Require(within(target.out[local], base0) && within(target.out[local + 1], base1) &&
                    within(target.out[frame + local], -0.0376049094f),
                    "expanded frameSamples measured delay");
        }
        destroyRig(rig);
    }

    struct FloatEntry { const float* values; std::uint32_t count; std::uint32_t reserved; };
    struct VectorValue { std::uint8_t reserved[0x10]; const void* entries; std::uint32_t count; std::uint32_t reserved1; };
    struct ElementValue { float values[6]; std::uint32_t type; };
    struct ElementEntry { const void* elements; std::uint32_t count; std::uint32_t reserved; };
    auto setAttr11 = [&](Rig& rig, std::uint32_t outer, std::uint32_t entryCount, float value) {
        std::array<float, 36> values{};
        values.fill(value);
        std::array<FloatEntry, 36> entries{};
        for (auto& entry : entries) entry = {values.data(), entryCount, 0};
        VectorValue vector{};
        vector.entries = entries.data();
        vector.count = outer;
        AudioPropagation::Attribute attribute{11, 0, &vector, sizeof(vector), 0, 0};
        return sceAudioPropagationSourceSetAttributes(rig.source, &attribute, 1);
    };
    {
        Rig rig;
        makeRig(rig, 1024, 8);
        Require(setAttr11(rig, 6, 36, 1.0f) == 0, "expanded attr11 all ones");
        FrameResult last;
        for (int frameIndex = 0; frameIndex < 3; ++frameIndex) last = renderFrame(rig, 0, 7, frameIndex == 0);
        Require(within(last.out[187], base0) && within(last.out[1024 + 187], base0) &&
                within(last.out[2048 + 187], base0) && within(last.out[3072 + 187], base0),
                "expanded attr11 all ones mirrors path into four channels");
        destroyRig(rig);
    }
    {
        Rig rig;
        makeRig(rig, 1024, 8);
        Require(setAttr11(rig, 6, 1, 0.0f) == 0, "expanded attr11 zero");
        FrameResult last;
        for (int frameIndex = 0; frameIndex < 3; ++frameIndex) last = renderFrame(rig, 0, 7, frameIndex == 0);
        Require(std::all_of(last.out.begin(), last.out.end(), [](float value) { return value == 0.0f; }), "expanded attr11 zero silences path");
        destroyRig(rig);
    }
    {
        Rig rig;
        makeRig(rig, 1024, 8);
        Require(setAttr11(rig, 6, 1, 0.5f) == 0, "expanded attr11 half");
        FrameResult last;
        for (int frameIndex = 0; frameIndex < 3; ++frameIndex) last = renderFrame(rig, 0, 7, frameIndex == 0);
        Require(within(last.out[187], base0 * 0.5f) && within(last.out[188], base1 * 0.5f), "expanded attr11 halves coefficients");
        destroyRig(rig);
    }
    {
        Rig rig;
        makeRig(rig, 1024, 8, 2);
        Require(setAttr11(rig, 6, 1, 1.0f) == AudioPropagation::ErrorInvalidArgument, "expanded attr11 rejects six paths on second order");
        Require(setAttr11(rig, 36, 1, 1.0f) == 0, "expanded attr11 accepts thirty-six paths on second order");
        Require(setAttr11(rig, 37, 1, 1.0f) == AudioPropagation::ErrorInvalidArgument, "expanded attr11 rejects oversized outer count");
        destroyRig(rig);
    }

    auto setAttr12 = [&](Rig& rig, std::uint32_t outer, std::uint32_t entryCount, std::uint32_t type, const float values[6]) {
        std::array<ElementValue, 3> elements{};
        for (std::uint32_t i = 0; i < 3; ++i) {
            for (int k = 0; k < 6; ++k) elements[i].values[k] = values[k];
            elements[i].type = type;
        }
        std::array<ElementEntry, 36> entries{};
        for (auto& entry : entries) entry = {elements.data(), entryCount, 0};
        VectorValue vector{};
        vector.entries = entries.data();
        vector.count = outer;
        AudioPropagation::Attribute attribute{12, 0, &vector, sizeof(vector), 0, 0};
        return sceAudioPropagationSourceSetAttributes(rig.source, &attribute, 1);
    };
    {
        const float half[6]{0.5f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
        Rig rig;
        makeRig(rig, 1024, 16);
        Require(setAttr12(rig, 1, 1, 1, half) == 0, "unmeasured attr12 scale setup");
        FrameResult last;
        for (int frameIndex = 0; frameIndex < 3; ++frameIndex) last = renderFrame(rig, 0, 7, frameIndex == 0);
        Require(within(last.out[187], base0 * 0.5f) && within(last.out[188], base1 * 0.5f) &&
                within(last.out[1024 + 187], -0.0376049094f * 0.5f),
                "unmeasured attr12 path scaling from the firmware contract");
        destroyRig(rig);
    }
    {
        const float lowpass[6]{0.5f, 0.0f, 0.0f, 1.0f, 0.5f, 0.0f};
        Rig rig;
        makeRig(rig, 1024, 16);
        Require(setAttr12(rig, 1, 1, 1, lowpass) == 0, "unmeasured attr12 first order setup");
        FrameResult last;
        for (int frameIndex = 0; frameIndex < 3; ++frameIndex) last = renderFrame(rig, 0, 7, frameIndex == 0);
        Require(within(last.out[187], base0 * 0.5f) &&
                within(last.out[188], base1 * 0.5f + base0 * 0.25f) &&
                within(last.out[189], base1 * 0.25f + base0 * 0.125f),
                "unmeasured attr12 biquad recurrence from the firmware contract");
        destroyRig(rig);
    }
    {
        const float lowpass[6]{0.5f, 0.0f, 0.0f, 1.0f, 0.999f, 0.0f};
        Rig rig;
        makeRig(rig, 256, 16);
        Require(setAttr12(rig, 1, 1, 1, lowpass) == 0, "unmeasured attr12 reset setup");
        FrameResult last;
        for (int frameIndex = 0; frameIndex < 9; ++frameIndex) last = renderFrame(rig, 0, 7, frameIndex == 0);
        Require(std::any_of(last.out.begin(), last.out.begin() + 256, [](float value) { return std::fabs(value) > 1e-6f; }),
                "unmeasured attr12 tail on impulse frame from the firmware contract");
        Require(setAttr12(rig, 1, 1, 2, lowpass) == 0, "unmeasured attr12 state reset setup");
        last = renderFrame(rig, 0, 7, false);
        Require(last.result == 0 && std::all_of(last.out.begin(), last.out.end(), [](float value) { return value == 0.0f; }),
                "unmeasured attr12 state reset from the firmware contract");
        destroyRig(rig);
    }
    {
        const float identity[6]{1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
        Rig rig;
        makeRig(rig, 1024, 16, 2);
        Require(setAttr12(rig, 36, 3, 1, identity) == 0, "expanded attr12 accepts thirty-six outer entries");
        Require(setAttr12(rig, 37, 3, 1, identity) == AudioPropagation::ErrorInvalidArgument, "expanded attr12 rejects oversized outer count");
        destroyRig(rig);
    }
}

class SystemStatePage {
public:
    SystemStatePage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        base = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr, "system state page allocation");
#else
        const long page = sysconf(_SC_PAGESIZE);
        Require(page > 0, "system state page size");
        pageSize = static_cast<std::size_t>(page);
        void* mapping = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapping != MAP_FAILED, "system state page mapping");
        base = static_cast<std::uint8_t*>(mapping);
#endif
    }

    ~SystemStatePage() {
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 2);
#endif
    }

    void SetProtection(bool writable, bool readable) {
        SetPageProtection(base, writable, readable);
    }

    void SetSecondProtection(bool writable, bool readable) {
        SetPageProtection(base + pageSize, writable, readable);
    }

    std::uint8_t* SecondPage() const { return base + pageSize; }

    std::uint8_t* base = nullptr;

private:
    void SetPageProtection(std::uint8_t* address, bool writable, bool readable) {
#ifdef _WIN32
        const DWORD protection = !readable ? PAGE_NOACCESS : writable ? PAGE_READWRITE : PAGE_READONLY;
        DWORD previous = 0;
        Require(VirtualProtect(address, pageSize, protection, &previous) != 0, "system state page protection");
#else
        const int protection = !readable ? PROT_NONE : writable ? (PROT_READ | PROT_WRITE) : PROT_READ;
        Require(mprotect(address, pageSize, protection) == 0, "system state page protection");
#endif
    }

    std::size_t pageSize = 0;
};

void TestSystemStateMemory() {
    using namespace AudioPropagation;
    const SystemOptions options{{SystemOptionsId, SystemOptionsSize}, 1, 1, 6, 1, 256, 343.0f, 343.0f, 0, {}};
    auto memory = Memory();
    Require(sceAudioPropagationSystemQueryMemory(&options, &memory) == 0, "guarded system query memory failed");
    SystemStatePage page;
    memory.p_cpu_mem = page.base;
    AudioPropagationHandle system = 0;
    Require(sceAudioPropagationSystemCreate(&options, &memory, &system) == 0, "guarded system create failed");
    SystemInfo info{};
    Require(sceAudioPropagationSystemQueryInfo(system, &info, sizeof(info)) == 0 && info.index == 0 && info.frameSamples == 256,
            "guarded system query info failed");
    page.SetProtection(false, true);
    errno = 71;
    Require(sceAudioPropagationSystemDestroy(system) == ErrorNullPointer && errno == 71, "read-only system state was cleared on destroy");
    Require(sceAudioPropagationSystemQueryInfo(system, &info, sizeof(info)) == 0 && errno == 71, "read-only system state was not readable");
    page.SetProtection(false, false);
    errno = 71;
    Require(sceAudioPropagationSystemQueryInfo(system, &info, sizeof(info)) == ErrorInvalidHandle && errno == 71,
            "unreadable system state was queried");
    errno = 71;
    Require(sceAudioPropagationSystemDestroy(system) == ErrorInvalidHandle && errno == 71, "unreadable system state was destroyed");
    page.SetProtection(true, true);
    Require(sceAudioPropagationSystemDestroy(system) == 0, "guarded system destroy failed");
    memory.p_cpu_mem = page.SecondPage() - sizeof(std::uint64_t);
    Require(sceAudioPropagationSystemCreate(&options, &memory, &system) == 0, "boundary system create failed");
    page.SetSecondProtection(false, false);
    AudioPropagationHandle room = 0;
    Require(sceAudioPropagationRoomCreate(system, &room) == 0 && room != 0, "a readable magic keeps the system live");
    Require(sceAudioPropagationSystemQueryInfo(system, &info, sizeof(info)) == ErrorInvalidHandle,
            "query info requires the full system state");
    Require(sceAudioPropagationSystemDestroy(system) == 0, "destroy clears only the readable magic");
}

}

int main() {
    TestSignedPcmConversionVectorTails();
    const AudioPropagation::SystemOptions options{{AudioPropagation::SystemOptionsId, AudioPropagation::SystemOptionsSize}, 2, 2, 6, 1, 256, 343.0f, 343.0f, 0, {}};

    auto memory = Memory();
    Require(sceAudioPropagationSystemQueryMemory(&options, &memory) == 0, "query memory failed");
    Require(memory.size_cpu_mem == 557264, "native CPU memory size mismatch");
    std::vector<std::uint64_t> arenaStorage((memory.size_cpu_mem + 7) / 8);
    auto* arena = reinterpret_cast<std::uint8_t*>(arenaStorage.data());
    Require(memory.size_gpu_mem == 0 && memory.p_cpu_mem == nullptr && memory.p_gpu_mem == nullptr, "query wrote more than the sizes");
    Require(sceAudioPropagationSystemQueryMemory(nullptr, &memory) == AudioPropagation::ErrorNullPointer, "null options");
    Require(sceAudioPropagationSystemQueryMemory(&options, nullptr) == AudioPropagation::ErrorNullPointer, "null memory");
    errno = 71;
    Require(sceAudioPropagationSystemQueryMemory(&options, reinterpret_cast<AudioPropagationSystemMemory*>(0x10)) == AudioPropagation::ErrorNullPointer, "unwritable memory");
    Require(errno == 71, "errno preserved");
    auto badOptionsMemory = Memory();
    errno = 71;
    Require(sceAudioPropagationSystemQueryMemory(reinterpret_cast<const AudioPropagation::SystemOptions*>(0x10), &badOptionsMemory) == AudioPropagation::ErrorNullPointer, "unreadable options");
    Require(errno == 71, "errno preserved for unreadable options");
    auto wrong = Memory();
    wrong.desc.size = 0x28;
    Require(sceAudioPropagationSystemQueryMemory(&options, &wrong) == static_cast<std::int32_t>(0x8A700007), "wrong descriptor size");
    wrong = Memory();
    wrong.desc.id = AudioPropagation::RayId;
    Require(sceAudioPropagationSystemQueryMemory(&options, &wrong) == static_cast<std::int32_t>(0x8A700007), "wrong descriptor id");

    auto probeOptions = options;
    auto probeMemory = Memory();
    probeMemory.p_cpu_mem = arena;
    probeMemory.p_gpu_mem = arena;
    probeOptions.maxSources = 0;
    Require(sceAudioPropagationSystemQueryMemory(&probeOptions, &probeMemory) == AudioPropagation::ErrorInvalidArgument, "zero source capacity accepted");
    Require(probeMemory.p_cpu_mem == nullptr && probeMemory.p_gpu_mem == nullptr && probeMemory.size_cpu_mem == 0 && probeMemory.size_gpu_mem == 0, "invalid options did not clear memory output");
    probeOptions = options;
    probeOptions.parameter24 = 7;
    Require(sceAudioPropagationSystemQueryMemory(&probeOptions, &probeMemory) == AudioPropagation::ErrorInvalidArgument, "unsupported parameter accepted");
    probeOptions = options;
    probeOptions.frameSamples = 768;
    Require(sceAudioPropagationSystemQueryMemory(&probeOptions, &probeMemory) == AudioPropagation::ErrorInvalidArgument, "unsupported frame size accepted");
    probeOptions = options;
    probeOptions.propagationSpeed = 0x1p-23f;
    Require(sceAudioPropagationSystemQueryMemory(&probeOptions, &probeMemory) == AudioPropagation::ErrorInvalidArgument, "invalid propagation speed accepted");
    probeOptions = options;
    probeOptions.frameSamples = 512;
    Require(sceAudioPropagationSystemQueryMemory(&probeOptions, &probeMemory) == 0 && probeMemory.size_cpu_mem == 524432, "512 sample memory size mismatch");
    probeOptions = options;
    probeOptions.reflectionOrder = 2;
    Require(sceAudioPropagationSystemQueryMemory(&probeOptions, &probeMemory) == 0 && probeMemory.size_cpu_mem == 1110608, "second order memory size mismatch");
    probeOptions = options;
    probeOptions.flags = 30;
    Require(sceAudioPropagationSystemQueryMemory(&probeOptions, &probeMemory) == 0 && probeMemory.size_cpu_mem == 2604064, "option memory sizes mismatch");
    probeOptions.flags = 1;
    Require(sceAudioPropagationSystemQueryMemory(&probeOptions, &probeMemory) == AudioPropagation::ErrorInvalidArgument, "GPU frame size constraint ignored");
    probeOptions.frameSamples = 512;
    Require(sceAudioPropagationSystemQueryMemory(&probeOptions, &probeMemory) == 0 && probeMemory.size_cpu_mem == 524432 && probeMemory.size_gpu_mem == 1835008, "measured GPU memory query size mismatch");

    AudioPropagationHandle system = 0;
    errno = 72;
    Require(sceAudioPropagationSystemCreate(reinterpret_cast<const AudioPropagation::SystemOptions*>(0x10), &memory, &system) == AudioPropagation::ErrorNullPointer, "create with unreadable options");
    Require(errno == 72, "errno preserved for unreadable create options");
    errno = 72;
    Require(sceAudioPropagationSystemCreate(&options, reinterpret_cast<const AudioPropagationSystemMemory*>(0x10), &system) == AudioPropagation::ErrorNullPointer, "create with unreadable memory");
    Require(errno == 72, "errno preserved for unreadable create memory");
    Require(sceAudioPropagationSystemCreate(&options, &memory, &system) == AudioPropagation::ErrorNullPointer, "create without cpu memory");
    memory.p_cpu_mem = arena + 1;
    RequireThrows<std::invalid_argument>([&] { sceAudioPropagationSystemCreate(&options, &memory, &system); }, "misaligned cpu memory");
    memory.p_cpu_mem = arena;
    memory.size_gpu_mem = 16;
    Require(sceAudioPropagationSystemCreate(&options, &memory, &system) == AudioPropagation::ErrorNullPointer, "unrequested gpu memory");
    memory.size_gpu_mem = 0;
    const auto required = memory.size_cpu_mem;
    memory.size_cpu_mem = required - 1;
    Require(sceAudioPropagationSystemCreate(&options, &memory, &system) == AudioPropagation::ErrorInsufficientMemory, "cpu memory too small");
    memory.size_cpu_mem = required;
    Require(sceAudioPropagationSystemCreate(&options, &memory, &system) == 0, "create failed");
    Require(system == reinterpret_cast<std::uintptr_t>(arena), "system handle is not its memory");
    AudioPropagation::SystemInfo systemInfo{};
    systemInfo.reserved44 = 0xdeadbeef;
    Require(sceAudioPropagationSystemQueryInfo(system, &systemInfo, sizeof(systemInfo)) == 0, "system query info failed");
    Require(systemInfo.cpuMemory == arena && systemInfo.cpuMemorySize == memory.size_cpu_mem && systemInfo.index == 0, "system query info memory or index");
    Require(systemInfo.frameSamples == options.frameSamples && systemInfo.parameter24 == 1 && systemInfo.maxSources == options.maxSources, "system query info options");
    Require(systemInfo.maxMaterials == options.maxMaterials && systemInfo.pathCapacityPerSource == 6 && systemInfo.propagationSpeed == options.propagationSpeed, "system query info capacities");
    Require(systemInfo.reserved44 == 0xdeadbeef, "system query info overwrote reserved output");
    Require(sceAudioPropagationSystemQueryInfo(system, &systemInfo, sizeof(systemInfo) - 1) == AudioPropagation::ErrorInvalidHandle, "system query info accepted wrong size");
    errno = 71;
    Require(sceAudioPropagationSystemQueryInfo(system, reinterpret_cast<AudioPropagation::SystemInfo*>(0x10), sizeof(systemInfo)) == AudioPropagation::ErrorInvalidHandle, "system query info accepted unmapped output");
    Require(errno == 71, "system query info preserved errno");
    Require(sceAudioPropagationRoomCreate(system, reinterpret_cast<AudioPropagationHandle*>(0x10)) == AudioPropagation::ErrorNullPointer, "room create accepted unmapped output");
    Require(sceAudioPropagationSystemQueryInfo(system, nullptr, sizeof(systemInfo)) == AudioPropagation::ErrorInvalidHandle, "system query info accepted null output");
    Require(sceAudioPropagationSystemUnlock(system) == AudioPropagation::ErrorInvalidArgument, "unbalanced system unlock was accepted");
    Require(sceAudioPropagationSystemLock(system) == 0, "system lock failed");
    Require(sceAudioPropagationSystemLock(system) == 0, "recursive system lock failed");
    Require(sceAudioPropagationSystemDestroy(system) == AudioPropagation::ErrorInvalidArgument, "same-thread destroy under system lock was accepted");
    std::atomic<std::int32_t> crossThreadUnlock{0};
    std::thread wrongUnlocker([&] { crossThreadUnlock.store(sceAudioPropagationSystemUnlock(system), std::memory_order_release); });
    wrongUnlocker.join();
    Require(crossThreadUnlock.load(std::memory_order_acquire) == AudioPropagation::ErrorInvalidArgument, "cross-thread system unlock was accepted");
    Require(sceAudioPropagationSystemUnlock(system) == 0, "first recursive system unlock failed");
    Require(sceAudioPropagationSystemUnlock(system) == 0, "system unlock failed");
    Require(sceAudioPropagationSystemLock(system + 16) == AudioPropagation::ErrorInvalidHandle, "invalid system lock result");
    Require(sceAudioPropagationSystemUnlock(system + 16) == AudioPropagation::ErrorInvalidHandle, "invalid system unlock result");
    Require(sceAudioPropagationSystemEnumHandles(nullptr, 0) == 1, "system handle count");
    Require(sceAudioPropagationSystemEnumHandles(nullptr, 1) == AudioPropagation::ErrorInvalidArgument, "null handle array with capacity");
    AudioPropagationHandle enumerated[2]{};
    Require(sceAudioPropagationSystemEnumHandles(enumerated, 1) == 1 && enumerated[0] == system, "single system enumeration");
    Require(sceAudioPropagationSystemEnumHandles(reinterpret_cast<AudioPropagationHandle*>(0x10), 1) == AudioPropagation::ErrorNullPointer, "enum handles into an unwritable array");
    AudioPropagationHandle twice = 0;
    RequireThrows<std::invalid_argument>([&] { sceAudioPropagationSystemCreate(&options, &memory, &twice); }, "second system in the same memory");
    {
        auto gateOptions = options;
        gateOptions.flags = 4;
        auto gateMemory = Memory();
        Require(sceAudioPropagationSystemQueryMemory(&gateOptions, &gateMemory) == 0, "gate system memory query");
        std::vector<std::uint64_t> gateArena((gateMemory.size_cpu_mem + 7) / 8);
        gateMemory.p_cpu_mem = gateArena.data();
        AudioPropagationHandle gateSystem = 0;
        Require(sceAudioPropagationSystemCreate(&gateOptions, &gateMemory, &gateSystem) == 0, "gate system create");
        const float validGate = 0.5f;
        const float lowGate = -0.1f;
        const float highGate = 1.1f;
        const AudioPropagation::Attribute validGateAttr{0x20001, 0, &validGate, sizeof(validGate), 0, 0};
        const AudioPropagation::Attribute lowGateAttr{0x20001, 0, &lowGate, sizeof(lowGate), 0, 0};
        const AudioPropagation::Attribute highGateAttr{0x20001, 0, &highGate, sizeof(highGate), 0, 0};
        Require(sceAudioPropagationSystemSetAttributes(gateSystem, &validGateAttr, 1) == 0, "gate attribute with flags enabled");
        Require(sceAudioPropagationSystemSetAttributes(gateSystem, &lowGateAttr, 1) == AudioPropagation::ErrorInvalidArgument, "gate attribute below range");
        Require(sceAudioPropagationSystemSetAttributes(gateSystem, &highGateAttr, 1) == AudioPropagation::ErrorInvalidArgument, "gate attribute above range");
        Require(sceAudioPropagationSystemDestroy(gateSystem) == 0, "gate system destroy");
    }
    const float disabledGate = 0.5f;
    const AudioPropagation::Attribute disabledGateAttr{0x20001, 0, &disabledGate, sizeof(disabledGate), 0, 0};
    Require(sceAudioPropagationSystemSetAttributes(system, &disabledGateAttr, 1) == AudioPropagation::ErrorInvalidArgument, "gate attribute without flags");

    const std::uint64_t value = 0;
    const auto attribute = Attribute(&value, sizeof(value));
    const auto empty = Attribute(nullptr, sizeof(value));
    Require(sceAudioPropagationSystemSetAttributes(system, &attribute, 1) == 0, "system attributes failed");
    Require(sceAudioPropagationSystemSetAttributes(system, nullptr, 0) == AudioPropagation::ErrorNullPointer, "empty system attributes failed");
    Require(sceAudioPropagationSystemSetAttributes(system, &empty, 1) == AudioPropagation::ErrorNullPointer, "attribute without value");
    Require(sceAudioPropagationSystemSetAttributes(system + 16, &attribute, 1) == AudioPropagation::ErrorInvalidHandle, "unknown system");
    const float listenerPosition[4]{1.0f, 2.0f, 3.0f, 0.0f};
    const AudioPropagation::Attribute listenerPositionAttr{0, 0, listenerPosition, sizeof(listenerPosition), 0, 0};
    Require(sceAudioPropagationSystemSetAttributes(system, &listenerPositionAttr, 1) == AudioPropagation::ErrorInvalidArgument, "system position attribute");
    const std::uint64_t badRoom = 1;
    const auto badRoomAttribute = Attribute(&badRoom, sizeof(badRoom));
    Require(sceAudioPropagationSystemSetAttributes(system, &badRoomAttribute, 1) == AudioPropagation::ErrorInvalidHandle, "system non-room handle");
    const auto* unreadable = reinterpret_cast<const AudioPropagation::Attribute*>(0x10);
    errno = 71;
    RequireThrows<std::invalid_argument>([&] { sceAudioPropagationSystemSetAttributes(system, unreadable, 1); }, "system attributes from an unreadable array");
    Require(errno == 71, "unreadable system attributes changed errno");
#ifndef _WIN32
    rusage before{};
    getrusage(RUSAGE_SELF, &before);
#endif
    RequireThrows<std::invalid_argument>([&] { sceAudioPropagationSystemSetAttributes(system, unreadable, 0x10000000u); }, "a huge count from an unreadable array");
#ifndef _WIN32
    rusage after{};
    getrusage(RUSAGE_SELF, &after);
#ifdef __APPLE__
    Require(after.ru_maxrss - before.ru_maxrss < 64 * 1024 * 1024, "a huge attribute count sized a buffer before reading");
#else
    Require(after.ru_maxrss - before.ru_maxrss < 64 * 1024, "a huge attribute count sized a buffer before reading");
#endif
#endif

    std::uint8_t materialBytes[AudioPropagation::MaterialSize]{};
    auto* material = reinterpret_cast<AudioPropagationStructDescriptor*>(materialBytes);
    AudioPropagationHandle materialHandle = 0;
    Require(sceAudioPropagationSystemRegisterMaterial(system, material, &materialHandle) == AudioPropagation::ErrorInvalidDescriptor, "material without descriptor");
    Require(sceAudioPropagationSystemRegisterMaterial(system, nullptr, &materialHandle) == AudioPropagation::ErrorNullPointer, "missing material descriptor");
    AudioPropagationHandle unreadableHandle = 0x12345678u;
    errno = 73;
    Require(sceAudioPropagationSystemRegisterMaterial(system, reinterpret_cast<const AudioPropagationStructDescriptor*>(0x10), &unreadableHandle) == AudioPropagation::ErrorNullPointer, "unreadable material descriptor");
    Require(errno == 73, "errno preserved for unreadable material descriptor");
    Require(unreadableHandle == 0x12345678u, "unreadable material descriptor modified output handle");
    *material = {AudioPropagation::MaterialId, AudioPropagation::MaterialSize};
    Require(sceAudioPropagationSystemRegisterMaterial(system, material, &materialHandle) == 0 && materialHandle != 0, "register material failed");
    Require(sceAudioPropagationSystemUnregisterMaterial(materialHandle) == 0, "unregister material failed");
    Require(sceAudioPropagationSystemUnregisterMaterial(materialHandle) == AudioPropagation::ErrorInvalidHandle, "unregister twice");

    AudioPropagationHandle rooms[2]{};
    Require(sceAudioPropagationRoomCreate(system, &rooms[0]) == 0 && sceAudioPropagationRoomCreate(system, &rooms[1]) == 0, "room create failed");
    Require(rooms[0] != 0 && rooms[0] != rooms[1], "room handles are not distinct");
    AudioPropagationHandle unreadablePortal = 0;
    Require(sceAudioPropagationPortalCreate(system, reinterpret_cast<const AudioPropagation::PortalParams*>(0x10), &unreadablePortal) == AudioPropagation::ErrorNullPointer, "portal create with unreadable params");
    AudioPropagation::PortalParams portalParams{};
    portalParams.desc = {AudioPropagation::PortalParamsId, AudioPropagation::PortalParamsSize};
    portalParams.rooms[0] = rooms[0];
    portalParams.rooms[1] = materialHandle;
    AudioPropagationHandle portal = 0;
    Require(sceAudioPropagationPortalCreate(system, &portalParams, &portal) == AudioPropagation::ErrorInvalidHandle, "portal to a non-room");
    Require(sceAudioPropagationPortalCreate(system, nullptr, &portal) == AudioPropagation::ErrorNullPointer, "portal without params");
    Require(sceAudioPropagationPortalCreate(system, &portalParams, nullptr) == AudioPropagation::ErrorNullPointer, "portal without output");
    portalParams.rooms[1] = rooms[1];
    Require(sceAudioPropagationPortalCreate(system, &portalParams, &portal) == 0, "portal create failed");
    const AudioPropagation::Attribute portalAttributes[4]{attribute, attribute, attribute, attribute};
    Require(sceAudioPropagationPortalSetAttributes(portal, portalAttributes, 4) == 0, "portal attributes failed");
    {
        const float matrixRow[4]{1.0f, 0.0f, 0.0f, 0.0f};
        const std::uint8_t portalOpen = 1;
        const float negativeRow[4]{-1.0f, 0.0f, 0.0f, 0.0f};
        const AudioPropagation::Attribute portalValid[] = {
            {0x10000, 0, matrixRow, sizeof(matrixRow), 0, 0},
            {0x10005, 0, &portalOpen, sizeof(portalOpen), 0, 0},
            {1, 0, matrixRow, sizeof(matrixRow), 0, 0},
        };
        Require(sceAudioPropagationPortalSetAttributes(portal, portalValid, 3) == 0, "measured portal attributes");
        const AudioPropagation::Attribute portalBadSize{0x10005, 0, &portalOpen, sizeof(portalOpen) + 3, 0, 0};
        Require(sceAudioPropagationPortalSetAttributes(portal, &portalBadSize, 1) == AudioPropagation::ErrorInvalidArgument, "portal openness size");
        const AudioPropagation::Attribute portalNegative{0x10002, 0, negativeRow, sizeof(negativeRow), 0, 0};
        Require(sceAudioPropagationPortalSetAttributes(portal, &portalNegative, 1) == AudioPropagation::ErrorInvalidArgument, "portal negative matrix row");
    }
    Require(sceAudioPropagationPortalSetAttributes(rooms[0], portalAttributes, 4) == AudioPropagation::ErrorInvalidHandle, "portal attributes on a room");
    RequireThrows<std::invalid_argument>([&] { sceAudioPropagationPortalSetAttributes(portal, unreadable, 2); }, "portal attributes from an unreadable array");

    AudioPropagationHandle source = 0;
    Require(sceAudioPropagationSourceCreate(system, &source) == 0, "source create failed");
    Require(sceAudioPropagationSourceCreate(system, nullptr) == AudioPropagation::ErrorNullPointer, "source without output");
    const std::uint32_t sourceFlag[2]{0, 0};
    const AudioPropagation::Attribute sourceInitial{9, 0, sourceFlag, sizeof(sourceFlag), 0, 0};
    Require(sceAudioPropagationSourceSetAttributes(source, &sourceInitial, 1) == 0, "source attributes failed");

    AudioPropagation::SourceInfo sourceInfo{};
    Require(sceAudioPropagationSourceQueryInfo(source, &sourceInfo) == 0, "source query info failed");
    Require(sourceInfo.system == system && sourceInfo.position[0] == 0.0f && sourceInfo.position[1] == 0.0f && sourceInfo.position[2] == 0.0f, "default source position");
    Require(sourceInfo.direction[0] == 0.0f && sourceInfo.direction[1] == 0.0f && sourceInfo.direction[2] == 1.0f, "default source direction");
    Require(sourceInfo.attribute2Mode == 3 && sourceInfo.attribute2Values[0] == 100.0f && sourceInfo.attribute2Values[1] == 1.0f && sourceInfo.attribute2Values[2] == 1.0f, "default source second attribute");
    Require(sourceInfo.attribute3Values[0] == 1.0f && sourceInfo.attribute3Values[1] == 30.0f && sourceInfo.attribute3Values[2] == 0.7f && sourceInfo.attribute3Values[3] == 270.0f, "default source third attribute");
    Require(sourceInfo.pathCapacity == systemInfo.pathCapacityPerSource, "default source path capacity");
    Require(sourceInfo.parameter76 == 1, "default source constant field");
    Require(sceAudioPropagationSourceQueryInfo(source, nullptr) == AudioPropagation::ErrorNullPointer, "null source info output");
    Require(sceAudioPropagationSourceQueryInfo(source + 16, &sourceInfo) == AudioPropagation::ErrorInvalidHandle, "unknown source info");
    errno = 71;
    Require(sceAudioPropagationSourceQueryInfo(source, reinterpret_cast<AudioPropagation::SourceInfo*>(0x10)) == AudioPropagation::ErrorNullPointer, "unwritable source info output");
    Require(errno == 71, "source query info changed errno on an unwritable output");

    const float sourcePosition[4]{1.0f, 2.0f, 3.0f, 7.0f};
    const float sourceDirection[4]{0.0f, 2.0f, 0.0f, 0.0f};
    const float secondValues[3]{10.0f, 20.0f, 30.0f};
    std::uint32_t sourceAttribute2[4]{2};
    std::memcpy(&sourceAttribute2[1], secondValues, sizeof(secondValues));
    const float sourceAttribute3[4]{1.5f, 2.5f, 3.5f, 4.5f};
    AudioPropagation::Attribute sourceAttributes[4]{};
    const std::uint32_t sourceIds[4]{0, 1, 2, 3};
    const void* sourcePointers[4]{sourcePosition, sourceDirection, sourceAttribute2, sourceAttribute3};
    for (int index = 0; index < 4; ++index) {
        sourceAttributes[index].id = sourceIds[index];
        sourceAttributes[index].value = sourcePointers[index];
        sourceAttributes[index].valueSize = 16;
    }
    Require(sceAudioPropagationSourceSetAttributes(source, sourceAttributes, 4) == 0, "source info attributes failed");
    Require(sceAudioPropagationSourceQueryInfo(source, &sourceInfo) == 0, "source query info after attributes");
    Require(sourceInfo.position[0] == 1.0f && sourceInfo.position[1] == 2.0f && sourceInfo.position[2] == 3.0f, "stored source position");
    float storedFourth = 0.0f;
    std::memcpy(&storedFourth, &sourceInfo.reserved20, sizeof(storedFourth));
    Require(storedFourth == 7.0f, "stored source position fourth word");
    Require(sourceInfo.direction[0] == 0.0f && sourceInfo.direction[1] == 1.0f && sourceInfo.direction[2] == 0.0f, "stored source direction");
    Require(sourceInfo.attribute2Mode == 2 && sourceInfo.attribute2Values[0] == 10.0f && sourceInfo.attribute2Values[1] == 20.0f && sourceInfo.attribute2Values[2] == 30.0f, "stored source second attribute");
    Require(sourceInfo.attribute3Values[0] == 1.5f && sourceInfo.attribute3Values[1] == 2.5f && sourceInfo.attribute3Values[2] == 3.5f && sourceInfo.attribute3Values[3] == 4.5f, "stored source third attribute");
    sourceAttributes[0].valueSize = 8;
    Require(sceAudioPropagationSourceSetAttributes(source, sourceAttributes, 1) == AudioPropagation::ErrorInvalidArgument, "source attribute with a wrong size");
    Require(sceAudioPropagationSourceQueryInfo(source, &sourceInfo) == 0 && sourceInfo.position[0] == 1.0f, "rejected source attribute changed the stored info");
    sourceAttributes[0].valueSize = 16;
    sourceAttributes[0].value = nullptr;
    Require(sceAudioPropagationSourceSetAttributes(source, sourceAttributes, 1) == AudioPropagation::ErrorNullPointer, "source attribute without value");
    sourceAttributes[0].value = sourcePosition;
    const AudioPropagation::Attribute sourceRoom20000{0x20000, 0, &rooms[0], sizeof(rooms[0]), 0, 0};
    Require(sceAudioPropagationSourceSetAttributes(source, &sourceRoom20000, 1) == AudioPropagation::ErrorInvalidArgument, "source room under system attribute id");
    errno = 71;
    RequireThrows<std::invalid_argument>([&] { sceAudioPropagationSourceSetAttributes(source, unreadable, 1); }, "source attributes from an unreadable array");
    Require(errno == 71 && sceAudioPropagationSourceQueryInfo(source, &sourceInfo) == 0 && sourceInfo.position[0] == 1.0f, "an unreadable source attribute array changed errno or the stored info");

    AudioPropagation::Attribute resets[13]{};
    Require(sceAudioPropagationResetAttributes(nullptr, 1) == AudioPropagation::ErrorNullPointer, "reset on a null array");
    Require(sceAudioPropagationResetAttributes(resets, 0) == AudioPropagation::ErrorInvalidArgument, "reset of zero attributes");
    errno = 71;
    Require(sceAudioPropagationResetAttributes(reinterpret_cast<AudioPropagation::Attribute*>(0x10), 1) == AudioPropagation::ErrorInvalidArgument, "reset accepted an unreadable attribute array");
    Require(errno == 71, "reset altered errno on an unreadable attribute array");
    AudioPropagation::Attribute badValue{};
    badValue.id = 0x10001;
    badValue.value = reinterpret_cast<void*>(0x10);
    badValue.valueSize = 16;
    Require(sceAudioPropagationResetAttributes(&badValue, 1) == AudioPropagation::ErrorInvalidArgument, "reset accepted unreadable nested room handles");
    Require(errno == 71, "reset altered errno on unreadable nested room handles");
    badValue.id = 0;
    Require(sceAudioPropagationResetAttributes(&badValue, 1) == AudioPropagation::ErrorNullPointer, "reset accepted an unwritable attribute value");
    Require(errno == 71, "reset altered errno on an unwritable attribute value");
    std::uint32_t resetValues[13][6]{};
    std::memset(resetValues, 0xff, sizeof(resetValues));
    constexpr std::uint32_t resetIds[13]{0, 1, 2, 3, 4, 5, 6, 7, 0x10001, 0x10002, 0x10003, 0x10004, 0x20000};
    constexpr std::size_t resetSizes[13]{16, 16, 16, 16, 24, 8, 16, 8, 16, 16, 16, 16, 8};
    for (int index = 0; index < 12; ++index) {
        resets[index].id = resetIds[index];
        resets[index].value = resetValues[index];
        resets[index].valueSize = resetSizes[index];
    }
    resetValues[8][0] = static_cast<std::uint32_t>(rooms[0]);
    resetValues[8][1] = static_cast<std::uint32_t>(rooms[0] >> 32);
    resetValues[8][2] = static_cast<std::uint32_t>(rooms[1]);
    resetValues[8][3] = static_cast<std::uint32_t>(rooms[1] >> 32);
    Require(sceAudioPropagationResetAttributes(resets, 12) == 0, "reset of all writable attributes");
    constexpr std::size_t resetWritten[12]{12, 12, 16, 16, 16, 4, 8, 8, 16, 12, 12, 12};
    constexpr std::uint32_t resetExpected[][6]{{0, 0, 0}, {0, 0, 0x3f800000}, {3, 0x42c80000, 0x3f800000, 0x3f800000}, {0x3f800000, 0x41f00000, 0x3f333333, 0x43870000}, {0, 0, 0, 0}, {0}, {0, 0}, {0, 0}, {0, 0, 0, 0}, {0x3f000000, 0x3f000000, 0x3f000000}, {0, 0, 0x3f800000}, {0, 0x3f800000, 0}};
    for (int index = 0; index < 12; ++index) {
        for (std::size_t field = 0; field < resetWritten[index] / 4; ++field) Require(resetValues[index][field] == resetExpected[index][field], "reset attribute default mismatch");
        Require(resetValues[index][resetWritten[index] / 4] == 0xffffffff, "reset wrote past its fill pattern");
    }
    resets[0].valueSize = 8;
    Require(sceAudioPropagationResetAttributes(resets, 1) == AudioPropagation::ErrorInvalidArgument, "reset accepted a wrong size");
    resets[0].valueSize = 16;
    resets[0].value = nullptr;
    Require(sceAudioPropagationResetAttributes(resets, 1) == AudioPropagation::ErrorNullPointer, "reset accepted a null value");
    resets[0].value = resetValues[0];
    resets[0].id = 0x10000;
    Require(sceAudioPropagationResetAttributes(resets, 1) == AudioPropagation::ErrorInvalidArgument, "reset wrote to a validate-only attribute");
    resets[0].id = 0x20000;
    resets[0].valueSize = 8;
    resetValues[0][0] = static_cast<std::uint32_t>(rooms[0]);
    resetValues[0][1] = static_cast<std::uint32_t>(rooms[0] >> 32);
    Require(sceAudioPropagationResetAttributes(resets, 1) == AudioPropagation::ErrorInvalidArgument, "reset wrote to a handle attribute");
    resetValues[0][0] = static_cast<std::uint32_t>(source);
    resetValues[0][1] = static_cast<std::uint32_t>(source >> 32);
    Require(sceAudioPropagationResetAttributes(resets, 1) == AudioPropagation::ErrorInvalidHandle, "reset accepted a non-room handle");
    resetValues[0][0] = 0;
    resetValues[0][1] = 0;
    Require(sceAudioPropagationResetAttributes(resets, 1) == AudioPropagation::ErrorInvalidArgument, "reset rejected a null 0x20000 handle");
    resets[0].id = 0x10001;
    resets[0].valueSize = 16;
    resetValues[0][0] = static_cast<std::uint32_t>(rooms[0]);
    resetValues[0][1] = static_cast<std::uint32_t>(rooms[0] >> 32);
    resetValues[0][2] = 0;
    resetValues[0][3] = 0;
    Require(sceAudioPropagationResetAttributes(resets, 1) == AudioPropagation::ErrorInvalidHandle, "reset accepted a null second room handle");
    resetValues[0][2] = static_cast<std::uint32_t>(source);
    resetValues[0][3] = static_cast<std::uint32_t>(source >> 32);
    Require(sceAudioPropagationResetAttributes(resets, 1) == AudioPropagation::ErrorInvalidHandle, "reset accepted a non-room second handle");
    resets[0].id = 8;
    Require(sceAudioPropagationResetAttributes(resets, 1) == AudioPropagation::ErrorInvalidArgument, "reset accepted an unknown attribute");
    resets[0].id = 10;
    resets[0].valueSize = 0x6cf;
    Require(sceAudioPropagationResetAttributes(resets, 1) == AudioPropagation::ErrorInvalidArgument, "reset rejected a wrong attribute 10 size");
    resets[0].valueSize = 16;

    std::uint32_t count = 7;
    Require(sceAudioPropagationSourceGetAudioPathCount(source, &count) == 0 && count == systemInfo.pathCapacityPerSource, "source path pool size");
    errno = 71;
    Require(sceAudioPropagationSourceGetAudioPathCount(source, reinterpret_cast<std::uint32_t*>(0x10)) == AudioPropagation::ErrorNullPointer, "unwritable count output");
    Require(errno == 71, "errno preserved on unwritable count output");
    std::uint32_t unknownCount = 7;
    Require(sceAudioPropagationSourceGetAudioPathCount(0, &unknownCount) == AudioPropagation::ErrorInvalidHandle && unknownCount == 7, "path count of handle 0");
    Require(sceAudioPropagationSourceGetAudioPathCount(static_cast<AudioPropagationHandle>(-1), &unknownCount) == AudioPropagation::ErrorInvalidHandle && unknownCount == 7, "path count of handle -1");
    AudioPropagationHandle path = 0;
    Require(sceAudioPropagationSourceGetAudioPath(source, 0, &path) == 0 && path != 0, "path lookup immediately after source creation");
    AudioPropagationHandle repeated = 0;
    Require(sceAudioPropagationSourceGetAudioPath(source, 0, &repeated) == 0 && repeated == path, "path handle is unstable");
    AudioPropagationHandle lastPath = 0;
    Require(sceAudioPropagationSourceGetAudioPath(source, count - 1, &lastPath) == 0 && lastPath != path, "last path slot");
    Require(sceAudioPropagationSourceGetAudioPath(source, count, &repeated) == AudioPropagation::ErrorInvalidArgument, "out of range path slot");
    Require(repeated == path, "rejected path lookup changed the output");
    Require(sceAudioPropagationSourceGetAudioPath(source, 0, nullptr) == AudioPropagation::ErrorNullPointer, "null path output");
    {
        std::array<AudioPropagationHandle, AudioPropagation::MaxPaths> expected{};
        for (std::uint32_t index = 0; index < count; ++index) {
            Require(sceAudioPropagationSourceGetAudioPath(source, index, &expected[index]) == 0, "query path handle");
        }
        std::uint64_t queried[AudioPropagation::MaxPaths + 2];
        Require(sceAudioPropagationSourceQueryAudioPaths(0, queried, sizeof(queried)) == AudioPropagation::ErrorInvalidHandle, "query on handle 0");
        Require(sceAudioPropagationSourceQueryAudioPaths(0, nullptr, 0) == AudioPropagation::ErrorInvalidHandle, "query handle checked before the null output");
        Require(sceAudioPropagationSourceQueryAudioPaths(source, nullptr, 0) == AudioPropagation::ErrorNullPointer, "query with a null output");
        for (const std::size_t size : {std::size_t{0}, 3 * sizeof(std::uint64_t) + 7, sizeof(queried)}) {
            std::fill(std::begin(queried), std::end(queried), 0x5a5a5a5a5a5a5a5aull);
            Require(sceAudioPropagationSourceQueryAudioPaths(source, queried, size) == count, "query did not report the path capacity");
            const std::size_t writable = std::min<std::size_t>(size / sizeof(std::uint64_t), count);
            for (std::size_t index = 0; index < writable; ++index) {
                Require(queried[index] == expected[index], "query wrote the wrong path handle");
            }
            for (std::size_t index = writable; index < std::size(queried); ++index) {
                Require(queried[index] == 0x5a5a5a5a5a5a5a5aull, "query wrote past the requested size");
            }
        }
        errno = 71;
        Require(sceAudioPropagationSourceQueryAudioPaths(source, reinterpret_cast<std::uint64_t*>(0x10), 0) == count && errno == 71, "a zero-size query touched an unwritable buffer");
        Require(sceAudioPropagationSourceQueryAudioPaths(source, reinterpret_cast<std::uint64_t*>(0x10), sizeof(queried)) == AudioPropagation::ErrorNullPointer && errno == 71, "a query with handles to write accepted an unwritable buffer");
    }
    errno = 71;
    Require(sceAudioPropagationSourceGetAudioPath(source, 0, reinterpret_cast<AudioPropagationHandle*>(0x10)) == AudioPropagation::ErrorNullPointer, "unwritable path output");
    Require(errno == 71, "errno preserved on unwritable path output");
    Require(sceAudioPropagationSourceGetAudioPath(0, 0, nullptr) == AudioPropagation::ErrorInvalidHandle, "path lookup handle precedence");
    Require(sceAudioPropagationPathGetNumPoints(path, &count) == 0 && count == 3, "initial path point capacity");
    errno = 71;
    Require(sceAudioPropagationPathGetNumPoints(path, reinterpret_cast<std::uint32_t*>(0x10)) == AudioPropagation::ErrorNullPointer, "unwritable path points output");
    Require(errno == 71, "errno preserved on unwritable path points output");
    std::uint32_t unknownPoints = 7;
    Require(sceAudioPropagationPathGetNumPoints(0, &unknownPoints) == AudioPropagation::ErrorInvalidHandle && unknownPoints == 7, "points of path handle 0");
    Require(sceAudioPropagationPathGetNumPoints(static_cast<AudioPropagationHandle>(-1), &unknownPoints) == AudioPropagation::ErrorInvalidHandle && unknownPoints == 7, "points of path handle -1");
    Require(sceAudioPropagationPathGetNumPoints(0, nullptr) == AudioPropagation::ErrorInvalidHandle, "points of path handle 0, null output");
    Require(sceAudioPropagationPathGetNumPoints(0, reinterpret_cast<std::uint32_t*>(0x10)) == AudioPropagation::ErrorInvalidHandle, "points of path handle 0, unmapped output");
    Require(sceAudioPropagationPathGetNumPoints(source, &count) == AudioPropagation::ErrorInvalidHandle, "source used as a path");
    Require(sceAudioPropagationPathGetNumPoints(path, nullptr) == AudioPropagation::ErrorNullPointer, "null point-count output");
    AudioPropagationHandle pathMaterial = 0;
    Require(sceAudioPropagationSystemRegisterMaterial(system, material, &pathMaterial) == 0, "path material creation");
    AudioPropagation::AudioPath configured{};
    configured.desc = {AudioPropagation::PathId, sizeof(configured)};
    configured.pointCount = 3;
    configured.flags = 0;
    for (auto& point : configured.points) {
        point.desc = {AudioPropagation::PathPointId, sizeof(point)};
        point.gain = 1.0f;
    }
    configured.points[0].material = pathMaterial;
    configured.points[0].opaque[0] = std::byte{0x7f};
    configured.opaque[0] = std::byte{0x55};
    configured.points[0].position[0] = 3.0f;
    configured.points[2].position[0] = 1.0f;
    Require(sceAudioPropagationSourceSetAudioPath(path, &configured, 0.0f) == 0, "path configuration");
    configured.pointCount = 0;
    Require(sceAudioPropagationPathGetNumPoints(path, &count) == 0 && count == 3, "path configuration aliases caller memory");
    configured.pointCount = 3;
    auto badPath = configured;
    badPath.desc.size--;
    Require(sceAudioPropagationSourceSetAudioPath(path, &badPath, 1.0f) == AudioPropagation::ErrorInvalidDescriptor, "wrong path size");
    badPath = configured;
    badPath.pointCount = AudioPropagation::MaxPathPoints + 1;
    Require(sceAudioPropagationSourceSetAudioPath(path, &badPath, 1.0f) == AudioPropagation::ErrorInvalidArgument, "too many path points");
    badPath = configured;
    badPath.points[0].material = rooms[0];
    Require(sceAudioPropagationSourceSetAudioPath(path, &badPath, 1.0f) == AudioPropagation::ErrorInvalidArgument, "room used as a path material");
    AudioPropagationHandle staleMaterial = 0;
    Require(sceAudioPropagationSystemRegisterMaterial(system, material, &staleMaterial) == 0, "temporary path material creation");
    Require(sceAudioPropagationSystemUnregisterMaterial(staleMaterial) == 0, "temporary path material cleanup");
    badPath.points[0].material = staleMaterial;
    Require(sceAudioPropagationSourceSetAudioPath(path, &badPath, 1.0f) == AudioPropagation::ErrorInvalidArgument, "unregistered path material");
    badPath = configured;
    badPath.points[0].position[0] = std::numeric_limits<float>::infinity();
    Require(sceAudioPropagationSourceSetAudioPath(path, &badPath, 1.0f) == AudioPropagation::ErrorInvalidArgument, "nonfinite point position");
    Require(sceAudioPropagationSourceSetAudioPath(path, &configured, std::numeric_limits<float>::quiet_NaN()) == AudioPropagation::ErrorInvalidArgument, "nonfinite path gain");
    Require(sceAudioPropagationSourceSetAudioPath(path, nullptr, 1.0f) == AudioPropagation::ErrorNullPointer, "null path data");
    errno = 71;
    Require(sceAudioPropagationSourceSetAudioPath(path, reinterpret_cast<const AudioPropagation::AudioPath*>(0x10), 1.0f) == AudioPropagation::ErrorNullPointer && errno == 71, "unreadable path data");
    Require(sceAudioPropagationPathGetNumPoints(path, &count) == 0 && count == 3, "rejected update changed path state");

    AudioPropagation::Ray rays[AudioPropagation::SystemRayCount]{};
    for (auto& ray : rays) ray.desc = {AudioPropagation::RayId, AudioPropagation::RaySize};
    count = AudioPropagation::SystemRayCount;
    Require(sceAudioPropagationSystemGetRays(system, rays, &count) == 0 && count == options.maxSources, "system requested rays");
    {
        float direction[3]{};
        std::memcpy(direction, rays[0].opaque + 0x10, sizeof(direction));
        const float length = std::sqrt(1.0f * 1.0f + 2.0f * 2.0f + 3.0f * 3.0f);
        Require(direction[0] == 1.0f / length && direction[1] == 2.0f / length && direction[2] == 3.0f / length, "system ray direction");
        float zeroRay[3]{};
        std::memcpy(zeroRay, rays[1].opaque + 0x10, sizeof(zeroRay));
        Require(zeroRay[0] == 0.0f && zeroRay[1] == 0.0f && zeroRay[2] == 0.0f, "empty system source ray");
    }
    count = AudioPropagation::SystemRayCount - 1;
    Require(sceAudioPropagationSystemGetRays(system, rays, &count) == AudioPropagation::ErrorInvalidArgument, "system ray capacity");
    rays[5].desc.size = 0;
    count = AudioPropagation::SystemRayCount;
    Require(sceAudioPropagationSystemGetRays(system, rays, &count) == AudioPropagation::ErrorInvalidDescriptor, "system ray descriptor");
    rays[5].desc.size = AudioPropagation::RaySize;
    count = AudioPropagation::SourceRayCount;
    Require(sceAudioPropagationSourceGetRays(source, rays, &count) == 0 && count == AudioPropagation::SourceRayCount, "source requested rays");
    {
        float origin[3]{};
        float direction[3]{};
        std::memcpy(origin, rays[0].opaque, sizeof(origin));
        std::memcpy(direction, rays[0].opaque + 0x10, sizeof(direction));
        Require(origin[0] == 1.0f && origin[1] == 2.0f && origin[2] == 3.0f, "source ray origin");
        Require(direction[0] == 1.0f && direction[1] == 0.0f && direction[2] == 0.0f, "source ray direction");
        std::memcpy(direction, rays[5].opaque + 0x10, sizeof(direction));
        Require(direction[0] == 0.0f && direction[1] == 0.0f && direction[2] == -1.0f, "source ray negative z direction");
    }
    Require(sceAudioPropagationSourceGetRays(source, rays, reinterpret_cast<std::uint32_t*>(0x10)) == AudioPropagation::ErrorNullPointer, "unwritable source ray count");
    Require(sceAudioPropagationSourceGetRays(source, rays, nullptr) == AudioPropagation::ErrorNullPointer, "rays without count");
    Require(sceAudioPropagationSourceGetRays(source, nullptr, &count) == AudioPropagation::ErrorNullPointer, "source rays null output");
    Require(sceAudioPropagationSourceGetRays(0x12345678u, rays, &count) == AudioPropagation::ErrorInvalidHandle, "source rays bad handle");
    Require(sceAudioPropagationSourceGetRays(system, rays, &count) == AudioPropagation::ErrorInvalidHandle, "system used as source rays");
    count = AudioPropagation::SourceRayCount - 1;
    Require(sceAudioPropagationSourceGetRays(source, rays, &count) == AudioPropagation::ErrorInvalidArgument, "source ray capacity");
    rays[0].desc.id = 0;
    count = AudioPropagation::SourceRayCount;
    Require(sceAudioPropagationSourceGetRays(source, rays, &count) == AudioPropagation::ErrorInvalidDescriptor, "source ray descriptor");
    rays[0].desc.id = AudioPropagation::RayId;
    Require(sceAudioPropagationSystemGetRays(system, rays, nullptr) == AudioPropagation::ErrorNullPointer, "system rays null count");
    Require(sceAudioPropagationSystemGetRays(system, nullptr, &count) == AudioPropagation::ErrorNullPointer, "system rays null output");
    Require(sceAudioPropagationSystemGetRays(0x12345678u, rays, &count) == AudioPropagation::ErrorInvalidHandle, "system rays bad handle");
    Require(sceAudioPropagationSystemSetRays(system, rays, 0) == AudioPropagation::ErrorInvalidArgument, "empty ray results");
    Require(sceAudioPropagationSystemSetRays(system, nullptr, 0) == AudioPropagation::ErrorNullPointer, "empty nullable ray results");
    Require(sceAudioPropagationSystemSetRays(system, rays, 1) == 0, "one ray result accepted");
    Require(sceAudioPropagationSystemSetRays(system, rays, 2) == 0, "multiple ray results accepted");
    Require(sceAudioPropagationSystemSetRays(system, nullptr, 1) == AudioPropagation::ErrorNullPointer, "ray results without data");
    Require(sceAudioPropagationSystemSetRays(0x12345678u, rays, 1) == AudioPropagation::ErrorInvalidHandle, "ray results bad system");
    rays[1].desc.id = 0;
    Require(sceAudioPropagationSystemSetRays(system, rays, 2) == AudioPropagation::ErrorInvalidDescriptor, "ray results bad descriptor");
    rays[1].desc.id = AudioPropagation::RayId;
    const float calcSourcePosition[4]{0.0f, 0.0f, 4.0f, 0.0f};
    const AudioPropagation::Attribute calcSourcePositionAttr{0, 0, calcSourcePosition, sizeof(calcSourcePosition), 0, 0};
    Require(sceAudioPropagationSourceSetAttributes(source, &calcSourcePositionAttr, 1) == 0, "calculating source position");
    AudioPropagationHandle rayMaterial = 0;
    Require(sceAudioPropagationSystemRegisterMaterial(system, reinterpret_cast<const AudioPropagationStructDescriptor*>(materialBytes), &rayMaterial) == 0, "ray material creation");
    const auto prepareOutputs = [](std::size_t countOutputs, std::uint32_t flags) {
        std::vector<AudioPropagation::AudioPath> outputs(countOutputs);
        for (auto& output : outputs) {
            output = {};
            output.desc = {AudioPropagation::PathId, sizeof(AudioPropagation::AudioPath)};
            for (auto& point : output.points) {
                point = {};
                point.desc = {AudioPropagation::PathPointId, sizeof(AudioPropagation::PathPoint)};
                point.material = 0x1122334455667788ull;
                point.gain = 0.25f;
                point.position[0] = 9.0f;
                point.position[1] = 9.0f;
                point.position[2] = 9.0f;
                std::fill(std::begin(point.opaque), std::end(point.opaque), std::byte{0xAA});
            }
            output.pointCount = 0;
            output.flags = flags;
            std::memset(output.opaque, 0xBB, sizeof(output.opaque));
        }
        return outputs;
    };
    const auto setRayPlane = [&](std::size_t index, float px, float py, float pz, float nx, float ny, float nz, AudioPropagationHandle material) {
        auto* record = reinterpret_cast<std::byte*>(&rays[index]);
        float* point = reinterpret_cast<float*>(record + 0x30);
        float* normal = reinterpret_cast<float*>(record + 0x40);
        point[0] = px;
        point[1] = py;
        point[2] = pz;
        normal[0] = nx;
        normal[1] = ny;
        normal[2] = nz;
        std::memcpy(record + 0x50, &material, sizeof(material));
    };
    const auto resetSourceRays = [&]() {
        std::uint32_t rayCount = AudioPropagation::SourceRayCount;
        Require(sceAudioPropagationSourceGetRays(source, rays, &rayCount) == 0 && rayCount == AudioPropagation::SourceRayCount, "source rays for path calculation");
        for (std::size_t index = 0; index < AudioPropagation::SourceRayCount; ++index) {
            std::memset(reinterpret_cast<std::byte*>(&rays[index]) + 0x30, 0, 0x28);
        }
    };
    const auto setSixPlanes = [&]() {
        setRayPlane(0, 5.0f, 0.0f, 4.0f, -1.0f, 0.0f, 0.0f, rayMaterial);
        setRayPlane(1, -5.0f, 0.0f, 4.0f, 1.0f, 0.0f, 0.0f, rayMaterial);
        setRayPlane(2, 0.0f, 5.0f, 4.0f, 0.0f, -1.0f, 0.0f, rayMaterial);
        setRayPlane(3, 0.0f, -5.0f, 4.0f, 0.0f, 1.0f, 0.0f, rayMaterial);
        setRayPlane(4, 0.0f, 0.0f, 9.0f, 0.0f, 0.0f, -1.0f, rayMaterial);
        setRayPlane(5, 0.0f, 0.0f, -1.0f, 0.0f, 0.0f, 1.0f, rayMaterial);
    };
    const auto nearFloat = [](float left, float right) { return std::fabs(left - right) <= 1e-5f; };

    resetSourceRays();
    {
        auto outputs = prepareOutputs(6, 0x40);
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 0, 1, nullptr, 0) == AudioPropagation::ErrorNullPointer, "path calculation null output");
        Require(sceAudioPropagationSourceCalculateAudioPaths(0, nullptr, 0, 0, nullptr, 0) == AudioPropagation::ErrorInvalidHandle, "path calculation handle precedence");
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 0, 1, outputs.data(), 6) == AudioPropagation::ErrorInvalidArgument, "path calculation zero rays");
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 5, 1, outputs.data(), 6) == AudioPropagation::ErrorInvalidArgument, "path calculation five rays");
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 7, 1, outputs.data(), 6) == AudioPropagation::ErrorInvalidArgument, "path calculation seven rays");
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 6, 0, outputs.data(), 6) == AudioPropagation::ErrorInvalidArgument, "path calculation zero reflection order");
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 6, 1, outputs.data(), 0) == AudioPropagation::ErrorInvalidArgument, "path calculation zero output capacity");
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 6, 3, outputs.data(), 6) == AudioPropagation::ErrorInvalidArgument, "path calculation reflection order above two");
        auto badOutputs = prepareOutputs(6, 0x40);
        badOutputs[0].desc.size--;
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 0, 1, badOutputs.data(), 6) == AudioPropagation::ErrorInvalidArgument, "ray count precedes output descriptors");
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 6, 3, badOutputs.data(), 6) == AudioPropagation::ErrorInvalidDescriptor, "output descriptor precedes reflection order");
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 6, 1, badOutputs.data(), 6) == AudioPropagation::ErrorInvalidDescriptor, "path calculation rejects an output descriptor");
        badOutputs = prepareOutputs(6, 0x40);
        badOutputs[1].pointCount = 1;
        badOutputs[1].points[0].desc.id = 0;
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 6, 1, badOutputs.data(), 6) == AudioPropagation::ErrorInvalidDescriptor, "path calculation rejects an output point descriptor");
        Require(badOutputs[1].pointCount == 1 && badOutputs[1].flags == 0x40 && badOutputs[0].flags == 0x40, "rejected path calculation wrote outputs");
        auto small = prepareOutputs(3, 0);
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 6, 1, small.data(), 3) == AudioPropagation::ErrorInvalidArgument, "path calculation below the first-order minimum");
        auto secondOrderSmall = prepareOutputs(35, 0);
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 6, 2, secondOrderSmall.data(), 35) == AudioPropagation::ErrorInvalidArgument, "path calculation below the second-order minimum");
        std::array<AudioPropagation::Ray, 6> otherRays{};
        for (auto& other : otherRays) other.desc = {AudioPropagation::RayId, AudioPropagation::RaySize};
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, otherRays.data(), 6, 1, outputs.data(), 6) == AudioPropagation::ErrorInvalidArgument, "path calculation requires the cached ray buffer");
        rays[0].desc.id = 0;
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 6, 3, outputs.data(), 6) == AudioPropagation::ErrorInvalidDescriptor, "ray descriptor precedes reflection order");
        rays[0].desc.id = AudioPropagation::RayId;
        const float infinity = std::numeric_limits<float>::infinity();
        std::memcpy(reinterpret_cast<std::byte*>(&rays[0]) + 0x40, &infinity, sizeof(infinity));
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 6, 1, outputs.data(), 6) == AudioPropagation::ErrorInvalidArgument, "path calculation rejects nonfinite ray normal");
        const float zero = 0.0f;
        std::memcpy(reinterpret_cast<std::byte*>(&rays[0]) + 0x40, &zero, sizeof(zero));
    }

    {
        resetSourceRays();
        setSixPlanes();
        auto outputs = prepareOutputs(6, 0x40);
        const auto slotBefore = QueryMeasuredPath(path);
        const auto lastBefore = QueryMeasuredPath(lastPath);
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 6, 1, outputs.data(), 6) == 0, "first-order path calculation succeeds");
        const float expected[6][3]{{5.0f, 0.0f, 2.0f}, {-5.0f, 0.0f, 2.0f}, {0.0f, 5.0f, 2.0f}, {0.0f, -5.0f, 2.0f}, {0.0f, 0.0f, 9.0f}, {0.0f, 0.0f, -1.0f}};
        for (std::size_t index = 0; index < outputs.size(); ++index) {
            const auto& output = outputs[index];
            Require(output.desc.id == AudioPropagation::PathId && output.desc.size == sizeof(AudioPropagation::AudioPath), "calculated path descriptor");
            Require(output.pointCount == 3 && output.flags == 0, "calculated path header");
            Require(std::all_of(std::begin(output.opaque), std::end(output.opaque), [](std::byte byte) { return byte == std::byte{0xBB}; }), "calculated path opaque");
            const auto& p0 = output.points[0];
            Require(p0.material == 0 && p0.gain == 0.25f && p0.position[0] == 0.0f && p0.position[1] == 0.0f && p0.position[2] == 4.0f, "calculated path source point");
            Require(p0.desc.id == AudioPropagation::PathPointId && p0.desc.size == sizeof(AudioPropagation::PathPoint), "calculated source point descriptor");
            const auto& p1 = output.points[1];
            Require(p1.material == rayMaterial && p1.gain == 1.0f, "calculated reflection point fields");
            Require(nearFloat(p1.position[0], expected[index][0]) && nearFloat(p1.position[1], expected[index][1]) && nearFloat(p1.position[2], expected[index][2]), "calculated reflection position");
            const auto& p2 = output.points[2];
            Require(p2.material == 0 && p2.gain == 1.0f && p2.position[0] == 0.0f && p2.position[1] == 0.0f && p2.position[2] == 0.0f, "calculated listener point");
            Require(p2.opaque[0] == std::byte{0} && p2.opaque[1] == std::byte{0} && p2.opaque[2] == std::byte{0} && p2.opaque[3] == std::byte{0} && p2.opaque[4] == std::byte{0xAA} && p2.opaque[5] == std::byte{0xAA} && p2.opaque[6] == std::byte{0xAA} && p2.opaque[7] == std::byte{0xAA}, "calculated listener point opaque");
            const auto& p3 = output.points[3];
            Require(p3.material == 0x1122334455667788ull && p3.gain == 0.25f && p3.position[0] == 9.0f && p3.position[1] == 9.0f && p3.position[2] == 9.0f, "first-order calculation wrote a fourth point");
        }
        const auto slotAfter = QueryMeasuredPath(path);
        const auto lastAfter = QueryMeasuredPath(lastPath);
        Require(slotAfter.info.pointCount == slotBefore.info.pointCount && slotAfter.info.flags == slotBefore.info.flags && slotAfter.info.gain == slotBefore.info.gain, "path calculation changed the configured source path");
        Require(lastAfter.info.pointCount == lastBefore.info.pointCount && lastAfter.info.flags == lastBefore.info.flags && lastAfter.info.gain == lastBefore.info.gain, "path calculation changed the empty source path");
    }

    {
        resetSourceRays();
        setSixPlanes();
        auto outputs = prepareOutputs(7, 0x40);
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 6, 1, outputs.data(), 7) == 0, "path calculation with an extra output");
        Require(outputs[6].pointCount == 0 && outputs[6].flags == AudioPropagation::PathInvalid, "extra output header");
        Require(outputs[6].points[0].material == 0 && outputs[6].points[0].gain == 0.25f && outputs[6].points[0].position[0] == 0.0f && outputs[6].points[0].position[1] == 0.0f && outputs[6].points[0].position[2] == 4.0f, "extra output source point");
        Require(outputs[6].points[1].material == 0x1122334455667788ull && outputs[6].points[1].gain == 0.25f && outputs[6].points[1].position[0] == 9.0f, "extra output reflection point");
    }

    {
        resetSourceRays();
        setSixPlanes();
        auto outputs = prepareOutputs(6, 0x40);
        setRayPlane(0, 5.0f, 0.0f, 4.0f, 0.0f, 0.0f, 0.0f, rayMaterial);
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 6, 1, outputs.data(), 6) == 0, "path calculation with a zero normal");
        Require(outputs[0].pointCount == 0 && outputs[0].flags == AudioPropagation::PathInvalid, "zero-normal path header");
        Require(outputs[0].points[0].material == 0 && outputs[0].points[0].gain == 0.25f && outputs[0].points[0].position[2] == 4.0f, "zero-normal path source point");
        Require(outputs[0].points[1].material == rayMaterial && outputs[0].points[1].gain == 1.0f && outputs[0].points[1].position[0] == 9.0f, "zero-normal path reflection point");
        Require(outputs[0].points[2].material == 0 && outputs[0].points[2].gain == 1.0f && outputs[0].points[2].position[0] == 0.0f && outputs[0].points[2].opaque[0] == std::byte{0}, "zero-normal path listener point");
        Require(outputs[1].pointCount == 3 && outputs[1].flags == 0, "other rays remain valid");
    }

    {
        resetSourceRays();
        setRayPlane(0, 5.0f, 0.0f, 4.0f, 2.0f, 0.0f, 0.0f, rayMaterial);
        auto outputs = prepareOutputs(6, 0);
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 6, 1, outputs.data(), 6) == 0, "non-unit normal path calculation");
        Require(outputs[0].pointCount == 3 && nearFloat(outputs[0].points[1].position[0], 5.0f) && nearFloat(outputs[0].points[1].position[1], 0.0f) && nearFloat(outputs[0].points[1].position[2], 0.5f), "non-unit normal reflection position");
        for (std::size_t index = 1; index < 6; ++index) Require(outputs[index].pointCount == 0 && outputs[index].flags == AudioPropagation::PathInvalid, "zero-normal rays are invalid");
    }

    {
        const float movedSource[4]{1.0f, 2.0f, 3.0f, 0.0f};
        const AudioPropagation::Attribute movedSourceAttr{0, 0, movedSource, sizeof(movedSource), 0, 0};
        Require(sceAudioPropagationSourceSetAttributes(source, &movedSourceAttr, 1) == 0, "moved source position");
        resetSourceRays();
        setRayPlane(0, 0.0f, 0.0f, 5.0f, 0.0f, 0.0f, -1.0f, rayMaterial);
        auto outputs = prepareOutputs(6, 0);
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 6, 1, outputs.data(), 6) == 0, "moved source path calculation");
        Require(outputs[0].pointCount == 3 && outputs[0].points[0].position[0] == 1.0f && outputs[0].points[0].position[1] == 2.0f && outputs[0].points[0].position[2] == 3.0f, "moved source point");
        Require(nearFloat(outputs[0].points[1].position[0], 5.0f / 7.0f) && nearFloat(outputs[0].points[1].position[1], 10.0f / 7.0f) && nearFloat(outputs[0].points[1].position[2], 5.0f), "moved source reflection position");
        Require(sceAudioPropagationSourceSetAttributes(source, &calcSourcePositionAttr, 1) == 0, "restored source position");
    }

    {
        resetSourceRays();
        setSixPlanes();
        auto outputs = prepareOutputs(36, 0x40);
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 6, 2, outputs.data(), 36) == 0, "second-order path calculation succeeds");
        for (std::size_t index = 0; index < 6; ++index) Require(outputs[index].pointCount == 3 && outputs[index].flags == 0, "second-order first-order outputs");
        const auto& pair = outputs[6];
        Require(pair.pointCount == 4 && pair.flags == 0 && pair.points[0].gain == 0.25f && pair.points[0].position[2] == 4.0f, "second-order pair header");
        Require(pair.points[1].material == rayMaterial && pair.points[2].material == rayMaterial && pair.points[1].gain == 1.0f && pair.points[2].gain == 1.0f, "second-order reflection materials");
        Require(nearFloat(pair.points[1].position[0], 5.0f) && nearFloat(pair.points[1].position[1], 0.0f) && nearFloat(pair.points[1].position[2], 3.0f), "second-order first reflection");
        Require(nearFloat(pair.points[2].position[0], -5.0f) && nearFloat(pair.points[2].position[1], 0.0f) && nearFloat(pair.points[2].position[2], 1.0f), "second-order second reflection");
        Require(pair.points[3].material == 0 && pair.points[3].gain == 1.0f && pair.points[3].position[0] == 0.0f && pair.points[3].position[1] == 0.0f && pair.points[3].position[2] == 0.0f && pair.points[3].opaque[0] == std::byte{0}, "second-order listener point");
        Require(outputs[9].pointCount == 0 && outputs[9].flags == AudioPropagation::PathInvalid, "second-order invalid pair");
        Require(outputs[30].pointCount == 4 && outputs[30].flags == 0 && nearFloat(outputs[30].points[1].position[2], 9.0f) && nearFloat(outputs[30].points[2].position[2], -1.0f), "second-order reversed plane pair");
        Require(outputs[31].pointCount == 0 && outputs[31].flags == AudioPropagation::PathInvalid && outputs[34].pointCount == 0 && outputs[34].flags == AudioPropagation::PathInvalid, "second-order invalid reversed pairs");
        Require(outputs[35].pointCount == 4 && outputs[35].flags == 0 && nearFloat(outputs[35].points[1].position[2], -1.0f) && nearFloat(outputs[35].points[2].position[2], 9.0f), "second-order last pair");
    }

    {
        resetSourceRays();
        setRayPlane(0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, rayMaterial);
        auto outputs = prepareOutputs(6, 0);
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 6, 1, outputs.data(), 6) == 0, "zero parameter reflection");
        Require(outputs[0].pointCount == 3 && outputs[0].flags == 0 && nearFloat(outputs[0].points[1].position[0], 0.0f) &&
                nearFloat(outputs[0].points[1].position[1], 0.0f) && nearFloat(outputs[0].points[1].position[2], 0.0f), "zero parameter reflection point");
        resetSourceRays();
        setRayPlane(0, 0.0f, 0.0f, 4.0f, 0.0f, 0.0f, 1.0f, rayMaterial);
        outputs = prepareOutputs(6, 0);
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 6, 1, outputs.data(), 6) == 0, "unit parameter reflection");
        Require(outputs[0].pointCount == 3 && outputs[0].flags == 0 && nearFloat(outputs[0].points[1].position[0], 0.0f) &&
                nearFloat(outputs[0].points[1].position[1], 0.0f) && nearFloat(outputs[0].points[1].position[2], 4.0f), "unit parameter reflection point");
        const AudioPropagationHandle bogusMaterial = 0xdeadbeefcafebabeull;
        resetSourceRays();
        setRayPlane(0, 5.0f, 0.0f, 4.0f, -1.0f, 0.0f, 0.0f, bogusMaterial);
        outputs = prepareOutputs(6, 0);
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 6, 1, outputs.data(), 6) == 0 && outputs[0].pointCount == 3 &&
                outputs[0].points[1].material == bogusMaterial, "ray material is copied without validation");
        resetSourceRays();
        setRayPlane(0, 5.0f, 0.0f, 4.0f, -1.0f, 0.0f, 0.0f, rayMaterial);
        outputs = prepareOutputs(6, 0);
        outputs[0].pointCount = 4;
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 6, 1, outputs.data(), 6) == 0, "prefilled valid point descriptors accepted");
        Require(outputs[0].pointCount == 3 && outputs[0].flags == 0 && outputs[0].points[3].material == 0x1122334455667788ull &&
                outputs[0].points[3].gain == 0.25f && outputs[0].points[3].position[0] == 9.0f, "prefilled output point count is replaced");
    }

    {
        const auto setSourceRoom = [&](AudioPropagationHandle room) {
            const AudioPropagation::Attribute sourceRoom{7, 0, &room, sizeof(room), 0, 0};
            Require(sceAudioPropagationSourceSetAttributes(source, &sourceRoom, 1) == 0, "set source room for path calculation");
        };
        const auto setListenerRoom = [&](AudioPropagationHandle room) {
            const AudioPropagation::Attribute listenerRoom{0x20000, 0, &room, sizeof(room), 0, 0};
            Require(sceAudioPropagationSystemSetAttributes(system, &listenerRoom, 1) == 0, "set listener room for path calculation");
        };
        resetSourceRays();
        setSixPlanes();
        const AudioPropagationHandle none = 0;
        const AudioPropagationHandle roomA = rooms[0];
        const AudioPropagationHandle roomB = rooms[1];
        struct RoomCase { AudioPropagationHandle sourceRoom; AudioPropagationHandle listenerRoom; std::uint32_t flags; };
        const RoomCase cases[]{{none, none, 0}, {none, roomA, AudioPropagation::PathInvalid}, {roomA, none, AudioPropagation::PathInvalid}, {roomA, roomA, 0}, {roomA, roomB, AudioPropagation::PathInvalid}};
        for (const auto& roomCase : cases) {
            setSourceRoom(roomCase.sourceRoom);
            setListenerRoom(roomCase.listenerRoom);
            auto outputs = prepareOutputs(6, 0x40);
            Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 6, 1, outputs.data(), 6) == 0, "room path calculation succeeds");
            for (const auto& output : outputs) {
                Require(output.pointCount == 3 && output.flags == roomCase.flags, "room path flags");
                Require(nearFloat(output.points[1].position[0], 5.0f) || nearFloat(output.points[1].position[0], -5.0f) || nearFloat(output.points[1].position[1], 5.0f) || nearFloat(output.points[1].position[1], -5.0f) || nearFloat(output.points[1].position[2], 9.0f) || nearFloat(output.points[1].position[2], -1.0f), "room path geometry");
            }
        }
        setSourceRoom(none);
        setListenerRoom(none);
        AudioPropagationHandle sameRoom = 0;
        Require(sceAudioPropagationRoomCreate(system, &sameRoom) == 0, "same room create");
        setSourceRoom(sameRoom);
        setListenerRoom(sameRoom);
        auto outputs = prepareOutputs(6, 0);
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 6, 1, outputs.data(), 6) == 0 && outputs[0].flags == 0, "same assigned room flags");
        Require(sceAudioPropagationRoomDestroy(system, sameRoom) == 0, "same room destroy");
        outputs = prepareOutputs(6, 0);
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 6, 1, outputs.data(), 6) == 0 && outputs[0].flags == 0, "destroyed same room reference stays equal");

        AudioPropagationHandle firstRoom = 0, secondRoom = 0;
        Require(sceAudioPropagationRoomCreate(system, &firstRoom) == 0 && sceAudioPropagationRoomCreate(system, &secondRoom) == 0, "distinct room pair create");
        setSourceRoom(firstRoom);
        setListenerRoom(secondRoom);
        outputs = prepareOutputs(6, 0);
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 6, 1, outputs.data(), 6) == 0 && outputs[0].flags == AudioPropagation::PathInvalid, "distinct room flags");
        Require(sceAudioPropagationRoomDestroy(system, firstRoom) == 0, "first distinct room destroy");
        outputs = prepareOutputs(6, 0);
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 6, 1, outputs.data(), 6) == 0 && outputs[0].flags == AudioPropagation::PathInvalid, "destroyed source room reference remains distinct");
        Require(sceAudioPropagationRoomDestroy(system, secondRoom) == 0, "second distinct room destroy");
        outputs = prepareOutputs(6, 0);
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 6, 1, outputs.data(), 6) == 0 && outputs[0].flags == AudioPropagation::PathInvalid, "destroyed distinct room references remain distinct");
        setSourceRoom(none);
        setListenerRoom(none);
        outputs = prepareOutputs(6, 0);
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 6, 1, outputs.data(), 6) == 0 && outputs[0].flags == 0, "explicit room clearing restores matching references");

        AudioPropagationHandle sourceOnlyRoom = 0;
        Require(sceAudioPropagationRoomCreate(system, &sourceOnlyRoom) == 0, "source-only room create");
        setSourceRoom(sourceOnlyRoom);
        outputs = prepareOutputs(6, 0);
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 6, 1, outputs.data(), 6) == 0 && outputs[0].flags == AudioPropagation::PathInvalid, "source-only room flags");
        Require(sceAudioPropagationRoomDestroy(system, sourceOnlyRoom) == 0, "source-only room destroy");
        outputs = prepareOutputs(6, 0);
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 6, 1, outputs.data(), 6) == 0 && outputs[0].flags == AudioPropagation::PathInvalid, "destroyed source-only room reference remains");
        setSourceRoom(none);
        outputs = prepareOutputs(6, 0);
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 6, 1, outputs.data(), 6) == 0 && outputs[0].flags == 0, "clearing source-only room restores flags");

        AudioPropagationHandle listenerOnlyRoom = 0;
        Require(sceAudioPropagationRoomCreate(system, &listenerOnlyRoom) == 0, "listener-only room create");
        setListenerRoom(listenerOnlyRoom);
        outputs = prepareOutputs(6, 0);
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 6, 1, outputs.data(), 6) == 0 && outputs[0].flags == AudioPropagation::PathInvalid, "listener-only room flags");
        Require(sceAudioPropagationRoomDestroy(system, listenerOnlyRoom) == 0, "listener-only room destroy");
        outputs = prepareOutputs(6, 0);
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 6, 1, outputs.data(), 6) == 0 && outputs[0].flags == AudioPropagation::PathInvalid, "destroyed listener-only room reference remains");
        setListenerRoom(none);
        outputs = prepareOutputs(6, 0);
        Require(sceAudioPropagationSourceCalculateAudioPaths(source, rays, 6, 1, outputs.data(), 6) == 0 && outputs[0].flags == 0, "clearing listener-only room restores flags");

        AudioPropagationHandle relativeRoom = 0;
        Require(sceAudioPropagationRoomCreate(system, &relativeRoom) == 0, "relative room create");
        setSourceRoom(relativeRoom);
        const std::uint32_t relativeOn[2]{1, 0};
        const std::uint32_t relativeOff[2]{0, 0};
        const AudioPropagation::Attribute relativeOnAttr{9, 0, relativeOn, sizeof(relativeOn), 0, 0};
        const AudioPropagation::Attribute relativeOffAttr{9, 0, relativeOff, sizeof(relativeOff), 0, 0};
        Require(sceAudioPropagationSourceSetAttributes(source, &relativeOnAttr, 1) == 0, "enable relative rays for destroyed room");
        std::uint32_t rayCount = AudioPropagation::SourceRayCount;
        Require(sceAudioPropagationSourceGetRays(source, rays, &rayCount) == 0, "relative rays with distinct room");
        float origin[3]{};
        std::memcpy(origin, rays[0].opaque, sizeof(origin));
        Require(origin[0] == 0.0f && origin[1] == 0.0f && origin[2] == 0.0f, "relative rays with distinct room origin");
        Require(sceAudioPropagationRoomDestroy(system, relativeRoom) == 0, "relative room destroy");
        rayCount = AudioPropagation::SourceRayCount;
        Require(sceAudioPropagationSourceGetRays(source, rays, &rayCount) == 0, "relative rays with destroyed room");
        std::memcpy(origin, rays[0].opaque, sizeof(origin));
        Require(origin[0] == 0.0f && origin[1] == 0.0f && origin[2] == 0.0f, "relative rays with destroyed room origin");
        setSourceRoom(none);
        rayCount = AudioPropagation::SourceRayCount;
        Require(sceAudioPropagationSourceGetRays(source, rays, &rayCount) == 0, "relative rays after clearing room");
        std::memcpy(origin, rays[0].opaque, sizeof(origin));
        Require(origin[0] == 0.0f && origin[1] == 0.0f && origin[2] == 4.0f, "relative rays after clearing room origin");
        Require(sceAudioPropagationSourceSetAttributes(source, &relativeOffAttr, 1) == 0, "disable relative rays after room test");
    }
    Require(sceAudioPropagationSystemUnregisterMaterial(rayMaterial) == 0, "ray material cleanup");

    std::array<AudioPropagation::PathEntry, 2> entries{};
    entries[0] = {{AudioPropagation::PathEntryId, AudioPropagation::PathEntrySize}, path, &configured, 0.0f, 0};
    entries[1] = {{AudioPropagation::PathEntryId, AudioPropagation::PathEntrySize}, lastPath, &configured, 0.0f, 0};
    Require(sceAudioPropagationSourceSetAudioPaths(source, nullptr, 0) == AudioPropagation::ErrorNullPointer, "empty audio paths without entries");
    Require(sceAudioPropagationSourceSetAudioPaths(source, entries.data(), 2) == 0, "audio paths failed");
    Require(sceAudioPropagationPathGetNumPoints(path, &count) == 0 && count == 3, "audio paths did not set the first path");
    Require(sceAudioPropagationPathGetNumPoints(lastPath, &count) == 0 && count == 3, "audio paths did not set the second path");
    entries[1].desc.size--;
    Require(sceAudioPropagationSourceSetAudioPaths(source, entries.data(), 2) == AudioPropagation::ErrorInvalidDescriptor, "audio path entry of the wrong size");
    Require(sceAudioPropagationPathGetNumPoints(path, &count) == 0 && count == 3, "rejected audio paths set an earlier entry");
    entries[1].desc.size++;
    entries[1].path = path;
    Require(sceAudioPropagationSourceSetAudioPaths(source, entries.data(), 2) == 0, "duplicate audio path entries");
    AudioPropagationHandle pathOwner = 0;
    AudioPropagationHandle ownedPath = 0;
    Require(sceAudioPropagationSourceCreate(system, &pathOwner) == 0 && sceAudioPropagationSourceGetAudioPath(pathOwner, 0, &ownedPath) == 0, "path owner source create failed");
    entries[1].path = ownedPath;
    Require(sceAudioPropagationSourceSetAudioPaths(source, entries.data(), 2) == 0, "audio path entry for a path of another source");
    Require(sceAudioPropagationPathGetNumPoints(ownedPath, &count) == 0 && count == 3, "audio paths did not set another source's path");
    Require(sceAudioPropagationSourceDestroy(system, pathOwner) == 0, "path owner source destroy failed");
    entries[1].path = lastPath;
    badPath = configured;
    badPath.points[0].material = rooms[0];
    entries[1].data = &badPath;
    Require(sceAudioPropagationSourceSetAudioPaths(source, entries.data(), 2) == AudioPropagation::ErrorInvalidArgument, "audio path entry naming a room instead of a material");
    badPath = configured;
    badPath.pointCount = AudioPropagation::MaxPathPoints + 1;
    entries[1].data = &badPath;
    Require(sceAudioPropagationSourceSetAudioPaths(source, entries.data(), 2) == AudioPropagation::ErrorInvalidArgument, "audio path entry with too many points");
    entries[1].data = &configured;
    entries[1].gain = -1.0f;
    Require(sceAudioPropagationSourceSetAudioPaths(source, entries.data(), 2) == AudioPropagation::ErrorInvalidArgument, "audio path entry with a negative gain");
    entries[1].gain = 0.0f;
    Require(sceAudioPropagationSourceSetAudioPaths(source, nullptr, 1) == AudioPropagation::ErrorNullPointer, "audio paths without entries");
    Require(sceAudioPropagationPathGetNumPoints(path, &count) == 0 && count == 3, "rejected audio paths changed path state");
    Require(sceAudioPropagationSourceSetAudioPaths(source, entries.data(), 2) == 0 && sceAudioPropagationPathGetNumPoints(path, &count) == 0 && count == 3, "audio paths did not replace a path");

    std::vector<std::uint64_t> otherArenaStorage(arenaStorage.size());
    auto* otherArena = reinterpret_cast<std::uint8_t*>(otherArenaStorage.data());
    auto otherMemory = Memory();
    Require(sceAudioPropagationSystemQueryMemory(&options, &otherMemory) == 0, "second query memory failed");
    otherMemory.p_cpu_mem = otherArena;
    AudioPropagationHandle otherSystem = 0;
    Require(sceAudioPropagationSystemCreate(&options, &otherMemory, &otherSystem) == 0, "second system create failed");
    AudioPropagationHandle enumeratedSystems[2]{};
    Require(sceAudioPropagationSystemEnumHandles(enumeratedSystems, 2) == 2 && enumeratedSystems[0] == otherSystem && enumeratedSystems[1] == system, "system enumeration is not newest first");
    Require(sceAudioPropagationSystemQueryInfo(otherSystem, &systemInfo, sizeof(systemInfo)) == 0 && systemInfo.index == 1, "second system slot index");
    AudioPropagationHandle otherSource = 0;
    Require(sceAudioPropagationSourceCreate(otherSystem, &otherSource) == 0, "second system source create failed");
    AudioPropagationHandle foreignMaterial = 0;
    Require(sceAudioPropagationSystemRegisterMaterial(otherSystem, material, &foreignMaterial) == 0, "foreign material create failed");
    badPath = configured;
    badPath.points[0].material = foreignMaterial;
    Require(sceAudioPropagationSourceSetAudioPath(path, &badPath, 1.0f) == AudioPropagation::ErrorInvalidArgument, "material from another system");
    Require(sceAudioPropagationSystemUnregisterMaterial(foreignMaterial) == 0, "foreign material cleanup");
    Require(sceAudioPropagationPathGetNumPoints(path, &count) == 0 && count == 3, "cross-system rejection changed path state");
    AudioPropagationHandle secondSource = 0;
    Require(sceAudioPropagationSourceCreate(system, &secondSource) == 0, "second source create failed");

    constexpr std::size_t frameValues = 256 * 16;
    float outputs[2][frameValues + 16];
    float expected[2][frameValues + 16];
    const auto fill = [&] {
        for (std::size_t channel = 0; channel < 2; ++channel) {
            for (std::size_t sample = 0; sample < frameValues + 16; ++sample) {
                outputs[channel][sample] = static_cast<float>(sample + 1) / (channel == 0 ? 128.0f : -128.0f);
            }
        }
        std::memcpy(expected, outputs, sizeof(outputs));
    };
    const auto untouched = [&] { return std::memcmp(outputs, expected, sizeof(outputs)) == 0; };
    AudioPropagation::RenderInfo infos[2]{};
    const auto reset = [&] {
        infos[0] = {{AudioPropagation::RenderInfoId, AudioPropagation::RenderInfoSize}, source, outputs[0], sizeof(outputs[0]), AudioPropagation::RenderFormat, 0};
        infos[1] = {{AudioPropagation::RenderInfoId, AudioPropagation::RenderInfoSize}, secondSource, outputs[1], sizeof(outputs[1]), AudioPropagation::RenderFormat, 0};
        fill();
    };
    reset();
    Require(sceAudioPropagationSourceRender(system, infos, 1) == 0, "render failed");
    Require(untouched(), "empty source erased an existing mix");
    infos[0].channelCount = 99;
    Require(sceAudioPropagationSourceRender(system, infos, 1) == 0 && infos[0].channelCount == 0, "fixed render format clears the channel count");
    Require(untouched(), "render wrote past the output size");
    reset();
    infos[0].outputSize = sizeof(float) * (frameValues - 1);
    Require(sceAudioPropagationSourceRender(system, infos, 2) == AudioPropagation::ErrorInsufficientMemory, "short frame output accepted");
    Require(untouched(), "short output modified a render buffer");
    reset();
    infos[0].outputSize = sizeof(float) * frameValues;
    Require(sceAudioPropagationSourceRender(system, infos, 2) == 0, "render of two sources failed");
    Require(untouched(), "empty sources modified separate destination mixes or their tails");
    reset();
    infos[1].output = outputs[0];
    Require(sceAudioPropagationSourceRender(system, infos, 2) == 0, "render into a shared mix failed");
    Require(untouched(), "empty sources modified a shared destination mix");
    reset();
    infos[0].outputSize = sizeof(float) * frameValues;
    infos[1].output = outputs[0] + 16;
    infos[1].outputSize = sizeof(float) * frameValues;
    Require(sceAudioPropagationSourceRender(system, infos, 2) == 0, "render into overlapping mixes failed");
    Require(untouched(), "empty sources modified overlapping destination mixes");
    reset();
    std::memset(outputs, 0, sizeof(outputs));
    std::memcpy(expected, outputs, sizeof(outputs));
    Require(sceAudioPropagationSourceRender(system, infos, 2) == 0, "render into silence failed");
    Require(untouched(), "empty sources modified a silent destination mix");

    reset();
    Require(sceAudioPropagationSourceRender(system, infos, 0) == AudioPropagation::ErrorInvalidArgument, "render without infos");
    Require(sceAudioPropagationSourceRender(system, infos, 3) == AudioPropagation::ErrorInvalidArgument, "render exceeds source capacity");
    Require(sceAudioPropagationSourceRender(system, nullptr, 1) == AudioPropagation::ErrorNullPointer, "render with null infos");
    Require(sceAudioPropagationSourceRender(system, reinterpret_cast<AudioPropagation::RenderInfo*>(0x10), 1) == AudioPropagation::ErrorNullPointer, "render with unreadable infos");
    Require(sceAudioPropagationSourceRender(system + 16, infos, 1) == AudioPropagation::ErrorInvalidHandle, "render on an unknown system");
    infos[1].desc.id = AudioPropagation::RayId;
    Require(sceAudioPropagationSourceRender(system, infos, 2) == AudioPropagation::ErrorInvalidDescriptor, "render info with a wrong descriptor id");
    Require(untouched(), "rejected render wrote an output");
    reset();
    infos[0].desc.size = 0x28;
    Require(sceAudioPropagationSourceRender(system, infos, 1) == AudioPropagation::ErrorInvalidDescriptor, "render info with a wrong descriptor size");
    reset();
    infos[0].source = rooms[0];
    Require(sceAudioPropagationSourceRender(system, infos, 1) == AudioPropagation::ErrorInvalidHandle, "render of a room");
    reset();
    infos[0].source = otherSource;
    Require(sceAudioPropagationSourceRender(system, infos, 1) == AudioPropagation::ErrorInvalidHandle, "render of another system's source");
    reset();
    infos[0].output = nullptr;
    Require(sceAudioPropagationSourceRender(system, infos, 1) == AudioPropagation::ErrorNullPointer, "render without output");
    reset();
    infos[0].outputSize = 0;
    Require(sceAudioPropagationSourceRender(system, infos, 1) == AudioPropagation::ErrorInsufficientMemory, "render with an empty output");
    for (const std::uint32_t format : {0u, 1u, 2u, 4u, 5u}) {
        reset();
        infos[0].format = format;
        const std::size_t channels = format == 0 ? 4 : format == 1 ? 9 : format == 2 ? 16 : 8;
        infos[0].outputSize = sizeof(float) * options.frameSamples * channels;
        Require(sceAudioPropagationSourceRender(system, infos, 1) == 0, "render in a known format failed");
        Require(untouched(), "empty source modified a mix in a known format");
        infos[0].outputSize -= sizeof(float) * channels;
        Require(sceAudioPropagationSourceRender(system, infos, 1) == AudioPropagation::ErrorInsufficientMemory, "known format accepted an undersized frame");
        Require(untouched(), "undersized known-format output modified a mix");
        reset();
        infos[0].format = format;
        infos[0].outputSize = sizeof(float) * (options.frameSamples * channels) + 4;
        Require(sceAudioPropagationSourceRender(system, infos, 1) == 0 && untouched(), "measured extra render bytes rejected");
    }
    reset();
    infos[0].format = 1;
    infos[0].outputSize = sizeof(float) * (options.frameSamples * 9 + 1);
    Require(sceAudioPropagationSourceRender(system, infos, 1) == 0 && untouched(), "render of a partial nine-channel frame");
    reset();
    infos[0].format = 3;
    infos[0].channelCount = 99;
    Require(sceAudioPropagationSourceRender(system, infos, 1) == AudioPropagation::ErrorInvalidArgument && infos[0].channelCount == 0 && untouched(), "render format three");
    reset();
    infos[0].format = 6;
    infos[0].outputSize = sizeof(float) * (options.frameSamples * 25);
    Require(sceAudioPropagationSourceRender(system, infos, 1) == AudioPropagation::ErrorInvalidArgument && untouched(), "render format six without flag");
    reset();
    infos[0].format = 10;
    Require(sceAudioPropagationSourceRender(system, infos, 1) == AudioPropagation::ErrorInvalidFormat && untouched(), "render unknown format");

    reset();
    configured.flags = 0;
    Require(sceAudioPropagationSourceSetAudioPath(path, &configured, 1.0f) == 0, "active path configuration");
    RequireThrows<std::runtime_error>([&] { sceAudioPropagationSourceRender(system, infos, 2); }, "active path silently rendered");
    Require(untouched(), "unsupported active-path render modified output");
    configured.flags = AudioPropagation::PathInvalid;
    Require(sceAudioPropagationSourceSetAudioPath(path, &configured, 1.0f) == 0, "invalidating path");

    Require(sceAudioPropagationSourceDestroy(system, secondSource) == 0, "second source destroy failed");
    reset();
    Require(sceAudioPropagationSourceRender(system, infos, 2) == AudioPropagation::ErrorInvalidHandle, "render of a destroyed source");
    Require(sceAudioPropagationSystemDestroy(otherSystem) == 0, "second system destroy failed");
    Require(sceAudioPropagationSystemEnumHandles(enumeratedSystems, 2) == 1 && enumeratedSystems[0] == system, "destroyed system remained enumerated");

    Require(sceAudioPropagationRoomDestroy(system, source) == AudioPropagation::ErrorInvalidHandle, "room destroy of a source");
    Require(sceAudioPropagationSourceDestroy(system + 16, source) == AudioPropagation::ErrorInvalidHandle, "source destroy with another system");
    Require(sceAudioPropagationPortalDestroy(system, portal) == 0, "portal destroy failed");
    Require(sceAudioPropagationSourceDestroy(system, source) == 0, "source destroy failed");
    Require(sceAudioPropagationPathGetNumPoints(path, &count) == AudioPropagation::ErrorInvalidHandle, "path survived source destruction");
    Require(sceAudioPropagationSourceSetAudioPath(lastPath, &configured, 1.0f) == AudioPropagation::ErrorInvalidHandle, "path update after source destruction");
    Require(sceAudioPropagationRoomDestroy(system, rooms[0]) == 0, "room destroy failed");

    AudioPropagationHandle lateSource = 0;
    AudioPropagationHandle lateMaterial = 0;
    Require(sceAudioPropagationSourceCreate(system, &lateSource) == 0, "late source create failed");
    AudioPropagationHandle latePath = 0;
    Require(sceAudioPropagationSourceGetAudioPath(lateSource, 0, &latePath) == 0 && latePath != path, "path handle reuse");
    Require(sceAudioPropagationSystemRegisterMaterial(system, material, &lateMaterial) == 0, "late material register failed");
    const AudioPropagation::Attribute oldListenerAttrs{0x20000, 0, &rooms[1], sizeof(rooms[1]), 0, 0};
    Require(sceAudioPropagationSystemSetAttributes(system, &oldListenerAttrs, 1) == 0, "set listener before system destruction");
    Require(sceAudioPropagationSystemDestroy(system) == 0, "system destroy failed");
    Require(sceAudioPropagationPathGetNumPoints(latePath, &count) == AudioPropagation::ErrorInvalidHandle, "path survived system destruction");
    Require(sceAudioPropagationSourceSetAttributes(lateSource, &attribute, 1) == AudioPropagation::ErrorInvalidHandle, "source used after its system");
    Require(sceAudioPropagationRoomDestroy(system, lateSource) == AudioPropagation::ErrorInvalidHandle, "orphan destroyed as the wrong kind");
    Require(sceAudioPropagationSourceDestroy(system + 16, lateSource) == AudioPropagation::ErrorInvalidHandle, "orphan destroyed with another system");
    Require(sceAudioPropagationRoomDestroy(system, rooms[1]) == 0, "orphaned room destroy is not a no-op");
    Require(sceAudioPropagationSourceDestroy(system, lateSource) == 0, "orphaned source destroy is not a no-op");
    Require(sceAudioPropagationSystemUnregisterMaterial(lateMaterial) == 0, "orphaned material unregister is not a no-op");
    Require(sceAudioPropagationSourceDestroy(system, lateSource) == AudioPropagation::ErrorInvalidHandle, "orphan destroyed twice");
    Require(sceAudioPropagationSystemDestroy(system) == AudioPropagation::ErrorInvalidHandle, "destroy twice");
    {
        auto forgedMemory = Memory();
        Require(sceAudioPropagationSystemQueryMemory(&options, &forgedMemory) == 0, "forged system memory query failed");
        std::vector<std::uint64_t> forgedStorage((forgedMemory.size_cpu_mem + 7) / 8);
        auto* forgedArena = reinterpret_cast<std::uint8_t*>(forgedStorage.data());
        forgedMemory.p_cpu_mem = forgedArena;
        AudioPropagationHandle forgedSystem = 0;
        Require(sceAudioPropagationSystemCreate(&options, &forgedMemory, &forgedSystem) == 0, "forged system create failed");
        AudioPropagation::SystemInfo forgedInfo{};
        Require(sceAudioPropagationSystemQueryInfo(forgedSystem, &forgedInfo, sizeof(forgedInfo)) == 0 && forgedInfo.index == 0, "forged system slot index");
        *reinterpret_cast<std::uint32_t*>(forgedArena + 24) = 0xFFFFFFFFu;
        Require(sceAudioPropagationSystemDestroy(forgedSystem) == 0, "destroy with a guest-forged slot index");
        AudioPropagationHandle reusedForged = 0;
        Require(sceAudioPropagationSystemCreate(&options, &forgedMemory, &reusedForged) == 0, "create after a guest-forged destroy");
        Require(sceAudioPropagationSystemQueryInfo(reusedForged, &forgedInfo, sizeof(forgedInfo)) == 0 && forgedInfo.index == 0, "guest-forged destroy released the slot");
        Require(sceAudioPropagationSystemDestroy(reusedForged) == 0, "destroy of the recreated forged system");
    }

    {
        std::array<std::vector<std::uint64_t>, 2> slotStorage;
        std::array<AudioPropagationHandle, 2> slotSystems{};
        std::array<std::uint8_t*, 2> slotArenas{};
        for (std::size_t slot = 0; slot < slotStorage.size(); ++slot) {
            auto slotMemory = Memory();
            Require(sceAudioPropagationSystemQueryMemory(&options, &slotMemory) == 0, "slot memory query failed");
            slotStorage[slot].assign((slotMemory.size_cpu_mem + 7) / 8, 0);
            slotArenas[slot] = reinterpret_cast<std::uint8_t*>(slotStorage[slot].data());
            slotMemory.p_cpu_mem = slotArenas[slot];
            Require(sceAudioPropagationSystemCreate(&options, &slotMemory, &slotSystems[slot]) == 0, "slot system create failed");
            AudioPropagation::SystemInfo slotInfo{};
            Require(sceAudioPropagationSystemQueryInfo(slotSystems[slot], &slotInfo, sizeof(slotInfo)) == 0 && slotInfo.index == slot, "slot allocation order");
        }
        *reinterpret_cast<std::uint32_t*>(slotArenas[0] + 24) = 1u;
        Require(sceAudioPropagationSystemDestroy(slotSystems[0]) == 0, "destroy with an in-range forged slot index");
        std::array<std::vector<std::uint64_t>, 2> reuseStorage;
        std::array<AudioPropagationHandle, 2> reuseSystems{};
        for (std::size_t reuse = 0; reuse < reuseStorage.size(); ++reuse) {
            auto reuseMemory = Memory();
            Require(sceAudioPropagationSystemQueryMemory(&options, &reuseMemory) == 0, "reuse memory query failed");
            reuseStorage[reuse].assign((reuseMemory.size_cpu_mem + 7) / 8, 0);
            reuseMemory.p_cpu_mem = reinterpret_cast<std::uint8_t*>(reuseStorage[reuse].data());
            Require(sceAudioPropagationSystemCreate(&options, &reuseMemory, &reuseSystems[reuse]) == 0, "reuse system create failed");
            AudioPropagation::SystemInfo reuseInfo{};
            Require(sceAudioPropagationSystemQueryInfo(reuseSystems[reuse], &reuseInfo, sizeof(reuseInfo)) == 0 && reuseInfo.index == reuse * 2u, "a forged in-range destroy cleared another system's slot");
        }
        Require(sceAudioPropagationSystemDestroy(slotSystems[1]) == 0, "slot system destroy failed");
        Require(sceAudioPropagationSystemDestroy(reuseSystems[0]) == 0 && sceAudioPropagationSystemDestroy(reuseSystems[1]) == 0, "reuse system destroy failed");
    }

    Require(sceAudioPropagationSystemCreate(&options, &memory, &system) == 0, "memory reuse after destroy failed");
    Require(sceAudioPropagationSystemQueryInfo(system, &systemInfo, sizeof(systemInfo)) == 0 && systemInfo.index == 0, "system slot was not reused");
    AudioPropagationHandle reusedSource = 0, reusedRoom = 0;
    Require(sceAudioPropagationSourceCreate(system, &reusedSource) == 0 && sceAudioPropagationRoomCreate(system, &reusedRoom) == 0,
            "create source and room in recreated system");
    const AudioPropagation::Attribute reusedSourceRoom{7, 0, &reusedRoom, sizeof(reusedRoom), 0, 0};
    Require(sceAudioPropagationSourceSetAttributes(reusedSource, &reusedSourceRoom, 1) == 0, "assign new source room");
    count = AudioPropagation::SourceRayCount;
    Require(sceAudioPropagationSourceGetRays(reusedSource, rays, &count) == 0 && count == AudioPropagation::SourceRayCount, "reused source rays");
    for (std::size_t index = 0; index < AudioPropagation::SourceRayCount; ++index) {
        std::memset(rays[index].opaque, 0, sizeof(rays[index].opaque));
    }
    {
        auto* record = reinterpret_cast<std::byte*>(&rays[0]);
        const float hit[3]{5.0f, 0.0f, 0.0f};
        const float normal[3]{-1.0f, 0.0f, 0.0f};
        std::memcpy(record + 0x30, hit, sizeof(hit));
        std::memcpy(record + 0x40, normal, sizeof(normal));
    }
    std::array<AudioPropagation::AudioPath, 6> reusedOutputs{};
    for (auto& output : reusedOutputs) output.desc = {AudioPropagation::PathId, sizeof(AudioPropagation::AudioPath)};
    Require(sceAudioPropagationSourceCalculateAudioPaths(reusedSource, rays, 6, 1, reusedOutputs.data(), 6) == 0 &&
            reusedOutputs[0].pointCount == 3 && reusedOutputs[0].flags == AudioPropagation::PathInvalid &&
            reusedOutputs[0].points[1].position[0] == 5.0f && reusedOutputs[0].points[1].position[1] == 0.0f &&
            reusedOutputs[0].points[1].position[2] == 0.0f && reusedOutputs[0].points[2].position[0] == 0.0f &&
            reusedOutputs[0].points[2].position[1] == 0.0f && reusedOutputs[0].points[2].position[2] == 0.0f,
            "recreated system resets the listener room and position");
    Require(sceAudioPropagationSourceDestroy(system, reusedSource) == 0 && sceAudioPropagationRoomDestroy(system, reusedRoom) == 0,
            "destroy source and room in recreated system");
    Require(sceAudioPropagationSystemLock(system) == 0, "system lock before destroy failed");
    std::atomic<bool> destroyStarted{false};
    std::atomic<bool> destroyFinished{false};
    std::thread destroyThread([&] {
        destroyStarted.store(true, std::memory_order_release);
        Require(sceAudioPropagationSystemDestroy(system) == 0, "concurrent system destroy failed");
        destroyFinished.store(true, std::memory_order_release);
    });
    while (!destroyStarted.load(std::memory_order_acquire)) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    Require(!destroyFinished.load(std::memory_order_acquire), "system destroy ignored the held lock");
    Require(sceAudioPropagationSystemUnlock(system) == 0, "system unlock before destroy failed");
    destroyThread.join();
    Require(destroyFinished.load(std::memory_order_acquire), "system destroy did not finish");

    Require(sceAudioPropagationSystemCreate(&options, &memory, &system) == 0, "create for stale lock waiter failed");
    Require(sceAudioPropagationSystemLock(system) == 0, "system lock before stale waiter failed");
    std::atomic<bool> waiterStarted{false};
    std::atomic<bool> waiterFinished{false};
    std::atomic<std::int32_t> waiterResult{0};
    std::thread waiter([&] {
        waiterStarted.store(true, std::memory_order_release);
        const auto result = sceAudioPropagationSystemLock(system);
        waiterResult.store(result, std::memory_order_release);
        if (result == 0) Require(sceAudioPropagationSystemUnlock(system) == 0, "stale lock waiter cleanup failed");
        waiterFinished.store(true, std::memory_order_release);
    });
    while (!waiterStarted.load(std::memory_order_acquire)) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    std::atomic<bool> reuseDestroyStarted{false};
    std::thread reuseDestroyer([&] {
        reuseDestroyStarted.store(true, std::memory_order_release);
        Require(sceAudioPropagationSystemDestroy(system) == 0, "destroy with a blocked lock waiter failed");
    });
    while (!reuseDestroyStarted.load(std::memory_order_acquire)) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    Require(sceAudioPropagationSystemUnlock(system) == 0, "unlock before address reuse failed");
    reuseDestroyer.join();
    waiter.join();
    Require(waiterFinished.load(std::memory_order_acquire) && waiterResult.load(std::memory_order_acquire) == AudioPropagation::ErrorInvalidHandle, "waiter acquired a destroyed system lock");
    Require(sceAudioPropagationSystemCreate(&options, &memory, &system) == 0, "create at reused system address failed");
    Require(sceAudioPropagationSystemLock(system) == 0 && sceAudioPropagationSystemUnlock(system) == 0, "new system lock was affected by a stale waiter");
    Require(sceAudioPropagationSystemDestroy(system) == 0, "destroy after address reuse failed");

    Require(sceAudioPropagationSystemLock(0) == AudioPropagation::ErrorInvalidHandle, "system lock invalid handle");
    Require(sceAudioPropagationSystemLock(0xdeadbeef) == AudioPropagation::ErrorInvalidHandle, "system lock non-zero invalid handle");
    Require(sceAudioPropagationSystemUnlock(0) == AudioPropagation::ErrorInvalidHandle, "system unlock invalid handle");
    Require(sceAudioPropagationSystemUnlock(0xdeadbeef) == AudioPropagation::ErrorInvalidHandle, "system unlock non-zero invalid handle");

    ReportProbe probe{};
    AudioPropagation::ReportRegistration* registration = nullptr;
    Require(sceAudioPropagationReportRegisterHandler(-1, CaptureReport, &probe, &registration) == -4, "negative report category");
    Require(sceAudioPropagationReportRegisterHandler(2, CaptureReport, &probe, &registration) == -4, "invalid report category");
    Require(sceAudioPropagationReportRegisterHandler(3, CaptureReport, &probe, &registration) == -4, "out of bounds report category");
    Require(sceAudioPropagationReportRegisterHandler(0, nullptr, &probe, &registration) == -2, "null report handler");
    errno = 71;
    Require(sceAudioPropagationReportRegisterHandler(0, CaptureReport, &probe, reinterpret_cast<AudioPropagation::ReportRegistration**>(0x10)) == -1, "unwritable report registration output");
    Require(errno == 71, "errno preserved on unwritable report registration output");
    Require(sceAudioPropagationReportRegisterHandler(0, CaptureReport, &probe, &registration) == 0 && registration, "report handler registration");
    Require(sceAudioPropagationReportApi(0, 0x1234, -7, 9, "sceAudioPropagationTest", "%d %s %f", 42, "ok", 3.25) == 0, "report dispatch");
    Require(probe.calls == 1 && probe.fieldsMatch && probe.integerArgument == 42 && std::strcmp(probe.stringArgument, "ok") == 0 && probe.floatingArgument == 3.25, "report info or va_list capture");
    Require(sceAudioPropagationReportUnregisterHandler(registration) == 0, "report handler unregister");
    Require(sceAudioPropagationReportUnregisterHandler(registration) == -1, "duplicate report handler unregister");
    Require(sceAudioPropagationReportUnregisterHandler(nullptr) == -1, "null report registration");
    Require(sceAudioPropagationReportUnregisterHandler(reinterpret_cast<AudioPropagation::ReportRegistration*>(0xdeadbeef)) == -1, "invalid pointer report registration");

    MixedReportProbe firstMixed{};
    MixedReportProbe secondMixed{};
    AudioPropagation::ReportRegistration* firstMixedRegistration = nullptr;
    AudioPropagation::ReportRegistration* secondMixedRegistration = nullptr;
    Require(sceAudioPropagationReportRegisterHandler(0, CaptureMixedReport, &firstMixed, &firstMixedRegistration) == 0, "first mixed report registration");
    Require(sceAudioPropagationReportRegisterHandler(0, CaptureMixedReport, &secondMixed, &secondMixedRegistration) == 0, "second mixed report registration");
    Require(sceAudioPropagationReportApi(0, 0, 0, 0, "mixed", "%d %f %s", 27, 6.5, "independent") == 0, "mixed report dispatch");
    for (const auto* probeValue : {&firstMixed, &secondMixed}) {
        Require(probeValue->calls == 1 && probeValue->integer == 27 && probeValue->floating == 6.5 && std::strcmp(probeValue->text, "independent") == 0, "handlers did not receive independent mixed varargs state");
    }
    Require(sceAudioPropagationReportUnregisterHandler(firstMixedRegistration) == 0, "first mixed report unregister");
    Require(sceAudioPropagationReportUnregisterHandler(secondMixedRegistration) == 0, "second mixed report unregister");

    FloatingReportProbe floatingProbe{};
    AudioPropagation::ReportRegistration* floatingRegistration = nullptr;
    Require(sceAudioPropagationReportRegisterHandler(0, CaptureFloatingReport, &floatingProbe, &floatingRegistration) == 0, "floating report registration");
    Require(sceAudioPropagationReportApi(0, 0, 0, 0, "floating", "%f%f%f%f%f%f%f%f%f", 1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0, 8.0, 9.0) == 0, "stack-spilled floating report dispatch");
    Require(floatingProbe.calls == 1, "stack-spilled floating callback count");
    for (std::size_t index = 0; index < floatingProbe.values.size(); ++index) Require(floatingProbe.values[index] == static_cast<double>(index + 1), "stack-spilled floating argument mismatch");
    Require(sceAudioPropagationReportUnregisterHandler(floatingRegistration) == 0, "floating report unregister");

    IntegerReportProbe integerProbe{};
    AudioPropagation::ReportRegistration* integerRegistration = nullptr;
    Require(sceAudioPropagationReportRegisterHandler(0, CaptureIntegerReport, &integerProbe, &integerRegistration) == 0, "integer-only report registration");
    Require(sceAudioPropagationReportApi(0, 0, 0, 0, "integer-only", "%d %s", -19, "no-floats") == 0, "integer-only report dispatch");
    Require(integerProbe.calls == 1 && integerProbe.integer == -19 && std::strcmp(integerProbe.text, "no-floats") == 0, "integer-only varargs mismatch");
    Require(sceAudioPropagationReportUnregisterHandler(integerRegistration) == 0, "integer-only report unregister");

    AudioPropagation::ReportRegistration* registrations[8]{};
    for (auto& slot : registrations) Require(sceAudioPropagationReportRegisterHandler(1, CaptureReport, &probe, &slot) == 0 && slot, "report category slot allocation");
    Require(sceAudioPropagationReportRegisterHandler(1, CaptureReport, &probe, nullptr) == -3, "report category capacity");
    for (auto* slot : registrations) Require(sceAudioPropagationReportUnregisterHandler(slot) == 0, "report category slot release");

    std::uint32_t oldHandlerCalls = 0;
    std::uint32_t newHandlerCalls = 0;
    AudioPropagation::ReportRegistration* oldRegistration = nullptr;
    AudioPropagation::ReportRegistration* newRegistration = nullptr;
    Require(sceAudioPropagationReportRegisterHandler(0, CountReport, &oldHandlerCalls, &oldRegistration) == 0, "old report registration");
    Require(sceAudioPropagationReportUnregisterHandler(oldRegistration) == 0, "old report unregister");
    Require(sceAudioPropagationReportRegisterHandler(0, CountReport, &newHandlerCalls, &newRegistration) == 0 && newRegistration == oldRegistration, "native report slot address was not reused");
    Require(sceAudioPropagationReportUnregisterHandler(oldRegistration) == 0, "stale registration did not release the reused native slot");
    Require(sceAudioPropagationReportApi(0, 0, 0, 0, "stale-registration", "") == 0 && newHandlerCalls == 0, "stale registration left the reused handler active");

    SelfUnregisterProbe selfUnregister{};
    Require(sceAudioPropagationReportRegisterHandler(0, SelfUnregisterReport, &selfUnregister, &selfUnregister.registration) == 0, "self-unregister handler registration");
    Require(sceAudioPropagationReportApi(0, 0, 0, 0, "test", "") == 0 && selfUnregister.calls == 1, "self-unregister callback dispatch");
    Require(sceAudioPropagationReportApi(0, 0, 0, 0, "test", "") == 0 && selfUnregister.calls == 1, "self-unregistered callback still dispatched");

    BlockingReportProbe blocking{};
    AudioPropagation::ReportRegistration* blockingRegistration = nullptr;
    Require(sceAudioPropagationReportRegisterHandler(0, BlockingReport, &blocking, &blockingRegistration) == 0, "blocking handler registration");
    std::thread reportThread([&] {
        Require(sceAudioPropagationReportApi(0, 0, 0, 0, "test", "") == 0, "blocking report dispatch");
    });
    while (!blocking.entered.load(std::memory_order_acquire)) std::this_thread::yield();
    std::atomic<bool> unregisterStarted{false};
    std::atomic<bool> unregisterFinished{false};
    std::thread unregisterThread([&] {
        unregisterStarted.store(true, std::memory_order_release);
        Require(sceAudioPropagationReportUnregisterHandler(blockingRegistration) == 0, "concurrent report unregister failed");
        unregisterFinished.store(true, std::memory_order_release);
    });
    while (!unregisterStarted.load(std::memory_order_acquire)) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    Require(!unregisterFinished.load(std::memory_order_acquire), "handler unregistered before in-flight callback completed");
    blocking.release.store(true, std::memory_order_release);
    reportThread.join();
    unregisterThread.join();
    Require(unregisterFinished.load(std::memory_order_acquire), "handler unregistration did not finish");
    Require(sceAudioPropagationReportApi(0, 0, 0, 0, "test", "") == 0 && blocking.calls.load() == 1, "unregistered handler dispatched again");

    std::uint32_t unreturnedRegistrationCalls = 0;
    Require(sceAudioPropagationReportRegisterHandler(1, CountReport, &unreturnedRegistrationCalls, nullptr) == 0, "registration without output pointer failed");
    Require(sceAudioPropagationReportApi(1, 0, 0, 0, "unreturned-registration", "") == 0 && unreturnedRegistrationCalls == 1, "registration without output pointer was not retained");

    Require(Resolve("sceAudioPropagationSystemCreate") != nullptr && Resolve("sceAudioPropagationSourceSetAudioPath") != nullptr, "export lookup");
    for (const char* name : {"sceAudioPropagationAudioPathInit", "sceAudioPropagationAudioPathPointInit", "sceAudioPropagationMaterialInit", "sceAudioPropagationPortalSettingsInit", "sceAudioPropagationRayInit", "sceAudioPropagationSourceRenderInfoInit", "sceAudioPropagationSourceSetAudioPathsParamInit", "sceAudioPropagationSystemMemoryInit", "sceAudioPropagationSystemOptionInit", "sceAudioPropagationSystem"}) {
        Require(Resolve(name) == nullptr, name);
    }

    {
        const AudioPropagation::SystemOptions renderOptions{{AudioPropagation::SystemOptionsId, AudioPropagation::SystemOptionsSize}, 1, 1, 6, 1, 1024, 343.0f, 150.0f, 0, {}};
        auto renderMemory = Memory();
        Require(sceAudioPropagationSystemQueryMemory(&renderOptions, &renderMemory) == 0, "render query memory failed");
        std::vector<std::uint64_t> renderArena((renderMemory.size_cpu_mem + 7) / 8);
        renderMemory.p_cpu_mem = renderArena.data();
        struct MeasuredRig {
            AudioPropagationHandle system = 0, source = 0, material = 0, path = 0;
            std::array<float, 1024> pcm{};
            std::array<float, 1024 * 4> out{};
            float position[4]{};
            float rolloff[4]{};
            bool useRolloff = false;
        };
        const auto make = [&](MeasuredRig& rig, const float* absorption) {
            Require(sceAudioPropagationSystemCreate(&renderOptions, &renderMemory, &rig.system) == 0, "render system create");
            std::uint8_t record[AudioPropagation::MaterialSize]{};
            *reinterpret_cast<AudioPropagationStructDescriptor*>(record) = {AudioPropagation::MaterialId, AudioPropagation::MaterialSize};
            std::memcpy(record + 32, absorption, 6 * sizeof(float));
            Require(sceAudioPropagationSystemRegisterMaterial(rig.system, reinterpret_cast<const AudioPropagationStructDescriptor*>(record), &rig.material) == 0, "render material");
            Require(sceAudioPropagationSourceCreate(rig.system, &rig.source) == 0, "render source");
            Require(sceAudioPropagationSourceGetAudioPath(rig.source, 0, &rig.path) == 0, "render path handle");
        };
        const auto attributes = [&](MeasuredRig& rig) {
            struct { const void* data; std::uint32_t size, type, reserved[2]; } pcm{rig.pcm.data(), sizeof(rig.pcm), 0, {}};
            AudioPropagation::Attribute list[3]{};
            list[0] = {0, 0, rig.position, 16, 0, 0};
            list[1] = {4, 0, &pcm, 24, 0, 0};
            list[2] = {2, 0, rig.rolloff, 16, 0, 0};
            Require(sceAudioPropagationSourceSetAttributes(rig.source, list, rig.useRolloff ? 3 : 2) == 0, "render attributes");
        };
        const auto makePath = [](const MeasuredRig& rig, float sx, float rx, float ry) {
            AudioPropagation::AudioPath path{};
            path.desc = {AudioPropagation::PathId, sizeof(path)};
            for (auto& point : path.points) {
                point.desc = {AudioPropagation::PathPointId, sizeof(point)};
                point.gain = 1.0f;
            }
            path.points[0].position[0] = sx;
            path.points[1].material = rig.material;
            path.points[1].position[0] = rx;
            path.points[1].position[1] = ry;
            path.pointCount = 3;
            return path;
        };
        const auto setPath = [&](MeasuredRig& rig, float sx, float rx, float ry, float gain) {
            const auto path = makePath(rig, sx, rx, ry);
            Require(sceAudioPropagationSourceSetAudioPath(rig.path, &path, gain) == 0, "render path");
        };
        const auto render = [&](MeasuredRig& rig) {
            rig.out.fill(0.0f);
            AudioPropagation::RenderInfo info{{AudioPropagation::RenderInfoId, AudioPropagation::RenderInfoSize}, rig.source, rig.out.data(), sizeof(rig.out), 0, 7};
            Require(sceAudioPropagationSourceRender(rig.system, &info, 1) == 0 && info.channelCount == 0, "measured render");
        };
        const auto within = [](float actual, float expected, float tolerance) { return std::fabs(actual - expected) <= tolerance; };
        const float none[6]{};

        MeasuredRig direct;
        make(direct, none);
        direct.pcm[0] = 1.0f;
        attributes(direct);
        std::array<std::uint8_t, 6 * AudioPropagation::RaySize> directRays{};
        for (std::size_t index = 0; index < 6; ++index) {
            AudioPropagationStructDescriptor descriptor{AudioPropagation::RayId, AudioPropagation::RaySize};
            std::memcpy(directRays.data() + index * AudioPropagation::RaySize, &descriptor, sizeof(descriptor));
        }
        auto prepareRays = [&](AudioPropagationHandle sourceHandle) {
            std::uint32_t count = AudioPropagation::SourceRayCount;
            Require(sceAudioPropagationSourceGetRays(sourceHandle, directRays.data(), &count) == 0 && count == AudioPropagation::SourceRayCount, "prepare render rays");
        };
        std::array<AudioPropagation::AudioPath, 6> directOutputs{};
        for (auto& output : directOutputs) output.desc = {AudioPropagation::PathId, sizeof(AudioPropagation::AudioPath)};
        prepareRays(direct.source);
        Require(sceAudioPropagationSourceCalculateAudioPaths(direct.source, directRays.data(), 6, 1, directOutputs.data(), 6) == 0 &&
                directOutputs[0].pointCount == 0 && directOutputs[0].flags == AudioPropagation::PathInvalid,
                "calculate paths without ray hits");
        const float directHits[6][3]{{5.0f, 0.0f, 4.0f}, {-5.0f, 0.0f, 4.0f}, {0.0f, 5.0f, 4.0f}, {0.0f, -5.0f, 4.0f}, {0.0f, 0.0f, 9.0f}, {0.0f, 0.0f, -1.0f}};
        const float directNormals[6][3]{{-1.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f, 1.0f}};
        for (std::size_t index = 0; index < 6; ++index) {
            auto* record = directRays.data() + index * AudioPropagation::RaySize;
            std::memcpy(record + 0x30, directHits[index], sizeof(directHits[index]));
            std::memcpy(record + 0x40, directNormals[index], sizeof(directNormals[index]));
            std::memcpy(record + 0x50, &direct.material, sizeof(direct.material));
        }
        Require(sceAudioPropagationSourceCalculateAudioPaths(direct.source, directRays.data(), 6, 1, directOutputs.data(), 6) == 0 &&
                directOutputs[0].pointCount == 3 && directOutputs[0].flags == 0 && directOutputs[0].points[1].position[0] == 5.0f &&
                directOutputs[0].points[1].position[1] == 0.0f && directOutputs[0].points[1].position[2] == 0.0f,
                "calculate a reflected path");
        render(direct);
        Require(std::all_of(direct.out.begin(), direct.out.end(), [](float sample) { return sample == 0.0f; }),
                "calculated paths are not committed to the source path slots");
        Require(sceAudioPropagationSystemDestroy(direct.system) == 0, "direct render system destroy");

        std::array<std::vector<float>, 2> directionOutputs;
        for (const std::size_t aimless : {std::size_t{0}, std::size_t{1}}) {
            MeasuredRig rig;
            make(rig, none);
            rig.pcm[0] = 1.0f;
            const float direction[4]{aimless != 0 ? 0.0f : 1.0f, 0.0f, 0.0f, 0.0f};
            const AudioPropagation::Attribute attribute{1, 0, direction, sizeof(direction), 0, 0};
            Require(sceAudioPropagationSourceSetAttributes(rig.source, &attribute, 1) == 0, "source direction");
            attributes(rig);
            setPath(rig, 1.0f, 0.5f, 0.0f, 1.0f);
            for (int frame = 0; frame < 3; ++frame) {
                render(rig);
                directionOutputs[aimless].insert(directionOutputs[aimless].end(), rig.out.begin(), rig.out.end());
            }
            Require(sceAudioPropagationSystemDestroy(rig.system) == 0, "direction render system destroy");
        }
        Require(std::any_of(directionOutputs[0].begin(), directionOutputs[0].end(), [](float sample) { return sample != 0.0f; }), "the source with a direction is audible");
        Require(directionOutputs[1] == directionOutputs[0], "a source without a direction renders as one inside its inner cone");

        MeasuredRig atomicCalc;
        make(atomicCalc, none);
        atomicCalc.pcm[0] = 1.0f;
        attributes(atomicCalc);
        setPath(atomicCalc, 1.0f, 0.5f, 0.0f, 1.0f);
        prepareRays(atomicCalc.source);
        std::array<AudioPropagation::AudioPath, 6> rejectedOut{};
        for (auto& output : rejectedOut) output.desc = {AudioPropagation::PathId, sizeof(AudioPropagation::AudioPath)};
        rejectedOut[0].pointCount = 1;
        rejectedOut[0].points[0].desc = {AudioPropagation::PathPointId, sizeof(AudioPropagation::PathPoint)};
        rejectedOut[0].flags = AudioPropagation::PathPortal;
        rejectedOut[1].desc.size = 0;
        Require(sceAudioPropagationSourceCalculateAudioPaths(atomicCalc.source, directRays.data(), 6, 1, rejectedOut.data(), 6) == AudioPropagation::ErrorInvalidDescriptor,
                "the second output descriptor rejects the calculation");
        Require(rejectedOut[0].pointCount == 1 && rejectedOut[0].flags == AudioPropagation::PathPortal,
                "failed path calculation did not overwrite guest outputs");
        AudioPropagationHandle second = 0;
        Require(sceAudioPropagationSourceGetAudioPath(atomicCalc.source, 1, &second) == 0, "get the empty second slot");
        const auto tooLong = makePath(atomicCalc, 5000.0f, 2500.0f, 0.0f);
        RequireThrows<std::runtime_error>([&] { sceAudioPropagationSourceSetAudioPath(second, &tooLong, 1.0f); },
                "a single path with an unsupported render delay fails");
        const auto replacementPath = makePath(atomicCalc, 2.0f, 1.0f, 0.0f);
        const AudioPropagation::PathEntry rejectedUpdates[] = {
            {{AudioPropagation::PathEntryId, AudioPropagation::PathEntrySize}, atomicCalc.path, &replacementPath, 1.0f, 0},
            {{AudioPropagation::PathEntryId, AudioPropagation::PathEntrySize}, second, &tooLong, 1.0f, 0},
        };
        RequireThrows<std::runtime_error>([&] { sceAudioPropagationSourceSetAudioPaths(atomicCalc.source, rejectedUpdates, 2); },
                "a failed second render preparation rejects the whole batch");
        std::uint32_t atomicPoints = 0;
        Require(sceAudioPropagationPathGetNumPoints(atomicCalc.path, &atomicPoints) == 0 && atomicPoints == 3 &&
                sceAudioPropagationPathGetNumPoints(second, &atomicPoints) == 0 && atomicPoints == 3,
                "failed updates preserve the committed path slots");
        render(atomicCalc);
        Require(std::any_of(atomicCalc.out.begin(), atomicCalc.out.begin() + 1024, [](float sample) { return sample > 0.0f; }),
                "failed updates preserve the measured reflection render");
        Require(sceAudioPropagationSystemDestroy(atomicCalc.system) == 0, "atomic calc system destroy");

        MeasuredRig bent;
        make(bent, none);
        setPath(bent, 10.0f, 5.0f, 5.0f, 1.0f);
        std::array<float, 4096 * 4> bentOut{};
        for (int frame = 0; frame < 4; ++frame) {
            bent.pcm.fill(0.0f);
            if (frame == 0) bent.pcm[0] = 1.0f;
            attributes(bent);
            render(bent);
            for (int channel = 0; channel < 4; ++channel) std::copy_n(bent.out.data() + channel * 1024, 1024, bentOut.data() + channel * 4096 + frame * 1024);
        }
        const float bentSum = bentOut[2235] + bentOut[2236];
        Require(within(bentSum, 0.0574524f, 2e-6f), "path delay and gain before the source position is set");
        Require(bentOut[2234] == 0.0f && bentOut[2237] == 0.0f && bentOut[2235] > bentOut[2236], "fractional delay at 1979.07 + 256 samples");
        Require(within(bentOut[4096 + 2235] + bentOut[4096 + 2236], -0.0406250f, 2e-6f) && within(bentOut[8192 + 2235] + bentOut[8192 + 2236], 0.0406250f, 2e-6f) && bentOut[12288 + 2235] == 0.0f, "first-order ambisonic Y and Z of a reflection at (5, 5, 0)");
        Require(sceAudioPropagationSystemDestroy(bent.system) == 0, "render system destroy");

        MeasuredRig exponent;
        make(exponent, none);
        exponent.position[0] = 40.0f;
        exponent.useRolloff = true;
        const std::uint32_t model = 2;
        std::memcpy(&exponent.rolloff[0], &model, sizeof(model));
        exponent.rolloff[1] = 150.0f;
        exponent.rolloff[2] = 0.5f;
        exponent.rolloff[3] = 20.0f;
        attributes(exponent);
        setPath(exponent, 40.0f, 20.0f, 0.0f, 1.0f);
        exponent.pcm.fill(0.0f);
        exponent.pcm[0] = 1.0f;
        attributes(exponent);
        render(exponent);
        exponent.pcm.fill(0.0f);
        attributes(exponent);
        render(exponent);
        Require(within(exponent.out[256], 0.574524f, 2e-6f) && within(exponent.out[1024 + 256], -0.574524f, 2e-6f), "exponent rolloff, cone and the delay relative to the source distance");
        Require(sceAudioPropagationSystemDestroy(exponent.system) == 0, "render system destroy");

        MeasuredRig filtered;
        float band2[6]{0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f};
        make(filtered, band2);
        filtered.position[0] = 34.3f;
        attributes(filtered);
        setPath(filtered, 34.3f, 17.15f, 0.0f, 1.0f);
        filtered.pcm.fill(0.0f);
        filtered.pcm[0] = 1.0f;
        attributes(filtered);
        render(filtered);
        filtered.pcm.fill(0.0f);
        attributes(filtered);
        render(filtered);
        const float scale = 1.0f / 34.3f * 0.8125f;
        Require(within(filtered.out[256] / scale, 1.0f - 0.015625019f, 1e-5f) && within(filtered.out[356] / scale, -0.00061584135f, 1e-5f), "material band filter centred on the path delay");
        Require(sceAudioPropagationSystemDestroy(filtered.system) == 0, "render system destroy");

        MeasuredRig portal;
        make(portal, none);
        AudioPropagation::AudioPath portalPath{};
        portalPath.desc = {AudioPropagation::PathId, sizeof(portalPath)};
        for (auto& point : portalPath.points) {
            point.desc = {AudioPropagation::PathPointId, sizeof(point)};
            point.gain = 1.0f;
        }
        portalPath.points[0].position[0] = 10.0f;
        portalPath.points[1].material = portal.material;
        portalPath.points[1].position[0] = 5.0f;
        portalPath.pointCount = 3;
        portalPath.flags = AudioPropagation::PathPortal;
        Require(sceAudioPropagationSourceSetAudioPath(portal.path, &portalPath, 1.0f) == 0, "portal path");
        attributes(portal);
        RequireThrows<std::runtime_error>([&] { render(portal); }, "rendering a portal path that was not measured");
        Require(sceAudioPropagationSystemDestroy(portal.system) == 0, "render system destroy");

        MeasuredRig unreadable;
        make(unreadable, none);
        setPath(unreadable, 10.0f, 5.0f, 0.0f, 1.0f);
        struct { const void* data; std::uint32_t size, type, reserved[2]; } badPcm{reinterpret_cast<const void*>(0x10), 4096, 0, {}};
        const AudioPropagation::Attribute badPcmAttribute{4, 0, &badPcm, 24, 0, 0};
        RequireThrows<std::runtime_error>([&] { sceAudioPropagationSourceSetAttributes(unreadable.source, &badPcmAttribute, 1); }, "setting unreadable PCM");
        Require(sceAudioPropagationSystemDestroy(unreadable.system) == 0, "render system destroy");
        MeasuredRig copied;
        make(copied, none);
        copied.position[0] = 10.0f;
        copied.pcm.fill(0.0f);
        attributes(copied);
        setPath(copied, 10.0f, 5.0f, 5.0f, 1.0f);
        copied.pcm.fill(0.0f);
        copied.pcm[0] = 1.0f;
        attributes(copied);
        copied.pcm[0] = 0.0f;
        copied.pcm[100] = 0.5f;
        render(copied);
        copied.pcm.fill(0.0f);
        render(copied);
        Require(within(copied.out[835] + copied.out[836], 0.0574524f, 2e-6f) && within(copied.out[935] + copied.out[936], 0.0f, 1e-6f), "PCM is copied when the attribute is set, not when the source renders");
        copied.pcm[200] = 0.25f;
        render(copied);
        render(copied);
        render(copied);
        Require(std::all_of(copied.out.begin(), copied.out.begin() + 1024, [&](float value) { return within(value, 0.0f, 1e-6f); }), "a render without a new PCM attribute reads silence, not the buffer again");
        Require(sceAudioPropagationSystemDestroy(copied.system) == 0, "render system destroy");

        MeasuredRig distant;
        make(distant, none);
        RequireThrows<std::runtime_error>([&] { setPath(distant, 10.0f, 5000.0f, 0.0f, 1.0f); }, "a path delay beyond the delay history");
        distant.position[0] = 3.0e38f;
        distant.position[1] = 3.0e38f;
        attributes(distant);
        RequireThrows<std::runtime_error>([&] { setPath(distant, 10.0f, 5.0f, 0.0f, 1.0f); }, "a source distance that overflows");
        Require(sceAudioPropagationSystemDestroy(distant.system) == 0, "render system destroy");

        MeasuredRig ramp;
        make(ramp, none);
        ramp.position[0] = 34.3f;
        attributes(ramp);
        setPath(ramp, 34.3f, 17.15f, 0.0f, 1.0f);
        for (int frame = 0; frame < 9; ++frame) {
            ramp.pcm.fill(1.0f);
            if (frame == 8) setPath(ramp, 34.3f, 17.15f, 0.0f, 0.5f);
            attributes(ramp);
            render(ramp);
        }
        Require(within(ramp.out[0], 0.0236880f, 2e-6f) && within(ramp.out[512], 0.0177660f, 2e-6f), "one-frame linear ramp after a path gain change");
        Require(sceAudioPropagationSystemDestroy(ramp.system) == 0, "render system destroy");
    }

    {
        auto secondOrder = options;
        secondOrder.reflectionOrder = 2;
        auto secondOrderMemory = Memory();
        Require(sceAudioPropagationSystemQueryMemory(&secondOrder, &secondOrderMemory) == 0, "second-order memory query");
        std::vector<std::uint64_t> storage((secondOrderMemory.size_cpu_mem + 7) / 8);
        secondOrderMemory.p_cpu_mem = storage.data();
        AudioPropagationHandle secondOrderSystem = 0;
        AudioPropagationHandle secondOrderSource = 0;
        Require(sceAudioPropagationSystemCreate(&secondOrder, &secondOrderMemory, &secondOrderSystem) == 0, "second-order system create");
        Require(sceAudioPropagationSourceCreate(secondOrderSystem, &secondOrderSource) == 0, "second-order source create");
        AudioPropagation::SourceInfo secondOrderInfo{};
        std::uint32_t secondOrderCount = 0;
        AudioPropagationHandle secondOrderPath = 0;
        Require(sceAudioPropagationSourceQueryInfo(secondOrderSource, &secondOrderInfo) == 0 && secondOrderInfo.pathCapacity == 36, "second-order source info capacity");
        Require(sceAudioPropagationSourceGetAudioPathCount(secondOrderSource, &secondOrderCount) == 0 && secondOrderCount == 36, "second-order path count");
        Require(sceAudioPropagationSourceGetAudioPath(secondOrderSource, 35, &secondOrderPath) == 0 && secondOrderPath != 0, "last second-order path slot");
        Require(sceAudioPropagationSourceGetAudioPath(secondOrderSource, 36, &secondOrderPath) == AudioPropagation::ErrorInvalidArgument, "out of range second-order path slot");
        Require(sceAudioPropagationSystemDestroy(secondOrderSystem) == 0, "second-order system destroy");
    }

    {
        const AudioPropagation::SystemOptions batchOptions{{AudioPropagation::SystemOptionsId, AudioPropagation::SystemOptionsSize}, 2, 3, 6, 1, 1024, 343.0f, 150.0f, 0, {}};
        auto batchMemory = Memory();
        Require(sceAudioPropagationSystemQueryMemory(&batchOptions, &batchMemory) == 0, "batch query memory");
        std::vector<std::uint64_t> batchArena((batchMemory.size_cpu_mem + 7) / 8);
        batchMemory.p_cpu_mem = batchArena.data();
        AudioPropagationHandle batchSystem = 0;
        Require(sceAudioPropagationSystemCreate(&batchOptions, &batchMemory, &batchSystem) == 0, "batch system create");

        auto registerMat = [&](const std::array<float, 6>& absorption) {
            std::uint8_t record[AudioPropagation::MaterialSize]{};
            *reinterpret_cast<AudioPropagationStructDescriptor*>(record) = {AudioPropagation::MaterialId, AudioPropagation::MaterialSize};
            std::memcpy(record + 32, absorption.data(), sizeof(absorption));
            AudioPropagationHandle h = 0;
            Require(sceAudioPropagationSystemRegisterMaterial(batchSystem, reinterpret_cast<const AudioPropagationStructDescriptor*>(record), &h) == 0, "batch material");
            return h;
        };
        const AudioPropagationHandle filteredMat = registerMat({0.10f, 0.25f, 0.55f, 0.70f, 0.85f, 0.92f});
        const AudioPropagationHandle nanMat = registerMat({std::numeric_limits<float>::quiet_NaN(), 0.2f, 0.3f, 0.4f, 0.5f, 0.6f});

        AudioPropagationHandle srcA = 0, srcB = 0, pathA = 0, pathB = 0;
        Require(sceAudioPropagationSourceCreate(batchSystem, &srcA) == 0 && sceAudioPropagationSourceCreate(batchSystem, &srcB) == 0, "batch sources");
        Require(sceAudioPropagationSourceGetAudioPath(srcA, 0, &pathA) == 0 && sceAudioPropagationSourceGetAudioPath(srcB, 0, &pathB) == 0, "batch paths");

        auto makeThreePoint = [](AudioPropagationHandle mat, float sx, float rx, float ry) {
            AudioPropagation::AudioPath path{};
            path.desc = {AudioPropagation::PathId, sizeof(path)};
            path.pointCount = 3;
            for (auto& pt : path.points) {
                pt.desc = {AudioPropagation::PathPointId, sizeof(pt)};
                pt.gain = 1.0f;
            }
            path.points[0].position[0] = sx;
            path.points[1].material = mat;
            path.points[1].position[0] = rx;
            path.points[1].position[1] = ry;
            return path;
        };

        const auto fracPath = makeThreePoint(filteredMat, 10.0f, 5.0f, 5.0f);
        Require(sceAudioPropagationSourceSetAudioPath(pathA, &fracPath, 1.0f) == 0, "fractional filtered path");
        Require(sceAudioPropagationSourceSetAudioPath(pathB, &fracPath, 1.0f) == 0, "second source filtered path");

        std::array<std::int16_t, 1024> s16Pcm{};
        s16Pcm[0] = 32767;
        std::array<float, 1024> f32Pcm{};
        f32Pcm[0] = 1.0f;
        struct { const void* data; std::uint32_t size, type, reserved[2]; } recS16{s16Pcm.data(), sizeof(s16Pcm), 1, {}};
        struct { const void* data; std::uint32_t size, type, reserved[2]; } recF32{f32Pcm.data(), sizeof(f32Pcm), 0, {}};
        const AudioPropagation::Attribute attrS16{4, 0, &recS16, 24, 0, 0};
        const AudioPropagation::Attribute attrF32{4, 0, &recF32, 24, 0, 0};
        Require(sceAudioPropagationSourceSetAttributes(srcA, &attrS16, 1) == 0, "set s16 pcm");
        Require(sceAudioPropagationSourceSetAttributes(srcB, &attrF32, 1) == 0, "set f32 pcm");

        std::array<float, 1024 * 4> outA{};
        std::array<float, 1024 * 4> outB{};
        AudioPropagation::RenderInfo batchInfos[2]{
            {{AudioPropagation::RenderInfoId, AudioPropagation::RenderInfoSize}, srcA, outA.data(), sizeof(outA), 0, 9},
            {{AudioPropagation::RenderInfoId, AudioPropagation::RenderInfoSize}, srcB, outB.data(), sizeof(outB), 0, 9},
        };
        std::array<std::array<float, 1024 * 4>, 4> initialResp{};
        float peakA = 0.0f;
        float peakB = 0.0f;
        for (int frame = 0; frame < 4; ++frame) {
            outA.fill(0.0f);
            outB.fill(0.0f);
            Require(sceAudioPropagationSourceRender(batchSystem, batchInfos, 2) == 0 && batchInfos[0].channelCount == 0 && batchInfos[1].channelCount == 0, "batch filtered render");
            initialResp[static_cast<std::size_t>(frame)] = outB;
            for (std::size_t i = 0; i < outA.size(); ++i) {
                Require(std::fabs(outA[i] - outB[i]) <= 1e-6f, "s16 full-scale matches f32 filtered render");
                peakA = std::max(peakA, std::fabs(outA[i]));
                peakB = std::max(peakB, std::fabs(outB[i]));
            }
        }
        Require(peakA > 0.005f && peakB > 0.005f, "fractional filtered reflection produced signal");
        Require(std::fabs(initialResp[2][186] - 0.0017161389f) <= 1e-5f &&
                std::fabs(initialResp[2][187] - 0.0059929369f) <= 1e-5f &&
                std::fabs(initialResp[2][188] - 0.0020627892f) <= 1e-5f &&
                std::fabs(initialResp[2][189] - 0.0016689302f) <= 1e-5f,
                "fractional filtered impulse matches pre-FFT FIR around samples 2234-2237");

        for (int frame = 0; frame < 252; ++frame) {
            outA.fill(0.0f);
            if (frame == 251) {
                Require(sceAudioPropagationSourceSetAttributes(srcA, &attrF32, 1) == 0, "wraparound impulse pcm");
            }
            Require(sceAudioPropagationSourceRender(batchSystem, &batchInfos[0], 1) == 0, "ring wraparound render");
            if (frame == 251) {
                for (std::size_t i = 0; i < outA.size(); ++i) {
                    Require(std::fabs(outA[i] - initialResp[0][i]) <= 1e-5f, "wraparound frame 0 waveform mismatch");
                }
            }
        }
        for (int frame = 1; frame < 4; ++frame) {
            outA.fill(0.0f);
            Require(sceAudioPropagationSourceRender(batchSystem, &batchInfos[0], 1) == 0, "post-wraparound render");
            for (std::size_t i = 0; i < outA.size(); ++i) {
                Require(std::fabs(outA[i] - initialResp[static_cast<std::size_t>(frame)][i]) <= 1e-5f, "post-wraparound waveform mismatch");
            }
        }

        std::array<float, 1024> onesPcm{};
        onesPcm.fill(1.0f);
        struct { const void* data; std::uint32_t size, type, reserved[2]; } recOnes{onesPcm.data(), sizeof(onesPcm), 0, {}};
        const AudioPropagation::Attribute attrOnes{4, 0, &recOnes, 24, 0, 0};
        for (int frame = 0; frame < 4; ++frame) {
            Require(sceAudioPropagationSourceSetAttributes(srcA, &attrOnes, 1) == 0, "prime sustained pcm for ramp-down");
            outA.fill(0.0f);
            Require(sceAudioPropagationSourceRender(batchSystem, &batchInfos[0], 1) == 0, "prime sustained render");
        }
        auto invalidPath = fracPath;
        invalidPath.flags = AudioPropagation::PathInvalid;
        Require(sceAudioPropagationSourceSetAudioPath(pathA, &invalidPath, 0.0f) == 0, "deactivate filtered path");
        Require(sceAudioPropagationSourceSetAttributes(srcA, &attrOnes, 1) == 0, "ramp-down pcm");
        outA.fill(0.0f);
        Require(sceAudioPropagationSourceRender(batchSystem, &batchInfos[0], 1) == 0, "ramp-down render");
        Require(outA[0] > 0.01f && std::fabs(outA[512] - outA[0] * 0.5f) <= 1e-4f && outA[1023] > 0.0f && outA[1023] < outA[0] * 0.01f, "deactivated path ramps linearly toward zero");
        outA.fill(0.0f);
        Require(sceAudioPropagationSourceRender(batchSystem, &batchInfos[0], 1) == 0, "post-ramp-down silent render");
        Require(std::all_of(outA.begin(), outA.end(), [](float v) { return v == 0.0f; }), "deactivated path is silent after ramp-down");

        std::array<float, 1024> tonePcm{};
        for (std::size_t i = 0; i < tonePcm.size(); ++i) tonePcm[i] = std::sin(static_cast<float>(i % 8) * 0.78539816f);
        struct { const void* data; std::uint32_t size, type, reserved[2]; } recTone{tonePcm.data(), sizeof(tonePcm), 0, {}};
        const AudioPropagation::Attribute attrTone{4, 0, &recTone, 24, 0, 0};
        Require(sceAudioPropagationSourceSetAudioPath(pathA, &fracPath, 1.0f) == 0, "reactivate filtered path");
        for (int frame = 0; frame < 6; ++frame) {
            if (frame == 5) Require(sceAudioPropagationSourceSetAudioPath(pathA, &invalidPath, 0.0f) == 0, "deactivate filtered path during a tone");
            Require(sceAudioPropagationSourceSetAttributes(srcA, &attrTone, 1) == 0 && sceAudioPropagationSourceSetAttributes(srcB, &attrTone, 1) == 0, "tone pcm");
            outA.fill(0.0f);
            outB.fill(0.0f);
            Require(sceAudioPropagationSourceRender(batchSystem, batchInfos, 2) == 0, "tone render");
        }
        float tonePeak = 0.0f;
        for (std::size_t i = 0; i < 1024; ++i) tonePeak = std::max(tonePeak, std::fabs(outB[i]));
        Require(tonePeak > 0.0f, "the filtered tone is audible");
        for (std::size_t i = 0; i < 1024; ++i) {
            const float faded = outB[i] * (1.0f - static_cast<float>(i) / 1024.0f);
            Require(std::fabs(outA[i] - faded) <= tonePeak * 0.01f, "a deactivated path fades out with its material filter");
        }

        const auto dryPath = makeThreePoint(registerMat({}), 10.0f, 5.0f, 5.0f);
        const auto shorterPath = makeThreePoint(filteredMat, 10.0f, 5.0f, 0.0f);
        const auto renderPair = [&] {
            Require(sceAudioPropagationSourceSetAttributes(srcA, &attrTone, 1) == 0 && sceAudioPropagationSourceSetAttributes(srcB, &attrTone, 1) == 0, "paired tone input");
            outA.fill(0.0f);
            outB.fill(0.0f);
            Require(sceAudioPropagationSourceRender(batchSystem, batchInfos, 2) == 0, "paired tone render");
        };
        for (const auto* temporary : {&dryPath, &shorterPath}) {
            Require(sceAudioPropagationSourceSetAudioPath(pathA, &fracPath, 1.0f) == 0, "restore filtered path A");
            Require(sceAudioPropagationSourceSetAudioPath(pathB, &fracPath, 1.0f) == 0, "restore filtered path B");
            renderPair();
            renderPair();
            std::array<AudioPropagation::PathEntry, 2> changes{};
            changes[0] = {{AudioPropagation::PathEntryId, AudioPropagation::PathEntrySize}, pathA, temporary, 1.0f, 0};
            changes[1] = {{AudioPropagation::PathEntryId, AudioPropagation::PathEntrySize}, pathA, &fracPath, 0.0f, 0};
            Require(sceAudioPropagationSourceSetAudioPaths(srcA, changes.data(), 2) == 0, "replace then silence the same path");
            Require(sceAudioPropagationSourceSetAudioPath(pathB, &fracPath, 0.0f) == 0, "silence the reference path");
            renderPair();
            Require(std::any_of(outB.begin(), outB.end(), [](float v) { return std::fabs(v) > 0.0f; }), "the reference fade is audible");
            for (std::size_t i = 0; i < outA.size(); ++i) {
                Require(std::fabs(outA[i] - outB[i]) <= 1e-6f, "a superseded path update changed the fade");
            }
        }

        const auto nanPath = makeThreePoint(nanMat, 10.0f, 5.0f, 0.0f);
        Require(sceAudioPropagationSourceSetAudioPath(pathB, &nanPath, 1.0f) == 0, "nan material path");
        outB.fill(0.0f);
        Require(sceAudioPropagationSourceRender(batchSystem, &batchInfos[1], 1) == 0, "nan material render fallback");
        Require(std::any_of(outB.begin(), outB.begin() + 1024, [](float v) { return std::isnan(v); }), "nan absorption propagates through scalar fallback");

        Require(sceAudioPropagationSourceSetAudioPath(pathB, &fracPath, 1.0f) == 0, "restore valid path");
        std::array<float, 1024> extremePcm{};
        extremePcm[0] = 1e30f;
        struct { const void* data; std::uint32_t size, type, reserved[2]; } recExtreme{extremePcm.data(), sizeof(extremePcm), 0, {}};
        const AudioPropagation::Attribute attrExtreme{4, 0, &recExtreme, 24, 0, 0};
        Require(sceAudioPropagationSourceSetAttributes(srcB, &attrExtreme, 1) == 0, "extreme pcm");
        bool sawFiniteLarge = false;
        for (int frame = 0; frame < 4; ++frame) {
            outB.fill(0.0f);
            Require(sceAudioPropagationSourceRender(batchSystem, &batchInfos[1], 1) == 0, "extreme amplitude fallback render");
            for (float v : outB) {
                Require(std::isfinite(v), "extreme amplitude did not overflow in fallback");
                if (std::fabs(v) > 1e27f) sawFiniteLarge = true;
            }
        }
        Require(sawFiniteLarge, "extreme amplitude fallback preserved large finite signal");

        Require(sceAudioPropagationSystemDestroy(batchSystem) == 0, "batch system destroy");
    }

    TestQueryInfo();
    TestMeasuredContracts();
    TestMeasuredListsAndReset();
    TestMeasuredGpuContracts();
    TestMeasuredRenderContracts();
    TestMeasuredRenderExpanded();
    TestSystemStateMemory();

    std::puts("AudioPropagation tests passed");
    return 0;
}
