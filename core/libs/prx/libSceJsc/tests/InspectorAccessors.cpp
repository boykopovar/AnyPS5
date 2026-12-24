#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceJsc/libSceJsc.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#endif

using Jsc::InspectorAbi::AsyncCallIdentifier;
using Jsc::InspectorAbi::InjectedScriptHost;
using Jsc::InspectorAbi::OptionalString;
using Jsc::InspectorAbi::RemoteTarget;

namespace {

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "Inspector accessors check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

template<typename F> bool Throws(F function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

void TestAsyncCallIdentifier() {
    const AsyncCallIdentifier timer = _ZN9Inspector22InspectorDebuggerAgent19asyncCallIdentifierENS0_13AsyncCallTypeEi(0, 7);
    Require(timer.type == 0 && timer.callbackId == 7);
    const AsyncCallIdentifier frame = _ZN9Inspector22InspectorDebuggerAgent19asyncCallIdentifierENS0_13AsyncCallTypeEi(3, -1);
    Require(frame.type == 3 && frame.callbackId == -1);
    const AsyncCallIdentifier large = _ZN9Inspector22InspectorDebuggerAgent19asyncCallIdentifierENS0_13AsyncCallTypeEi(5, INT32_MIN);
    Require(large.type == 5 && large.callbackId == INT32_MIN);
}

void TestRemoteTargets() {
    RemoteTarget target{reinterpret_cast<const void*>(0x1000), 42, false};
    Require(!_ZNK9Inspector22RemoteInspectionTarget22remoteDebuggingAllowedEv(&target));
    Require(_ZNK9Inspector22RemoteAutomationTarget20remoteControlAllowedEv(&target));
    target.flag = true;
    Require(_ZNK9Inspector22RemoteInspectionTarget22remoteDebuggingAllowedEv(&target));
    Require(!_ZNK9Inspector22RemoteAutomationTarget20remoteControlAllowedEv(&target));
    target.identifier = 0;
    Require(_ZNK9Inspector22RemoteInspectionTarget22remoteDebuggingAllowedEv(&target));
    Require(Throws([] { _ZNK9Inspector22RemoteInspectionTarget22remoteDebuggingAllowedEv(nullptr); }));
    Require(Throws([] { _ZNK9Inspector22RemoteAutomationTarget20remoteControlAllowedEv(nullptr); }));
    Require(Throws([] {
        _ZNK9Inspector22RemoteInspectionTarget22remoteDebuggingAllowedEv(reinterpret_cast<const RemoteTarget*>(std::uintptr_t{0x10}));
    }));
    Require(Throws([] {
        _ZNK9Inspector22RemoteAutomationTarget20remoteControlAllowedEv(reinterpret_cast<const RemoteTarget*>(std::uintptr_t{0x10}));
    }));
}

void TestRemoteAutomationTargetCopy() {
    const RemoteTarget source{reinterpret_cast<const void*>(0x3000), 9, true};
    RemoteTarget copy{reinterpret_cast<const void*>(0x4000), 0, false};
    _ZN9Inspector22RemoteAutomationTargetC2ERKS0_(&copy, &source);
    Require(copy.identifier == 9 && copy.flag);
    Require(copy.vtable == reinterpret_cast<const void*>(0x4000));
    Require(!_ZNK9Inspector22RemoteAutomationTarget20remoteControlAllowedEv(&copy));
    const RemoteTarget unpaired{reinterpret_cast<const void*>(0x3000), 0, false};
    _ZN9Inspector22RemoteAutomationTargetC2ERKS0_(&copy, &unpaired);
    Require(copy.identifier == 0 && !copy.flag);
    _ZN9Inspector22RemoteAutomationTargetC2ERKS0_(&copy, &copy);
    Require(copy.identifier == 0 && !copy.flag);
    Require(Throws([&] { _ZN9Inspector22RemoteAutomationTargetC2ERKS0_(nullptr, &source); }));
    Require(Throws([&] { _ZN9Inspector22RemoteAutomationTargetC2ERKS0_(&copy, nullptr); }));
    Require(Throws([&] { _ZN9Inspector22RemoteAutomationTargetC2ERKS0_(&copy, reinterpret_cast<const RemoteTarget*>(std::uintptr_t{0x10})); }));
#ifdef _WIN32
    auto* page = static_cast<unsigned char*>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(page != nullptr);
    std::memset(page, 0xA5, 4096);
    DWORD previous = 0;
    Require(VirtualProtect(page, 4096, PAGE_READONLY, &previous) != 0);
#else
    void* mapped = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    Require(mapped != MAP_FAILED);
    auto* page = static_cast<unsigned char*>(mapped);
    std::memset(page, 0xA5, 4096);
    Require(mprotect(page, 4096, PROT_READ) == 0);
#endif
    unsigned char expected[sizeof(RemoteTarget)];
    std::memcpy(expected, page, sizeof(expected));
    errno = 1234;
    Require(Throws([&] { _ZN9Inspector22RemoteAutomationTargetC2ERKS0_(reinterpret_cast<RemoteTarget*>(page), &source); }));
    Require(errno == 1234);
    Require(std::memcmp(page, expected, sizeof(expected)) == 0);
#ifdef _WIN32
    Require(VirtualFree(page, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(page, 4096) == 0);
#endif
}

void TestSavedResultAlias() {
    int impl = 0;
    InjectedScriptHost host{reinterpret_cast<const void*>(0x2000), 1, nullptr, {true, &impl}};
    const OptionalString* alias = _ZNK9Inspector18InjectedScriptHost16savedResultAliasEv(&host);
    Require(alias == &host.savedResultAlias);
    Require(reinterpret_cast<const char*>(alias) - reinterpret_cast<const char*>(&host) == 24);
    Require(alias->engaged && alias->impl == &impl);
    host.savedResultAlias = {false, nullptr};
    Require(!_ZNK9Inspector18InjectedScriptHost16savedResultAliasEv(&host)->engaged);
    Require(Throws([] { _ZNK9Inspector18InjectedScriptHost16savedResultAliasEv(nullptr); }));
}

} // namespace

int main() {
    TestAsyncCallIdentifier();
    TestRemoteTargets();
    TestRemoteAutomationTargetCopy();
    TestSavedResultAlias();
    std::puts("Inspector accessors tests passed");
    return 0;
}
