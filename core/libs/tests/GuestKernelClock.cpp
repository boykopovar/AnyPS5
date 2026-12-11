#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "SceTypes.hpp"
#include <array>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static constexpr int SCE_OK = 0;
static constexpr int GUEST_CLOCK_REALTIME = 0;
static constexpr int GUEST_CLOCK_MONOTONIC = 4;
static constexpr int GUEST_EFAULT = 14;
static constexpr int GUEST_EINVAL = 22;
static constexpr std::int64_t NANOS_PER_SECOND = 1000000000LL;

static void Require(bool value) {
    if (!value) std::abort();
}

static void ClobberErrno(std::uintptr_t, std::size_t) {
    errno = 99;
}

static std::size_t PageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return static_cast<std::size_t>(info.dwPageSize);
#else
    const long size = sysconf(_SC_PAGESIZE);
    Require(size > 0);
    return static_cast<std::size_t>(size);
#endif
}

struct GuardedPages {
    char* base = nullptr;
    char* end = nullptr;
    char* readOnly = nullptr;
    std::size_t pageSize = 0;

    GuardedPages() : pageSize(PageSize()) {
#ifdef _WIN32
        base = static_cast<char*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr);
        DWORD previous = 0;
        Require(VirtualProtect(base + pageSize, pageSize, PAGE_NOACCESS, &previous) != 0);
        readOnly = static_cast<char*>(VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(readOnly != nullptr);
        Require(VirtualProtect(readOnly, pageSize, PAGE_READONLY, &previous) != 0);
#else
        void* guarded = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(guarded != MAP_FAILED);
        base = static_cast<char*>(guarded);
        Require(mprotect(base + pageSize, pageSize, PROT_NONE) == 0);
        void* ro = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(ro != MAP_FAILED);
        readOnly = static_cast<char*>(ro);
        Require(mprotect(readOnly, pageSize, PROT_READ) == 0);
#endif
        end = base + pageSize;
    }

    ~GuardedPages() {
#ifdef _WIN32
        if (base != nullptr) VirtualFree(base, 0, MEM_RELEASE);
        if (readOnly != nullptr) VirtualFree(readOnly, 0, MEM_RELEASE);
#else
        if (base != nullptr) munmap(base, pageSize * 2);
        if (readOnly != nullptr) munmap(readOnly, pageSize);
#endif
    }
};

static void TestClockRealtime() {
    KernelTimespec res{-1, -1};
    Require(clock_getres_nid_postfix(GUEST_CLOCK_REALTIME, &res) == SCE_OK);
    Require(res.tv_sec == 0);
    Require(res.tv_nsec > 0 && res.tv_nsec < NANOS_PER_SECOND);

    KernelTimespec sceRes{-1, -1};
    Require(sceKernelClockGetres(GUEST_CLOCK_REALTIME, &sceRes) == SCE_OK);
    Require(sceRes.tv_sec == res.tv_sec);
    Require(sceRes.tv_nsec == res.tv_nsec);

    KernelTimespec time{-1, -1};
    Require(clock_gettime_nid_postfix(GUEST_CLOCK_REALTIME, &time) == SCE_OK);
    Require(time.tv_sec >= 0);
    Require(time.tv_nsec >= 0 && time.tv_nsec < NANOS_PER_SECOND);

    *__error_nid_postfix() = 97;
    const auto libcxxTime = _ZNSt3__16chrono12system_clock3nowEv_nid_postfix();
    Require(*__error_nid_postfix() == 97);

    KernelTimespec sceTime{-1, -1};
    Require(sceKernelClockGettime(GUEST_CLOCK_REALTIME, &sceTime) == SCE_OK);
    Require(sceTime.tv_sec >= 0);
    Require(sceTime.tv_nsec >= 0 && sceTime.tv_nsec < NANOS_PER_SECOND);

    const auto toMicroseconds = [](const KernelTimespec& reading) {
        return reading.tv_sec * 1000000 + reading.tv_nsec / 1000;
    };
    Require(toMicroseconds(time) <= libcxxTime && libcxxTime <= toMicroseconds(sceTime));
}

