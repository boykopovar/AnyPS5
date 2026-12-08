#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <thread>

struct TypeRecord { const void* vtable; const char* name; const TypeRecord* base; };

static_assert(sizeof(LibcException::SystemErrorObject) == 32 && offsetof(LibcException::SystemErrorObject, code) == 16);

using GuestWhat = const char* (APS5_VABI *)(const LibcException::SystemErrorObject*);
using CategoryDelete = void (APS5_VABI *)(const LibcException::CategoryObject*);
using CategoryName = const char* (APS5_VABI *)(const LibcException::CategoryObject*);
using CategoryMessage = void* (APS5_VABI *)(void*, const LibcException::CategoryObject*, int);
using CategoryCondition = LibcException::ErrorCode (APS5_VABI *)(const LibcException::CategoryObject*, int);
using CategoryEquivalentCondition = bool (APS5_VABI *)(const LibcException::CategoryObject*, int, const LibcException::ErrorCode*);
using CategoryEquivalentCode = bool (APS5_VABI *)(const LibcException::CategoryObject*, const LibcException::ErrorCode*, int);

struct Expected { int value; const char* what; };
static constexpr Expected Errors[] {
    {16, "device or resource busy: device or resource busy"},
    {22, "invalid argument: invalid argument"},
    {3, "no such process: no such process"},
    {12, "not enough memory: not enough memory"},
    {1, "operation not permitted: operation not permitted"},
    {11, "resource deadlock would occur: resource deadlock would occur"},
    {35, "resource unavailable try again: operation would block"}
};

extern "C" {
extern const unsigned char _ZTISt9exception_nid_postfix[];
extern const unsigned char _ZTISt11logic_error_nid_postfix[];
extern const unsigned char _ZTISt13runtime_error_nid_postfix[];
extern const unsigned char _ZTISt12system_error_nid_postfix[];

int APS5_VABI __cxa_guard_acquire_nid_postfix(std::uint64_t* guardObject);
void APS5_VABI __cxa_guard_release_nid_postfix(std::uint64_t* guardObject);
void APS5_VABI __cxa_guard_abort_nid_postfix(std::uint64_t* guardObject);

void APS5_VABI GuestCatch(int code);

void (APS5_VABI *FixtureThrow)(int) = nullptr;
const void* FixtureCatchType = nullptr;
const void* FixtureOtherType = nullptr;
const Expected* FixtureExpected = nullptr;
unsigned FixtureInspected = 0;

[[noreturn]] void APS5_VABI FixtureFail(unsigned code) {
    std::fprintf(stderr, "guest _Throw_Cpp_error failure %u\n", code);
    std::exit(static_cast<int>(code));
}
}

static void Require(bool value, unsigned code) {
    if (!value) FixtureFail(code);
}

template<class TFunction>
static TFunction Slot(const void* const* vtable, int index) {
    return reinterpret_cast<TFunction>(const_cast<void*>(vtable[index]));
}

static const TypeRecord* TypeOf(const void* const* vtable, int destroySlot) {
    return static_cast<const TypeRecord*>(vtable[destroySlot - 1]);
}

static void CheckCategory(const LibcException::SystemErrorObject& error) {
    const LibcException::CategoryObject* category = error.code.category;
    Require(category != nullptr, 20);
    const TypeRecord* type = TypeOf(static_cast<const void* const*>(category->vtable), 0);
    Require(std::strcmp(type->name, "St23_Generic_error_category") == 0, 21);
    Require(type->base && std::strcmp(type->base->name, "St14error_category") == 0, 22);
    Require(std::strcmp(Slot<CategoryName>(reinterpret_cast<const void* const*>(category->vtable), 2)(category), "generic") == 0, 23);
    const LibcException::ErrorCode condition = Slot<CategoryCondition>(reinterpret_cast<const void* const*>(category->vtable), 4)(category, error.code.value);
    Require(condition.value == error.code.value && condition.category == category, 24);
    const LibcException::ErrorCode other {0, error.code.value + 1, category};
    const LibcException::ErrorCode foreign {0, error.code.value, nullptr};
    auto equivalentCondition = Slot<CategoryEquivalentCondition>(reinterpret_cast<const void* const*>(category->vtable), 5);
    Require(equivalentCondition(category, error.code.value, &condition), 25);
    Require(!equivalentCondition(category, error.code.value, &other), 26);
    Require(!equivalentCondition(category, error.code.value, &foreign), 27);
    auto equivalentCode = Slot<CategoryEquivalentCode>(reinterpret_cast<const void* const*>(category->vtable), 6);
    Require(equivalentCode(category, &error.code, error.code.value), 28);
    Require(!equivalentCode(category, &error.code, error.code.value + 1), 29);
    Require(!equivalentCode(category, &foreign, error.code.value), 30);
    GuestLocale::String result {};
    Require(Slot<CategoryMessage>(reinterpret_cast<const void* const*>(category->vtable), 3)(&result, category, error.code.value) == &result, 33);
    const char* data = result.capacity <= 15 ? result.buffer : result.pointer;
    Require(std::strcmp(data, std::strstr(FixtureExpected->what, ": ") + 2) == 0, 34);
    if (result.capacity > 15) _ZdlPv_nid_postfix(result.pointer);
    bool deleteThrew = false;
    try {
        Slot<CategoryDelete>(reinterpret_cast<const void* const*>(category->vtable), 1)(category);
    } catch (const std::invalid_argument&) {
        deleteThrew = true;
    }
    Require(deleteThrew, 32);
}

