#include "prx/libSceAudioOut/include/AudioOut2.hpp"
#include "prx/libSceAudioOut/include/InventoryExports.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <vector>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int audioOut2ErrorInvalidParam = static_cast<int>(0x80268001);
constexpr int audioOut2ErrorInvalidArgument = static_cast<int>(0x80260502);
constexpr int audioOut2ErrorInvalidHandle = static_cast<int>(0x80268001);

void Require(bool condition, const std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "Require failed at line %u\n", static_cast<unsigned>(location.line()));
        std::fflush(stderr);
        std::abort();
    }
}

void TestAudioOut2Set3DLatencyValidation() {
    for (const std::uint32_t output : {0u, 1u, 2u}) {
        Require(sceAudioOut2Set3DLatency(0, output) == 0);
    }
    for (const std::uint32_t output : {3u, 4u, 10u, 100u, 0xFFFFFFFFu}) {
        Require(sceAudioOut2Set3DLatency(0, output) == audioOut2ErrorInvalidParam);
    }

    Require(sceAudioOut2Set3DLatency(0xFF, 0) == audioOut2ErrorInvalidParam);
    Require(sceAudioOut2Set3DLatency(255, 0) == audioOut2ErrorInvalidParam);
    Require(sceAudioOut2Set3DLatency(0xFF, 1) == 0);
    Require(sceAudioOut2Set3DLatency(255, 1) == 0);
    Require(sceAudioOut2Set3DLatency(0xFF, 2) == 0);
    Require(sceAudioOut2Set3DLatency(255, 2) == 0);
    for (const std::uint32_t output : {3u, 4u, 10u, 100u, 0xFFFFFFFFu}) {
        Require(sceAudioOut2Set3DLatency(0xFF, output) == audioOut2ErrorInvalidParam);
        Require(sceAudioOut2Set3DLatency(255, output) == audioOut2ErrorInvalidParam);
    }

    for (const int badUserId : {-100, -1, 1, 2, 10, 50, 254, 256, 1000, 0x10000000}) {
        for (const std::uint32_t output : {0u, 1u, 2u, 3u, 10u}) {
            Require(sceAudioOut2Set3DLatency(badUserId, output) == audioOut2ErrorInvalidParam);
        }
    }
}