static void TestClockMonotonic() {
    KernelTimespec res{-1, -1};
    Require(clock_getres_nid_postfix(GUEST_CLOCK_MONOTONIC, &res) == SCE_OK);
    Require(res.tv_sec == 0);
    Require(res.tv_nsec > 0 && res.tv_nsec < NANOS_PER_SECOND);

    KernelTimespec sceRes{-1, -1};
    Require(sceKernelClockGetres(GUEST_CLOCK_MONOTONIC, &sceRes) == SCE_OK);
    Require(sceRes.tv_sec == res.tv_sec);
    Require(sceRes.tv_nsec == res.tv_nsec);

    KernelTimespec prev{-1, -1};
    Require(clock_gettime_nid_postfix(GUEST_CLOCK_MONOTONIC, &prev) == SCE_OK);
    Require(prev.tv_sec >= 0);
    Require(prev.tv_nsec >= 0 && prev.tv_nsec < NANOS_PER_SECOND);

    for (int i = 0; i < 1000; ++i) {
        KernelTimespec curr{-1, -1};
        Require(clock_gettime_nid_postfix(GUEST_CLOCK_MONOTONIC, &curr) == SCE_OK);
        Require(curr.tv_sec > prev.tv_sec || (curr.tv_sec == prev.tv_sec && curr.tv_nsec >= prev.tv_nsec));
        prev = curr;
    }

    KernelTimespec scePrev{-1, -1};
    Require(sceKernelClockGettime(GUEST_CLOCK_MONOTONIC, &scePrev) == SCE_OK);
    Require(scePrev.tv_sec >= 0);
    Require(scePrev.tv_nsec >= 0 && scePrev.tv_nsec < NANOS_PER_SECOND);

    for (int i = 0; i < 1000; ++i) {
        KernelTimespec sceCurr{-1, -1};
        Require(sceKernelClockGettime(GUEST_CLOCK_MONOTONIC, &sceCurr) == SCE_OK);
        Require(sceCurr.tv_sec > scePrev.tv_sec || (sceCurr.tv_sec == scePrev.tv_sec && sceCurr.tv_nsec >= scePrev.tv_nsec));
        scePrev = sceCurr;
    }
}

static std::int64_t ReadGuestMonotonicNanos() {
    KernelTimespec reading{};
    Require(clock_gettime_nid_postfix(GUEST_CLOCK_MONOTONIC, &reading) == SCE_OK);
    return reading.tv_sec * NANOS_PER_SECOND + reading.tv_nsec;
}

static void TestLibcxxSteadyClock() {
    *__error_nid_postfix() = 97;
    const auto before = ReadGuestMonotonicNanos();
    const auto first = _ZNSt3__16chrono12steady_clock3nowEv_nid_postfix();
    const auto after = ReadGuestMonotonicNanos();
    Require(before <= first && first <= after);
    Require(*__error_nid_postfix() == 97);
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    *__error_nid_postfix() = 97;
    const auto laterBefore = ReadGuestMonotonicNanos();
    const auto second = _ZNSt3__16chrono12steady_clock3nowEv_nid_postfix();
    const auto laterAfter = ReadGuestMonotonicNanos();
    Require(first < second && laterBefore <= second && second <= laterAfter);
    Require(*__error_nid_postfix() == 97);
}

static void TestInvalidClockIds() {
    for (int clockId : {-1, 9999}) {
        KernelTimespec ts{-1, -1};
        *__error_nid_postfix() = 0;
        Require(clock_gettime_nid_postfix(clockId, &ts) == -1);
        Require(*__error_nid_postfix() == GUEST_EINVAL);
        Require(ts.tv_sec == -1 && ts.tv_nsec == -1);

        *__error_nid_postfix() = 0;
        Require(sceKernelClockGettime(static_cast<KernelClockid>(clockId), &ts) == SCE_KERNEL_ERROR_EINVAL);
        Require(ts.tv_sec == -1 && ts.tv_nsec == -1);
    }
}

