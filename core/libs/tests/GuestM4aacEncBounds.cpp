#include "prx/libSceM4aacEnc/libSceM4aacEnc.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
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

constexpr int32_t ErrorEncoderState = static_cast<int32_t>(0x80A90001u);
constexpr int32_t ErrorInvalidPointer = static_cast<int32_t>(0x80A90002u);
constexpr int32_t ErrorChannels = static_cast<int32_t>(0x80A90003u);
constexpr int32_t ErrorInputSize = static_cast<int32_t>(0x80A90008u);
constexpr int32_t Stale = 0x5A5A5A5A;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "M4AACENC_BOUNDS: %s\n", message);
    std::abort();
}

void ClobberErrno(std::uintptr_t, std::size_t) {
    errno = 99;
}

std::size_t PageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return static_cast<std::size_t>(info.dwPageSize);
#else
    const long size = sysconf(_SC_PAGESIZE);
    Require(size > 0, "page size");
    return static_cast<std::size_t>(size);
#endif
}

struct GuardSpan {
    std::uint8_t* base = nullptr;
    std::size_t page = 0;

    GuardSpan() : page(PageSize()) {
#ifdef _WIN32
        base = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr, "guard VirtualAlloc");
        DWORD previous = 0;
        Require(VirtualProtect(base + page, page, PAGE_NOACCESS, &previous) != 0, "guard VirtualProtect");
#else
        void* mapped = mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED, "guard mmap");
        base = static_cast<std::uint8_t*>(mapped);
        Require(mprotect(base + page, page, PROT_NONE) == 0, "guard mprotect");
#endif
    }

    ~GuardSpan() {
        if (!base) return;
#ifdef _WIN32
        Require(VirtualFree(base, 0, MEM_RELEASE) != 0, "guard VirtualFree");
#else
        Require(munmap(base, page * 2) == 0, "guard munmap");
#endif
    }

    std::uint8_t* End() const { return base + page; }
};

struct ReadOnlyPage {
    std::uint8_t* base = nullptr;
    std::size_t page = 0;

    ReadOnlyPage(const void* data, std::size_t bytes) : page(PageSize()) {
        Require(bytes <= page, "readonly size");
#ifdef _WIN32
        base = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr, "readonly VirtualAlloc");
        std::memcpy(base, data, bytes);
        DWORD previous = 0;
        Require(VirtualProtect(base, page, PAGE_READONLY, &previous) != 0, "readonly VirtualProtect");
#else
        void* mapped = mmap(nullptr, page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED, "readonly mmap");
        base = static_cast<std::uint8_t*>(mapped);
        std::memcpy(base, data, bytes);
        Require(mprotect(base, page, PROT_READ) == 0, "readonly mprotect");
#endif
    }

    ~ReadOnlyPage() {
        if (!base) return;
#ifdef _WIN32
        Require(VirtualFree(base, 0, MEM_RELEASE) != 0, "readonly VirtualFree");
#else
        Require(munmap(base, page) == 0, "readonly munmap");
#endif
    }

    template <typename T>
    T* Ptr(std::size_t offset = 0) const {
        return reinterpret_cast<T*>(base + offset);
    }
};

