#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/libc.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <stdexcept>
#include <unordered_map>

namespace {

std::unordered_map<void*, std::size_t> allocations;
std::size_t allocated = 0;
std::size_t freed = 0;

void Require(bool condition) {
    if (!condition) throw std::runtime_error("CodecSpecificInfo assertion failed");
}

struct GuardedPage {
    void* base = nullptr;
    std::size_t size = 0;

    GuardedPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        base = VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
#else
        size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        base = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (base == MAP_FAILED) base = nullptr;
#endif
        Require(base != nullptr);
    }

    ~GuardedPage() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, size);
#endif
    }

    GuardedPage(const GuardedPage&) = delete;
    GuardedPage& operator=(const GuardedPage&) = delete;

    template<typename T> T* As() const { return static_cast<T*>(base); }

    void SetReadOnly() const {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(base, size, PAGE_READONLY, &previous) != 0);
#else
        Require(mprotect(base, size, PROT_READ) == 0);
#endif
    }

    void SetInaccessible() const {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(base, size, PAGE_NOACCESS, &previous) != 0);
#else
        Require(mprotect(base, size, PROT_NONE) == 0);
#endif
    }
};

void* APS5_VABI Allocate_nid_no_patch(std::size_t size) {
    auto* pointer = std::malloc(size);
    if (pointer) {
        allocations.emplace(pointer, size);
        ++allocated;
        std::memset(pointer, 0xa5, size);
    }
    return pointer;
}

void APS5_VABI Free_nid_no_patch(void* pointer) {
    Require(allocations.erase(pointer) == 1);
    ++freed;
    std::free(pointer);
}

void* APS5_VABI Calloc_nid_no_patch(std::size_t count, std::size_t size) { return std::calloc(count, size); }
void* APS5_VABI Reallocate_nid_no_patch(void* pointer, std::size_t size) { return std::realloc(pointer, size); }
void* APS5_VABI Align_nid_no_patch(std::size_t, std::size_t size) { return Allocate_nid_no_patch(size); }
void* APS5_VABI Realign_nid_no_patch(void* pointer, std::size_t size, std::size_t) { return Reallocate_nid_no_patch(pointer, size); }
int APS5_VABI PosixAlign_nid_no_patch(void** pointer, std::size_t alignment, std::size_t size) {
    *pointer = Align_nid_no_patch(alignment, size);
    return *pointer ? 0 : 12;
}

template<std::size_t TInlineBytes>
void Allocate(WebRtcInlinedVector<TInlineBytes>& vector, std::size_t size, std::size_t bytes) {
    vector.metadata = (size << 1) | 1;
    vector.allocated.data = _Znwm_nid_postfix(bytes);
    vector.allocated.capacity = size;
}

template<std::size_t TInlineBytes>
void Inline(WebRtcInlinedVector<TInlineBytes>& vector, std::size_t size) {
    vector.metadata = size << 1;
    std::memset(vector.inlined, 0x5a, sizeof(vector.inlined));
}

void Construct(WebRtcCodecSpecificInfo& info) {
    std::memset(&info, 0xa5, sizeof(info));
    _ZN6webrtc17CodecSpecificInfoC1Ev_nid_postfix(&info);
}

template <typename Call>
void RequireInvalidArgumentKeepingErrno(Call call) {
    errno = 71;
    try {
        call();
    } catch (const std::invalid_argument&) {
        Require(errno == 71);
        return;
    }
    Require(false);
}

void RequireTemplateDestructorThrows(WebRtcFrameDependencyTemplate* templates) {
    WebRtcCodecSpecificInfo info;
    Construct(info);
    info.hasTemplateStructure = true;
    std::memset(&info.templateStructure, 0, sizeof(info.templateStructure));
    info.templateStructure.templatesBegin = templates;
    info.templateStructure.templatesEnd = templates + 1;
    info.templateStructure.templatesCapacity = templates + 1;
    RequireInvalidArgumentKeepingErrno([&] { _ZN6webrtc17CodecSpecificInfoD1Ev_nid_postfix(&info); });
    info.hasTemplateStructure = false;
    _ZN6webrtc17CodecSpecificInfoD1Ev_nid_postfix(&info);
}

