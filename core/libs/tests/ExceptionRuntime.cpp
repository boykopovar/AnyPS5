#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "tests/GuardedBuffer.hpp"
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <typeinfo>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <cerrno>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <variant>
#include <optional>
#include <csignal>
#include <pthread.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __linux__
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <malloc.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#endif

thread_local int destroyed = 0;
struct Guard {
    ~Guard() { assert(__cxa_uncaught_exceptions_nid_postfix() > 0); ++destroyed; }
};
thread_local int counted = 0;
struct Counted {
    ~Counted() { ++counted; }
};
struct Base { virtual ~Base() = default; int value = 7; };
struct Other { virtual ~Other() = default; int padding = 9; };
struct Derived : Other, Base {};
struct Virtual : virtual Base {};

[[gnu::noinline]] void ThrowInt() { Guard guard; throw 42; }
[[gnu::noinline]] void ThrowClass() { Guard guard; throw Derived(); }

struct Left : Base {};
struct Right : Base {};
struct Repeated : Left, Right {};
struct MixedRepeated : Left, private Right {};
struct LeftVirtual : virtual Base {};
struct RightVirtual : virtual Base {};
struct Diamond : LeftVirtual, RightVirtual {};
struct PrivateDerived : private Derived {
    Base* source() { return this; }
    Derived* target() { return this; }
};
[[gnu::noinline]] Derived* ToDerived(Base* p) { return dynamic_cast<Derived*>(p); }
[[gnu::noinline]] Repeated* ToRepeated(Base* p) { return dynamic_cast<Repeated*>(p); }
void CheckRtti() {
    Repeated repeated;
    Base* left = static_cast<Left*>(&repeated);
    assert(ToRepeated(left) == &repeated);
    assert(dynamic_cast<Right*>(left) == static_cast<Right*>(&repeated));
    PrivateDerived hidden;
    assert(ToDerived(hidden.source()) == hidden.target());
    try { throw static_cast<Repeated*>(nullptr); }
    catch (Base*) { assert(false); }
    catch (Repeated* p) { assert(p == nullptr); }
    try { throw MixedRepeated(); }
    catch (Base&) { assert(false); }
    catch (MixedRepeated&) {}
    try { throw static_cast<Diamond*>(nullptr); }
    catch (Base* p) { assert(p == nullptr); }
    try { throw nullptr; }
    catch (Base* p) { assert(p == nullptr); }
    int value = 1; int* pointer = &value;
    try { throw &pointer; }
    catch (const int**) { assert(false); }
    catch (int** p) { assert(p == &pointer); }
    try { throw &pointer; }
    catch (const int* const* p) { assert(**p == value); }
}
int foreignDeleted;
void CheckForeign() {
    auto* exception = new _Unwind_Exception {};
    exception->exception_class = 0x54455354464f5200;
    exception->exception_cleanup = [](_Unwind_Reason_Code reason, _Unwind_Exception* p) {
        assert(reason == _URC_FOREIGN_EXCEPTION_CAUGHT); ++foreignDeleted; delete p;
    };
    try {
        try { _Unwind_RaiseException_nid_postfix(exception); assert(false); }
        catch (...) { assert(__cxa_current_primary_exception_nid_postfix() == nullptr); throw; }
    } catch (...) {}
    assert(foreignDeleted == 1);
}

int staticAttempts = 0;
[[gnu::noinline]] int StaticValue() {
    static int value = [] { if (++staticAttempts == 1) throw 91; return 37; }();
    return value;
}
void CheckStaticInitialization() {
    try { StaticValue(); assert(false); } catch (int value) { assert(value == 91); }
    assert(StaticValue() == 37 && StaticValue() == 37 && staticAttempts == 2);
}

