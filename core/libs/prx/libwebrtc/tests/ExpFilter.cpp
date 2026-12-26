#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/include/GuestArena.hpp"

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "libwebrtc ExpFilter check failed at line %u\n", location.line());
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
        if (base == MAP_FAILED)
            base = nullptr;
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
        DWORD prev = 0;
        Require(VirtualProtect(base, size, PAGE_READONLY, &prev) != 0);
#else
        Require(mprotect(base, size, PROT_READ) == 0);
#endif
    }
};

template<typename T>
struct MappedObject {
    GuardedPage page;
    T* get() const { return page.As<T>(); }
    T& operator*() const { return *get(); }
    T* operator->() const { return get(); }
};

void Reset(WebRtcExpFilter& filter, float alpha) {
    _ZN3rtc9ExpFilter5ResetEf_nid_postfix(&filter, alpha);
}

float Apply(WebRtcExpFilter& filter, float exponent, float sample) {
    return _ZN3rtc9ExpFilter5ApplyEff_nid_postfix(&filter, exponent, sample);
}

void TestReset() {
    MappedObject<WebRtcExpFilter> filter;
    *filter = WebRtcExpFilter {0.25f, 7.0f, 3.0f};
    Reset(*filter, 0.5f);
    Require(filter->alpha == 0.5f);
    Require(filter->filtered == WebRtcExpFilterValueUndefined);
    Require(filter->max == 3.0f);
}

void TestApply() {
    MappedObject<WebRtcExpFilter> filter;
    *filter = WebRtcExpFilter {0.0f, 0.0f, WebRtcExpFilterValueUndefined};
    Reset(*filter, 0.5f);
    Require(Apply(*filter, 1.0f, 4.0f) == 4.0f);
    Require(Apply(*filter, 1.0f, 8.0f) == 6.0f);
    Require(Apply(*filter, 2.0f, 10.0f) == 9.0f);
    Require(filter->filtered == 9.0f);
    float alpha = std::pow(0.5f, 0.5f);
    float expected = alpha * 9.0f + (1 - alpha) * 1.0f;
    Require(Apply(*filter, 0.5f, 1.0f) == expected);
    Require(Apply(*filter, 1.0f, 1000.0f) > 400.0f);
}

void TestUndefinedOutputRestarts() {
    MappedObject<WebRtcExpFilter> filter;
    *filter = WebRtcExpFilter {0.0f, 0.0f, WebRtcExpFilterValueUndefined};
    Reset(*filter, 0.5f);
    Require(Apply(*filter, 1.0f, 0.0f) == 0.0f);
    Require(Apply(*filter, 1.0f, -2.0f) == -1.0f);
    Require(Apply(*filter, 1.0f, 10.0f) == 10.0f);
}

void TestMax() {
    MappedObject<WebRtcExpFilter> filter;
    *filter = WebRtcExpFilter {0.0f, 0.0f, 5.0f};
    Reset(*filter, 0.5f);
    Require(Apply(*filter, 1.0f, 9.0f) == 5.0f);
    Require(Apply(*filter, 1.0f, 1.0f) == 3.0f);
    Require(Apply(*filter, 1.0f, 5.0f) == 4.0f);
    Require(filter->max == 5.0f);
}

void TestNullFilter() {
    RequireInvalidArgument([] { _ZN3rtc9ExpFilter5ResetEf_nid_postfix(nullptr, 0.5f); });
    RequireInvalidArgument([] { _ZN3rtc9ExpFilter5ApplyEff_nid_postfix(nullptr, 1.0f, 1.0f); });
}

void TestGuardedPointers() {
    {
        GuardedPage page;
        *page.As<WebRtcExpFilter>() = WebRtcExpFilter{0.5f, 4.0f, 10.0f};
        page.SetReadOnly();
        RequireInvalidArgument([&] { _ZN3rtc9ExpFilter5ResetEf_nid_postfix(page.As<WebRtcExpFilter>(), 0.25f); });
        RequireInvalidArgument([&] { _ZN3rtc9ExpFilter5ApplyEff_nid_postfix(page.As<WebRtcExpFilter>(), 1.0f, 8.0f); });
    }
}

std::uintptr_t g_expectedHostWriteAddress = 0;
std::size_t g_expectedHostWriteSize = 0;
std::size_t g_expectedHostWriteHits = 0;

void ClobberErrnoHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_expectedHostWriteAddress && bytes == g_expectedHostWriteSize)
        ++g_expectedHostWriteHits;
    errno = EIO;
}

struct ScopedHostWriteHook {
    ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ClobberErrnoHostWriteHook);
    }
    ~ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    }
};

void TestHostWriteGuards() {
    GuardedPage readOnly;
    *readOnly.As<WebRtcExpFilter>() = WebRtcExpFilter{0.5f, 4.0f, 10.0f};
    readOnly.SetReadOnly();

    const ScopedHostWriteHook hook;
    g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(readOnly.base);
    g_expectedHostWriteSize = sizeof(WebRtcExpFilter);

    g_expectedHostWriteHits = 0;
    errno = 71;
    RequireInvalidArgument([&] { _ZN3rtc9ExpFilter5ResetEf_nid_postfix(readOnly.As<WebRtcExpFilter>(), 0.25f); });
    Require(g_expectedHostWriteHits == 1 && errno == 71);

    g_expectedHostWriteHits = 0;
    errno = 71;
    RequireInvalidArgument([&] { _ZN3rtc9ExpFilter5ApplyEff_nid_postfix(readOnly.As<WebRtcExpFilter>(), 1.0f, 8.0f); });
    Require(g_expectedHostWriteHits == 1 && errno == 71);
}

}

int main() {
    TestReset();
    TestApply();
    TestUndefinedOutputRestarts();
    TestMax();
    TestNullFilter();
    TestGuardedPointers();
    TestHostWriteGuards();
    std::puts("libwebrtc ExpFilter tests passed");
}