void TestAudioOut2LoPortSetAttributesExAndPortAttributes() {
    AudioOut2ContextParam ctxParams{};
    Require(sceAudioOut2ContextResetParam(&ctxParams) == 0);

    size_t memorySize = 0;
    Require(sceAudioOut2ContextQueryMemory(&ctxParams, &memorySize) == 0);
    Require(memorySize > 0);

    std::vector<std::uint8_t> contextBuffer(memorySize);
    AudioOut2ContextHandle ctx = 0;
    Require(sceAudioOut2ContextCreate(&ctxParams, contextBuffer.data(), memorySize, &ctx) == 0);
    Require(ctx != 0);

    AudioOut2PortParam portParams{};
    portParams.port_type = 0;
    portParams.data_format = 0x200;
    portParams.sampling_freq = 48000;
    AudioOut2PortHandle port = 0;
    Require(sceAudioOut2PortCreate(ctx, &portParams, &port) == 0);
    Require(port != 0);

    for (const AudioOut2PortHandle badHandle : {0ULL, 999ULL, 0xFFFFFFFFFFFFFFFFULL}) {
        Require(sceAudioOut2LoPortSetAttributesEx(badHandle, nullptr, 0) == audioOut2ErrorInvalidHandle);
        Require(sceAudioOut2PortSetAttributes(badHandle, nullptr, 0) == audioOut2ErrorInvalidHandle);
        Require(sceAudioOut2PortSetAttributesEx(badHandle, nullptr, 0) == audioOut2ErrorInvalidHandle);
    }

    Require(sceAudioOut2LoPortSetAttributesEx(port, nullptr, 1) == audioOut2ErrorInvalidParam);
    Require(sceAudioOut2PortSetAttributes(port, nullptr, 1) == audioOut2ErrorInvalidParam);
    Require(sceAudioOut2PortSetAttributesEx(port, nullptr, 1) == audioOut2ErrorInvalidParam);
    Require(sceAudioOut2LoPortSetAttributesEx(port, nullptr, 4) == audioOut2ErrorInvalidParam);
    Require(sceAudioOut2PortSetAttributes(port, nullptr, 4) == audioOut2ErrorInvalidParam);
    Require(sceAudioOut2PortSetAttributesEx(port, nullptr, 4) == audioOut2ErrorInvalidParam);

    Require(sceAudioOut2LoPortSetAttributesEx(port, nullptr, 0) == audioOut2ErrorInvalidParam);
    Require(sceAudioOut2PortSetAttributes(port, nullptr, 0) == audioOut2ErrorInvalidParam);
    Require(sceAudioOut2PortSetAttributesEx(port, nullptr, 0) == audioOut2ErrorInvalidParam);

    float volume[2] = {1.0f, 0.5f};
    AudioOut2Attribute attrVol{};
    attrVol.attribute_id = 1;
    attrVol.value = volume;
    attrVol.value_size = sizeof(volume);

    Require(sceAudioOut2LoPortSetAttributesEx(port, &attrVol, 0) == audioOut2ErrorInvalidParam);
    Require(sceAudioOut2PortSetAttributes(port, &attrVol, 0) == audioOut2ErrorInvalidParam);
    Require(sceAudioOut2PortSetAttributesEx(port, &attrVol, 0) == audioOut2ErrorInvalidParam);
    Require(sceAudioOut2LoPortSetAttributesEx(port, &attrVol, 1) == 0);

    float queryVolume[2] = {0.0f, 0.0f};
    AudioOut2Attribute getAttr{};
    getAttr.attribute_id = 1;
    getAttr.value = queryVolume;
    getAttr.value_size = sizeof(queryVolume);
    Require(sceAudioOut2LoPortGetAttributes(port, &getAttr, 1) == 0);
    Require(queryVolume[0] == 1.0f && queryVolume[1] == 0.5f);

    float newVolume[2] = {0.25f, 0.75f};
    attrVol.value = newVolume;
    Require(sceAudioOut2PortSetAttributes(port, &attrVol, 1) == 0);
    Require(sceAudioOut2LoPortGetAttributes(port, &getAttr, 1) == 0);
    Require(queryVolume[0] == 0.25f && queryVolume[1] == 0.75f);

    float exVolume[2] = {0.125f, 0.875f};
    attrVol.value = exVolume;
    Require(sceAudioOut2PortSetAttributesEx(port, &attrVol, 1) == 0);
    Require(sceAudioOut2LoPortGetAttributes(port, &getAttr, 1) == 0);
    Require(queryVolume[0] == 0.125f && queryVolume[1] == 0.875f);

    std::vector<float> pcm(256 * 2, 0.0f);
    void* pcmPtr = pcm.data();
    AudioOut2Attribute attrData{};
    attrData.attribute_id = 0;
    attrData.value = &pcmPtr;
    attrData.value_size = sizeof(pcmPtr);
    Require(sceAudioOut2LoPortSetAttributesEx(port, &attrData, 1) == 0);

    const std::uint32_t checkerValue = 1;
    AudioOut2Attribute checker{};
    checker.value = &checkerValue;
    checker.value_size = sizeof(checkerValue);
    for (const std::uint32_t accepted : {0x0du, 0x20u, 0x36u}) {
        checker.attribute_id = accepted;
        Require(sceAudioOut2PortSetAttributes(port, &checker, 1) == 0);
        Require(sceAudioOut2PortSetAttributesEx(port, &checker, 1) == 0);
    }
    for (const std::uint32_t extendedOnly : {0x37u, 0x38u, 0x39u}) {
        checker.attribute_id = extendedOnly;
        Require(sceAudioOut2PortSetAttributes(port, &checker, 1) == audioOut2ErrorInvalidParam);
        Require(sceAudioOut2LoPortSetAttributes(port, &checker, 1) == audioOut2ErrorInvalidParam);
        Require(sceAudioOut2PortSetAttributesEx(port, &checker, 1) == 0);
        Require(sceAudioOut2LoPortSetAttributesEx(port, &checker, 1) == audioOut2ErrorInvalidParam);
    }
    for (const std::uint32_t rejected : {0x0eu, 0x1fu, 0x3au}) {
        checker.attribute_id = rejected;
        Require(sceAudioOut2PortSetAttributes(port, &checker, 1) == audioOut2ErrorInvalidParam);
        Require(sceAudioOut2PortSetAttributesEx(port, &checker, 1) == audioOut2ErrorInvalidParam);
    }
    checker.attribute_id = 6;
    checker.value = nullptr;
    Require(sceAudioOut2PortSetAttributes(port, &checker, 1) == 0);
    Require(sceAudioOut2PortSetAttributesEx(port, &checker, 1) == 0);
    for (const std::uint32_t needsValue : {0u, 1u, 2u, 3u, 5u, 8u, 0x36u, 0x37u}) {
        checker.attribute_id = needsValue;
        Require(sceAudioOut2PortSetAttributesEx(port, &checker, 1) == audioOut2ErrorInvalidParam);
    }
    errno = 73;
    Require(sceAudioOut2PortSetAttributes(port, reinterpret_cast<const AudioOut2Attribute*>(std::uintptr_t{0x10}), 1) == audioOut2ErrorInvalidArgument);
    Require(errno == 73);
    float orderingBefore[2] = {0.25f, 0.75f};
    float orderingAfter[2] = {0.5f, 0.5f};
    AudioOut2Attribute orderingVolume{};
    orderingVolume.attribute_id = 1;
    orderingVolume.value = orderingBefore;
    orderingVolume.value_size = sizeof(orderingBefore);
    Require(sceAudioOut2PortSetAttributes(port, &orderingVolume, 1) == 0);
    AudioOut2Attribute orderingPair[2]{};
    orderingPair[0].attribute_id = 1;
    orderingPair[0].value = orderingAfter;
    orderingPair[0].value_size = sizeof(orderingAfter);
    orderingPair[1].attribute_id = 0x3a;
    orderingPair[1].value = &checkerValue;
    orderingPair[1].value_size = sizeof(checkerValue);
    Require(sceAudioOut2PortSetAttributes(port, orderingPair, 2) == audioOut2ErrorInvalidParam);
    queryVolume[0] = 0.0f;
    queryVolume[1] = 0.0f;
    Require(sceAudioOut2LoPortGetAttributes(port, &getAttr, 1) == 0 && queryVolume[0] == 0.25f && queryVolume[1] == 0.75f);

    Require(sceAudioOut2PortDestroy(port) == 0);
    Require(sceAudioOut2ContextDestroy(ctx) == 0);

    Require(sceAudioOut2LoPortSetAttributesEx(port, &attrVol, 1) == audioOut2ErrorInvalidHandle);
    Require(sceAudioOut2PortSetAttributes(port, &attrVol, 1) == audioOut2ErrorInvalidHandle);
    Require(sceAudioOut2PortSetAttributesEx(port, &attrVol, 1) == audioOut2ErrorInvalidHandle);
}

