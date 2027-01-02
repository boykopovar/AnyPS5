#include "prx/libSceLibcInternal/include/InventoryExports6.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "tests/GuardedBuffer.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <type_traits>

namespace {

constexpr auto CheckName = _ZSt15_sceLibcLocinfoPKc_nid_postfix;
static_assert(std::is_same_v<decltype(&_ZSt15_sceLibcLocinfoPKc_nid_postfix), void (APS5_VABI *)(const char*)>);

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "_sceLibcLocinfo: %s\n", message);
    std::abort();
}

void RequireBadName(const char* name) {
    try {
        CheckName(name);
    } catch (const GuestFaultError&) {
        Require(false, "invalid locale name faulted");
    } catch (const std::runtime_error& error) {
        LibcException::ExceptionObject expected{};
        _ZNSt13runtime_errorC1EPKc_nid_postfix(&expected, "");
        const void* vtable = nullptr;
        std::memcpy(&vtable, static_cast<const void*>(&error), sizeof(vtable));
        const bool guestRuntimeError = vtable == expected.vtable;
        _ZNSt13runtime_errorD1Ev_nid_no_patch(&expected);
        Require(guestRuntimeError, "guest runtime_error vtable");
        const auto* object = reinterpret_cast<const LibcException::ExceptionObject*>(&error);
        Require(std::strcmp(_ZNKSt13runtime_error4whatEv_nid_postfix(object), "bad locale name") == 0, "guest runtime_error message");
        return;
    }
    Require(false, "invalid locale name accepted");
}

void RequireFault(const char* name) {
    try {
        CheckName(name);
    } catch (const GuestFaultError&) {
        return;
    }
    Require(false, "unreadable name did not fault");
}

}

int main() {
    CheckName("");
    CheckName("C");
    RequireBadName(nullptr);
    RequireBadName("C.UTF-8");
    RequireBadName("POSIX");
    RequireBadName("c");

    GuardedBuffer page;
    char* last = page.At<char>(1);
    *last = '\0';
    CheckName(last);
    last[-1] = 'C';
    CheckName(last - 1);
    *last = 'X';
    RequireBadName(last);
    RequireBadName(last - 1);
    *last = 'C';
    RequireFault(last);
    RequireFault(last + 1);
    return 0;
}
