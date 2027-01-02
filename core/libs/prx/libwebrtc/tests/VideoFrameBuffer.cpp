#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/include/General.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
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
#include <source_location>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "libwebrtc VideoFrameBuffer check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction>
void RequireFault(TAction action, const char* message, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const GuestFaultError& error) {
        Require(std::strstr(error.what(), message) != nullptr && std::strstr(error.what(), "faults on") != nullptr, location);
        return;
    }
    Require(false, location);
}

bool FilledWith(const void* bytes, std::size_t size, unsigned char value) {
    const auto* data = static_cast<const unsigned char*>(bytes);
    for (std::size_t i = 0; i < size; ++i)
        if (data[i] != value) return false;
    return true;
}

struct GuardedPages {
    unsigned char* base = nullptr;
    std::size_t pageSize = 4096;

    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : 4096;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr);
        std::memset(base, 0x5a, pageSize * 2);
        DWORD oldProtect = 0;
        Require(VirtualProtect(base, pageSize, PAGE_READONLY, &oldProtect) != 0);
        Require(VirtualProtect(base + pageSize, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
#else
        const long size = sysconf(_SC_PAGESIZE);
        pageSize = size > 0 ? static_cast<std::size_t>(size) : 4096;
        void* mapped = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        base = static_cast<unsigned char*>(mapped);
        std::memset(base, 0x5a, pageSize * 2);
        Require(mprotect(base, pageSize, PROT_READ) == 0);
        Require(mprotect(base + pageSize, pageSize, PROT_NONE) == 0);
#endif
    }

    ~GuardedPages() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 2);
#endif
    }

    unsigned char* ReadOnly() const { return base; }
    unsigned char* Guard() const { return base + pageSize; }
};

struct FakeBuffer {
    WebRtcVideoFrameBuffer base;
    const void* vtable[16];
    int addRefs = 0;
    std::int32_t type = 0;
    FakeBuffer(void (APS5_VABI* addRef)(const WebRtcVideoFrameBuffer*), std::int32_t (APS5_VABI* typeGetter)(const WebRtcVideoFrameBuffer*), std::int32_t typeValue)
        : base{vtable}, vtable{}, type(typeValue) {
        vtable[0] = reinterpret_cast<const void*>(addRef);
        vtable[4] = reinterpret_cast<const void*>(typeGetter);
    }
};

FakeBuffer* Fake(const WebRtcVideoFrameBuffer* buffer) {
    return reinterpret_cast<FakeBuffer*>(const_cast<WebRtcVideoFrameBuffer*>(buffer));
}

void APS5_VABI CountAddRef(const WebRtcVideoFrameBuffer* buffer) {
    ++Fake(buffer)->addRefs;
}

void APS5_VABI CountAddRefTwice(const WebRtcVideoFrameBuffer* buffer) {
    Fake(buffer)->addRefs += 2;
}

std::int32_t APS5_VABI FieldType(const WebRtcVideoFrameBuffer* buffer) {
    return Fake(buffer)->type;
}

std::int32_t APS5_VABI AlwaysNative(const WebRtcVideoFrameBuffer*) {
    return 0;
}

void TestGetI420() {
    FakeBuffer buffer(CountAddRef, FieldType, 1);
    Require(_ZNK6webrtc19I420BufferInterface7GetI420Ev_nid_postfix(&buffer.base) == &buffer.base);
    Require(buffer.addRefs == 0);
    GuardedPages pages;
    for (const WebRtcVideoFrameBuffer* unreadable : {reinterpret_cast<const WebRtcVideoFrameBuffer*>(0x10), reinterpret_cast<const WebRtcVideoFrameBuffer*>(pages.Guard())}) {
        errno = 71;
        Require(_ZNK6webrtc19I420BufferInterface7GetI420Ev_nid_postfix(unreadable) == unreadable);
        Require(errno == 71);
    }
    WebRtcVideoFrameBuffer unreadableVtable{reinterpret_cast<const void*>(0x10)};
    errno = 71;
    Require(_ZNK6webrtc19I420BufferInterface7GetI420Ev_nid_postfix(&unreadableVtable) == &unreadableVtable);
    Require(errno == 71);
}

void TestToI420() {
    FakeBuffer first(CountAddRef, FieldType, 1);
    FakeBuffer second(CountAddRefTwice, FieldType, 1);
    void* result = nullptr;
    Require(_ZN6webrtc19I420BufferInterface6ToI420Ev_nid_postfix(&result, &first.base) == &result);
    Require(result == &first.base);
    Require(first.addRefs == 1 && second.addRefs == 0);
    void* other = nullptr;
    Require(_ZN6webrtc19I420BufferInterface6ToI420Ev_nid_postfix(&other, &second.base) == &other);
    Require(other == &second.base);
    Require(first.addRefs == 1 && second.addRefs == 2);
}

void TestGetMappedFrameBuffer() {
    FakeBuffer native(CountAddRef, FieldType, 0);
    FakeBuffer overridden(CountAddRef, AlwaysNative, 1);
    const std::int32_t types[] = {0, 1};
    const WebRtcVideoFrameBufferTypes view{types, 2};
    void* result = &native;
    Require(_ZN6webrtc16VideoFrameBuffer20GetMappedFrameBufferEN3rtc9ArrayViewINS0_4TypeELln4711EEE_nid_postfix(&result, &native.base, view) == &result);
    Require(result == nullptr);
    Require(native.addRefs == 0);
    result = &native;
    _ZN6webrtc16VideoFrameBuffer20GetMappedFrameBufferEN3rtc9ArrayViewINS0_4TypeELln4711EEE_nid_postfix(&result, &native.base, WebRtcVideoFrameBufferTypes{nullptr, 0});
    Require(result == nullptr);
    result = &overridden;
    Require(_ZN6webrtc16VideoFrameBuffer20GetMappedFrameBufferEN3rtc9ArrayViewINS0_4TypeELln4711EEE_nid_postfix(&result, &overridden.base, view) == &result);
    Require(result == nullptr);
}