int arrayConstructed, arrayDestroyed, arrayFreed;
bool failArray;
void ArrayConstruct(void* pointer) {
    if (failArray && arrayConstructed == 2) throw 73;
    *static_cast<int*>(pointer) = arrayConstructed++;
}
void ArrayDestroy(void* pointer) {
    assert(*static_cast<int*>(pointer) == arrayConstructed - 1 - arrayDestroyed);
    ++arrayDestroyed;
}
void ArrayFree(void* pointer, std::size_t size) {
    assert(size == 4 * sizeof(int) + sizeof(std::size_t));
    ++arrayFreed;
    std::free(pointer);
}
void CheckArrays() {
    failArray = true;
    try {
        __cxa_vec_new3_nid_postfix(4, sizeof(int), sizeof(std::size_t), ArrayConstruct, ArrayDestroy, std::malloc, ArrayFree);

        assert(false);
    } catch (int value) { assert(value == 73); }
    assert(arrayConstructed == 2 && arrayDestroyed == 2 && arrayFreed == 1);
    arrayConstructed = arrayDestroyed = arrayFreed = 0;
    failArray = false;
    void* array = __cxa_vec_new3_nid_postfix(4, sizeof(int), sizeof(std::size_t), ArrayConstruct, ArrayDestroy, std::malloc, ArrayFree);
    __cxa_vec_delete3_nid_postfix(array, sizeof(int), sizeof(std::size_t), ArrayDestroy, ArrayFree);

    assert(arrayConstructed == 4 && arrayDestroyed == 4 && arrayFreed == 1);
}
void* ThreadTest(void*) {
    for (int i = 0; i < 100; ++i) {
        try { ThrowInt(); } catch (int value) { assert(value == 42); }
        assert(__cxa_uncaught_exceptions_nid_postfix() == 0);
    }
    assert(destroyed == 100);
    return nullptr;
}
void CheckThreads() {
    pthread_t threads[4];
    for (auto& thread : threads) assert(pthread_create(&thread, nullptr, ThreadTest, nullptr) == 0);
    for (auto& thread : threads) assert(pthread_join(thread, nullptr) == 0);
}
[[gnu::noinline]] void UncaughtThrow() { throw 19; }
[[gnu::noinline]] void NoexceptThrow() noexcept { UncaughtThrow(); }
void CheckTerminate(void (*function)()) {
    pid_t child = fork();
    assert(child >= 0);
    if (child == 0) {
        _ZSt13set_terminatePFvvE_nid_postfix([] { _exit(61); });
        function();
        _exit(62);
    }
    int status;
    assert(waitpid(child, &status, 0) == child);
    assert(WIFEXITED(status) && WEXITSTATUS(status) == 61);
}
void CheckDefaultTerminateMessage() {
    const std::string message = std::string(3000, 'w') + " end of message";
    int channel[2];
    assert(pipe(channel) == 0);
    pid_t child = fork();
    assert(child >= 0);
    if (child == 0) {
        close(channel[0]);
        dup2(channel[1], 2);
#ifdef __linux__
        assert(prctl(PR_SET_DUMPABLE, 0) == 0);
#endif
        throw std::runtime_error(message);
    }
    close(channel[1]);
    std::string output;
    char buffer[4096];
    for (ssize_t count; (count = read(channel[0], buffer, sizeof(buffer))) > 0;) output.append(buffer, static_cast<std::size_t>(count));
    close(channel[0]);
    int status;
    assert(waitpid(child, &status, 0) == child);
    assert(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT);
    assert(output.find("  what():  " + message + "\n") != std::string::npos);
}
struct ForcedGuard { ~ForcedGuard() { ++destroyed; } };
[[gnu::noinline]] void ForceUnwind() {
    ForcedGuard guard;
    auto* exception = new _Unwind_Exception {};
    _Unwind_ForcedUnwind_nid_postfix(exception,
        [](int, _Unwind_Action actions, std::uint64_t, _Unwind_Exception*, _Unwind_Context*, void*) {
            if (actions & _UA_END_OF_STACK) _exit(destroyed == 1 ? 63 : 64);
            return _URC_NO_REASON;
        }, nullptr);
    _exit(65);
}
void CheckForcedUnwind() {
    pid_t child = fork(); assert(child >= 0);
    if (child == 0) { destroyed = 0; ForceUnwind(); }
    int status; assert(waitpid(child, &status, 0) == child);
    assert(WIFEXITED(status) && WEXITSTATUS(status) == 63);
}
#ifdef __linux__
void CheckMessageReleasedWhenCopyThrows() {
    const pid_t child = fork();
    assert(child >= 0);
    if (child == 0) {
        if (setenv("APS5_GUEST_COPY_SYSCALL", "1", 1) != 0) _exit(2);
        sock_filter filter[] = {
            BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
            BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_process_vm_writev, 0, 1),
            BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM),
            BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
        };
        sock_fprog program{static_cast<unsigned short>(sizeof(filter) / sizeof(filter[0])), filter};
        if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0 || prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &program) != 0) _exit(2);
        const std::string message(65536, 'm');
        LibcException::ExceptionObject object {};
        std::memset(&object, 0xa5, sizeof(object));
        const auto before = mallinfo2().uordblks;
        bool threw = false;
        try {
            _ZNSt11logic_errorC1EPKc_nid_postfix(&object, message.c_str());
        } catch (const std::runtime_error&) {
            threw = true;
        }
        const auto after = mallinfo2().uordblks;
        if (!threw) _exit(3);
        const auto* bytes = reinterpret_cast<const unsigned char*>(&object);
        for (std::size_t index = 0; index < sizeof(object); ++index) {
            if (bytes[index] != 0xa5) _exit(5);
        }
        if (after > before + 4096) _exit(4);
        _exit(0);
    }
    int status = 0;
    assert(waitpid(child, &status, 0) == child);
    assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
}
#endif

template<typename TCall>
bool FaultsAs(TCall&& call, const char* function) {
    try {
        call();
    } catch (const GuestFaultError& error) {
        return std::strstr(error.what(), function) != nullptr;
    }
    return false;
}

void FillBytes(void* destination, unsigned char value, std::size_t bytes) {
    std::memset(destination, value, bytes);
}

bool BytesEqual(const void* pointer, unsigned char value, std::size_t bytes) {
    const auto* data = static_cast<const unsigned char*>(pointer);
    for (std::size_t index = 0; index < bytes; ++index) {
        if (data[index] != value) return false;
    }
    return true;
}