void CheckCreateBounds(const GuardSpan& span) {
    const int32_t sentinel = Stale;
    const ReadOnlyPage roInt(&sentinel, sizeof(sentinel));
    auto* roErr = roInt.Ptr<int32_t>();
    auto* guardErr = reinterpret_cast<int32_t*>(span.End() - 2);
    auto* exactErr = reinterpret_cast<int32_t*>(span.End() - sizeof(int32_t));

    errno = 71;
    Require(sceM4aacEncCreateEncoder(2, 48000, 128000, 0, 0, guardErr) == ErrorInvalidPointer, "Create: guard err");
    Require(errno == 71, "Create: guard err errno");
    errno = 71;
    Require(sceM4aacEncCreateEncoder(2, 48000, 128000, 0, 0, roErr) == ErrorInvalidPointer, "Create: readonly err");
    Require(errno == 71, "Create: readonly err errno");
    Require(*roErr == Stale, "Create: readonly intact");

    *exactErr = Stale;
    errno = 71;
    Require(sceM4aacEncCreateEncoder(3, 48000, 128000, 0, 0, exactErr) == ErrorChannels, "Create: exact err channels");
    Require(errno == 71, "Create: exact err errno");
    Require(*exactErr == 0, "Create: exact err cleared");

    const int32_t idleCtxVals[2]{7, -1};
    const int32_t activeCtxVals[2]{7, 0};
    const ReadOnlyPage roIdle(idleCtxVals, sizeof(idleCtxVals));
    const ReadOnlyPage roActive(activeCtxVals, sizeof(activeCtxVals));
    auto* guardCtx = reinterpret_cast<int32_t*>(span.End() - 4);

    errno = 71;
    Require(sceM4aacEncCreateEncoderEx(guardCtx, 2, 48000, 128000, 0, 0, exactErr) == ErrorInvalidPointer, "CreateEx: guard ctx");
    Require(errno == 71, "CreateEx: guard ctx errno");
    errno = 71;
    Require(sceM4aacEncCreateEncoderEx(roIdle.Ptr<int32_t>(), 2, 48000, 128000, 0, 0, guardErr) == ErrorInvalidPointer, "CreateEx: guard err");
    Require(errno == 71, "CreateEx: guard err errno");
    errno = 71;
    Require(sceM4aacEncCreateEncoderEx(roIdle.Ptr<int32_t>(), 2, 48000, 128000, 0, 0, roErr) == ErrorInvalidPointer, "CreateEx: readonly err");
    Require(errno == 71, "CreateEx: readonly err errno");
    Require(*roErr == Stale, "CreateEx: readonly err intact");

    *exactErr = Stale;
    errno = 71;
    Require(sceM4aacEncCreateEncoderEx(roActive.Ptr<int32_t>(), 3, 48000, 128000, 0, 0, exactErr) == ErrorEncoderState, "CreateEx: ro active state");
    Require(errno == 71, "CreateEx: ro active errno");
    Require(*exactErr == Stale, "CreateEx: active preserves err");

    *exactErr = Stale;
    errno = 71;
    Require(sceM4aacEncCreateEncoderEx(roIdle.Ptr<int32_t>(), 3, 48000, 128000, 0, 0, exactErr) == ErrorChannels, "CreateEx: ro idle channels");
    Require(errno == 71, "CreateEx: ro idle errno");
    Require(*exactErr == 0, "CreateEx: ro idle clears err");
}

void CheckDeleteBounds(const GuardSpan& span) {
    const int32_t sentinel = Stale;
    const ReadOnlyPage roInt(&sentinel, sizeof(sentinel));
    auto* roErr = roInt.Ptr<int32_t>();
    auto* guardErr = reinterpret_cast<int32_t*>(span.End() - 2);
    auto* exactErr = reinterpret_cast<int32_t*>(span.End() - sizeof(int32_t));
    auto* guardCtx = reinterpret_cast<int32_t*>(span.End() - 4);
    const int32_t idleCtxVals[2]{7, -1};
    const int32_t liveCtxVals[2]{7, 3};
    const ReadOnlyPage roIdle(idleCtxVals, sizeof(idleCtxVals));
    const ReadOnlyPage roLive(liveCtxVals, sizeof(liveCtxVals));

    errno = 71;
    Require(sceM4aacEncDeleteEncoder(1, guardErr) == ErrorInvalidPointer, "Delete: guard err");
    Require(errno == 71, "Delete: guard err errno");
    errno = 71;
    Require(sceM4aacEncDeleteEncoder(1, roErr) == ErrorInvalidPointer, "Delete: readonly err");
    Require(errno == 71, "Delete: readonly err errno");

    errno = 71;
    Require(sceM4aacEncDeleteEncoderEx(guardCtx, exactErr) == ErrorInvalidPointer, "DeleteEx: guard ctx");
    Require(errno == 71, "DeleteEx: guard ctx errno");
    *exactErr = Stale;
    errno = 71;
    Require(sceM4aacEncDeleteEncoderEx(roIdle.Ptr<int32_t>(), exactErr) == ErrorEncoderState, "DeleteEx: ro idle");
    Require(errno == 71, "DeleteEx: ro idle errno");
    Require(*exactErr == Stale, "DeleteEx: ro idle leaves err");
    errno = 71;
    Require(sceM4aacEncDeleteEncoderEx(roLive.Ptr<int32_t>(), guardErr) == ErrorInvalidPointer, "DeleteEx: guard err");
    Require(errno == 71, "DeleteEx: guard err errno");
    errno = 71;
    Require(sceM4aacEncDeleteEncoderEx(roLive.Ptr<int32_t>(), roErr) == ErrorInvalidPointer, "DeleteEx: readonly err");
    Require(errno == 71, "DeleteEx: readonly err errno");
    Require(*roErr == Stale, "DeleteEx: readonly err intact");
}

