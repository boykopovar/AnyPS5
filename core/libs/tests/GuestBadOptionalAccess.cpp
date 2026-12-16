#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <new>
#include <optional>
#include <typeinfo>

extern "C" {
extern LibcException::TypeRecord _ZTISt19bad_optional_access_nid_postfix;
extern LibcException::ExceptionVtable _ZTVSt19bad_optional_access_nid_postfix;
}

namespace {

void Require(bool condition, const char* message) {
    if (condition) {
        return;
    }
    std::fprintf(stderr, "bad_optional_access test failed: %s\n", message);
    std::fflush(stderr);
    std::abort();
}

int destroyed = 0;

struct Cleanup {
    ~Cleanup() {
        ++destroyed;
    }
};

[[gnu::noinline]] void ThrowBadOptionalAccess() {
    Cleanup cleanup;
    _ZSt26_Throw_bad_optional_accessv_nid_postfix();
}

void TestCatchExactType() {
    destroyed = 0;
    bool caught = false;
    try {
        ThrowBadOptionalAccess();
    } catch (const std::bad_optional_access& error) {
        caught = typeid(error) == typeid(std::bad_optional_access) &&
            std::strcmp(error.what(), "bad_optional_access") == 0;
    }
    Require(caught, "std::bad_optional_access was not caught by exact type with expected what()");
    Require(destroyed == 1, "stack frame was not unwound on exact catch");
}

void TestCatchBaseException() {
    destroyed = 0;
    bool caught = false;
    try {
        ThrowBadOptionalAccess();
    } catch (const std::exception& error) {
        caught = std::strcmp(error.what(), "bad_optional_access") == 0;
    }
    Require(caught, "std::bad_optional_access was not caught as std::exception");
    Require(destroyed == 1, "stack frame was not unwound on base catch");
}

void TestCatchAll() {
    destroyed = 0;
    bool caught = false;
    try {
        ThrowBadOptionalAccess();
    } catch (...) {
        caught = true;
    }
    Require(caught, "catch (...) did not catch bad_optional_access");
    Require(destroyed == 1, "stack frame was not unwound on catch (...)");
}

void TestRethrowAndExceptionPtr() {
    std::exception_ptr saved;
    try {
        try {
            ThrowBadOptionalAccess();
        } catch (const std::bad_optional_access&) {
            saved = std::current_exception();
            throw;
        }
    } catch (const std::exception& error) {
        Require(std::strcmp(error.what(), "bad_optional_access") == 0,
            "rethrown bad_optional_access lost its what() string");
    }
    Require(static_cast<bool>(saved), "std::current_exception was null for bad_optional_access");

    bool caught = false;
    try {
        std::rethrow_exception(saved);
    } catch (const std::bad_optional_access& error) {
        caught = std::strcmp(error.what(), "bad_optional_access") == 0;
    }
    Require(caught, "std::rethrow_exception did not deliver std::bad_optional_access");
}

void TestRttiVtableAndLifecycle() {
    const auto& rtti = _ZTISt19bad_optional_access_nid_postfix;
    const auto& table = _ZTVSt19bad_optional_access_nid_postfix;
    const auto* category = static_cast<const LibcException::TypeRecord*>(rtti.vtable[-1]);

    Require(std::strcmp(rtti.name, "St19bad_optional_access") == 0,
        "incorrect bad_optional_access RTTI name");
    Require(category != nullptr &&
        std::strcmp(category->name, "N10__cxxabiv120__si_class_type_infoE") == 0 &&
        rtti.base != nullptr &&
        std::strcmp(rtti.base->name, "St9exception") == 0,
        "bad_optional_access must derive singly from std::exception");
    Require(table.offset == 0 && table.type == &rtti,
        "bad_optional_access vtable must point to its RTTI record");

    LibcException::ExceptionObject first{};
    _ZNSt19bad_optional_accessC1Ev_nid_postfix(&first);
    Require(first.vtable == &table.destroy, "C1 constructor did not set vtable");
    Require(std::strcmp(_ZNKSt19bad_optional_access4whatEv_nid_postfix(&first), "bad_optional_access") == 0,
        "bad_optional_access what() mismatch on C1 object");
    _ZNSt19bad_optional_accessD1Ev_nid_postfix(&first);

    LibcException::ExceptionObject second{};
    _ZNSt19bad_optional_accessC2Ev_nid_postfix(&second);
    Require(second.vtable == &table.destroy, "C2 constructor did not set vtable");
    Require(std::strcmp(table.what(&second), "bad_optional_access") == 0,
        "vtable what() mismatch on C2 object");
    _ZNSt19bad_optional_accessD2Ev_nid_postfix(&second);

    void* const heap[10]{};
    ApplicationHeapRegister_nid_no_patch(heap);
    void* allocation = _Znwm_nid_postfix(sizeof(LibcException::ExceptionObject));
    Require(allocation != nullptr, "failed to allocate bad_optional_access object");
    auto* allocated = new (allocation) LibcException::ExceptionObject{&table.destroy, nullptr};
    table.deleteObject(allocated);
}

}

int main() {
    TestCatchExactType();
    TestCatchBaseException();
    TestCatchAll();
    TestRethrowAndExceptionPtr();
    TestRttiVtableAndLifecycle();
    std::puts("bad_optional_access tests passed");
    return EXIT_SUCCESS;
}