void TestAudioOut2ContextGuestRecords() {
    auto* const unmappedAttributes = reinterpret_cast<const AudioOut2Attribute*>(std::uintptr_t{0x10});
    size_t memorySize = 0;
    AudioOut2ContextParam ctxParams{};
    Require(sceAudioOut2ContextResetParam(&ctxParams) == 0);
    Require(sceAudioOut2ContextQueryMemory(&ctxParams, &memorySize) == 0 && memorySize > 0);
    std::vector<std::uint8_t> contextBuffer(memorySize);
    AudioOut2ContextHandle ctx = 0;
    Require(sceAudioOut2ContextCreate(&ctxParams, contextBuffer.data(), memorySize, &ctx) == 0);
    Require(sceAudioOut2ContextSetAttributes(ctx, unmappedAttributes, 1) == audioOut2ErrorInvalidParam);
    AudioOut2Attribute attribute{};
    attribute.attribute_id = 1;
    Require(sceAudioOut2ContextSetAttributes(ctx, &attribute, 1) == 0);
    attribute.attribute_id = 0x100;
    Require(sceAudioOut2ContextSetAttributes(ctx, &attribute, 1) == audioOut2ErrorInvalidParam);
    Require(sceAudioOut2ContextDestroy(ctx) == 0);
}

std::size_t PageSize() {
#ifdef _WIN32
    return 4096;
#else
    const long page = sysconf(_SC_PAGESIZE);
    return page > 0 ? static_cast<std::size_t>(page) : 4096;
#endif
}

