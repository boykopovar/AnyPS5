#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/exceptions/Runtime.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <typeinfo>

namespace {

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        std::abort();
    }
}

void Rethrow(GuestExceptionPointer* pointer, int expected) {
    bool caught = false;
    try {
        _ZSt17rethrow_exceptionNSt15__exception_ptr13exception_ptrE_nid_postfix(*pointer);
    } catch (int value) {
        caught = value == expected;
    }
    Require(caught, "exception_ptr did not rethrow its guest exception");
}

std::atomic<int> destructorCalls{0};

void APS5_VABI TestDestructor(void*) {
    ++destructorCalls;
}

#ifndef __APPLE__
constexpr std::size_t UnwindVecCount = 3;
constexpr std::size_t UnwindVecStride = 16;
constexpr std::size_t UnwindVecPadding = 16;
constexpr std::size_t UnwindVecTotalBytes = UnwindVecCount * UnwindVecStride + UnwindVecPadding;

alignas(16) std::array<std::byte, UnwindVecTotalBytes> unwindVecStorage{};
unsigned char* unwindVecBase = nullptr;
std::size_t unwindVecOrder[UnwindVecCount]{};
std::size_t unwindVecDestroyed = 0;
std::size_t unwindVecDeallocated = 0;
void* unwindVecDeallocPtr = nullptr;

void ResetUnwindVec(unsigned char* base) {
    unwindVecBase = base;
    for (std::size_t index = 0; index < UnwindVecCount; ++index) unwindVecOrder[index] = UnwindVecCount;
    unwindVecDestroyed = 0;
    unwindVecDeallocated = 0;
    unwindVecDeallocPtr = nullptr;
}

void APS5_VABI UnwindVecConstruct(void* element) {
    (void)element;
}

void APS5_VABI UnwindVecDestroyThrowIndex2(void* element) {
    auto* ptr = static_cast<unsigned char*>(element);
    Require(unwindVecBase != nullptr && ptr >= unwindVecBase, "unexpected array element pointer");
    const auto offset = static_cast<std::size_t>(ptr - unwindVecBase);
    Require(offset % UnwindVecStride == 0, "unaligned array element pointer");
    const std::size_t index = offset / UnwindVecStride;
    Require(index < UnwindVecCount && unwindVecDestroyed < UnwindVecCount, "array destructor out of range");
    unwindVecOrder[unwindVecDestroyed++] = index;
    if (index == 2) throw 73;
}

void* APS5_VABI UnwindVecAlloc(std::size_t bytes) {
    Require(bytes == UnwindVecTotalBytes, "unexpected __cxa_vec_new2 allocation size");
    return unwindVecStorage.data();
}

void APS5_VABI UnwindVecDealloc(void* pointer) {
    ++unwindVecDeallocated;
    unwindVecDeallocPtr = pointer;
}

