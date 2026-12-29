#include "prx/libSceAgc/Misc/include/Platform.hpp"
#include "prx/libSceAgc/include/Agc.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/Shutdown.hpp"

#include <array>
#include <cstdio>
#include <cstring>
#include <stdexcept>

namespace {

void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

template <typename TAction>
void expectFault(TAction action) {
    constexpr const char* expected = "sceAgcGetIsTrinityMode called with an input the console module faults on";
    try {
        action();
    } catch (const std::runtime_error& error) {
        check(std::strncmp(error.what(), expected, std::strlen(expected)) == 0, "exception was not a console fault");
        return;
    }
    throw std::runtime_error("expected a console-fault exception");
}

void testTrinityMode() {
    std::array<bool, 3> flags{true, true, true};
    check(sceAgcGetIsTrinityMode(&flags[1]) == 0, "Trinity mode query did not return 0");
    check(!flags[1], "base PS5 GPU reported as Trinity");
    check(flags[0] && flags[2], "Trinity mode query wrote past its one-byte flag");
}

void testRejections() {
    expectFault([] { sceAgcGetIsTrinityMode(nullptr); });
    expectFault([] { sceAgcGetIsTrinityMode(reinterpret_cast<bool*>(std::uintptr_t{0x10})); });
}

void testExportLinked() {
    auto* volatile linked = &sceAgcSuspendPointAndCheckStatus;
    check(linked != nullptr, "sceAgcSuspendPointAndCheckStatus is not linked");
}

}

int main() {
    try {
        testTrinityMode();
        testRejections();
        testExportLinked();
        LibcRunShutdown_nid_postfix();
        std::puts("AGC platform tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        try { LibcRunShutdown_nid_postfix(); }
        catch (const std::exception& shutdown) { std::fprintf(stderr, "shutdown: %s\n", shutdown.what()); }
        return 1;
    }
}
