#include "prx/libSceLibcInternal/include/Forwards.hpp"
#include <cstdio>
#include <cstring>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstdlib>
#endif

namespace {

volatile bool returned = false;

void AbortProbe() {
    abort_nid_disambig1_nid_postfix();
}

void TerminateProbe() {
    _Exit_nid_disambig1_nid_postfix(42);
    returned = true;
}

void ExitProbe() {
    exit_nid_disambig1_nid_postfix(43);
    returned = true;
}

}

int main(int argc, char** argv) {
    if (argc != 2) return 2;
#ifdef _WIN32
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
    void (*volatile probe)() = nullptr;
    if (std::strcmp(argv[1], "abort") == 0) probe = AbortProbe;
    if (std::strcmp(argv[1], "_Exit") == 0) probe = TerminateProbe;
    if (std::strcmp(argv[1], "exit") == 0) probe = ExitProbe;
    if (probe == nullptr) return 2;
    std::fprintf(stderr, "probe: %p\n", reinterpret_cast<void*>(probe));
    std::fflush(stderr);
    probe();
    return 3;
}
