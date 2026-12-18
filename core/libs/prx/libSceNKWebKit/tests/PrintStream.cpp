#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libc/include/Api.hpp"

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "WTF PrintStream check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

struct TestStream {
    void* const* vtable;
    std::string* log;
};

void APS5_VABI Unexpected(TestStream*) {
    std::abort();
}

void APS5_VABI Vprintf(TestStream* self, const char* format, VaList* arguments) {
    char buffer[256];
    Require(vsnprintf_nid_postfix(buffer, sizeof(buffer), format, arguments) >= 0);
    *self->log += '[';
    *self->log += buffer;
    *self->log += ']';
}

void* const testVtable[] = {
    reinterpret_cast<void*>(&Unexpected),
    reinterpret_cast<void*>(&Unexpected),
    reinterpret_cast<void*>(&Vprintf),
    reinterpret_cast<void*>(&Unexpected),
    reinterpret_cast<void*>(&Unexpected),
    reinterpret_cast<void*>(&Unexpected),
};

void* const nullSlotVtable[] = {
    reinterpret_cast<void*>(&Unexpected),
    reinterpret_cast<void*>(&Unexpected),
    nullptr,
    reinterpret_cast<void*>(&Unexpected),
    reinterpret_cast<void*>(&Unexpected),
    reinterpret_cast<void*>(&Unexpected),
};