void CheckEncodeAndFlushBounds(const GuardSpan& span) {
    uint8_t input[16]{};
    uint8_t output[16]{};
    const uint32_t roSizeVal = 0x12345678u;
    const ReadOnlyPage roOutSize(&roSizeVal, sizeof(roSizeVal));
    const int32_t sentinel = Stale;
    const ReadOnlyPage roInt(&sentinel, sizeof(sentinel));
    int32_t dummyCtx[2]{7, 3};
    auto* guardErr = reinterpret_cast<int32_t*>(span.End() - 2);
    auto* guardSize = reinterpret_cast<uint32_t*>(span.End() - 2);
    auto* exactErr = reinterpret_cast<int32_t*>(span.End() - sizeof(int32_t));
    auto* exactSize = reinterpret_cast<uint32_t*>(span.End() - sizeof(int32_t) - sizeof(uint32_t));

    errno = 71;
    Require(sceM4aacEncEncode(1, input, 16, output, exactSize, guardErr) == ErrorInvalidPointer, "Encode: guard err");
    Require(errno == 71, "Encode: guard err errno");
    errno = 71;
    Require(sceM4aacEncEncode(1, input, 16, output, exactSize, roInt.Ptr<int32_t>()) == ErrorInvalidPointer, "Encode: readonly err");
    Require(errno == 71, "Encode: readonly err errno");

    *exactErr = Stale;
    errno = 71;
    Require(sceM4aacEncEncode(1, input, 16, output, guardSize, exactErr) == ErrorInvalidPointer, "Encode: guard size");
    Require(errno == 71, "Encode: guard size errno");
    Require(*exactErr == 0, "Encode: guard size cleared err");
    *exactErr = Stale;
    errno = 71;
    Require(sceM4aacEncEncode(1, input, 16, output, roOutSize.Ptr<uint32_t>(), exactErr) == ErrorInvalidPointer, "Encode: readonly size");
    Require(errno == 71, "Encode: readonly size errno");
    Require(*roOutSize.Ptr<uint32_t>() == roSizeVal, "Encode: readonly size intact");

    *exactErr = Stale;
    *exactSize = 77;
    Require(sceM4aacEncEncode(1, input, 0x2001, output, exactSize, exactErr) == ErrorInputSize, "Encode: exact input size error");
    Require(*exactErr == 0 && *exactSize == 77, "Encode: exact outputs preserved");

    *exactErr = Stale;
    Require(sceM4aacEncEncodeEx(dummyCtx, input, 16, output, guardSize, exactErr) == ErrorInvalidPointer, "EncodeEx: guard size");
    Require(*exactErr == 0, "EncodeEx: guard size cleared err");
    *exactErr = Stale;
    Require(sceM4aacEncEncodeEx(dummyCtx, input, 16, output, roOutSize.Ptr<uint32_t>(), exactErr) == ErrorInvalidPointer, "EncodeEx: readonly size");
    Require(sceM4aacEncEncodeEx(dummyCtx, input, 0x2001, output, exactSize, exactErr) == ErrorInputSize, "EncodeEx: exact size");

    *exactErr = Stale;
    Require(sceM4aacEncEncodeWithPriority(1, input, 16, output, guardSize, exactErr, 1) == ErrorInvalidPointer, "EncodePrio: guard size");
    Require(sceM4aacEncEncodeWithPriority(1, input, 0x2001, output, exactSize, exactErr, 1) == ErrorInputSize, "EncodePrio: exact size");
    Require(sceM4aacEncEncodeWithPriorityEx(dummyCtx, input, 16, output, roOutSize.Ptr<uint32_t>(), exactErr, 1) == ErrorInvalidPointer, "EncodePrioEx: readonly size");
    Require(sceM4aacEncEncodeWithPriorityEx(dummyCtx, input, 0x2001, output, exactSize, exactErr, 1) == ErrorInputSize, "EncodePrioEx: exact size");

    for (auto fn : {sceM4aacEncFlush, }) {
        Require(fn(1, output, exactSize, guardErr) == ErrorInvalidPointer, "Flush: guard err");
        Require(fn(1, output, exactSize, roInt.Ptr<int32_t>()) == ErrorInvalidPointer, "Flush: readonly err");
        Require(fn(1, output, guardSize, exactErr) == ErrorInvalidPointer, "Flush: guard size");
        Require(fn(1, output, roOutSize.Ptr<uint32_t>(), exactErr) == ErrorInvalidPointer, "Flush: readonly size");
    }
    for (auto fn : {sceM4aacEncFlushEx, }) {
        Require(fn(dummyCtx, output, exactSize, guardErr) == ErrorInvalidPointer, "FlushEx: guard err");
        Require(fn(dummyCtx, output, exactSize, roInt.Ptr<int32_t>()) == ErrorInvalidPointer, "FlushEx: readonly err");
        Require(fn(dummyCtx, output, guardSize, exactErr) == ErrorInvalidPointer, "FlushEx: guard size");
        Require(fn(dummyCtx, output, roOutSize.Ptr<uint32_t>(), exactErr) == ErrorInvalidPointer, "FlushEx: readonly size");
    }
    Require(sceM4aacEncFlushWithPriority(1, output, exactSize, guardErr, 1) == ErrorInvalidPointer, "FlushPrio: guard err");
    Require(sceM4aacEncFlushWithPriority(1, output, guardSize, exactErr, 1) == ErrorInvalidPointer, "FlushPrio: guard size");
    Require(sceM4aacEncFlushWithPriority(1, output, roOutSize.Ptr<uint32_t>(), exactErr, 1) == ErrorInvalidPointer, "FlushPrio: readonly size");
    Require(sceM4aacEncFlushWithPriorityEx(dummyCtx, output, exactSize, roInt.Ptr<int32_t>(), 1) == ErrorInvalidPointer, "FlushPrioEx: readonly err");
    Require(sceM4aacEncFlushWithPriorityEx(dummyCtx, output, guardSize, exactErr, 1) == ErrorInvalidPointer, "FlushPrioEx: guard size");
    Require(sceM4aacEncFlushWithPriorityEx(dummyCtx, output, roOutSize.Ptr<uint32_t>(), exactErr, 1) == ErrorInvalidPointer, "FlushPrioEx: readonly size");
    Require(*roOutSize.Ptr<uint32_t>() == roSizeVal, "Flush: readonly intact");
}

