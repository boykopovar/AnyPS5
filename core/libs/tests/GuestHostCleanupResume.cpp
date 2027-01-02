#include "prx/libc/include/Api.hpp"

#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace {

int cleanups = 0;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "host cleanup resume: %s\n", message);
    std::abort();
}

struct Cleanup {
    ~Cleanup() { ++cleanups; }
};

[[gnu::noinline]] void ThrowGuest() { _ZSt18_Xinvalid_argumentPKc_nid_postfix("guest exception"); }

[[gnu::noinline]] void ThrowGuestThroughCleanup() {
    Cleanup cleanup;
    ThrowGuest();
}

[[gnu::noinline]] void ThrowGuestThroughTwoCleanups() {
    Cleanup cleanup;
    ThrowGuestThroughCleanup();
}

struct CatchingCleanup {
    ~CatchingCleanup() {
        try {
            ThrowGuestThroughCleanup();
        } catch (const std::invalid_argument&) {
            cleanups += 10;
        }
    }
};

[[gnu::noinline]] void ThrowGuestThroughCatchingCleanup() {
    CatchingCleanup cleanup;
    ThrowGuest();
}

[[gnu::noinline]] void RethrowGuest() {
    try {
        ThrowGuest();
    } catch (...) {
        throw;
    }
}

[[gnu::noinline]] void RethrowGuestThroughCleanup() {
    Cleanup cleanup;
    RethrowGuest();
}

[[gnu::noinline]] void ThrowHostThroughCleanup() {
    Cleanup cleanup;
    throw std::runtime_error("host exception");
}

template <typename TException>
bool Caught(void (*action)(), int expectedCleanups) {
    cleanups = 0;
    try {
        action();
    } catch (const TException&) {
        return cleanups == expectedCleanups;
    }
    return false;
}

bool CaughtAny(void (*action)(), int expectedCleanups) {
    cleanups = 0;
    try {
        action();
    } catch (...) {
        return cleanups == expectedCleanups;
    }
    return false;
}

}

int main() {
    Require(Caught<std::invalid_argument>(ThrowGuestThroughCleanup, 1), "a guest exception reaches a typed catch through a host cleanup");
    Require(Caught<std::invalid_argument>(ThrowGuestThroughTwoCleanups, 2), "a guest exception reaches a typed catch through two host cleanups");
    Require(Caught<std::invalid_argument>(ThrowGuestThroughCatchingCleanup, 11),
            "a host cleanup throws and catches a guest exception while another one unwinds");
    Require(CaughtAny(RethrowGuestThroughCleanup, 1), "a guest exception rethrown by a host catch passes a host cleanup");
    Require(Caught<std::runtime_error>(ThrowHostThroughCleanup, 1), "a host exception reaches a typed catch through a host cleanup");
    std::puts("host cleanup resume checks passed");
    return 0;
}