static void CheckCopies(const LibcException::SystemErrorObject& error) {
    LibcException::SystemErrorObject copy {};
    _ZNSt12system_errorC1ERKS__nid_postfix(&copy, &error);

    Require(copy.base.vtable == error.base.vtable && copy.base.message == error.base.message, 40);
    Require(copy.code.value == error.code.value && copy.code.category == error.code.category, 41);
    LibcException::SystemErrorObject assigned {};
    _ZNSt12system_errorC1ERKS__nid_postfix(&assigned, &error);

    assigned.code = {0, 0, nullptr};
    Require(_ZNSt12system_erroraSERKS__nid_postfix(&assigned, &error) == &assigned, 42);
    Require(assigned.code.value == error.code.value && assigned.code.category == error.code.category, 43);
    _ZNSt12system_errorD1Ev_nid_postfix(&assigned.base);
    _ZNSt12system_errorD1Ev_nid_postfix(&copy.base);

    Require(copy.base.message == nullptr && assigned.base.message == nullptr, 44);
}

extern "C" void APS5_VABI FixtureInspect(void* object) {
    const auto& error = *static_cast<const LibcException::SystemErrorObject*>(object);
    Require(std::strcmp(TypeOf(static_cast<const void* const*>(error.base.vtable), 0)->name, "St12system_error") == 0, 10);
    const char* what = Slot<GuestWhat>(reinterpret_cast<const void* const*>(error.base.vtable), 2)(&error);
    Require(what && std::strcmp(what, FixtureExpected->what) == 0, 11);
    Require(error.code.value == FixtureExpected->value, 12);
    CheckCategory(error);
    CheckCopies(error);
    ++FixtureInspected;
}

static void Catch(const void* type, int code) {
    FixtureThrow = _ZSt16_Throw_Cpp_errori_nid_postfix;
    FixtureCatchType = type;
    FixtureExpected = &Errors[code];
    const auto before = FixtureInspected;
    GuestCatch(code);
    Require(FixtureInspected == before + 1, 2);
}

static void CatchCError(const void* type, int code, int cppIndex) {
    FixtureThrow = _ZSt14_Throw_C_errori_nid_postfix;
    FixtureCatchType = type;
    FixtureExpected = &Errors[cppIndex];
    const auto before = FixtureInspected;
    GuestCatch(code);
    Require(FixtureInspected == before + 1, 5);
}

static void CheckOutOfRange(int code) {
    bool threw = false;
    try {
        _ZSt16_Throw_Cpp_errori_nid_postfix(code);

    } catch (const std::out_of_range& error) {
        threw = std::string(error.what()).find(std::to_string(code)) != std::string::npos;
    }
    Require(threw, 3);
}

static GuestLocale::String* APS5_VABI TestCategoryMessage(GuestLocale::String* result, const LibcException::CategoryObject*, int) {
    result->reserved = 0;
    result->size = 16;
    result->capacity = 31;
    result->pointer = static_cast<char*>(GuestLocale::AllocateStringStorage(17));
    std::memcpy(result->pointer, "Invalid argument", 17);
    return result;
}
static const void* const TestCategoryVtable[] = {nullptr, nullptr, nullptr, reinterpret_cast<const void*>(TestCategoryMessage)};
static const LibcException::CategoryObject TestCategory {TestCategoryVtable};

static void CheckConstructor() {
    LibcException::SystemErrorObject constructed {};
    const LibcException::ErrorCode code {0, 22, &TestCategory};
    _ZNSt12system_errorC2ESt10error_codePKc_nid_postfix(&constructed, code, "invalid argument");
    Require(constructed.code.reserved == 0 && constructed.code.value == 22 && constructed.code.category == &TestCategory, 50);
    const char* what = Slot<GuestWhat>(reinterpret_cast<const void* const*>(constructed.base.vtable), 2)(&constructed);
    Require(what && std::strcmp(what, "invalid argument: Invalid argument") == 0, 51);
    _ZNSt12system_errorD1Ev_nid_postfix(&constructed.base);
    Require(constructed.base.message == nullptr, 52);

    LibcException::SystemErrorObject empty {};
    _ZNSt12system_errorC2ESt10error_codePKc_nid_postfix(&empty, code, "");
    const char* emptyWhat = Slot<GuestWhat>(reinterpret_cast<const void* const*>(empty.base.vtable), 2)(&empty);
    Require(emptyWhat && std::strcmp(emptyWhat, "Invalid argument") == 0, 53);
    _ZNSt12system_errorD1Ev_nid_postfix(&empty.base);

    bool threw = false;
    try {
        LibcException::SystemErrorObject invalid {};
        _ZNSt12system_errorC2ESt10error_codePKc_nid_postfix(&invalid, {0, 22, nullptr}, "invalid argument");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw, 54);
}