void CheckUnknownBounds(const GuardSpan& span) {
    const int32_t ctxValue = 0x13572468;
    const ReadOnlyPage roCtx(&ctxValue, sizeof(ctxValue));
    const int32_t sentinel = Stale;
    const ReadOnlyPage roOut(&sentinel, sizeof(sentinel));
    auto* guardCtx = reinterpret_cast<const int32_t*>(span.End() - 2);
    auto* guardOut = reinterpret_cast<int32_t*>(span.End() - 2);
    auto* exactOut = reinterpret_cast<int32_t*>(span.End() - sizeof(int32_t));

    *exactOut = Stale;
    errno = 71;
    Require(libSceM4aacEncUnknown_dyjd6gEaAXw_nid_no_patch(guardCtx, exactOut) == ErrorInvalidPointer, "dyjd6gEaAXw: guard ctx");
    Require(errno == 71, "dyjd6gEaAXw: guard ctx errno");
    Require(*exactOut == Stale, "dyjd6gEaAXw: guard ctx leaves out");

    errno = 71;
    Require(libSceM4aacEncUnknown_dyjd6gEaAXw_nid_no_patch(roCtx.Ptr<int32_t>(), guardOut) == ErrorInvalidPointer, "dyjd6gEaAXw: guard out");
    Require(errno == 71, "dyjd6gEaAXw: guard out errno");

    errno = 71;
    Require(libSceM4aacEncUnknown_dyjd6gEaAXw_nid_no_patch(roCtx.Ptr<int32_t>(), roOut.Ptr<int32_t>()) == ErrorInvalidPointer, "dyjd6gEaAXw: readonly out");
    Require(errno == 71, "dyjd6gEaAXw: readonly out errno");
    Require(*roOut.Ptr<int32_t>() == Stale, "dyjd6gEaAXw: readonly out intact");

    errno = 71;
    Require(libSceM4aacEncUnknown_dyjd6gEaAXw_nid_no_patch(roCtx.Ptr<int32_t>(), exactOut) == 0, "dyjd6gEaAXw: exact copy");
    Require(errno == 71, "dyjd6gEaAXw: exact copy errno");
    Require(*exactOut == ctxValue, "dyjd6gEaAXw: exact copy value");
}

}

int main() {
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(ClobberErrno);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ClobberErrno);
    const GuardSpan span;
    CheckCreateBounds(span);
    CheckDeleteBounds(span);
    CheckEncodeAndFlushBounds(span);
    CheckUnknownBounds(span);
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    std::puts("M4aacEnc bounds tests passed");
    return 0;
}
