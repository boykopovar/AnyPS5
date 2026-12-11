#include "prx/libwebrtc/libwebrtc.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "libwebrtc I420Buffer check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction> void RequireInvalidArgument(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    Require(false, location);
}

const std::uint8_t* APS5_VABI BaseDataY(const WebRtcI420Buffer* buffer) {
    return buffer->data;
}

const std::uint8_t* APS5_VABI BaseDataU(const WebRtcI420Buffer* buffer) {
    return buffer->data + buffer->strideY * buffer->height;
}

const std::uint8_t* APS5_VABI BaseDataV(const WebRtcI420Buffer* buffer) {
    return BaseDataU(buffer) + buffer->strideU * ((buffer->height + 1) / 2);
}

std::uint8_t overridePlanes[3];

const std::uint8_t* APS5_VABI DerivedDataY(const WebRtcI420Buffer*) {
    return &overridePlanes[0];
}

const std::uint8_t* APS5_VABI DerivedDataU(const WebRtcI420Buffer*) {
    return &overridePlanes[1];
}

const std::uint8_t* APS5_VABI DerivedDataV(const WebRtcI420Buffer*) {
    return &overridePlanes[2];
}

struct Vtable {
    const void* slots[20];
};

Vtable MakeVtable(const void* dataY, const void* dataU, const void* dataV) {
    Vtable vtable {};
    vtable.slots[17] = dataY;
    vtable.slots[18] = dataU;
    vtable.slots[19] = dataV;
    return vtable;
}

const Vtable i420Vtable = MakeVtable(reinterpret_cast<const void*>(BaseDataY), reinterpret_cast<const void*>(BaseDataU), reinterpret_cast<const void*>(BaseDataV));
const Vtable derivedVtable = MakeVtable(reinterpret_cast<const void*>(DerivedDataY), reinterpret_cast<const void*>(DerivedDataU), reinterpret_cast<const void*>(DerivedDataV));

void Check(std::int32_t width, std::int32_t height, std::int32_t strideY, std::int32_t strideU, std::int32_t strideV) {
    const std::int32_t chromaHeight = (height + 1) / 2;
    std::vector<std::uint8_t> data(static_cast<std::size_t>(strideY * height + (strideU + strideV) * chromaHeight) + 1);
    WebRtcI420Buffer buffer {i420Vtable.slots, width, height, strideY, strideU, strideV, data.data()};
    Require(_ZN6webrtc10I420Buffer12MutableDataYEv_nid_postfix(&buffer) == data.data());
    Require(_ZN6webrtc10I420Buffer12MutableDataUEv_nid_postfix(&buffer) == data.data() + strideY * height);
    Require(_ZN6webrtc10I420Buffer12MutableDataVEv_nid_postfix(&buffer) == data.data() + strideY * height + strideU * chromaHeight);
}

void TestOverriddenGetters() {
    std::vector<std::uint8_t> data(640 * 480 * 3 / 2);
    WebRtcI420Buffer buffer {derivedVtable.slots, 640, 480, 640, 320, 320, data.data()};
    Require(_ZN6webrtc10I420Buffer12MutableDataYEv_nid_postfix(&buffer) == &overridePlanes[0]);
    Require(_ZN6webrtc10I420Buffer12MutableDataUEv_nid_postfix(&buffer) == &overridePlanes[1]);
    Require(_ZN6webrtc10I420Buffer12MutableDataVEv_nid_postfix(&buffer) == &overridePlanes[2]);
}

void TestNullBufferThrows() {
    RequireInvalidArgument([] { _ZN6webrtc10I420Buffer12MutableDataYEv_nid_postfix(nullptr); });
    RequireInvalidArgument([] { _ZN6webrtc10I420Buffer12MutableDataUEv_nid_postfix(nullptr); });
    RequireInvalidArgument([] { _ZN6webrtc10I420Buffer12MutableDataVEv_nid_postfix(nullptr); });
}

