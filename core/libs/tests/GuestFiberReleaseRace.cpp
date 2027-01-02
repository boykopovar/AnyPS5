#include "prx/libSceFiber/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <sys/mman.h>

namespace {

constexpr std::int32_t SCE_OK = 0;
constexpr std::int32_t FiberErrorState = static_cast<std::int32_t>(0x80590006);
constexpr std::size_t HostStackMargin = 1024 * 1024;

enum class Interrupt { None, RunAtUnmap, RunAtMap, FinalizeAfterMagicCheck };

alignas(16) std::uint8_t g_context[16384];
alignas(8) std::uint8_t g_storage[256];
FiberObject* const g_fiber = reinterpret_cast<FiberObject*>(g_storage);

Interrupt g_interrupt = Interrupt::None;
std::int32_t g_interruptResult = 0;
int g_entries = 0;

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "fiber release race check failed at line %d (interrupting call returned 0x%x, entry ran %d times)\n", line, static_cast<unsigned>(g_interruptResult), g_entries);
    std::abort();
}
#define Require(value) Check((value), __LINE__)

void APS5_VABI Entry(std::uint64_t, std::uint64_t) {
    ++g_entries;
    for (;;) sceFiberReturnToThread(0, nullptr);
}

std::int32_t Initialize() {
    return _sceFiberInitializeImpl_nid_postfix(g_fiber, "race", Entry, 0, g_context, sizeof(g_context), nullptr, 0);
}

std::int32_t Run() {
    return sceFiberRun_nid_postfix(g_fiber, 0, nullptr);
}

void RunAt(Interrupt point, std::size_t length) {
    if (g_interrupt != point || length < HostStackMargin) return;
    g_interrupt = Interrupt::None;
    g_interruptResult = Run();
}

}

extern "C" void* mmap(void* address, std::size_t length, int protection, int flags, int descriptor, off_t offset) noexcept {
    static const auto actual = reinterpret_cast<decltype(&mmap)>(dlsym(RTLD_NEXT, "mmap"));
    RunAt(Interrupt::RunAtMap, length);
    return actual(address, length, protection, flags, descriptor, offset);
}

extern "C" int munmap(void* address, std::size_t length) noexcept {
    static const auto actual = reinterpret_cast<decltype(&munmap)>(dlsym(RTLD_NEXT, "munmap"));
    RunAt(Interrupt::RunAtUnmap, length);
    return actual(address, length);
}

extern "C" bool GuestCopyIn_nid_no_patch(void* destination, const void* source, std::size_t bytes) {
    static const auto actual = reinterpret_cast<decltype(&GuestCopyIn_nid_no_patch)>(dlsym(RTLD_NEXT, "GuestCopyIn_nid_no_patch"));
    const bool copied = actual(destination, source, bytes);
    if (g_interrupt == Interrupt::FinalizeAfterMagicCheck && source == g_storage) {
        g_interrupt = Interrupt::None;
        g_interruptResult = sceFiberFinalize(g_fiber);
    }
    return copied;
}

int main() {
    Require(Initialize() == SCE_OK);
    for (const auto point : {Interrupt::RunAtUnmap, Interrupt::RunAtMap}) {
        g_interrupt = point;
        g_interruptResult = SCE_OK;
        Require(Initialize() == SCE_OK);
        Require(g_interrupt == Interrupt::None);
        Require(g_interruptResult == FiberErrorState);
        Require(g_entries == 0);
    }

    g_interrupt = Interrupt::FinalizeAfterMagicCheck;
    g_interruptResult = FiberErrorState;
    const auto runResult = Run();
    Require(g_interrupt == Interrupt::None);
    Require(g_interruptResult == SCE_OK);
    Require(runResult == FiberErrorState);
    Require(g_entries == 0);

    Require(Initialize() == SCE_OK);
    Require(Run() == SCE_OK);
    Require(g_entries == 1);
    Require(sceFiberFinalize(g_fiber) == SCE_OK);
}
