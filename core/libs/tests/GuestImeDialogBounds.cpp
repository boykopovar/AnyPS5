#include "prx/libSceImeDialog/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "SceTypes.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int StatusNone = 0;
constexpr int StatusRunning = 1;
constexpr int StatusFinished = 2;
constexpr int ErrorNotOpened = static_cast<int>(0x80bc0002u);
constexpr int ErrorInvalidInputTextBuffer = static_cast<int>(0x80bc0017u);
constexpr int ErrorInvalidAddress = static_cast<int>(0x80bc0031u);

void ClobberErrno(std::uintptr_t, std::size_t) {
    errno = 99;
}

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "ImeDialogBounds failed: %s\n", message);
    std::abort();
}

struct GuardedPair {
    std::uint8_t* data = nullptr;
    std::size_t page = 0;

    GuardedPair() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        page = info.dwPageSize;
        data = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(data != nullptr, "VirtualAlloc failed");
        DWORD previous = 0;
        Require(VirtualProtect(data + page, page, PAGE_NOACCESS, &previous) != 0, "VirtualProtect guard failed");
#else
        const long pageSize = sysconf(_SC_PAGESIZE);
        Require(pageSize > 0, "sysconf page size failed");
        page = static_cast<std::size_t>(pageSize);
        void* mapping = mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapping != MAP_FAILED, "mmap failed");
        data = static_cast<std::uint8_t*>(mapping);
        Require(mprotect(data + page, page, PROT_NONE) == 0, "mprotect guard failed");
#endif
    }

    ~GuardedPair() {
#ifdef _WIN32
        if (data) VirtualFree(data, 0, MEM_RELEASE);
#else
        if (data) munmap(data, page * 2);
#endif
    }

    void SetFirstPageReadOnly(bool readOnly) const {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(data, page, readOnly ? PAGE_READONLY : PAGE_READWRITE, &previous) != 0, "VirtualProtect page mode failed");
#else
        Require(mprotect(data, page, readOnly ? PROT_READ : (PROT_READ | PROT_WRITE)) == 0, "mprotect page mode failed");
#endif
    }

    std::uint8_t* Guard() const { return data + page; }

    GuardedPair(const GuardedPair&) = delete;
    GuardedPair& operator=(const GuardedPair&) = delete;
};

}