struct GuardedPages {
    unsigned char* base = nullptr;
    std::size_t pageSize = 4096;

    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : 4096;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 3, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr);
        DWORD oldProtect = 0;
        Require(VirtualProtect(base, pageSize, PAGE_READONLY, &oldProtect) != 0);
        Require(VirtualProtect(base + pageSize * 2, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
#else
        const long size = sysconf(_SC_PAGESIZE);
        pageSize = size > 0 ? static_cast<std::size_t>(size) : 4096;
        void* mapped = mmap(nullptr, pageSize * 3, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        base = static_cast<unsigned char*>(mapped);
        Require(mprotect(base, pageSize, PROT_READ) == 0);
        Require(mprotect(base + pageSize * 2, pageSize, PROT_NONE) == 0);
#endif
    }

    ~GuardedPages() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 3);
#endif
    }

    unsigned char* ReadOnly() const { return base; }
    unsigned char* Guard() const { return base + pageSize * 2; }
};

void TestGuardedPointers() {
    GuardedPages pages;
    errno = EAGAIN;
    auto* guardBuffer = reinterpret_cast<WebRtcI420Buffer*>(pages.Guard());
    auto* straddlingBuffer = reinterpret_cast<WebRtcI420Buffer*>(pages.Guard() - sizeof(void*) / 2);
    RequireInvalidArgument([&] { _ZN6webrtc10I420Buffer12MutableDataYEv_nid_postfix(guardBuffer); });
    RequireInvalidArgument([&] { _ZN6webrtc10I420Buffer12MutableDataUEv_nid_postfix(straddlingBuffer); });
    RequireInvalidArgument([&] { _ZN6webrtc10I420Buffer12MutableDataVEv_nid_postfix(guardBuffer); });

    WebRtcI420Buffer badVtable{pages.Guard(), 4, 4, 4, 2, 2, nullptr};
    RequireInvalidArgument([&] { _ZN6webrtc10I420Buffer12MutableDataYEv_nid_postfix(&badVtable); });
    RequireInvalidArgument([&] { _ZN6webrtc10I420Buffer12MutableDataUEv_nid_postfix(&badVtable); });
    RequireInvalidArgument([&] { _ZN6webrtc10I420Buffer12MutableDataVEv_nid_postfix(&badVtable); });

    WebRtcI420Buffer straddlingVtable{pages.Guard() - 18 * sizeof(void*), 4, 4, 4, 2, 2, nullptr};
    RequireInvalidArgument([&] { _ZN6webrtc10I420Buffer12MutableDataUEv_nid_postfix(&straddlingVtable); });
    RequireInvalidArgument([&] { _ZN6webrtc10I420Buffer12MutableDataVEv_nid_postfix(&straddlingVtable); });

    const Vtable nullSlotVtable = MakeVtable(nullptr, nullptr, nullptr);
    WebRtcI420Buffer nullSlotBuffer{nullSlotVtable.slots, 4, 4, 4, 2, 2, nullptr};
    RequireInvalidArgument([&] { _ZN6webrtc10I420Buffer12MutableDataYEv_nid_postfix(&nullSlotBuffer); });
    RequireInvalidArgument([&] { _ZN6webrtc10I420Buffer12MutableDataUEv_nid_postfix(&nullSlotBuffer); });
    RequireInvalidArgument([&] { _ZN6webrtc10I420Buffer12MutableDataVEv_nid_postfix(&nullSlotBuffer); });

    const Vtable nonExecVtable = MakeVtable(pages.ReadOnly(), pages.ReadOnly(), pages.ReadOnly());
    WebRtcI420Buffer nonExecBuffer{nonExecVtable.slots, 4, 4, 4, 2, 2, nullptr};
    RequireInvalidArgument([&] { _ZN6webrtc10I420Buffer12MutableDataYEv_nid_postfix(&nonExecBuffer); });
    RequireInvalidArgument([&] { _ZN6webrtc10I420Buffer12MutableDataUEv_nid_postfix(&nonExecBuffer); });
    RequireInvalidArgument([&] { _ZN6webrtc10I420Buffer12MutableDataVEv_nid_postfix(&nonExecBuffer); });
    Require(errno == EAGAIN);
}

}

int main() {
    Check(640, 480, 640, 320, 320);
    Check(641, 361, 641, 321, 321);
    Check(1, 1, 1, 1, 1);
    Check(1920, 1080, 1984, 992, 1000);
    Check(0, 0, 0, 0, 0);
    TestOverriddenGetters();
    TestNullBufferThrows();
    TestGuardedPointers();
    return 0;
}