void TestVecDtorDuringStackUnwinding() {
    struct OuterException {
        int code;
    };

    struct ScopeGuard {
        bool& dtorChecked;
        bool& delete2Checked;
        ~ScopeGuard() {
            Require(__cxa_uncaught_exceptions_nid_postfix() == 1, "expected active uncaught exception during stack unwinding");

            alignas(16) std::array<std::byte, UnwindVecCount * UnwindVecStride> directArray{};
            ResetUnwindVec(reinterpret_cast<unsigned char*>(directArray.data()));
            int caughtDtor = 0;
            try {
                __cxa_vec_dtor_nid_postfix(directArray.data(), UnwindVecCount, UnwindVecStride, UnwindVecDestroyThrowIndex2);
            } catch (int value) {
                caughtDtor = value;
            }
            Require(caughtDtor == 73, "__cxa_vec_dtor did not rethrow element destructor exception during unwinding");
            Require(unwindVecDestroyed == 3 && unwindVecOrder[0] == 2 && unwindVecOrder[1] == 1 && unwindVecOrder[2] == 0,
                "__cxa_vec_dtor did not destroy remaining elements in reverse order during unwinding");
            dtorChecked = true;

            unwindVecStorage.fill(std::byte{0});
            void* allocatedArray = __cxa_vec_new2_nid_postfix(
                UnwindVecCount, UnwindVecStride, UnwindVecPadding, UnwindVecConstruct, UnwindVecDestroyThrowIndex2, UnwindVecAlloc, UnwindVecDealloc);
            Require(allocatedArray == unwindVecStorage.data() + UnwindVecPadding, "__cxa_vec_new2 returned unexpected array pointer");
            ResetUnwindVec(static_cast<unsigned char*>(allocatedArray));
            int caughtDelete2 = 0;
            try {
                __cxa_vec_delete2_nid_postfix(allocatedArray, UnwindVecStride, UnwindVecPadding, UnwindVecDestroyThrowIndex2, UnwindVecDealloc);
            } catch (int value) {
                caughtDelete2 = value;
            }
            Require(caughtDelete2 == 73, "__cxa_vec_delete2 did not rethrow element destructor exception during unwinding");
            Require(unwindVecDestroyed == 3 && unwindVecOrder[0] == 2 && unwindVecOrder[1] == 1 && unwindVecOrder[2] == 0,
                "__cxa_vec_delete2 did not destroy remaining elements in reverse order during unwinding");
            Require(unwindVecDeallocated == 1 && unwindVecDeallocPtr == unwindVecStorage.data(),
                "__cxa_vec_delete2 did not invoke custom deallocator during unwinding");
            delete2Checked = true;
        }
    };

    bool dtorChecked = false;
    bool delete2Checked = false;
    int outerCaught = 0;
    try {
        ScopeGuard guard{dtorChecked, delete2Checked};
        throw OuterException{17};
    } catch (const OuterException& outer) {
        outerCaught = outer.code;
    }
    Require(outerCaught == 17, "outer exception was not caught cleanly");
    Require(dtorChecked && delete2Checked, "scope guard did not complete array destructor checks");
    Require(__cxa_uncaught_exceptions_nid_postfix() == 0, "uncaught exception count did not return to zero");
}
#endif

struct Counted {
    int value;
    ~Counted() { ++destructorCalls; }
};

void APS5_VABI DestroyCounted(void* object) {
    static_cast<Counted*>(object)->~Counted();
}

[[noreturn]] void ThrowCounted(int value) {
    void* object = __cxa_allocate_exception_nid_postfix(sizeof(Counted));
    ::new (object) Counted{value};
    __cxa_throw_nid_postfix(object, const_cast<std::type_info*>(&typeid(Counted)), reinterpret_cast<void (*)(void*)>(DestroyCounted));
}

void TestCurrentExceptionInCatch() {
    destructorCalls.store(0);
    GuestExceptionPointer outside(_ZSt17current_exceptionv_nid_postfix());
    Require(_ZNKSt15__exception_ptr13exception_ptr6_M_getEv_nid_postfix(&outside) == nullptr, "current_exception outside catch returned non-null");

    void* caughtAddr = nullptr;
    GuestExceptionPointer retained(nullptr);
    try {
        ThrowCounted(99);
    } catch (const Counted& value) {
        caughtAddr = const_cast<Counted*>(&value);
        GuestExceptionPointer captured(_ZSt17current_exceptionv_nid_postfix());
        Require(_ZNKSt15__exception_ptr13exception_ptr6_M_getEv_nid_postfix(&captured) == caughtAddr, "current_exception inside catch returned wrong pointer");
        _ZNSt15__exception_ptr13exception_ptrC1EPv_nid_postfix(&retained, caughtAddr);
        _ZNSt15__exception_ptr13exception_ptr10_M_releaseEv_nid_postfix(&captured);
        Require(destructorCalls.load() == 0, "destructor ran prematurely inside catch");
    }
    Require(destructorCalls.load() == 0, "retained current_exception did not survive end of catch");

    GuestExceptionPointer extra(nullptr);
    _ZNSt15__exception_ptr13exception_ptrC1EPv_nid_postfix(&extra, caughtAddr);
    Require(destructorCalls.load() == 0, "extra copy did not preserve object");
    _ZNSt15__exception_ptr13exception_ptr10_M_releaseEv_nid_postfix(&retained);
    Require(destructorCalls.load() == 0, "object destroyed before final reference released");

    bool rethrownSame = false;
    try {
        _ZSt17rethrow_exceptionNSt15__exception_ptr13exception_ptrE_nid_postfix(extra);
    } catch (const Counted& value) {
        rethrownSame = (&value == caughtAddr && value.value == 99);
    }
    Require(rethrownSame, "rethrow_exception did not rethrow same object");
    Require(destructorCalls.load() == 0, "object destroyed while extra reference held");
    _ZNSt15__exception_ptr13exception_ptr10_M_releaseEv_nid_postfix(&extra);
    Require(destructorCalls.load() == 1, "object not destroyed exactly once on final release");
    destructorCalls.store(0);
}

}