int main() {
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(ClobberErrno);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ClobberErrno);

    GuardedPair pair;

    {
        auto* straddlingParam = reinterpret_cast<Param*>(pair.Guard() - sizeof(Param) / 2);
        std::memset(straddlingParam, 0, sizeof(Param) / 2);
        errno = 71;
        Require(sceImeDialogInit(straddlingParam, nullptr) == ErrorInvalidAddress, "straddling Param must fail");
        Require(errno == 71, "straddling Param must preserve errno");
        Require(sceImeDialogGetStatus() == StatusNone, "straddling Param leaves dialog closed");
    }

    {
        char16_t text[8]{};
        Param param{};
        param.max_text_length = 8;
        param.input_text_buffer = text;
        auto* straddlingExt = reinterpret_cast<ExtendedParam*>(pair.Guard() - sizeof(ExtendedParam) / 2);
        std::memset(straddlingExt, 0, sizeof(ExtendedParam) / 2);
        errno = 71;
        Require(sceImeDialogInit(&param, straddlingExt) == ErrorInvalidAddress, "straddling ExtendedParam must fail");
        Require(errno == 71, "straddling ExtendedParam must preserve errno");
        Require(sceImeDialogGetStatus() == StatusNone, "straddling ExtendedParam leaves dialog closed");
    }

    {
        auto* straddlingText = reinterpret_cast<char16_t*>(pair.Guard() - sizeof(char16_t));
        straddlingText[0] = u'A';
        Param param{};
        param.max_text_length = 4;
        param.input_text_buffer = straddlingText;
        errno = 71;
        Require(sceImeDialogInit(&param, nullptr) == ErrorInvalidInputTextBuffer, "straddling input_text_buffer must fail");
        Require(errno == 71, "straddling input_text_buffer must preserve errno");
        Require(sceImeDialogGetStatus() == StatusNone, "straddling input_text_buffer leaves dialog closed");
    }

    {
        auto* roText = reinterpret_cast<char16_t*>(pair.data);
        roText[0] = u'\0';
        pair.SetFirstPageReadOnly(true);
        Param param{};
        param.max_text_length = 8;
        param.input_text_buffer = roText;
        errno = 71;
        Require(sceImeDialogInit(&param, nullptr) == 0, "readable read-only input_text_buffer opens dialog");
        Require(errno == 71, "readable read-only init preserves errno");
        Require(sceImeDialogAbort() == 0, "abort closes into finished state");
        Require(sceImeDialogGetStatus() == StatusFinished, "aborted dialog reports finished");
        Result result{};
        Require(sceImeDialogGetResult(&result) == 0 && result.endstatus == 2, "valid result succeeds before term");
        Require(sceImeDialogTerm() == 0, "term succeeds");
        pair.SetFirstPageReadOnly(false);
    }

    {
        char16_t text[16]{};
        Param param{};
        param.max_text_length = 16;
        param.input_text_buffer = text;
        Require(sceImeDialogInit(&param, nullptr) == 0, "init for output bounds checks");
        Require(sceImeDialogGetStatus() == StatusRunning, "dialog is running");

        auto* straddlingForm = reinterpret_cast<PositionAndForm*>(pair.Guard() - sizeof(PositionAndForm) / 2);
        std::memset(straddlingForm, 0xa5, sizeof(PositionAndForm) / 2);
        errno = 71;
        Require(sceImeDialogGetPanelPositionAndForm(straddlingForm) == ErrorInvalidAddress, "straddling PositionAndForm rejected");
        Require(errno == 71, "straddling PositionAndForm preserves errno");
        for (std::size_t i = 0; i < sizeof(PositionAndForm) / 2; ++i) {
            Require(pair.Guard()[static_cast<std::ptrdiff_t>(i) - static_cast<std::ptrdiff_t>(sizeof(PositionAndForm) / 2)] == 0xa5,
                "straddling PositionAndForm prefix untouched");
        }

        pair.SetFirstPageReadOnly(true);
        errno = 71;
        Require(sceImeDialogGetPanelPositionAndForm(reinterpret_cast<PositionAndForm*>(pair.data)) == ErrorInvalidAddress,
            "read-only PositionAndForm rejected");
        Require(errno == 71, "read-only PositionAndForm preserves errno");
        pair.SetFirstPageReadOnly(false);

        auto* straddlingStar = reinterpret_cast<std::uint8_t*>(pair.Guard() - 2);
        straddlingStar[0] = 0x5a;
        straddlingStar[1] = 0x5a;
        errno = 71;
        Require(sceImeDialogGetCurrentStarState(static_cast<std::int64_t>(reinterpret_cast<std::uintptr_t>(straddlingStar))) == ErrorInvalidAddress,
            "straddling star state rejected");
        Require(errno == 71, "straddling star state preserves errno");
        Require(straddlingStar[0] == 0x5a && straddlingStar[1] == 0x5a, "straddling star state prefix untouched");

        pair.SetFirstPageReadOnly(true);
        errno = 71;
        Require(sceImeDialogGetCurrentStarState(static_cast<std::int64_t>(reinterpret_cast<std::uintptr_t>(pair.data))) == ErrorInvalidAddress,
            "read-only star state rejected");
        Require(errno == 71, "read-only star state preserves errno");
        pair.SetFirstPageReadOnly(false);

        std::uint32_t w = 0x11223344u;
        std::uint32_t h = 0x55667788u;
        auto* straddlingU32 = reinterpret_cast<std::uint32_t*>(pair.Guard() - 2);
        std::uint8_t savedBytes[2]{0xaa, 0xbb};
        std::memcpy(straddlingU32, savedBytes, sizeof(savedBytes));

        errno = 71;
        Require(sceImeDialogGetPanelSize(nullptr, straddlingU32, &h) == ErrorInvalidAddress, "straddling width rejected");
        Require(errno == 71, "straddling width preserves errno");
        Require(h == 0x55667788u && std::memcmp(straddlingU32, savedBytes, sizeof(savedBytes)) == 0, "straddling width leaves memory untouched");

        errno = 71;
        Require(sceImeDialogGetPanelSize(nullptr, &w, straddlingU32) == ErrorInvalidAddress, "straddling height rejected");
        Require(errno == 71, "straddling height preserves errno");
        Require(w == 0x11223344u && std::memcmp(straddlingU32, savedBytes, sizeof(savedBytes)) == 0, "straddling height leaves width and prefix untouched");

        pair.SetFirstPageReadOnly(true);
        auto* roU32 = reinterpret_cast<std::uint32_t*>(pair.data);
        errno = 71;
        Require(sceImeDialogGetPanelSizeExtended(nullptr, nullptr, roU32, &h) == ErrorInvalidAddress, "read-only width rejected");
        Require(errno == 71, "read-only width preserves errno");
        Require(h == 0x55667788u, "read-only width leaves height untouched");
        errno = 71;
        Require(sceImeDialogGetPanelSizeExtended(nullptr, nullptr, &w, roU32) == ErrorInvalidAddress, "read-only height rejected");
        Require(errno == 71, "read-only height preserves errno");
        Require(w == 0x11223344u, "read-only height leaves width untouched");
        pair.SetFirstPageReadOnly(false);

        Require(sceImeDialogAbort() == 0, "abort running dialog");
        auto* straddlingResult = reinterpret_cast<Result*>(pair.Guard() - sizeof(Result) / 2);
        std::memset(straddlingResult, 0x5c, sizeof(Result) / 2);
        errno = 71;
        Require(sceImeDialogGetResult(straddlingResult) == ErrorNotOpened, "straddling Result rejected with ErrorNotOpened");
        Require(errno == 71, "straddling Result preserves errno");
        for (std::size_t i = 0; i < sizeof(Result) / 2; ++i) {
            Require(pair.Guard()[static_cast<std::ptrdiff_t>(i) - static_cast<std::ptrdiff_t>(sizeof(Result) / 2)] == 0x5c,
                "straddling Result prefix untouched");
        }

        pair.SetFirstPageReadOnly(true);
        errno = 71;
        Require(sceImeDialogGetResult(reinterpret_cast<Result*>(pair.data)) == ErrorNotOpened, "read-only Result rejected");
        Require(errno == 71, "read-only Result preserves errno");
        pair.SetFirstPageReadOnly(false);

        Require(sceImeDialogTerm() == 0, "final term succeeds");
    }

    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    std::puts("ImeDialog bounds tests passed");
    return 0;
}