void CheckGuestExceptionConstructors() {
    using PlainConstructor = void (APS5_VABI*)(LibcException::ExceptionObject*);
    using MessageConstructor = void (APS5_VABI*)(LibcException::ExceptionObject*, const char*);
    using CopyConstructor = void (APS5_VABI*)(LibcException::ExceptionObject*, const LibcException::ExceptionObject*);
    struct PlainCase {
        const char* name;
        PlainConstructor construct;
        void (APS5_VABI* destroy)(LibcException::ExceptionObject*);
    };
    const PlainCase plainCases[] {
        {"_ZNSt9exceptionC1Ev_nid_postfix", _ZNSt9exceptionC1Ev_nid_postfix, _ZNSt9exceptionD1Ev_nid_postfix},
        {"_ZNSt9exceptionC2Ev_nid_postfix", _ZNSt9exceptionC2Ev_nid_postfix, _ZNSt9exceptionD1Ev_nid_postfix},
        {"_ZNSt8bad_castC1Ev_nid_postfix", _ZNSt8bad_castC1Ev_nid_postfix, _ZNSt8bad_castD1Ev_nid_postfix},
        {"_ZNSt8bad_castC2Ev_nid_postfix", _ZNSt8bad_castC2Ev_nid_postfix, _ZNSt8bad_castD1Ev_nid_postfix},
        {"_ZNSt10bad_typeidC1Ev_nid_postfix", _ZNSt10bad_typeidC1Ev_nid_postfix, _ZNSt10bad_typeidD1Ev_nid_postfix},
        {"_ZNSt10bad_typeidC2Ev_nid_postfix", _ZNSt10bad_typeidC2Ev_nid_postfix, _ZNSt10bad_typeidD1Ev_nid_postfix},
        {"_ZNSt9bad_allocC1Ev_nid_postfix", _ZNSt9bad_allocC1Ev_nid_postfix, _ZNSt9bad_allocD1Ev_nid_postfix},
        {"_ZNSt9bad_allocC2Ev_nid_postfix", _ZNSt9bad_allocC2Ev_nid_postfix, _ZNSt9bad_allocD1Ev_nid_postfix},
        {"_ZNSt20bad_array_new_lengthC1Ev_nid_postfix", _ZNSt20bad_array_new_lengthC1Ev_nid_postfix, _ZNSt20bad_array_new_lengthD1Ev_nid_postfix},
        {"_ZNSt20bad_array_new_lengthC2Ev_nid_postfix", _ZNSt20bad_array_new_lengthC2Ev_nid_postfix, _ZNSt20bad_array_new_lengthD1Ev_nid_postfix},
        {"_ZNSt17bad_function_callC1Ev_nid_postfix", _ZNSt17bad_function_callC1Ev_nid_postfix, _ZNSt17bad_function_callD1Ev_nid_postfix},
        {"_ZNSt17bad_function_callC2Ev_nid_postfix", _ZNSt17bad_function_callC2Ev_nid_postfix, _ZNSt17bad_function_callD1Ev_nid_postfix},
        {"_ZNSt19bad_optional_accessC1Ev_nid_postfix", _ZNSt19bad_optional_accessC1Ev_nid_postfix, _ZNSt19bad_optional_accessD1Ev_nid_postfix},
        {"_ZNSt19bad_optional_accessC2Ev_nid_postfix", _ZNSt19bad_optional_accessC2Ev_nid_postfix, _ZNSt19bad_optional_accessD1Ev_nid_postfix},
    };
    const long pageSize = sysconf(_SC_PAGESIZE);
    assert(pageSize > 0);
    for (const auto& test : plainCases) {
        LibcException::ExceptionObject object {};
        errno = 41;
        test.construct(&object);
        assert(errno == 41);
        assert(object.vtable != nullptr);
        test.destroy(&object);

        errno = 42;
        assert(FaultsAs([&] { test.construct(nullptr); }, test.name));
        assert(errno == 42);

        GuardedBuffer unmapped;
        auto* unmappedObject = unmapped.Front<LibcException::ExceptionObject>();
        unmapped.NoAccess();
        errno = 43;
        assert(FaultsAs([&] { test.construct(unmappedObject); }, test.name));
        assert(errno == 43);

        GuardedBuffer readOnly;
        auto* readOnlyObject = readOnly.Front<LibcException::ExceptionObject>();
        FillBytes(readOnlyObject, 0xa5, sizeof(*readOnlyObject));
        readOnly.ReadOnly();
        errno = 44;
        assert(FaultsAs([&] { test.construct(readOnlyObject); }, test.name));
        assert(errno == 44);
        assert(BytesEqual(readOnlyObject, 0xa5, sizeof(*readOnlyObject)));

        GuardedBuffer straddling;
        auto* straddlingBytes = straddling.Front<unsigned char>() + static_cast<std::size_t>(pageSize) - 4;
        FillBytes(straddlingBytes, 0xa5, 4);
        errno = 45;
        assert(FaultsAs([&] { test.construct(reinterpret_cast<LibcException::ExceptionObject*>(straddlingBytes)); }, test.name));
        assert(errno == 45);
        assert(BytesEqual(straddlingBytes, 0xa5, 4));

        GuardedBuffer mappedStraddle;
        mappedStraddle.ReadableAfter();
        auto* mappedBytes = mappedStraddle.Front<unsigned char>() + static_cast<std::size_t>(pageSize) - 4;
        FillBytes(mappedBytes, 0xa5, 4);
        mappedStraddle.ReadOnly();
        errno = 46;
        assert(FaultsAs([&] { test.construct(reinterpret_cast<LibcException::ExceptionObject*>(mappedBytes)); }, test.name));
        assert(errno == 46);
        assert(BytesEqual(mappedBytes, 0xa5, 4));
    }

    struct MessageCase {
        const char* name;
        MessageConstructor construct;
        CopyConstructor copy;
        void (APS5_VABI* destroy)(LibcException::ExceptionObject*);
        const char* (APS5_VABI* what)(const LibcException::ExceptionObject*);
    };
    const MessageCase messageCases[] {
        {"_ZNSt11logic_errorC1EPKc_nid_postfix", _ZNSt11logic_errorC1EPKc_nid_postfix, nullptr, _ZNSt11logic_errorD1Ev_nid_postfix, _ZNKSt11logic_error4whatEv_nid_postfix},
        {"_ZNSt11logic_errorC2EPKc_nid_postfix", _ZNSt11logic_errorC2EPKc_nid_postfix, nullptr, _ZNSt11logic_errorD1Ev_nid_postfix, _ZNKSt11logic_error4whatEv_nid_postfix},
        {"_ZNSt11logic_errorC1ERKS__nid_postfix", nullptr, _ZNSt11logic_errorC1ERKS__nid_postfix, _ZNSt11logic_errorD1Ev_nid_postfix, _ZNKSt11logic_error4whatEv_nid_postfix},
        {"_ZNSt11logic_errorC2ERKS__nid_postfix", nullptr, _ZNSt11logic_errorC2ERKS__nid_postfix, _ZNSt11logic_errorD1Ev_nid_postfix, _ZNKSt11logic_error4whatEv_nid_postfix},
        {"_ZNSt13runtime_errorC1EPKc_nid_postfix", _ZNSt13runtime_errorC1EPKc_nid_postfix, nullptr, _ZNSt13runtime_errorD1Ev_nid_postfix, _ZNKSt13runtime_error4whatEv_nid_postfix},
        {"_ZNSt13runtime_errorC2EPKc_nid_postfix", _ZNSt13runtime_errorC2EPKc_nid_postfix, nullptr, _ZNSt13runtime_errorD1Ev_nid_postfix, _ZNKSt13runtime_error4whatEv_nid_postfix},
        {"_ZNSt13runtime_errorC1ERKS__nid_postfix", nullptr, _ZNSt13runtime_errorC1ERKS__nid_postfix, _ZNSt13runtime_errorD1Ev_nid_postfix, _ZNKSt13runtime_error4whatEv_nid_postfix},
        {"_ZNSt13runtime_errorC2ERKS__nid_postfix", nullptr, _ZNSt13runtime_errorC2ERKS__nid_postfix, _ZNSt13runtime_errorD1Ev_nid_postfix, _ZNKSt13runtime_error4whatEv_nid_postfix},
    };
    for (const auto& test : messageCases) {
        LibcException::ExceptionObject object {};
        LibcException::ExceptionObject source {};
        if (test.construct) {
            errno = 51;
            test.construct(&object, "guest message");
            assert(errno == 51);
            assert(std::strcmp(test.what(&object), "guest message") == 0);
            test.destroy(&object);
            errno = 52;
            test.construct(&object, nullptr);
            assert(errno == 52);
            assert(std::strcmp(test.what(&object), "") == 0);
            test.destroy(&object);
        } else {
            _ZNSt11logic_errorC1EPKc_nid_postfix(&source, "copied message");
            if (test.copy == _ZNSt13runtime_errorC1ERKS__nid_postfix || test.copy == _ZNSt13runtime_errorC2ERKS__nid_postfix) {
                _ZNSt11logic_errorD1Ev_nid_postfix(&source);
                _ZNSt13runtime_errorC1EPKc_nid_postfix(&source, "copied message");
            }
            errno = 53;
            test.copy(&object, &source);
            assert(errno == 53);
            assert(std::strcmp(test.what(&object), "copied message") == 0);
            test.destroy(&object);
            if (test.copy == _ZNSt13runtime_errorC1ERKS__nid_postfix || test.copy == _ZNSt13runtime_errorC2ERKS__nid_postfix)
                _ZNSt13runtime_errorD1Ev_nid_postfix(&source);
            else
                _ZNSt11logic_errorD1Ev_nid_postfix(&source);
        }

        errno = 54;
        if (test.construct) assert(FaultsAs([&] { test.construct(nullptr, "guest message"); }, test.name));
        else assert(FaultsAs([&] { test.copy(nullptr, &source); }, test.name));
        assert(errno == 54);

        GuardedBuffer unmapped;
        auto* unmappedObject = unmapped.Front<LibcException::ExceptionObject>();
        unmapped.NoAccess();
        errno = 55;
        if (test.construct) assert(FaultsAs([&] { test.construct(unmappedObject, "guest message"); }, test.name));
        else {
            LibcException::ExceptionObject live {};
            if (test.copy == _ZNSt13runtime_errorC1ERKS__nid_postfix || test.copy == _ZNSt13runtime_errorC2ERKS__nid_postfix)
                _ZNSt13runtime_errorC1EPKc_nid_postfix(&live, "copied message");
            else
                _ZNSt11logic_errorC1EPKc_nid_postfix(&live, "copied message");
            assert(FaultsAs([&] { test.copy(unmappedObject, &live); }, test.name));
            if (test.copy == _ZNSt13runtime_errorC1ERKS__nid_postfix || test.copy == _ZNSt13runtime_errorC2ERKS__nid_postfix)
                _ZNSt13runtime_errorD1Ev_nid_postfix(&live);
            else
                _ZNSt11logic_errorD1Ev_nid_postfix(&live);
        }
        assert(errno == 55);

        GuardedBuffer readOnly;
        auto* readOnlyObject = readOnly.Front<LibcException::ExceptionObject>();
        FillBytes(readOnlyObject, 0xa5, sizeof(*readOnlyObject));
        readOnly.ReadOnly();
        errno = 56;
        if (test.construct) assert(FaultsAs([&] { test.construct(readOnlyObject, "guest message"); }, test.name));
        else {
            LibcException::ExceptionObject live {};
            if (test.copy == _ZNSt13runtime_errorC1ERKS__nid_postfix || test.copy == _ZNSt13runtime_errorC2ERKS__nid_postfix)
                _ZNSt13runtime_errorC1EPKc_nid_postfix(&live, "copied message");
            else
                _ZNSt11logic_errorC1EPKc_nid_postfix(&live, "copied message");
            assert(FaultsAs([&] { test.copy(readOnlyObject, &live); }, test.name));
            if (test.copy == _ZNSt13runtime_errorC1ERKS__nid_postfix || test.copy == _ZNSt13runtime_errorC2ERKS__nid_postfix)
                _ZNSt13runtime_errorD1Ev_nid_postfix(&live);
            else
                _ZNSt11logic_errorD1Ev_nid_postfix(&live);
        }
        assert(errno == 56);
        assert(BytesEqual(readOnlyObject, 0xa5, sizeof(*readOnlyObject)));

        GuardedBuffer straddling;
        auto* straddlingBytes = straddling.Front<unsigned char>() + static_cast<std::size_t>(pageSize) - 4;
        FillBytes(straddlingBytes, 0xa5, 4);
        errno = 57;
        if (test.construct)
            assert(FaultsAs([&] { test.construct(reinterpret_cast<LibcException::ExceptionObject*>(straddlingBytes), "guest message"); }, test.name));
        else {
            LibcException::ExceptionObject live {};
            if (test.copy == _ZNSt13runtime_errorC1ERKS__nid_postfix || test.copy == _ZNSt13runtime_errorC2ERKS__nid_postfix)
                _ZNSt13runtime_errorC1EPKc_nid_postfix(&live, "copied message");
            else
                _ZNSt11logic_errorC1EPKc_nid_postfix(&live, "copied message");
            assert(FaultsAs([&] { test.copy(reinterpret_cast<LibcException::ExceptionObject*>(straddlingBytes), &live); }, test.name));
            if (test.copy == _ZNSt13runtime_errorC1ERKS__nid_postfix || test.copy == _ZNSt13runtime_errorC2ERKS__nid_postfix)
                _ZNSt13runtime_errorD1Ev_nid_postfix(&live);
            else
                _ZNSt11logic_errorD1Ev_nid_postfix(&live);
        }
        assert(errno == 57);
        assert(BytesEqual(straddlingBytes, 0xa5, 4));

        if (test.construct) {
            GuardedBuffer unmappedMessage;
            auto* messageBytes = unmappedMessage.Front<char>();
            unmappedMessage.NoAccess();
            LibcException::ExceptionObject destination {};
            FillBytes(&destination, 0xa5, sizeof(destination));
            errno = 58;
            assert(FaultsAs([&] { test.construct(&destination, messageBytes); }, test.name));
            assert(errno == 58);
            assert(BytesEqual(&destination, 0xa5, sizeof(destination)));
        } else {
            GuardedBuffer unmappedSource;
            auto* sourceObject = unmappedSource.Front<LibcException::ExceptionObject>();
            unmappedSource.NoAccess();
            LibcException::ExceptionObject destination {};
            FillBytes(&destination, 0xa5, sizeof(destination));
            errno = 59;
            assert(FaultsAs([&] { test.copy(&destination, sourceObject); }, test.name));
            assert(errno == 59);
            assert(BytesEqual(&destination, 0xa5, sizeof(destination)));
        }
    }
}

