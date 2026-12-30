#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <typeinfo>

struct TypeRecord { const void* const* vtable; const char* name; const TypeRecord* base; };
struct Vtable { std::ptrdiff_t offset; const TypeRecord* type; const void* destroy; const void* deleteObject; const char* (APS5_VABI *what)(const LibcException::ExceptionObject*); };

extern "C" {
extern const TypeRecord _ZTISt9bad_alloc_nid_postfix;
extern const TypeRecord _ZTISt20bad_array_new_length_nid_postfix;
extern const Vtable _ZTVSt20bad_array_new_length_nid_postfix;
}

static void Require(bool value) { if (!value) std::abort(); }

struct UnwindGuard {
    int& destroyed;
    unsigned& uncaughtDuringUnwind;
    ~UnwindGuard() {
        ++destroyed;
        uncaughtDuringUnwind = __cxa_uncaught_exceptions_nid_postfix();
    }
};

static void CheckCaughtBadArrayNewLength(const char* expectedName) {
    const std::type_info* caught = __cxa_current_exception_type_nid_postfix();
    Require(caught != nullptr && caught->name() != nullptr && std::strcmp(caught->name(), expectedName) == 0);
}

int main() {
    const auto& type = _ZTISt20bad_array_new_length_nid_postfix;
    Require(std::strcmp(type.name, "St20bad_array_new_length") == 0);
    Require(type.base == &_ZTISt9bad_alloc_nid_postfix);
    const auto& table = _ZTVSt20bad_array_new_length_nid_postfix;
    Require(table.offset == 0 && table.type == &type && table.what != nullptr);

    LibcException::ExceptionObject plain {&table.destroy, nullptr};
    const char* what = table.what(&plain);
    Require(what != nullptr && std::strcmp(what, "bad allocation") == 0);

    bool caughtThrowObject = false;
    try {
        _ZSt6_ThrowRKSt20bad_array_new_length_nid_postfix(nullptr);
    } catch (...) {
        caughtThrowObject = true;
        CheckCaughtBadArrayNewLength(type.name);
    }
    Require(caughtThrowObject);
    Require(__cxa_current_exception_type_nid_postfix() == nullptr);

    int destroyed = 0;
    unsigned uncaughtDuringUnwind = 0;
    bool caughtCxaThrow = false;
    try {
        UnwindGuard guard {destroyed, uncaughtDuringUnwind};
        __cxa_throw_bad_array_new_length_nid_postfix();
    } catch (...) {
        caughtCxaThrow = true;
        Require(__cxa_uncaught_exceptions_nid_postfix() == 0);
        CheckCaughtBadArrayNewLength(type.name);
    }
    Require(caughtCxaThrow);
    Require(destroyed == 1 && uncaughtDuringUnwind == 1);
    Require(__cxa_current_exception_type_nid_postfix() == nullptr);
    Require(__cxa_uncaught_exceptions_nid_postfix() == 0);

    bool caughtInner = false;
    bool caughtOuter = false;
    try {
        try {
            __cxa_throw_bad_array_new_length_nid_postfix();
        } catch (...) {
            caughtInner = true;
            CheckCaughtBadArrayNewLength(type.name);
            throw;
        }
    } catch (...) {
        caughtOuter = true;
        CheckCaughtBadArrayNewLength(type.name);
    }
    Require(caughtInner && caughtOuter);
    Require(__cxa_current_exception_type_nid_postfix() == nullptr);

    for (int iteration = 0; iteration < 2; ++iteration) {
        bool caughtLoop = false;
        try {
            __cxa_throw_bad_array_new_length_nid_postfix();
        } catch (...) {
            caughtLoop = true;
            CheckCaughtBadArrayNewLength(type.name);
        }
        Require(caughtLoop);
        Require(__cxa_current_exception_type_nid_postfix() == nullptr);
    }
    return 0;
}
