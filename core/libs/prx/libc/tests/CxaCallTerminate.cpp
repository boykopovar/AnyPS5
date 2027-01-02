#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/exceptions/Runtime.hpp"
#include "prx/libc/include/exceptions/Unwind.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <typeinfo>
#if defined(__linux__) && defined(__x86_64__)
#include <dlfcn.h>
#include <sys/prctl.h>
#endif
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

LibcException::Header* expectedHeader = nullptr;
LibcException::Globals* expectedGlobals = nullptr;

void Require(bool condition, int line) {
    if (condition) {
        return;
    }
    std::fprintf(stderr, "cxa_call_terminate check failed at line %d\n", line);
    std::fflush(stderr);
    std::_Exit(5);
}

#define REQUIRE(value) Require((value), __LINE__)

void NativeTerminateHandler() {
    REQUIRE(expectedGlobals != nullptr && expectedHeader != nullptr);
    REQUIRE(expectedGlobals->caught == expectedHeader);
    REQUIRE(expectedHeader->handlers == 1);
    REQUIRE(__cxa_uncaught_exceptions_nid_postfix() == 0);
    REQUIRE(!__cxa_uncaught_exception_nid_postfix());
    const std::type_info* currentType = __cxa_current_exception_type_nid_postfix();
    REQUIRE(currentType != nullptr && std::strcmp(currentType->name(), typeid(int).name()) == 0);
    std::fputs("native-handler-invoked\n", stderr);
    std::fflush(stderr);
}

LibcTerminateHandler previousHandler = nullptr;

void ChainedTerminateHandler() {
    std::fputs("chained-handler-invoked\n", stderr);
    std::fflush(stderr);
    previousHandler();
}

void ForeignTerminateHandler() {
    REQUIRE(expectedGlobals != nullptr);
    REQUIRE(expectedGlobals->caught != nullptr);
    REQUIRE(expectedGlobals->caught->handlers == 1);
    REQUIRE(__cxa_current_exception_type_nid_postfix() == nullptr);
    std::fputs("foreign-handler-invoked\n", stderr);
    std::fflush(stderr);
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        return 2;
    }
#ifdef _WIN32
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
#if defined(__linux__) && defined(__x86_64__)
    REQUIRE(prctl(PR_SET_NAME, "terminate-test", 0, 0, 0) == 0);
    if (std::strcmp(argv[1], "host") == 0) {
        void* library = dlopen("libstdc++.so.6", RTLD_NOW | RTLD_NOLOAD);
        REQUIRE(library != nullptr);
        const auto terminate = reinterpret_cast<void (*)()>(dlsym(library, "_ZSt9terminatev"));
        REQUIRE(terminate != nullptr);
        terminate();
        return 4;
    }
#endif
    if (std::strcmp(argv[1], "chained-handler") == 0) {
        previousHandler = _ZSt13set_terminatePFvvE_nid_postfix(ChainedTerminateHandler);
        __cxa_call_terminate_nid_postfix(nullptr);
    }
    if (std::strcmp(argv[1], "null") == 0) {
        __cxa_call_terminate_nid_postfix(nullptr);
    }
    if (std::strcmp(argv[1], "native-default") == 0) {
        void* object = __cxa_allocate_exception_nid_postfix(sizeof(int));
        REQUIRE(object != nullptr);
        *static_cast<int*>(object) = 77;
        auto* header = __cxa_init_primary_exception_nid_postfix(
            object, const_cast<std::type_info*>(&typeid(int)), nullptr);
        REQUIRE(header != nullptr);
        __cxa_call_terminate_nid_postfix(&header->unwind);
    }
    if (std::strcmp(argv[1], "native-handler") == 0) {
        void* object = __cxa_allocate_exception_nid_postfix(sizeof(int));
        REQUIRE(object != nullptr);
        *static_cast<int*>(object) = 99;
        auto* header = __cxa_init_primary_exception_nid_postfix(
            object, const_cast<std::type_info*>(&typeid(int)), nullptr);
        auto* globals = static_cast<LibcException::Globals*>(__cxa_get_globals_nid_postfix());
        REQUIRE(header != nullptr && globals != nullptr);
        globals->uncaught = 1;
        expectedHeader = header;
        expectedGlobals = globals;
        _ZSt13set_terminatePFvvE_nid_postfix(NativeTerminateHandler);
        __cxa_call_terminate_nid_postfix(&header->unwind);
    }
    if (std::strcmp(argv[1], "foreign") == 0) {
        _Unwind_Exception foreign {};
        foreign.exception_class = 0x123456789abcdef0ULL;
        __cxa_call_terminate_nid_postfix(&foreign);
    }
    if (std::strcmp(argv[1], "foreign-handler") == 0) {
        _Unwind_Exception foreign {};
        foreign.exception_class = 0x123456789abcdef0ULL;
        auto* globals = static_cast<LibcException::Globals*>(__cxa_get_globals_nid_postfix());
        REQUIRE(globals != nullptr);
        expectedGlobals = globals;
        _ZSt13set_terminatePFvvE_nid_postfix(ForeignTerminateHandler);
        __cxa_call_terminate_nid_postfix(&foreign);
    }
    return 3;
}
