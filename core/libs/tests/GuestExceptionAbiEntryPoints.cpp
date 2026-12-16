#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <typeinfo>

namespace {

void Require(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "exception ABI entry point check failed at line %d\n", line);
    std::exit(1);
}
#define REQUIRE(value) Require((value), __LINE__)

struct UnwindGuard {
    int& destroyed;
    ~UnwindGuard() {
        REQUIRE(__cxa_uncaught_exceptions_nid_postfix() == 1);
        ++destroyed;
    }
};

[[gnu::noinline]] void TriggerBadTypeid(int& destroyed) {
    UnwindGuard guard{destroyed};
    __cxa_bad_typeid_nid_postfix();
}

void CheckBadTypeid() {
    int destroyed = 0;
    bool caughtWrongType = false;
    bool caughtBadTypeid = false;
    std::exception_ptr captured;
    try {
        TriggerBadTypeid(destroyed);
        REQUIRE(false);
    } catch (const std::bad_cast&) {
        caughtWrongType = true;
    } catch (const std::bad_typeid& error) {
        caughtBadTypeid = true;
        REQUIRE(std::strcmp(error.what(), "std::bad_typeid") == 0);
        REQUIRE(typeid(error) == typeid(std::bad_typeid));
        REQUIRE(__cxa_uncaught_exceptions_nid_postfix() == 0);
        captured = std::current_exception();
    }
    REQUIRE(!caughtWrongType && caughtBadTypeid);
    REQUIRE(destroyed == 1);
    REQUIRE(static_cast<bool>(captured));

    bool caughtAsBase = false;
    try {
        std::rethrow_exception(captured);
        REQUIRE(false);
    } catch (const std::exception& error) {
        caughtAsBase = true;
        REQUIRE(std::strcmp(error.what(), "std::bad_typeid") == 0);
        REQUIRE(typeid(error) == typeid(std::bad_typeid));
    }
    REQUIRE(caughtAsBase);
    REQUIRE(!__cxa_uncaught_exception_nid_postfix() && __cxa_uncaught_exceptions_nid_postfix() == 0);
}

}

int main() {
    REQUIRE(!__cxa_uncaught_exception_nid_postfix() && __cxa_uncaught_exceptions_nid_postfix() == 0);
    REQUIRE(!_ZSt18uncaught_exceptionv_nid_postfix());

    void* const globals = __cxa_get_globals_nid_postfix();
    REQUIRE(globals != nullptr && __cxa_get_globals_fast_nid_postfix() == globals && __cxa_get_globals_nid_postfix() == globals);

    void* const first = __cxa_allocate_dependent_exception_nid_postfix();
    void* const second = __cxa_allocate_dependent_exception_nid_postfix();
    REQUIRE(first != nullptr && second != nullptr && first != second);
    __cxa_free_dependent_exception_nid_postfix(first);
    __cxa_free_dependent_exception_nid_postfix(second);
    __cxa_free_dependent_exception_nid_postfix(nullptr);

    CheckBadTypeid();

    std::puts("exception ABI entry points passed");
    return 0;
}
