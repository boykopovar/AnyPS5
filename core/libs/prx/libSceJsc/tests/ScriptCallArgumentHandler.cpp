#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceJsc/libSceJsc.hpp"
#include "prx/libc/include/General.hpp"
#include "tests/GuardedBuffer.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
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

using Jsc::ScriptCallAbi::ScriptCallArgumentHandler;

namespace {

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "ScriptCallArgumentHandler check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

template<typename E, typename F> bool Throws(F function) {
    try {
        function();
    } catch (const E&) {
        return true;
    }
    return false;
}

std::uint64_t Double(double value) {
    std::uint64_t bits;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits + (1ull << 49);
}

constexpr std::uint64_t Int32(std::int32_t value) {
    return 0xfffe000000000000ull | static_cast<std::uint32_t>(value);
}

void TestConstructAndDestroy() {
    ScriptCallArgumentHandler handler;
    std::memset(&handler, 0xcd, sizeof(handler));
    int globalObject = 0;
    _ZN10Deprecated25ScriptCallArgumentHandlerC1EPN3JSC14JSGlobalObjectE(&handler, &globalObject);
    Require(handler.arguments.overflowed == 0);
    Require(handler.arguments.size == 0);
    Require(handler.arguments.capacity == 8);
    Require(handler.arguments.buffer == handler.arguments.inlineBuffer);
    Require(handler.arguments.markSet == nullptr);
    Require(handler.globalObject == &globalObject);
    _ZN10Deprecated25ScriptCallArgumentHandlerD1Ev(&handler);

    std::memset(&handler, 0xcd, sizeof(handler));
    _ZN10Deprecated25ScriptCallArgumentHandlerC2EPN3JSC14JSGlobalObjectE(&handler, nullptr);
    Require(handler.arguments.buffer == handler.arguments.inlineBuffer && handler.globalObject == nullptr);
    _ZN10Deprecated25ScriptCallArgumentHandlerD2Ev(&handler);

    int markSet = 0;
    handler.arguments.markSet = &markSet;
    Require(Throws<std::runtime_error>([&] { _ZN10Deprecated25ScriptCallArgumentHandlerD1Ev(&handler); }));
    handler.arguments.markSet = nullptr;
    std::uint64_t heap[16] = {};
    handler.arguments.buffer = heap;
    Require(Throws<std::runtime_error>([&] { _ZN10Deprecated25ScriptCallArgumentHandlerD2Ev(&handler); }));

    Require(Throws<std::invalid_argument>([] { _ZN10Deprecated25ScriptCallArgumentHandlerC1EPN3JSC14JSGlobalObjectE(nullptr, nullptr); }));
    Require(Throws<std::invalid_argument>([] { _ZN10Deprecated25ScriptCallArgumentHandlerD1Ev(nullptr); }));
}

void TestAppend() {
    ScriptCallArgumentHandler handler;
    _ZN10Deprecated25ScriptCallArgumentHandlerC1EPN3JSC14JSGlobalObjectE(&handler, nullptr);
    _ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEN3JSC7JSValueE(&handler, 0x0a);
    _ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEb(&handler, true);
    _ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEb(&handler, false);
    _ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEi(&handler, -1);
    _ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEj(&handler, 0x80000000u);
    _ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEl(&handler, std::numeric_limits<std::int32_t>::min());
    _ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEm(&handler, 0x7fffffffull);
    _ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEx(&handler, -0x80000001ll);
    const std::uint64_t expected[8] = {0x0a, 0x07, 0x06, Int32(-1), Double(2147483648.0), Int32(std::numeric_limits<std::int32_t>::min()), Int32(0x7fffffff), Double(-2147483649.0)};
    Require(handler.arguments.size == 8);
    Require(std::memcmp(handler.arguments.inlineBuffer, expected, sizeof(expected)) == 0);
    Require(Throws<std::runtime_error>([&] { _ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEi(&handler, 1); }));
    Require(handler.arguments.size == 8);
    _ZN10Deprecated25ScriptCallArgumentHandlerD1Ev(&handler);

    _ZN10Deprecated25ScriptCallArgumentHandlerC1EPN3JSC14JSGlobalObjectE(&handler, nullptr);
    _ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEm(&handler, std::numeric_limits<std::uint64_t>::max());
    _ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEl(&handler, std::numeric_limits<std::int64_t>::max());
    _ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEj(&handler, 0x7fffffffu);
    Require(handler.arguments.inlineBuffer[0] == Double(18446744073709551616.0));
    Require(handler.arguments.inlineBuffer[1] == Double(9223372036854775808.0));
    Require(handler.arguments.inlineBuffer[2] == Int32(0x7fffffff));

    handler.arguments.size = 9;
    Require(Throws<std::invalid_argument>([&] { _ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEb(&handler, true); }));
    handler.arguments.size = -1;
    Require(Throws<std::invalid_argument>([&] { _ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEb(&handler, true); }));
    handler.arguments.size = 0;
    std::uint64_t heap[16] = {};
    handler.arguments.buffer = heap;
    handler.arguments.capacity = 16;
    Require(Throws<std::runtime_error>([&] { _ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEb(&handler, true); }));
    Require(heap[0] == 0);
    Require(Throws<std::invalid_argument>([] { _ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEx(nullptr, 0); }));
}

void TestAppendDoubleRounding() {
    ScriptCallArgumentHandler handler;
    _ZN10Deprecated25ScriptCallArgumentHandlerC1EPN3JSC14JSGlobalObjectE(&handler, nullptr);
    _ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEm(&handler, 9007199254740992ull);
    _ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEm(&handler, 9007199254740993ull);
    _ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEm(&handler, 9007199254740994ull);
    _ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEl(&handler, -9007199254740992ll);
    _ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEl(&handler, -9007199254740993ll);
    _ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEl(&handler, -9007199254740994ll);
    const std::uint64_t expected[6] = {0x4342000000000000ull, 0x4342000000000000ull, 0x4342000000000001ull, 0xc342000000000000ull, 0xc342000000000000ull, 0xc342000000000001ull};
    Require(handler.arguments.size == 6);
    Require(handler.arguments.buffer == handler.arguments.inlineBuffer);
    Require(std::memcmp(handler.arguments.inlineBuffer, expected, sizeof(expected)) == 0);
    _ZN10Deprecated25ScriptCallArgumentHandlerD1Ev(&handler);
}

enum class ExportKind { ConstructC1, ConstructC2, DestroyD1, DestroyD2, AppendValue, AppendBool, AppendInt, AppendUnsigned, AppendLong, AppendULong, AppendLongLong };

struct ExportCase {
    ExportKind kind;
    const char* name;
    bool writes;
};

constexpr ExportCase Cases[] = {
    {ExportKind::ConstructC1, "_ZN10Deprecated25ScriptCallArgumentHandlerC1EPN3JSC14JSGlobalObjectE", true},
    {ExportKind::ConstructC2, "_ZN10Deprecated25ScriptCallArgumentHandlerC2EPN3JSC14JSGlobalObjectE", true},
    {ExportKind::DestroyD1, "_ZN10Deprecated25ScriptCallArgumentHandlerD1Ev", false},
    {ExportKind::DestroyD2, "_ZN10Deprecated25ScriptCallArgumentHandlerD2Ev", false},
    {ExportKind::AppendValue, "_ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEN3JSC7JSValueE", true},
    {ExportKind::AppendBool, "_ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEb", true},
    {ExportKind::AppendInt, "_ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEi", true},
    {ExportKind::AppendUnsigned, "_ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEj", true},
    {ExportKind::AppendLong, "_ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEl", true},
    {ExportKind::AppendULong, "_ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEm", true},
    {ExportKind::AppendLongLong, "_ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEx", true},
};

void Invoke(ExportKind kind, ScriptCallArgumentHandler* self) {
    switch (kind) {
    case ExportKind::ConstructC1:
        _ZN10Deprecated25ScriptCallArgumentHandlerC1EPN3JSC14JSGlobalObjectE(self, nullptr);
        return;
    case ExportKind::ConstructC2:
        _ZN10Deprecated25ScriptCallArgumentHandlerC2EPN3JSC14JSGlobalObjectE(self, nullptr);
        return;
    case ExportKind::DestroyD1:
        _ZN10Deprecated25ScriptCallArgumentHandlerD1Ev(self);
        return;
    case ExportKind::DestroyD2:
        _ZN10Deprecated25ScriptCallArgumentHandlerD2Ev(self);
        return;
    case ExportKind::AppendValue:
        _ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEN3JSC7JSValueE(self, 0x0a);
        return;
    case ExportKind::AppendBool:
        _ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEb(self, true);
        return;
    case ExportKind::AppendInt:
        _ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEi(self, 1);
        return;
    case ExportKind::AppendUnsigned:
        _ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEj(self, 1u);
        return;
    case ExportKind::AppendLong:
        _ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEl(self, 1);
        return;
    case ExportKind::AppendULong:
        _ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEm(self, 1ull);
        return;
    case ExportKind::AppendLongLong:
        _ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEx(self, 1);
        return;
    }
}

bool FaultsNamed(ExportKind kind, ScriptCallArgumentHandler* self, const char* name) {
    try {
        Invoke(kind, self);
    } catch (const GuestFaultError& error) {
        return std::string(error.what()).find(name) != std::string::npos;
    }
    return false;
}

void Prepare(ExportKind kind, ScriptCallArgumentHandler* self) {
    if (kind == ExportKind::ConstructC1 || kind == ExportKind::ConstructC2) return;
    _ZN10Deprecated25ScriptCallArgumentHandlerC1EPN3JSC14JSGlobalObjectE(self, nullptr);
}

void RequireIntact(const void* memory, const void* expected, std::size_t bytes) {
    Require(std::memcmp(memory, expected, bytes) == 0);
}

std::size_t PageBytes() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : 4096;
#else
    const long size = sysconf(_SC_PAGESIZE);
    return size > 0 ? static_cast<std::size_t>(size) : 4096;
#endif
}