void TestConstructorGuards() {
    RequireInvalidArgumentKeepingErrno([] { _ZN6webrtc17CodecSpecificInfoC1Ev_nid_postfix(reinterpret_cast<WebRtcCodecSpecificInfo*>(static_cast<std::uintptr_t>(0x10))); });
    GuardedPage guard;
    guard.SetInaccessible();
    RequireInvalidArgumentKeepingErrno([&] { _ZN6webrtc17CodecSpecificInfoC1Ev_nid_postfix(guard.As<WebRtcCodecSpecificInfo>()); });
    GuardedPage readOnly;
    std::memset(readOnly.As<WebRtcCodecSpecificInfo>(), 0xa5, sizeof(WebRtcCodecSpecificInfo));
    const WebRtcCodecSpecificInfo saved = *readOnly.As<WebRtcCodecSpecificInfo>();
    readOnly.SetReadOnly();
    RequireInvalidArgumentKeepingErrno([&] { _ZN6webrtc17CodecSpecificInfoC1Ev_nid_postfix(readOnly.As<WebRtcCodecSpecificInfo>()); });
    Require(std::memcmp(readOnly.As<void>(), &saved, sizeof(saved)) == 0);
}

void TestDestructorGuards() {
    RequireInvalidArgumentKeepingErrno([] { _ZN6webrtc17CodecSpecificInfoD1Ev_nid_postfix(reinterpret_cast<WebRtcCodecSpecificInfo*>(static_cast<std::uintptr_t>(0x10))); });
    GuardedPage guard;
    guard.SetInaccessible();
    RequireInvalidArgumentKeepingErrno([&] { _ZN6webrtc17CodecSpecificInfoD1Ev_nid_postfix(guard.As<WebRtcCodecSpecificInfo>()); });
    RequireTemplateDestructorThrows(reinterpret_cast<WebRtcFrameDependencyTemplate*>(static_cast<std::uintptr_t>(0x10)));
    RequireTemplateDestructorThrows(guard.As<WebRtcFrameDependencyTemplate>());
    Require(allocated == freed && allocations.empty());
}

void TestDefault() {
    WebRtcCodecSpecificInfo info;
    Construct(info);
    Require(info.codecType == 0 && info.endOfPicture);
    for (auto byte : info.codecSpecific) Require(byte == 0);
    Require(!info.hasGenericFrameInfo && !info.hasTemplateStructure);
    Require(!info.hasScalabilityMode && !info.hasFrameInstrumentationData);
    _ZN6webrtc17CodecSpecificInfoD1Ev_nid_postfix(&info);
    Require(allocated == 0 && freed == 0);
    bool threw = false;
    try { _ZN6webrtc17CodecSpecificInfoC1Ev_nid_postfix(nullptr); }
    catch (const std::invalid_argument&) { threw = true; }
    Require(threw);
}

void FillGenericFrameInfo(WebRtcGenericFrameInfo& info) {
    Allocate(info.frameDependency.decodeTargetIndications, 12, 12 * 4);
    Inline(info.frameDependency.frameDiffs, 2);
    Allocate(info.frameDependency.chainDiffs, 5, 5 * 4);
    Allocate(info.encoderBuffers, 9, 9 * 8);
    info.partOfChain.begin = static_cast<std::uint64_t*>(_Znwm_nid_postfix(8));
    info.partOfChain.size = 3;
    info.partOfChain.capacity = 1;
    info.activeDecodeTargets = 0xffffffffu;
}

void FillTemplateStructure(WebRtcFrameDependencyStructure& structure) {
    Allocate(structure.decodeTargetProtectedByChain, 11, 11 * 4);
    Inline(structure.resolutions, 1);
    structure.templatesBegin = static_cast<WebRtcFrameDependencyTemplate*>(_Znwm_nid_postfix(3 * sizeof(WebRtcFrameDependencyTemplate)));
    structure.templatesEnd = structure.templatesBegin + 2;
    structure.templatesCapacity = structure.templatesBegin + 3;
    auto& first = structure.templatesBegin[0];
    Inline(first.decodeTargetIndications, 3);
    Allocate(first.frameDiffs, 6, 6 * 4);
    Inline(first.chainDiffs, 0);
    auto& second = structure.templatesBegin[1];
    Inline(second.decodeTargetIndications, 1);
    Inline(second.frameDiffs, 1);
    Inline(second.chainDiffs, 1);
}

