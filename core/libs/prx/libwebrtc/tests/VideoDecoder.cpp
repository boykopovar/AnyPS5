#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/GuestStringStorage.hpp"
#include "prx/libc/include/General.hpp"

#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <string>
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

namespace {

void* lastFreed = nullptr;
void* lastAllocated = nullptr;

void* APS5_VABI TestAllocate(std::size_t size) { return lastAllocated = std::malloc(size); }
void APS5_VABI TestFree(void* pointer) { lastFreed = pointer; std::free(pointer); }
void* APS5_VABI TestCalloc(std::size_t count, std::size_t size) { return std::calloc(count, size); }
void* APS5_VABI TestReallocate(void* pointer, std::size_t size) { return std::realloc(pointer, size); }
void* APS5_VABI TestAlign(std::size_t, std::size_t size) { return std::malloc(size); }
void* APS5_VABI TestRealign(void* pointer, std::size_t size, std::size_t) { return std::realloc(pointer, size); }
int APS5_VABI TestPosixAlign(void** pointer, std::size_t, std::size_t size) {
    *pointer = std::malloc(size);
    return *pointer ? 0 : 12;
}

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "libwebrtc VideoDecoder check failed at line %u\n", location.line());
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

template<typename TAction>
void RequireGuestFault(TAction action, const char* expected, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const GuestFaultError& error) {
        const char* message = error.what();
        Require(std::strstr(message, expected) != nullptr && std::strstr(message, "faults on") != nullptr, location);
        return;
    }
    Require(false, location);
}

enum class Access { ReadOnly, None };

class HostPage {
public:
    explicit HostPage(Access access) {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        page = VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        Require(page != nullptr);
        std::memset(page, 0x5A, size);
        DWORD previous = 0;
        const DWORD mode = access == Access::ReadOnly ? PAGE_READONLY : PAGE_NOACCESS;
        Require(VirtualProtect(page, size, mode, &previous) != 0);
#else
        size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        page = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(page != MAP_FAILED);
        std::memset(page, 0x5A, size);
        const int mode = access == Access::ReadOnly ? PROT_READ : PROT_NONE;
        Require(mprotect(page, size, mode) == 0);
#endif
    }

    ~HostPage() {
#ifdef _WIN32
        VirtualFree(page, 0, MEM_RELEASE);
#else
        munmap(page, size);
#endif
    }

    HostPage(const HostPage&) = delete;
    HostPage& operator=(const HostPage&) = delete;

    void* Get() const { return page; }

private:
    void* page = nullptr;
    std::size_t size = 0;
};

struct FakeDecoder {
    const void* const* vtable;
    const char* name;
    const void* asked;
};

const char* APS5_VABI ImplementationName(const WebRtcVideoDecoder* decoder) {
    auto* fake = reinterpret_cast<FakeDecoder*>(const_cast<WebRtcVideoDecoder*>(decoder));
    fake->asked = decoder;
    return fake->name;
}

std::array<const void*, 9> Vtable() {
    std::array<const void*, 9> vtable {};
    vtable[8] = reinterpret_cast<const void*>(&ImplementationName);
    return vtable;
}

WebRtcVideoDecoderInfo Filled() {
    WebRtcVideoDecoderInfo info;
    std::memset(&info, 0xA5, sizeof(info));
    info.isHardwareAccelerated = true;
    return info;
}

WebRtcVideoDecoderInfo* GetDecoderInfo(WebRtcVideoDecoderInfo* info, FakeDecoder& fake) {
    return _ZNK6webrtc12VideoDecoder14GetDecoderInfoEv_nid_postfix(info, reinterpret_cast<const WebRtcVideoDecoder*>(&fake));
}

void TestInlineName() {
    const auto vtable = Vtable();
    for (const char* name : {"unknown", "", "libvpx-vp9-1234"}) {
        FakeDecoder fake {vtable.data(), name, nullptr};
        WebRtcVideoDecoderInfo info = Filled();
        Require(GetDecoderInfo(&info, fake) == &info);
        Require(fake.asked == &fake);
        Require(info.implementationName.reserved == 0 && info.implementationName.size == std::strlen(name));
        Require(info.implementationName.capacity == 15 && std::strcmp(info.implementationName.buffer, name) == 0);
        Require(!info.isHardwareAccelerated);
    }
}

