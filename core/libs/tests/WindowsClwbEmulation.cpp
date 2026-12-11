#include <cstdint>
#include <cstdio>
#include <cstring>
#include <windows.h>

namespace {

std::uintptr_t g_stub1Ud2 = 0;
std::uintptr_t g_stub2Ud2 = 0;

LONG WINAPI RedirectUd2ToClwb(EXCEPTION_POINTERS* info) {
    if (info->ExceptionRecord->ExceptionCode == EXCEPTION_ILLEGAL_INSTRUCTION) {
        const auto rip = static_cast<std::uintptr_t>(info->ContextRecord->Rip);
        if (rip == g_stub1Ud2 || rip == g_stub2Ud2) {
            info->ContextRecord->Rip += 2;
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

}

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: %s <libc.prx>\n", argv[0]);
        return 2;
    }
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    SetUnhandledExceptionFilter([](EXCEPTION_POINTERS*) -> LONG {
        TerminateProcess(GetCurrentProcess(), 3);
        return EXCEPTION_EXECUTE_HANDLER;
    });
    if (LoadLibraryExA(argv[1], nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS) == nullptr) {
        std::fprintf(stderr, "%s: LoadLibraryEx failed with error %lu\n", argv[1], GetLastError());
        return 1;
    }
    auto* code = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    if (code == nullptr) {
        std::fprintf(stderr, "VirtualAlloc failed with error %lu\n", GetLastError());
        return 1;
    }
    static constexpr std::uint8_t Stub1[] = {
        0xf9,
        0x0f, 0x0b,
        0x66, 0x0f, 0xae, 0x32,
        0x73, 0x05,
        0x48, 0x8d, 0x42, 0x40,
        0xc3,
        0x31, 0xc0,
        0xc3,
    };
    static constexpr std::uint8_t Stub2[] = {
        0x0f, 0x0b,
        0x66, 0x41, 0x0f, 0xae, 0xb4, 0x88, 0x00, 0x10, 0x00, 0x00,
        0x48, 0xff, 0xc1,
        0x49, 0x8d, 0x04, 0x08,
        0xc3,
    };
    std::uint8_t* const stub1 = code;
    std::uint8_t* const stub2 = code + 64;
    std::memcpy(stub1, Stub1, sizeof(Stub1));
    std::memcpy(stub2, Stub2, sizeof(Stub2));
    FlushInstructionCache(GetCurrentProcess(), code, 4096);
    g_stub1Ud2 = reinterpret_cast<std::uintptr_t>(stub1 + 1);
    g_stub2Ud2 = reinterpret_cast<std::uintptr_t>(stub2);
    void* const handler = AddVectoredExceptionHandler(1, RedirectUd2ToClwb);
    if (handler == nullptr) {
        std::fprintf(stderr, "AddVectoredExceptionHandler failed\n");
        return 1;
    }

    using Fn1 = std::uint64_t (*)(std::uint64_t, std::uint64_t);
    using Fn2 = std::uint64_t (*)(std::uint64_t, std::uint64_t, std::uint64_t);
    const auto fn1 = reinterpret_cast<Fn1>(stub1);
    const auto fn2 = reinterpret_cast<Fn2>(stub2);

    const std::uint64_t res1 = fn1(0, 0x1000);
    if (res1 != 0x1040) {
        std::fprintf(stderr, "stub1 failed: res=0x%llx\n", static_cast<unsigned long long>(res1));
        RemoveVectoredExceptionHandler(handler);
        return 1;
    }

    const std::uint64_t res2 = fn2(0x20, 0, 0x2000);
    if (res2 != 0x2021) {
        std::fprintf(stderr, "stub2 failed: res=0x%llx\n", static_cast<unsigned long long>(res2));
        RemoveVectoredExceptionHandler(handler);
        return 1;
    }

    RemoveVectoredExceptionHandler(handler);
    std::puts("windows_clwb_emulation: ok");
    return 0;
}