unsigned char* MapTwoPages() {
    const std::size_t page = PageBytes();
#ifdef _WIN32
    auto* memory = static_cast<unsigned char*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(memory != nullptr);
    DWORD previous = 0;
    Require(VirtualProtect(memory + page, page, PAGE_NOACCESS, &previous) != 0);
#else
    void* memory = mmap(nullptr, page * 2, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(memory != MAP_FAILED);
    Require(mprotect(memory, page, PROT_READ | PROT_WRITE) == 0);
#endif
    return static_cast<unsigned char*>(memory);
}

void UnmapTwoPages(unsigned char* memory) {
    const std::size_t page = PageBytes();
#ifdef _WIN32
    Require(VirtualFree(memory, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(memory, page * 2) == 0);
#endif
}

void TestGuestPointers() {
    auto* unmapped = reinterpret_cast<ScriptCallArgumentHandler*>(std::uintptr_t{0x10});
    for (const ExportCase& test : Cases) {
        errno = 4321;
        Require(FaultsNamed(test.kind, unmapped, test.name));
        Require(errno == 4321);
        Require(Throws<std::invalid_argument>([&] { Invoke(test.kind, nullptr); }));
    }

    for (const ExportCase& test : Cases) {
        GuardedBuffer mapped;
        auto* self = mapped.At<ScriptCallArgumentHandler>(1);
        std::memset(self, 0xa5, sizeof(*self));
        Prepare(test.kind, self);
        Invoke(test.kind, self);
        if (test.kind == ExportKind::ConstructC1 || test.kind == ExportKind::ConstructC2) {
            Require(self->arguments.overflowed == 0);
            Require(self->arguments.size == 0);
            Require(self->arguments.capacity == 8);
            Require(self->arguments.buffer == self->arguments.inlineBuffer);
            Require(self->arguments.markSet == nullptr);
            Require(self->globalObject == nullptr);
        } else if (test.writes) {
            Require(self->arguments.size == 1);
        }
        if (test.kind != ExportKind::DestroyD1 && test.kind != ExportKind::DestroyD2) {
            _ZN10Deprecated25ScriptCallArgumentHandlerD1Ev(self);
        }
    }

    for (const ExportCase& test : Cases) {
        GuardedBuffer mapped;
        auto* self = mapped.At<ScriptCallArgumentHandler>(1);
        std::memset(self, 0xa5, sizeof(*self));
        Prepare(test.kind, self);
        unsigned char before[sizeof(ScriptCallArgumentHandler)];
        std::memcpy(before, self, sizeof(before));
        mapped.ReadOnly();
        errno = 4321;
        if (test.writes) {
            Require(FaultsNamed(test.kind, self, test.name));
            Require(errno == 4321);
            RequireIntact(self, before, sizeof(before));
        } else {
            Invoke(test.kind, self);
            RequireIntact(self, before, sizeof(before));
        }
    }

    for (const ExportCase& test : Cases) {
        GuardedBuffer mapped;
        mapped.NoAccess();
        auto* self = mapped.At<ScriptCallArgumentHandler>(1);
        errno = 4321;
        Require(FaultsNamed(test.kind, self, test.name));
        Require(errno == 4321);
    }

    const std::size_t page = PageBytes();
    constexpr std::size_t MappedPrefix = 8;
    for (const ExportCase& test : Cases) {
        unsigned char* memory = MapTwoPages();
        auto* self = reinterpret_cast<ScriptCallArgumentHandler*>(memory + page - MappedPrefix);
        unsigned char fill[sizeof(ScriptCallArgumentHandler)];
        std::memset(fill, 0xa5, sizeof(fill));
        std::memcpy(self, fill, MappedPrefix);
        if (test.kind != ExportKind::ConstructC1 && test.kind != ExportKind::ConstructC2) {
            ScriptCallArgumentHandler constructed;
            std::memset(&constructed, 0xa5, sizeof(constructed));
            _ZN10Deprecated25ScriptCallArgumentHandlerC1EPN3JSC14JSGlobalObjectE(&constructed, nullptr);
            std::memcpy(self, &constructed, MappedPrefix);
        }
        unsigned char before[MappedPrefix];
        std::memcpy(before, self, MappedPrefix);
        errno = 4321;
        Require(FaultsNamed(test.kind, self, test.name));
        Require(errno == 4321);
        RequireIntact(self, before, MappedPrefix);
        UnmapTwoPages(memory);
    }
}

void RequireOversizedInlineRejected(std::int32_t size, std::int32_t capacity) {
    ScriptCallArgumentHandler handler;
    _ZN10Deprecated25ScriptCallArgumentHandlerC1EPN3JSC14JSGlobalObjectE(&handler, nullptr);
    handler.arguments.size = size;
    handler.arguments.capacity = capacity;
    handler.arguments.buffer = handler.arguments.inlineBuffer;
    unsigned char before[sizeof(handler)];
    std::memcpy(before, &handler, sizeof(before));
    Require(Throws<std::invalid_argument>([&] { _ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEb(&handler, true); }));
    Require(std::memcmp(&handler, before, sizeof(before)) == 0);
    handler.arguments.size = 0;
    handler.arguments.capacity = 8;
    _ZN10Deprecated25ScriptCallArgumentHandlerD1Ev(&handler);
}

void TestAppendOversizedInlineCapacity() {
    ScriptCallArgumentHandler full;
    _ZN10Deprecated25ScriptCallArgumentHandlerC1EPN3JSC14JSGlobalObjectE(&full, nullptr);
    full.arguments.size = 8;
    full.arguments.capacity = 8;
    Require(Throws<std::runtime_error>([&] { _ZN10Deprecated25ScriptCallArgumentHandler14appendArgumentEi(&full, 1); }));
    Require(full.arguments.size == 8);
    _ZN10Deprecated25ScriptCallArgumentHandlerD1Ev(&full);

    constexpr std::int32_t sizes[] = {11, 14, 3000};
    for (const std::int32_t size : sizes) RequireOversizedInlineRejected(size, 4000);
    RequireOversizedInlineRejected(11, 12);
}

} // namespace

int main() {
    TestConstructAndDestroy();
    TestAppend();
    TestAppendDoubleRounding();
    TestGuestPointers();
    TestAppendOversizedInlineCapacity();
    std::puts("ScriptCallArgumentHandler tests passed");
    return 0;
}