int main() {
#ifndef __APPLE__
    TestVecDtorDuringStackUnwinding();
#endif
    TestCurrentExceptionInCatch();

    void* object = __cxa_allocate_exception_nid_postfix(sizeof(int));
    *static_cast<int*>(object) = 42;
    auto* header = LibcException::FromObject(object);
    header->type = const_cast<std::type_info*>(&typeid(int));
    header->destructor = reinterpret_cast<decltype(header->destructor)>(TestDestructor);
    auto* allocation = LibcException::AllocationOf(header);

    GuestExceptionPointer owner(nullptr);
    _ZNSt15__exception_ptr13exception_ptrC1EPv_nid_postfix(&owner, object);
    Require(_ZNKSt15__exception_ptr13exception_ptr6_M_getEv_nid_postfix(&owner) == object, "exception_ptr construction did not store object");
    Require(allocation->references.load() == 2, "exception_ptr construction did not increment refcount");

    GuestExceptionPointer copy(nullptr);
    _ZNSt15__exception_ptr13exception_ptrC1EPv_nid_postfix(&copy, object);
    Require(_ZNKSt15__exception_ptr13exception_ptr6_M_getEv_nid_postfix(&copy) == object && allocation->references.load() == 3, "second exception_ptr construction did not increment refcount");

    _ZNSt15__exception_ptr13exception_ptr9_M_addrefEv_nid_postfix(&copy);
    Require(allocation->references.load() == 4, "_M_addref did not increment refcount");

    Rethrow(&copy, 42);
    Require(allocation->references.load() == 4, "rethrow leaked a guest exception reference");

    _ZNSt15__exception_ptr13exception_ptr10_M_releaseEv_nid_postfix(&owner);
    Require(allocation->references.load() == 3, "_M_release did not decrement refcount");
    Require(_ZNKSt15__exception_ptr13exception_ptr6_M_getEv_nid_postfix(&owner) == nullptr, "_M_release did not nullify owner");

    Rethrow(&copy, 42);
    Require(allocation->references.load() == 3, "copy did not survive owner release");

    _ZNSt15__exception_ptr13exception_ptr10_M_releaseEv_nid_postfix(&copy);
    Require(allocation->references.load() == 2, "copy _M_release did not decrement refcount");
    Require(_ZNKSt15__exception_ptr13exception_ptr6_M_getEv_nid_postfix(&copy) == nullptr, "copy _M_release did not nullify copy");

    __cxa_decrement_exception_refcount_nid_postfix(object);
    Require(allocation->references.load() == 1, "final decrement did not bring refcount to 1");
    _ZNSt15__exception_ptr13exception_ptr10_M_releaseEv_nid_postfix(&copy);
    Require(allocation->references.load() == 1, "releasing null exception_ptr altered refcount");
    Require(_ZNKSt15__exception_ptr13exception_ptr6_M_getEv_nid_postfix(&copy) == nullptr, "double _M_release corrupted pointer");

    Require(destructorCalls.load() == 0, "destructor ran before final release");
    __cxa_decrement_exception_refcount_nid_postfix(object);
    Require(destructorCalls.load() == 1, "destructor not called exactly once on final release");
    std::puts("exception_ptr copy, addref, release, rethrow and destruction passed");
    return 0;
}