void CheckGuestExceptionPointers() {
    const long pageSize = sysconf(_SC_PAGESIZE);
    assert(pageSize > 0);

    GuestExceptionPointer live {};
    errno = 61;
    _ZNSt15__exception_ptr13exception_ptrC1EPv_nid_postfix(&live, nullptr);
    assert(errno == 61);
    assert(_ZNKSt15__exception_ptr13exception_ptr6_M_getEv_nid_postfix(&live) == nullptr);
    _ZNSt15__exception_ptr13exception_ptrC2EPv_nid_postfix(&live, nullptr);
    _ZNSt15__exception_ptr13exception_ptr9_M_addrefEv_nid_postfix(&live);
    _ZNSt15__exception_ptr13exception_ptr10_M_releaseEv_nid_postfix(&live);
    assert(_ZNKSt15__exception_ptr13exception_ptr6_M_getEv_nid_postfix(&live) == nullptr);
    assert(_ZNKSt15__exception_ptr13exception_ptr20__cxa_exception_typeEv_nid_postfix(nullptr) == nullptr);
    assert(_ZNKSt15__exception_ptr13exception_ptr20__cxa_exception_typeEv_nid_postfix(&live) == nullptr);

    struct PointerCase {
        const char* name;
        void (*invoke)(GuestExceptionPointer*);
        bool writes;
        bool faultsOnNull;
    };
    const PointerCase pointerCases[] {
        {"_ZNSt15__exception_ptr13exception_ptr9_M_addrefEv_nid_postfix", [](GuestExceptionPointer* self) { _ZNSt15__exception_ptr13exception_ptr9_M_addrefEv_nid_postfix(self); }, false, true},
        {"_ZNSt15__exception_ptr13exception_ptr10_M_releaseEv_nid_postfix", [](GuestExceptionPointer* self) { _ZNSt15__exception_ptr13exception_ptr10_M_releaseEv_nid_postfix(self); }, true, true},
        {"_ZNKSt15__exception_ptr13exception_ptr6_M_getEv_nid_postfix", [](GuestExceptionPointer* self) { static_cast<void>(_ZNKSt15__exception_ptr13exception_ptr6_M_getEv_nid_postfix(self)); }, false, true},
        {"_ZNSt15__exception_ptr13exception_ptrC1EPv_nid_postfix", [](GuestExceptionPointer* self) { _ZNSt15__exception_ptr13exception_ptrC1EPv_nid_postfix(self, nullptr); }, true, true},
        {"_ZNSt15__exception_ptr13exception_ptrC2EPv_nid_postfix", [](GuestExceptionPointer* self) { _ZNSt15__exception_ptr13exception_ptrC2EPv_nid_postfix(self, nullptr); }, true, true},
        {"_ZNKSt15__exception_ptr13exception_ptr20__cxa_exception_typeEv_nid_postfix", [](GuestExceptionPointer* self) { static_cast<void>(_ZNKSt15__exception_ptr13exception_ptr20__cxa_exception_typeEv_nid_postfix(self)); }, false, false},
    };
    for (const auto& test : pointerCases) {
        if (test.faultsOnNull) {
            errno = 62;
            assert(FaultsAs([&] { test.invoke(nullptr); }, test.name));
            assert(errno == 62);
        }

        GuardedBuffer unmapped;
        auto* unmappedPointer = unmapped.Front<GuestExceptionPointer>();
        unmapped.NoAccess();
        errno = 63;
        assert(FaultsAs([&] { test.invoke(unmappedPointer); }, test.name));
        assert(errno == 63);

        GuardedBuffer straddling;
        auto* straddlingBytes = straddling.Front<unsigned char>() + static_cast<std::size_t>(pageSize) - 4;
        FillBytes(straddlingBytes, 0xa5, 4);
        errno = 64;
        assert(FaultsAs([&] { test.invoke(reinterpret_cast<GuestExceptionPointer*>(straddlingBytes)); }, test.name));
        assert(errno == 64);
        assert(BytesEqual(straddlingBytes, 0xa5, 4));

        if (test.writes) {
            GuardedBuffer readOnly;
            auto* readOnlyPointer = readOnly.Front<GuestExceptionPointer>();
            FillBytes(readOnlyPointer, 0xa5, sizeof(*readOnlyPointer));
            readOnly.ReadOnly();
            errno = 65;
            assert(FaultsAs([&] { test.invoke(readOnlyPointer); }, test.name));
            assert(errno == 65);
            assert(BytesEqual(readOnlyPointer, 0xa5, sizeof(*readOnlyPointer)));
        } else {
            GuardedBuffer readOnly;
            auto* readOnlyPointer = readOnly.Front<GuestExceptionPointer>();
            void* empty = nullptr;
            std::memcpy(readOnlyPointer, &empty, sizeof(empty));
            readOnly.ReadOnly();
            errno = 66;
            test.invoke(readOnlyPointer);
            assert(errno == 66);
        }
    }

    GuestLibcxxExceptionPointer libcxxSelf {};
    GuestLibcxxExceptionPointer libcxxSource {};
    errno = 71;
    _ZNSt13exception_ptrC1ERKS__nid_postfix(&libcxxSelf, &libcxxSource);
    assert(errno == 71);
    assert(libcxxSelf.object == nullptr);
    auto* assigned = _ZNSt13exception_ptraSERKS__nid_postfix(&libcxxSelf, &libcxxSource);
    assert(assigned == &libcxxSelf);
    _ZNSt13exception_ptrD1Ev_nid_postfix(&libcxxSelf);
    GuestLibcxxExceptionPointer native {};
    assert(_ZNSt13exception_ptr31__from_native_exception_pointerEPv_nid_postfix(&native, nullptr) == &native);

    struct LibcxxCase {
        const char* name;
        void (*invoke)(GuestLibcxxExceptionPointer*, GuestLibcxxExceptionPointer*);
        bool writesSelf;
        bool readsSource;
    };
    const LibcxxCase libcxxCases[] {
        {"_ZNSt13exception_ptrC1ERKS__nid_postfix", [](GuestLibcxxExceptionPointer* self, GuestLibcxxExceptionPointer* source) { _ZNSt13exception_ptrC1ERKS__nid_postfix(self, source); }, true, true},
        {"_ZNSt13exception_ptraSERKS__nid_postfix", [](GuestLibcxxExceptionPointer* self, GuestLibcxxExceptionPointer* source) { static_cast<void>(_ZNSt13exception_ptraSERKS__nid_postfix(self, source)); }, true, true},
        {"_ZNSt13exception_ptr31__from_native_exception_pointerEPv_nid_postfix", [](GuestLibcxxExceptionPointer* self, GuestLibcxxExceptionPointer*) { static_cast<void>(_ZNSt13exception_ptr31__from_native_exception_pointerEPv_nid_postfix(self, nullptr)); }, true, false},
        {"_ZNSt13exception_ptrD1Ev_nid_postfix", [](GuestLibcxxExceptionPointer* self, GuestLibcxxExceptionPointer*) { _ZNSt13exception_ptrD1Ev_nid_postfix(self); }, false, false},
        {"_ZSt17rethrow_exceptionSt13exception_ptr_nid_postfix", [](GuestLibcxxExceptionPointer* self, GuestLibcxxExceptionPointer*) { _ZSt17rethrow_exceptionSt13exception_ptr_nid_postfix(self); }, false, false},
    };
    for (const auto& test : libcxxCases) {
        GuestLibcxxExceptionPointer source {};
        errno = 72;
        assert(FaultsAs([&] { test.invoke(nullptr, &source); }, test.name));
        assert(errno == 72);

        GuardedBuffer unmapped;
        auto* unmappedPointer = unmapped.Front<GuestLibcxxExceptionPointer>();
        unmapped.NoAccess();
        errno = 73;
        assert(FaultsAs([&] { test.invoke(unmappedPointer, &source); }, test.name));
        assert(errno == 73);

        GuardedBuffer straddling;
        auto* straddlingBytes = straddling.Front<unsigned char>() + static_cast<std::size_t>(pageSize) - 4;
        FillBytes(straddlingBytes, 0xa5, 4);
        errno = 74;
        assert(FaultsAs([&] { test.invoke(reinterpret_cast<GuestLibcxxExceptionPointer*>(straddlingBytes), &source); }, test.name));
        assert(errno == 74);
        assert(BytesEqual(straddlingBytes, 0xa5, 4));

        if (test.writesSelf) {
            GuardedBuffer readOnly;
            auto* readOnlyPointer = readOnly.Front<GuestLibcxxExceptionPointer>();
            FillBytes(readOnlyPointer, 0, sizeof(*readOnlyPointer));
            readOnly.ReadOnly();
            errno = 75;
            if (test.readsSource) {
                GuestLibcxxExceptionPointer other {};
                other.object = reinterpret_cast<void*>(static_cast<std::uintptr_t>(1));
                assert(FaultsAs([&] { test.invoke(readOnlyPointer, &other); }, test.name));
            } else {
                assert(FaultsAs([&] { test.invoke(readOnlyPointer, &source); }, test.name));
            }
            assert(errno == 75);
            assert(BytesEqual(readOnlyPointer, 0, sizeof(*readOnlyPointer)));
        }

        if (test.readsSource) {
            GuestLibcxxExceptionPointer destination {};
            errno = 76;
            assert(FaultsAs([&] { test.invoke(&destination, nullptr); }, test.name));
            assert(errno == 76);
            GuardedBuffer unmappedSource;
            auto* sourcePointer = unmappedSource.Front<GuestLibcxxExceptionPointer>();
            unmappedSource.NoAccess();
            FillBytes(&destination, 0xa5, sizeof(destination));
            errno = 77;
            assert(FaultsAs([&] { test.invoke(&destination, sourcePointer); }, test.name));
            assert(errno == 77);
            assert(BytesEqual(&destination, 0xa5, sizeof(destination)));
        }
    }
}