static void CheckGuardNesting() {
    std::array<std::uint64_t, 200> deepGuards {};
    for (std::size_t i = 0; i < deepGuards.size(); ++i)
        Require(__cxa_guard_acquire_nid_postfix(&deepGuards[i]) == 1, 60);
    for (std::size_t i = 0; i < deepGuards.size(); i += 2)
        __cxa_guard_release_nid_postfix(&deepGuards[i]);
    for (std::size_t i = deepGuards.size(); i > 0; --i) {
        if ((i - 1) % 2 == 1) __cxa_guard_release_nid_postfix(&deepGuards[i - 1]);
    }
    for (std::size_t i = 0; i < deepGuards.size(); ++i)
        Require(__cxa_guard_acquire_nid_postfix(&deepGuards[i]) == 0, 61);

    std::uint64_t guardA {};
    std::uint64_t guardB {};
    Require(__cxa_guard_acquire_nid_postfix(&guardA) == 1, 62);
    Require(__cxa_guard_acquire_nid_postfix(&guardB) == 1, 63);
    __cxa_guard_release_nid_postfix(&guardA);
    Require(__cxa_guard_acquire_nid_postfix(&guardA) == 0, 64);
    __cxa_guard_abort_nid_postfix(&guardB);
    Require(__cxa_guard_acquire_nid_postfix(&guardB) == 1, 65);
    __cxa_guard_release_nid_postfix(&guardB);
    Require(__cxa_guard_acquire_nid_postfix(&guardB) == 0, 66);

    std::atomic<bool> teardownOk {false};
    struct TeardownGuardProbe {
        std::atomic<bool>* done;
        bool armed {false};
        ~TeardownGuardProbe() {
            if (!armed) return;
            std::array<std::uint64_t, 80> lateGuards {};
            for (std::size_t i = 0; i < lateGuards.size(); ++i)
                if (__cxa_guard_acquire_nid_postfix(&lateGuards[i]) != 1) return;
            for (std::size_t i = lateGuards.size(); i > 0; --i)
                __cxa_guard_release_nid_postfix(&lateGuards[i - 1]);
            for (std::size_t i = 0; i < lateGuards.size(); ++i)
                if (__cxa_guard_acquire_nid_postfix(&lateGuards[i]) != 0) return;
            done->store(true, std::memory_order_release);
        }
    };
    std::thread([&] {
        thread_local TeardownGuardProbe probe {&teardownOk, false};
        probe.armed = true;
        std::array<std::uint64_t, 80> threadGuards {};
        for (std::size_t i = 0; i < threadGuards.size(); ++i)
            Require(__cxa_guard_acquire_nid_postfix(&threadGuards[i]) == 1, 67);
        for (std::size_t i = threadGuards.size(); i > 0; --i)
            __cxa_guard_release_nid_postfix(&threadGuards[i - 1]);
    }).join();
    Require(teardownOk.load(std::memory_order_acquire), 68);
}

static void CheckCErrorReturns(int code) {
    try {
        _ZSt14_Throw_C_errori_nid_postfix(code);
    } catch (...) {
        std::fprintf(stderr, "guest _Throw_C_error unexpectedly threw for %d\n", code);
        FixtureFail(6);
    }
}

int main() {
    const std::array<void*, 10> api {};
    ApplicationHeapRegister_nid_no_patch(api.data());
    CheckConstructor();
    CheckGuardNesting();
    FixtureOtherType = _ZTISt11logic_error_nid_postfix;
    for (int code = 0; code < static_cast<int>(std::size(Errors)); ++code) Catch(_ZTISt12system_error_nid_postfix, code);
    Catch(_ZTISt13runtime_error_nid_postfix, 5);
    Catch(_ZTISt9exception_nid_postfix, 6);
    CheckOutOfRange(-1);
    CheckOutOfRange(static_cast<int>(std::size(Errors)));
    CatchCError(_ZTISt12system_error_nid_postfix, 1, 6);
    CatchCError(_ZTISt12system_error_nid_postfix, 2, 6);
    CatchCError(_ZTISt12system_error_nid_postfix, 3, 0);
    CatchCError(_ZTISt12system_error_nid_postfix, 4, 1);
    CatchCError(_ZTISt13runtime_error_nid_postfix, 3, 0);
    CatchCError(_ZTISt9exception_nid_postfix, 4, 1);
    const std::array returnCodes {std::numeric_limits<int>::min(), -1, 0, 6, std::numeric_limits<int>::max()};
    for (const int code : returnCodes) CheckCErrorReturns(code);
    CatchCError(_ZTISt12system_error_nid_postfix, 5, 4);
    std::puts("guest _Throw_Cpp_error and _Throw_C_error system_error, generic category and range: PASS");
    return 0;
}