void* AllocatePage(bool readable, bool writable) {
#ifdef _WIN32
    DWORD protect = PAGE_NOACCESS;
    if (writable) protect = PAGE_READWRITE;
    else if (readable) protect = PAGE_READONLY;
    return VirtualAlloc(nullptr, PageSize(), MEM_COMMIT | MEM_RESERVE, protect);
#else
    int protect = PROT_NONE;
    if (writable) protect = PROT_READ | PROT_WRITE;
    else if (readable) protect = PROT_READ;
    void* page = mmap(nullptr, PageSize(), protect, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return page == MAP_FAILED ? nullptr : page;
#endif
}

void FreePage(void* page) {
#ifdef _WIN32
    VirtualFree(page, 0, MEM_RELEASE);
#else
    munmap(page, PageSize());
#endif
}

void TestAudioOut2LoContextGuestPointers() {
    constexpr std::size_t sizeSentinel = 0x5A5A5A5A;
    constexpr AudioOut2ContextHandle handleSentinel = 0x6B6B6B6B6B6B6B6BULL;
    Require(sceAudioOut2LoInit() == 0);

    void* const unreadable = AllocatePage(false, false);
    Require(unreadable != nullptr);
    const auto* const badParams = static_cast<const AudioOut2ContextParam*>(unreadable);
    std::size_t size = sizeSentinel;
    errno = 73;
    Require(sceAudioOut2LoContextQueryMemory(badParams, &size) == audioOut2ErrorInvalidParam);
    Require(size == sizeSentinel && errno == 73);
    errno = 73;
    Require(sceAudioOut2LoContextQueryMemoryEx(badParams, nullptr, &size) == audioOut2ErrorInvalidParam);
    Require(size == sizeSentinel && errno == 73);
    AudioOut2ContextHandle context = handleSentinel;
    std::vector<std::uint8_t> scratch(0x20000);
    errno = 73;
    Require(sceAudioOut2LoContextCreate(badParams, scratch.data(), scratch.size(), &context) == audioOut2ErrorInvalidParam);
    Require(context == static_cast<AudioOut2ContextHandle>(-1) && errno == 73);
    context = handleSentinel;
    errno = 73;
    Require(sceAudioOut2LoContextCreateEx(badParams, nullptr, scratch.data(), scratch.size(), &context) == audioOut2ErrorInvalidParam);
    Require(context == static_cast<AudioOut2ContextHandle>(-1) && errno == 73);
    FreePage(unreadable);

    const auto* const unmapped = reinterpret_cast<const AudioOut2ContextParam*>(std::uintptr_t{0x10});
    size = sizeSentinel;
    errno = 61;
    Require(sceAudioOut2LoContextQueryMemory(unmapped, &size) == audioOut2ErrorInvalidParam);
    Require(size == sizeSentinel && errno == 61);

    AudioOut2ContextParam params{};
    Require(sceAudioOut2ContextResetParam(&params) == 0);
    void* const unreadableExtension = AllocatePage(false, false);
    Require(unreadableExtension != nullptr);
    size = sizeSentinel;
    errno = 73;
    Require(sceAudioOut2LoContextQueryMemoryEx(&params, unreadableExtension, &size) == audioOut2ErrorInvalidParam);
    Require(size == sizeSentinel && errno == 73);
    context = handleSentinel;
    errno = 73;
    Require(sceAudioOut2LoContextCreateEx(&params, unreadableExtension, scratch.data(), scratch.size(), &context) == audioOut2ErrorInvalidParam);
    Require(context == static_cast<AudioOut2ContextHandle>(-1) && errno == 73);
    FreePage(unreadableExtension);

    size = 0;
    Require(sceAudioOut2LoContextQueryMemory(&params, &size) == 0 && size == 0x5b1c);
    Require(sceAudioOut2LoContextQueryMemoryEx(&params, nullptr, &size) == 0 && size == 0x5b1c);
    std::vector<std::uint8_t> buffer(size);
    void* const readOnly = AllocatePage(true, false);
    Require(readOnly != nullptr);
    auto* const unwritable = static_cast<AudioOut2ContextHandle*>(readOnly);
    errno = 73;
    Require(sceAudioOut2LoContextCreate(&params, buffer.data(), buffer.size(), unwritable) == audioOut2ErrorInvalidParam);
    Require(errno == 73);
    errno = 73;
    Require(sceAudioOut2LoContextCreateEx(&params, nullptr, buffer.data(), buffer.size(), unwritable) == audioOut2ErrorInvalidParam);
    Require(errno == 73);
    FreePage(readOnly);

    context = 0;
    Require(sceAudioOut2LoContextCreate(&params, buffer.data(), buffer.size(), &context) == 0);
    Require(context != 0 && context != static_cast<AudioOut2ContextHandle>(-1));
    Require(sceAudioOut2LoContextDestroy(context) == 0);
    const std::uint32_t extension[2] = {0, 0};
    std::size_t exSize = 0;
    Require(sceAudioOut2LoContextQueryMemoryEx(&params, extension, &exSize) == 0 && exSize != 0);
    std::vector<std::uint8_t> exBuffer(exSize);
    context = 0;
    Require(sceAudioOut2LoContextCreateEx(&params, extension, exBuffer.data(), exBuffer.size(), &context) == 0);
    Require(context != 0 && context != static_cast<AudioOut2ContextHandle>(-1));
    Require(sceAudioOut2LoContextDestroy(context) == 0);
}

} // namespace

int main() {
    Require(sceAudioOut2Initialize() == 0 || sceAudioOut2Initialize() == static_cast<int>(0x80268004));

    TestAudioOut2Set3DLatencyValidation();
    TestAudioOut2LoPortSetAttributesExAndPortAttributes();
    TestAudioOut2ContextGuestRecords();
    TestAudioOut2LoContextGuestPointers();

    LibcRunShutdown_nid_postfix();
    return 0;
}