void TestHeapName() {
    const auto vtable = Vtable();
    const std::string name = "libvpx-vp9-12345";
    FakeDecoder fake {vtable.data(), name.c_str(), nullptr};
    WebRtcVideoDecoderInfo info = Filled();
    GetDecoderInfo(&info, fake);
    Require(info.implementationName.reserved == 0 && info.implementationName.size == 16 && info.implementationName.capacity == 31);
    Require(info.implementationName.pointer == lastAllocated && name == WebRtcGuestStringData(info.implementationName));
    Require(!info.isHardwareAccelerated);
    GuestStringStorage::Deallocate(info.implementationName.pointer, info.implementationName.capacity + 1);
    Require(lastFreed == lastAllocated);
}

void TestLargeName() {
    const auto vtable = Vtable();
    const std::string name(5000, 'n');
    FakeDecoder fake {vtable.data(), name.c_str(), nullptr};
    WebRtcVideoDecoderInfo info = Filled();
    GetDecoderInfo(&info, fake);
    Require(info.implementationName.size == 5000 && info.implementationName.capacity == (5000 | 15));
    Require(reinterpret_cast<std::uintptr_t>(info.implementationName.pointer) % 32 == 0);
    Require(static_cast<void**>(static_cast<void*>(info.implementationName.pointer))[-1] == lastAllocated);
    Require(name == WebRtcGuestStringData(info.implementationName));
    GuestStringStorage::Deallocate(info.implementationName.pointer, info.implementationName.capacity + 1);
    Require(lastFreed == lastAllocated);
}

void TestInvalidArgumentsThrow() {
    auto vtable = Vtable();
    FakeDecoder fake {vtable.data(), nullptr, nullptr};
    WebRtcVideoDecoderInfo info = Filled();
    RequireInvalidArgument([&] { GetDecoderInfo(&info, fake); });
    fake.name = "unknown";
    RequireInvalidArgument([&] { GetDecoderInfo(nullptr, fake); });
    RequireInvalidArgument([&] { _ZNK6webrtc12VideoDecoder14GetDecoderInfoEv_nid_postfix(&info, nullptr); });
    vtable[8] = nullptr;
    RequireInvalidArgument([&] { GetDecoderInfo(&info, fake); });
    FakeDecoder empty {nullptr, "unknown", nullptr};
    RequireInvalidArgument([&] { GetDecoderInfo(&info, empty); });
    Require(info.isHardwareAccelerated);
}

void TestGuestPointerFaults() {
    const auto vtable = Vtable();
    const HostPage noAccess(Access::None);
    WebRtcVideoDecoderInfo info = Filled();
    errno = 71;
    RequireGuestFault([&] {
        _ZNK6webrtc12VideoDecoder14GetDecoderInfoEv_nid_postfix(&info, reinterpret_cast<const WebRtcVideoDecoder*>(noAccess.Get()));
    }, "libwebrtc: unreadable VideoDecoder called");
    Require(errno == 71);
    Require(info.isHardwareAccelerated);
    FakeDecoder unreadableVtable{static_cast<const void* const*>(noAccess.Get()), "unknown", nullptr};
    errno = 71;
    RequireGuestFault([&] { GetDecoderInfo(&info, unreadableVtable); }, "libwebrtc: unreadable VideoDecoder vtable called");
    Require(errno == 71);
    Require(info.isHardwareAccelerated && unreadableVtable.asked == nullptr);
    const HostPage readOnly(Access::ReadOnly);
    const std::string name = "libvpx-vp9-12345";
    FakeDecoder heapName{vtable.data(), name.c_str(), nullptr};
    lastAllocated = nullptr;
    lastFreed = nullptr;
    errno = 71;
    RequireGuestFault([&] {
        GetDecoderInfo(reinterpret_cast<WebRtcVideoDecoderInfo*>(readOnly.Get()), heapName);
    }, "libwebrtc: unwritable VideoDecoderInfo called");
    Require(errno == 71);
    Require(heapName.asked == &heapName);
    Require(lastAllocated != nullptr && lastFreed == lastAllocated);
    std::array<unsigned char, sizeof(WebRtcVideoDecoderInfo)> untouched{};
    untouched.fill(0x5A);
    Require(std::memcmp(readOnly.Get(), untouched.data(), untouched.size()) == 0);
}

}

int main() {
    const std::array<void*, 10> api {
        reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestFree),
        reinterpret_cast<void*>(&TestCalloc), reinterpret_cast<void*>(&TestReallocate),
        reinterpret_cast<void*>(&TestAlign), reinterpret_cast<void*>(&TestRealign),
        reinterpret_cast<void*>(&TestPosixAlign), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());
    TestInlineName();
    TestHeapName();
    TestLargeName();
    TestInvalidArgumentsThrow();
    TestGuestPointerFaults();
    return 0;
}