int main() {
#ifdef __linux__
    CheckMessageReleasedWhenCopyThrows();
#endif
    CheckGuestExceptionConstructors();
    CheckGuestExceptionPointers();
    try { ThrowInt(); assert(false); } catch (int value) { assert(value == 42); }
    assert(destroyed == 1);
    try { ThrowClass(); assert(false); } catch (const Base& value) { assert(value.value == 7); }
    assert(destroyed == 2);
    try {
        try { throw 13; } catch (int value) { assert(value == 13); throw; }
    } catch (int value) { assert(value == 13); }
    assert(__cxa_uncaught_exceptions_nid_postfix() == 0);
    void* retained = nullptr;
    try { throw 27; } catch (...) { retained = __cxa_current_primary_exception_nid_postfix(); }
    try { __cxa_rethrow_primary_exception_nid_postfix(retained); assert(false); }
    catch (int value) { assert(value == 27); }
    __cxa_decrement_exception_refcount_nid_postfix(retained);

    {
        auto made = std::make_exception_ptr(Counted());
        try { std::rethrow_exception(made); assert(false); } catch (const Counted&) {}
    }
    assert(counted == 2);
    Derived object;
    Base* pointer = &object;
    try { throw &object; } catch (Base* value) { assert(value == pointer); }
    assert(dynamic_cast<Derived*>(pointer) == &object);
    assert(dynamic_cast<Other*>(pointer) == static_cast<Other*>(&object));
    try { throw Virtual(); } catch (Base& value) { assert(value.value == 7); }
    try { _ZSt14_Xout_of_rangePKc_nid_postfix("test message"); }
    catch (const std::logic_error& value) { assert(std::strcmp(value.what(), "test message") == 0); }
    try { _ZSt13_Xrange_errorPKc_nid_postfix("range message"); }
    catch (const std::range_error& value) { if (std::strcmp(value.what(), "range message") != 0) std::abort(); }
    try { _ZSt13_Xrange_errorPKc_nid_postfix(nullptr); }
    catch (const std::runtime_error& value) { if (std::strcmp(value.what(), "") != 0) std::abort(); }
    try { _ZSt13_Xrange_errorPKc_nid_postfix("not a logic error"); }
    catch (const std::logic_error&) { std::abort(); }
    catch (const std::range_error&) {}
    bool badFunctionCall = false;
    try { _ZNSt8__sce_v219_Xbad_function_callEv_nid_postfix(); }
    catch (const std::bad_function_call&) { std::abort(); }
    catch (const std::exception& value) {
        if (std::strcmp(typeid(value).name(), "NSt8__sce_v217bad_function_callE") != 0) std::abort();
        if (std::strcmp(value.what(), "bad function call") != 0) std::abort();
        badFunctionCall = true;
    }
    if (!badFunctionCall) std::abort();
    bool plainBadFunctionCall = false;
    try { _ZSt19_Xbad_function_callv_nid_postfix(); }
    catch (const std::bad_function_call&) { plainBadFunctionCall = true; }
    if (!plainBadFunctionCall) std::abort();
    try { __cxa_bad_cast_nid_postfix(); }
    catch (const std::exception& value) { assert(value.what() != nullptr); }
    try { _ZSt19_Throw_bad_weak_ptrv_nid_postfix(); std::abort(); }
    catch (const std::bad_weak_ptr& value) { if (std::strcmp(value.what(), "bad_weak_ptr") != 0) std::abort(); }
    try { _ZSt26__throw_bad_variant_accessv_nid_postfix(); std::abort(); }
    catch (const std::bad_variant_access& value) { if (std::strcmp(value.what(), "bad_variant_access") != 0) std::abort(); }
    try { _ZSt26_Throw_bad_optional_accessv_nid_postfix(); std::abort(); }
    catch (const std::bad_optional_access& value) { if (std::strcmp(value.what(), "bad_optional_access") != 0) std::abort(); }
    try { _ZNKSt9exception6_RaiseEv_nid_postfix(nullptr); assert(false); }
    catch (const std::invalid_argument&) {}
    LibcException::ExceptionObject exceptionObject {};
    _ZNSt9exceptionC1Ev_nid_postfix(&exceptionObject);
    try { _ZNKSt9exception6_RaiseEv_nid_postfix(&exceptionObject); assert(false); }
    catch (const std::exception& value) { assert(std::strcmp(value.what(), "std::exception") == 0); }
    _ZNSt9exceptionD1Ev_nid_postfix(&exceptionObject);
    try { _ZNKSt8bad_cast8_DoraiseEv_nid_postfix(nullptr); assert(false); }
    catch (const std::invalid_argument&) {}
    _ZNSt8bad_castC1Ev_nid_postfix(&exceptionObject);
    try { _ZNKSt8bad_cast8_DoraiseEv_nid_postfix(&exceptionObject); assert(false); }
    catch (const std::bad_cast&) {}
    _ZNSt8bad_castD1Ev_nid_postfix(&exceptionObject);
    CheckRtti();
    CheckForeign();
    CheckStaticInitialization();
    CheckArrays();
    CheckThreads();
    CheckTerminate(UncaughtThrow);
    CheckTerminate(NoexceptThrow);
    CheckDefaultTerminateMessage();
    CheckForcedUnwind();
    int frames = 0;
    auto backtrace = _Unwind_Backtrace_nid_postfix([](_Unwind_Context* context, void* argument) {
        assert(_Unwind_GetIP_nid_postfix(context) != 0);
        ++*static_cast<int*>(argument);
        return _URC_NO_REASON;
    }, &frames);
    assert(backtrace == _URC_END_OF_STACK && frames >= 2);
    frames = 0;
    backtrace = _Unwind_Backtrace_nid_postfix([](_Unwind_Context* context, void* argument) {
        const auto* slots = *reinterpret_cast<const std::uintptr_t* const*>(context);
        const auto validRegister = reinterpret_cast<bool (*)(_Unwind_Context*, int)>(slots[2]);
        const auto getRegister = reinterpret_cast<std::uintptr_t (*)(_Unwind_Context*, int)>(slots[3]);
        const auto setRegister = reinterpret_cast<void (*)(_Unwind_Context*, int, std::uintptr_t)>(slots[4]);
        const auto validFloatRegister = reinterpret_cast<bool (*)(_Unwind_Context*, int)>(slots[5]);
        const auto isSignalFrame = reinterpret_cast<bool (*)(_Unwind_Context*)>(slots[11]);
        assert(validRegister(context, -1) && validRegister(context, -2) && validRegister(context, 16) && !validRegister(context, 17));
        assert(getRegister(context, -1) == _Unwind_GetIP_nid_postfix(context) && getRegister(context, -1) != 0);
        assert(getRegister(context, -2) == _Unwind_GetGR_nid_postfix(context, 7));
        const auto rbx = getRegister(context, 3);
        setRegister(context, 3, rbx + 1);
        assert(_Unwind_GetGR_nid_postfix(context, 3) == rbx + 1);
        setRegister(context, 3, rbx);
        assert(!validFloatRegister(context, 17) && !isSignalFrame(context));
        ++*static_cast<int*>(argument);
        return _URC_NO_REASON;
    }, &frames);
    assert(backtrace == _URC_END_OF_STACK && frames >= 2);
    std::puts("exception runtime tests passed");
}