struct GuardedPages {
    void* base{nullptr};
    std::size_t pageSize{0};
    std::size_t totalSize{0};

    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        totalSize = pageSize * 3;
        base = VirtualAlloc(nullptr, totalSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(base != nullptr);
        DWORD oldProtect = 0;
        Require(VirtualProtect(static_cast<char*>(base) + pageSize, pageSize, PAGE_READONLY, &oldProtect) != 0);
        Require(VirtualProtect(static_cast<char*>(base) + pageSize * 2, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
#else
        pageSize = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        totalSize = pageSize * 3;
        base = mmap(nullptr, totalSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(base != MAP_FAILED);
        Require(mprotect(static_cast<char*>(base) + pageSize, pageSize, PROT_READ) == 0);
        Require(mprotect(static_cast<char*>(base) + pageSize * 2, pageSize, PROT_NONE) == 0);
#endif
    }

    ~GuardedPages() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, totalSize);
#endif
    }

    char* ReadOnly() const {
        return static_cast<char*>(base) + pageSize;
    }

    char* Guard() const {
        return static_cast<char*>(base) + pageSize * 2;
    }
};

template<typename TFunction>
bool ThrowsInvalidArgument(TFunction function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

template<typename TFunction>
bool ThrowsNotImplemented(TFunction function, const char* symbol) {
    try {
        function();
    } catch (const std::runtime_error& error) {
        return std::string(error.what()) == std::string(symbol) + " not implemented";
    }
    return false;
}

void TestPrintfForwarding() {
    std::string log;
    TestStream stream{testVtable, &log};
    auto* out = reinterpret_cast<NKWebKit::WtfDumpAbi::PrintStream*>(&stream);

    _ZN3WTF11PrintStream6printfEPKcz(out, "plain");
    _ZN3WTF11PrintStream6printfEPKcz(out, " %s:%d:%.2f", "val", 42, 3.5);
    _ZN3WTF11PrintStream20printfVariableFormatEPKcz(out, " %u-%s", 7u, "ok");

    const char* dynamicFormat = " %ld/%c";
    _ZN3WTF11PrintStream20printfVariableFormatEPKcz(out, dynamicFormat, -9LL, 'Z');

    Require(log == "[plain][ val:42:3.50][ 7-ok][ -9/Z]");
}

void TestNullStreams() {
    std::string log;
    TestStream nullVtableStream{nullptr, &log};
    auto* badOut = reinterpret_cast<NKWebKit::WtfDumpAbi::PrintStream*>(&nullVtableStream);

    Require(ThrowsInvalidArgument([&] {
        _ZN3WTF11PrintStream6printfEPKcz(nullptr, "%d", 1);
    }));
    Require(ThrowsInvalidArgument([&] {
        _ZN3WTF11PrintStream20printfVariableFormatEPKcz(nullptr, "%d", 1);
    }));
    Require(ThrowsInvalidArgument([&] {
        _ZN3WTF11PrintStream6printfEPKcz(badOut, "%d", 1);
    }));
    Require(ThrowsInvalidArgument([&] {
        _ZN3WTF11PrintStream20printfVariableFormatEPKcz(badOut, "%d", 1);
    }));
    Require(log.empty());
}

void TestGuestPointers() {
    GuardedPages pages;
    std::string log;
    constexpr const char* kPrintfSymbol = "_ZN3WTF11PrintStream6printfEPKcz";
    constexpr const char* kPrintfVarSymbol = "_ZN3WTF11PrintStream20printfVariableFormatEPKcz";

    auto* guardStream = reinterpret_cast<NKWebKit::WtfDumpAbi::PrintStream*>(pages.Guard());
    Require(ThrowsNotImplemented([&] {
        _ZN3WTF11PrintStream6printfEPKcz(guardStream, "%s", "x");
    }, kPrintfSymbol));
    Require(ThrowsNotImplemented([&] {
        _ZN3WTF11PrintStream20printfVariableFormatEPKcz(guardStream, "%s", "x");
    }, kPrintfVarSymbol));

    TestStream badVtableStream{reinterpret_cast<void* const*>(pages.Guard()), &log};
    auto* badVtableOut = reinterpret_cast<NKWebKit::WtfDumpAbi::PrintStream*>(&badVtableStream);
    Require(ThrowsNotImplemented([&] {
        _ZN3WTF11PrintStream6printfEPKcz(badVtableOut, "%s", "x");
    }, kPrintfSymbol));
    Require(ThrowsNotImplemented([&] {
        _ZN3WTF11PrintStream20printfVariableFormatEPKcz(badVtableOut, "%s", "x");
    }, kPrintfVarSymbol));

    TestStream badSlotStream{reinterpret_cast<void* const*>(pages.Guard() - sizeof(void*)), &log};
    auto* badSlotOut = reinterpret_cast<NKWebKit::WtfDumpAbi::PrintStream*>(&badSlotStream);
    Require(ThrowsNotImplemented([&] {
        _ZN3WTF11PrintStream6printfEPKcz(badSlotOut, "%s", "x");
    }, kPrintfSymbol));
    Require(ThrowsNotImplemented([&] {
        _ZN3WTF11PrintStream20printfVariableFormatEPKcz(badSlotOut, "%s", "x");
    }, kPrintfVarSymbol));

    TestStream nullSlotStream{nullSlotVtable, &log};
    auto* nullSlotOut = reinterpret_cast<NKWebKit::WtfDumpAbi::PrintStream*>(&nullSlotStream);
    Require(ThrowsNotImplemented([&] {
        _ZN3WTF11PrintStream6printfEPKcz(nullSlotOut, "%s", "x");
    }, kPrintfSymbol));
    Require(ThrowsNotImplemented([&] {
        _ZN3WTF11PrintStream20printfVariableFormatEPKcz(nullSlotOut, "%s", "x");
    }, kPrintfVarSymbol));

    void* const nonExecSlotVtable[] = {
        reinterpret_cast<void*>(&Unexpected),
        reinterpret_cast<void*>(&Unexpected),
        pages.ReadOnly(),
        reinterpret_cast<void*>(&Unexpected),
        reinterpret_cast<void*>(&Unexpected),
        reinterpret_cast<void*>(&Unexpected),
    };
    TestStream nonExecSlotStream{nonExecSlotVtable, &log};
    auto* nonExecSlotOut = reinterpret_cast<NKWebKit::WtfDumpAbi::PrintStream*>(&nonExecSlotStream);
    Require(ThrowsNotImplemented([&] {
        _ZN3WTF11PrintStream6printfEPKcz(nonExecSlotOut, "%s", "x");
    }, kPrintfSymbol));
    Require(ThrowsNotImplemented([&] {
        _ZN3WTF11PrintStream20printfVariableFormatEPKcz(nonExecSlotOut, "%s", "x");
    }, kPrintfVarSymbol));

    Require(log.empty());
}

}  // namespace

int main() {
    TestPrintfForwarding();
    TestNullStreams();
    TestGuestPointers();
    return 0;
}