void TestGuestPointerFaults() {
    GuardedPages pages;
    const WebRtcVideoFrameBufferTypes view{nullptr, 0};
    void* result = nullptr;
    for (WebRtcVideoFrameBuffer* unreadable : {reinterpret_cast<WebRtcVideoFrameBuffer*>(0x10), reinterpret_cast<WebRtcVideoFrameBuffer*>(pages.Guard())}) {
        result = nullptr;
        errno = 71;
        RequireFault([&] { _ZN6webrtc19I420BufferInterface6ToI420Ev_nid_postfix(&result, unreadable); }, "I420BufferInterface::ToI420 requires a buffer with AddRef");
        Require(errno == 71 && result == nullptr);
        errno = 71;
        RequireFault([&] { _ZN6webrtc16VideoFrameBuffer20GetMappedFrameBufferEN3rtc9ArrayViewINS0_4TypeELln4711EEE_nid_postfix(&result, unreadable, view); }, "VideoFrameBuffer::GetMappedFrameBuffer requires a buffer with type");
        Require(errno == 71 && result == nullptr);
    }
    for (const void* unreadableVtable : {reinterpret_cast<const void*>(0x10), reinterpret_cast<const void*>(pages.Guard())}) {
        WebRtcVideoFrameBuffer buffer{unreadableVtable};
        result = nullptr;
        errno = 71;
        RequireFault([&] { _ZN6webrtc19I420BufferInterface6ToI420Ev_nid_postfix(&result, &buffer); }, "I420BufferInterface::ToI420 requires a buffer with AddRef");
        Require(errno == 71 && result == nullptr);
        errno = 71;
        RequireFault([&] { _ZN6webrtc16VideoFrameBuffer20GetMappedFrameBufferEN3rtc9ArrayViewINS0_4TypeELln4711EEE_nid_postfix(&result, &buffer, view); }, "VideoFrameBuffer::GetMappedFrameBuffer requires a buffer with type");
        Require(errno == 71 && result == nullptr);
    }
    WebRtcVideoFrameBuffer addRefCrossing{pages.Guard() - 4};
    result = nullptr;
    errno = 71;
    RequireFault([&] { _ZN6webrtc19I420BufferInterface6ToI420Ev_nid_postfix(&result, &addRefCrossing); }, "I420BufferInterface::ToI420 requires a buffer with AddRef");
    Require(errno == 71 && result == nullptr);
    WebRtcVideoFrameBuffer typeCrossing{pages.Guard() - 4 - 4 * sizeof(void*)};
    errno = 71;
    RequireFault([&] { _ZN6webrtc16VideoFrameBuffer20GetMappedFrameBufferEN3rtc9ArrayViewINS0_4TypeELln4711EEE_nid_postfix(&result, &typeCrossing, view); }, "VideoFrameBuffer::GetMappedFrameBuffer requires a buffer with type");
    Require(errno == 71 && result == nullptr);

    auto* const readOnlyResult = reinterpret_cast<void**>(pages.ReadOnly());
    FakeBuffer buffer(CountAddRef, FieldType, 1);
    errno = 71;
    RequireFault([&] { _ZN6webrtc19I420BufferInterface6ToI420Ev_nid_postfix(readOnlyResult, &buffer.base); }, "_ZN6webrtc19I420BufferInterface6ToI420Ev_nid_postfix");
    Require(errno == 71 && buffer.addRefs == 1);
    Require(FilledWith(pages.ReadOnly(), sizeof(void*), 0x5a));
    for (void** unreadableResult : {reinterpret_cast<void**>(0x10), reinterpret_cast<void**>(pages.Guard())}) {
        FakeBuffer resultBuffer(CountAddRef, FieldType, 1);
        errno = 71;
        RequireFault([&] { _ZN6webrtc19I420BufferInterface6ToI420Ev_nid_postfix(unreadableResult, &resultBuffer.base); }, "_ZN6webrtc19I420BufferInterface6ToI420Ev_nid_postfix");
        Require(errno == 71 && resultBuffer.addRefs == 1);
    }
    FakeBuffer native(CountAddRef, FieldType, 0);
    errno = 71;
    RequireFault([&] { _ZN6webrtc16VideoFrameBuffer20GetMappedFrameBufferEN3rtc9ArrayViewINS0_4TypeELln4711EEE_nid_postfix(readOnlyResult, &native.base, view); }, "_ZN6webrtc16VideoFrameBuffer20GetMappedFrameBufferEN3rtc9ArrayViewINS0_4TypeELln4711EEE_nid_postfix");
    Require(errno == 71 && native.addRefs == 0);
    Require(FilledWith(pages.ReadOnly(), sizeof(void*), 0x5a));
    for (void** unreadableResult : {reinterpret_cast<void**>(0x10), reinterpret_cast<void**>(pages.Guard())}) {
        errno = 71;
        RequireFault([&] { _ZN6webrtc16VideoFrameBuffer20GetMappedFrameBufferEN3rtc9ArrayViewINS0_4TypeELln4711EEE_nid_postfix(unreadableResult, &native.base, view); }, "_ZN6webrtc16VideoFrameBuffer20GetMappedFrameBufferEN3rtc9ArrayViewINS0_4TypeELln4711EEE_nid_postfix");
        Require(errno == 71 && native.addRefs == 0);
    }
}

}

int main() {
    TestGetI420();
    TestToI420();
    TestGetMappedFrameBuffer();
    TestGuestPointerFaults();
    return 0;
}