static void TestNullPointerPassing() {
    *__error_nid_postfix() = 0;
    Require(clock_gettime_nid_postfix(GUEST_CLOCK_REALTIME, nullptr) == -1);
    Require(*__error_nid_postfix() == GUEST_EFAULT);

    *__error_nid_postfix() = 0;
    Require(clock_gettime_nid_postfix(GUEST_CLOCK_MONOTONIC, nullptr) == -1);
    Require(*__error_nid_postfix() == GUEST_EFAULT);

    Require(sceKernelClockGettime(GUEST_CLOCK_REALTIME, nullptr) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelClockGettime(GUEST_CLOCK_MONOTONIC, nullptr) == SCE_KERNEL_ERROR_EFAULT);

    Require(sceKernelClockGetres(GUEST_CLOCK_REALTIME, nullptr) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelClockGetres(GUEST_CLOCK_MONOTONIC, nullptr) == SCE_KERNEL_ERROR_EFAULT);

    *__error_nid_postfix() = 0;
    Require(clock_getres_nid_postfix(GUEST_CLOCK_REALTIME, nullptr) == SCE_OK);
    Require(*__error_nid_postfix() == 0);

    *__error_nid_postfix() = 0;
    Require(clock_getres_nid_postfix(GUEST_CLOCK_MONOTONIC, nullptr) == SCE_OK);
    Require(*__error_nid_postfix() == 0);
}

static void TestUnwritableOutputPointers() {
    auto* const unmapped = reinterpret_cast<KernelTimespec*>(0x10);
    *__error_nid_postfix() = 0;
    Require(clock_gettime_nid_postfix(-1, unmapped) == -1);
    Require(*__error_nid_postfix() == GUEST_EINVAL);
    *__error_nid_postfix() = 0;
    Require(clock_getres_nid_postfix(9999, unmapped) == -1);
    Require(*__error_nid_postfix() == GUEST_EINVAL);
    Require(sceKernelClockGettime(static_cast<KernelClockid>(-1), unmapped) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelClockGetres(static_cast<KernelClockid>(9999), unmapped) == SCE_KERNEL_ERROR_EINVAL);

    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ClobberErrno);
    GuardedPages pages;
    const std::array<KernelTimespec*, 3> badOutputs{
        reinterpret_cast<KernelTimespec*>(0x10),
        reinterpret_cast<KernelTimespec*>(pages.readOnly),
        reinterpret_cast<KernelTimespec*>(pages.end - 8),
    };
    const bool sharedErrno = __error_nid_postfix() == &errno;
    for (int clockId : {GUEST_CLOCK_REALTIME, GUEST_CLOCK_MONOTONIC}) {
        for (KernelTimespec* bad : badOutputs) {
            *__error_nid_postfix() = 0;
            if (!sharedErrno) errno = 71;
            Require(clock_gettime_nid_postfix(clockId, bad) == -1);
            Require(*__error_nid_postfix() == GUEST_EFAULT);
            if (!sharedErrno) Require(errno == 71);

            *__error_nid_postfix() = 0;
            if (!sharedErrno) errno = 71;
            Require(clock_getres_nid_postfix(clockId, bad) == -1);
            Require(*__error_nid_postfix() == GUEST_EFAULT);
            if (!sharedErrno) Require(errno == 71);

            if (!sharedErrno) errno = 71;
            Require(sceKernelClockGettime(static_cast<KernelClockid>(clockId), bad) == SCE_KERNEL_ERROR_EFAULT);
            if (!sharedErrno) Require(errno == 71);

            if (!sharedErrno) errno = 71;
            Require(sceKernelClockGetres(static_cast<KernelClockid>(clockId), bad) == SCE_KERNEL_ERROR_EFAULT);
            if (!sharedErrno) Require(errno == 71);
        }
    }

    KernelTimespec ok{};
    *__error_nid_postfix() = 55;
    if (!sharedErrno) errno = 71;
    Require(clock_gettime_nid_postfix(GUEST_CLOCK_MONOTONIC, &ok) == SCE_OK);
    Require(*__error_nid_postfix() == 55);
    Require(errno == (sharedErrno ? 55 : 71));

    ok = {};
    *__error_nid_postfix() = 55;
    if (!sharedErrno) errno = 71;
    Require(clock_getres_nid_postfix(GUEST_CLOCK_MONOTONIC, &ok) == SCE_OK);
    Require(*__error_nid_postfix() == 55);
    Require(errno == (sharedErrno ? 55 : 71));
    Require(ok.tv_nsec > 0);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
}

int main() {
    TestClockRealtime();
    TestClockMonotonic();
    TestLibcxxSteadyClock();
    TestInvalidClockIds();
    TestNullPointerPassing();
    TestUnwritableOutputPointers();
    return 0;
}