void FillInstrumentationData(WebRtcFrameInstrumentationVariant& variant) {
    variant.index = WebRtcFrameInstrumentationDataIndex;
    variant.data.sequenceIndex = 7;
    variant.data.sampleValuesBegin = static_cast<double*>(_Znwm_nid_postfix(4 * sizeof(double)));
    variant.data.sampleValuesEnd = variant.data.sampleValuesBegin + 3;
    variant.data.sampleValuesCapacity = variant.data.sampleValuesBegin + 4;
}

void ExpectThrow(WebRtcCodecSpecificInfo* info) {
    bool threw = false;
    try { _ZN6webrtc17CodecSpecificInfoD1Ev_nid_postfix(info); }
    catch (const std::invalid_argument&) { threw = true; }
    Require(threw);
}

void TestDestructor() {
    WebRtcCodecSpecificInfo info;
    Construct(info);
    info.hasGenericFrameInfo = true;
    FillGenericFrameInfo(info.genericFrameInfo);
    info.hasTemplateStructure = true;
    FillTemplateStructure(info.templateStructure);
    info.hasScalabilityMode = true;
    info.scalabilityMode = 3;
    info.hasFrameInstrumentationData = true;
    FillInstrumentationData(info.frameInstrumentationData);
    Require(allocated == 8);
    _ZN6webrtc17CodecSpecificInfoD1Ev_nid_postfix(&info);
    Require(freed == 8 && allocations.empty());

    for (auto index : {WebRtcFrameInstrumentationSyncIndex, WebRtcFrameInstrumentationValueless}) {
        Construct(info);
        info.hasFrameInstrumentationData = true;
        info.frameInstrumentationData.index = index;
        info.frameInstrumentationData.sync = {3, true};
        _ZN6webrtc17CodecSpecificInfoD1Ev_nid_postfix(&info);
        Require(freed == 8);
    }

    Construct(info);
    info.hasFrameInstrumentationData = true;
    FillInstrumentationData(info.frameInstrumentationData);
    info.hasTemplateStructure = true;
    FillTemplateStructure(info.templateStructure);
    const auto before = allocations.size();
    info.frameInstrumentationData.index = 2;
    ExpectThrow(&info);
    info.frameInstrumentationData.index = WebRtcFrameInstrumentationDataIndex;
    auto* end = info.templateStructure.templatesEnd;
    info.templateStructure.templatesEnd = info.templateStructure.templatesCapacity + 1;
    ExpectThrow(&info);
    info.templateStructure.templatesEnd = end;
    auto* samples = info.frameInstrumentationData.data.sampleValuesEnd;
    info.frameInstrumentationData.data.sampleValuesEnd = info.frameInstrumentationData.data.sampleValuesBegin - 1;
    ExpectThrow(&info);
    info.frameInstrumentationData.data.sampleValuesEnd = samples;
    Require(allocations.size() == before);
    _ZN6webrtc17CodecSpecificInfoD1Ev_nid_postfix(&info);
    Require(allocations.empty());

    Construct(info);
    info.hasTemplateStructure = true;
    std::memset(&info.templateStructure, 0, sizeof(info.templateStructure));
    info.hasGenericFrameInfo = true;
    std::memset(&info.genericFrameInfo, 0, sizeof(info.genericFrameInfo));
    _ZN6webrtc17CodecSpecificInfoD1Ev_nid_postfix(&info);
    ExpectThrow(nullptr);
}

}

int main(int argc, char** argv) {
    void* api[10] = {reinterpret_cast<void*>(&Allocate_nid_no_patch), reinterpret_cast<void*>(&Free_nid_no_patch),
        reinterpret_cast<void*>(&Calloc_nid_no_patch), reinterpret_cast<void*>(&Reallocate_nid_no_patch),
        reinterpret_cast<void*>(&Align_nid_no_patch), reinterpret_cast<void*>(&Realign_nid_no_patch), reinterpret_cast<void*>(&PosixAlign_nid_no_patch)};
    ApplicationHeapRegister_nid_no_patch(api);
    try {
        Require(argc == 2);
        if (std::strcmp(argv[1], "default") == 0) {
            TestDefault();
            TestConstructorGuards();
        } else if (std::strcmp(argv[1], "destructor") == 0) {
            TestDestructor();
            TestDestructorGuards();
        } else {
            Require(false);
        }
        Require(allocations.empty() && allocated == freed);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "CodecSpecificInfo exception: %s\n", error.what());
        return 1;
    }
}
