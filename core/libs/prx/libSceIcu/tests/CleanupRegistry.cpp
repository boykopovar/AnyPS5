#include "prx/libSceIcu/CleanupRegistry.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace {

int CustomCalls = 0;
int I18nCalls = 0;

std::int8_t APS5_VABI CleanCustom() {
    ++CustomCalls;
    return 1;
}

std::int8_t APS5_VABI CleanI18n() {
    ++I18nCalls;
    return 1;
}

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "CleanupRegistry test failed: %s\n", what);
    std::abort();
}

template <typename Function>
void ExpectThrow(Function function, const char* what) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return;
    }
    Expect(false, what);
}

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());

    ucln_registerCleanup_nid_postfix(1, CleanCustom);
    ucln_registerCleanup_nid_postfix(7, CleanI18n);
    ucln_cleanupOne_nid_postfix(1);
    Expect(CustomCalls == 1 && I18nCalls == 0, "ucln_cleanupOne invokes only registered library callback");

    ucln_cleanupOne_nid_postfix(1);
    Expect(CustomCalls == 1, "second ucln_cleanupOne does not re-invoke cleared callback");

    ucln_cleanupOne_nid_postfix(7);
    Expect(I18nCalls == 1, "i18n cleanup runs on slot 7");

    ucln_registerCleanup_nid_postfix(0, nullptr);
    ucln_cleanupOne_nid_postfix(0);

    ExpectThrow([&] { ucln_registerCleanup_nid_postfix(-1, CleanCustom); }, "warm up");
    errno = ERANGE;
    ExpectThrow([&] { ucln_cleanupOne_nid_postfix(8); }, "out-of-range library type throws");
    Expect(errno == ERANGE, "errno preserved on invalid ECleanupLibraryType");

    std::puts("cleanup registry tests passed");
    return 0;
}
