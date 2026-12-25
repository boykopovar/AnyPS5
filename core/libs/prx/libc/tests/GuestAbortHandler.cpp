#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

extern "C" [[noreturn]] void APS5_VABI abort_nid_postfix(
    std::uint64_t, std::uint64_t, std::uint64_t,
    std::uint64_t, std::uint64_t, std::uint64_t);
extern "C" [[noreturn]] void APS5_VABI _Exit_nid_postfix(int);

namespace {

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "abort_handler_s: %s\n", message);
        std::abort();
    }
}

void DirectAbortProbe() {
    abort_nid_postfix(0, 0, 0, 0, 0, 0);
}

void DirectExitProbe() {
    _Exit_nid_postfix(42);
}

}

int main(int argc, char** argv) {
    if (argc != 2) return 2;
#ifdef _WIN32
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
    if (std::strcmp(argv[1], "message") == 0) {
        int context = 42;
        abort_handler_s_nid_postfix("constraint failed", &context, 22);
    }
    if (std::strcmp(argv[1], "empty") == 0) {
        abort_handler_s_nid_postfix("", nullptr, 0);
    }
    if (std::strcmp(argv[1], "constraint") == 0) {
        int item = 7;
        set_constraint_handler_s_nid_postfix(reinterpret_cast<void*>(&abort_handler_s_nid_postfix));
        bsearch_s_nid_postfix(nullptr, &item, 1, sizeof(int), nullptr, nullptr);
        return 4;
    }
    if (std::strcmp(argv[1], "direct") == 0) {
        std::fprintf(stderr, "direct-reference: %p\n", reinterpret_cast<void*>(&DirectAbortProbe));
        std::fflush(stderr);
        DirectAbortProbe();
        return 6;
    }
    if (std::strcmp(argv[1], "directexit") == 0) {
        std::fprintf(stderr, "direct-reference: %p\n", reinterpret_cast<void*>(&DirectExitProbe));
        std::fflush(stderr);
        DirectExitProbe();
        return 6;
    }
    if (std::strcmp(argv[1], "null") == 0) {
        bool faulted = false;
        try {
            abort_handler_s_nid_postfix(nullptr, nullptr, 0);
        } catch (const GuestFaultError&) {
            faulted = true;
        }
        Require(faulted, "abort_handler_s(nullptr) must fault");
        void* const previous = set_constraint_handler_s_nid_postfix(
            reinterpret_cast<void*>(&abort_handler_s_nid_postfix));
        Require(previous != nullptr, "previous constraint handler must be non-null");
        Require(
            set_constraint_handler_s_nid_postfix(previous) ==
                reinterpret_cast<void*>(&abort_handler_s_nid_postfix),
            "set_constraint_handler_s did not return abort_handler_s");
        return 0;
    }
    return 5;
}
