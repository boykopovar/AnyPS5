#include "Unwind.cpp"
#include "Runtime.cpp"
#include "TypeInfo.cpp"
#include "ExceptionPointer.cpp"
#include "StandardExceptions.cpp"
#include "ArraySupport.cpp"
#include "GuardSupport.cpp"
#include "Personality.cpp"

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/specifics/gcc/SymbolAlias.hpp"

extern "C" [[noreturn]] GCC_HIDDEN_FN void APS5_VABI LibcRuntimeAssertion(const char* file, int line, const char* function, const char* condition) {
    std::fprintf(stderr, "%s:%d: %s: Assertion '%s' failed.\n", file, line, function, condition);
    std::fflush(stderr);
    std::abort();
}

GCC_LOCAL_ALIAS(_ZSt21__glibcxx_assert_failPKciS0_S0_, LibcRuntimeAssertion);
GCC_GLOBAL_ALIAS(__cxa_free_exception, __cxa_free_exception_nid_postfix);
GCC_GLOBAL_ALIAS(_ZSt9terminatev, _ZSt9terminatev_nid_postfix);
GCC_GLOBAL_ALIAS(__cxa_call_terminate, __cxa_call_terminate_nid_postfix);
GCC_GLOBAL_ALIAS(__cxa_allocate_exception, __cxa_allocate_exception_nid_postfix);
GCC_GLOBAL_ALIAS(__cxa_throw, __cxa_throw_nid_postfix);
GCC_GLOBAL_ALIAS(__cxa_init_primary_exception, __cxa_init_primary_exception_nid_postfix);
GCC_GLOBAL_ALIAS(__cxa_begin_catch, __cxa_begin_catch_nid_postfix);
GCC_GLOBAL_ALIAS(__cxa_end_catch, __cxa_end_catch_nid_postfix);
GCC_GLOBAL_ALIAS(__cxa_rethrow, __cxa_rethrow_nid_postfix);
GCC_GLOBAL_ALIAS(__cxa_get_exception_ptr, __cxa_get_exception_ptr_nid_postfix);
GCC_GLOBAL_ALIAS(__cxa_current_exception_type, __cxa_current_exception_type_nid_postfix);
GCC_GLOBAL_ALIAS(_ZSt13set_terminatePFvvE, _ZSt13set_terminatePFvvE_nid_postfix);
GCC_GLOBAL_ALIAS(_ZSt13get_terminatev, _ZSt13get_terminatev_nid_postfix);
GCC_GLOBAL_ALIAS(_ZSt18uncaught_exceptionv, _ZSt18uncaught_exceptionv_nid_postfix);
GCC_GLOBAL_ALIAS(_ZSt19uncaught_exceptionsv, _ZSt19uncaught_exceptionsv_nid_postfix);
GCC_GLOBAL_ALIAS(_Unwind_Resume, _Unwind_Resume_nid_postfix);
GCC_GLOBAL_ALIAS(_Unwind_RaiseException, _Unwind_RaiseException_nid_postfix);
GCC_GLOBAL_ALIAS(_Unwind_Resume_or_Rethrow, _Unwind_Resume_or_Rethrow_nid_postfix);
GCC_GLOBAL_ALIAS(_Unwind_DeleteException, _Unwind_DeleteException_nid_postfix);

[[noreturn]] void APS5_VABI __cxa_call_unexpected_nid_postfix(void* exception) { __cxa_call_terminate_nid_postfix(exception); }

#ifdef __APPLE__
extern "C" {
[[noreturn]] void NativeResume(_Unwind_Exception* exception) asm("__Unwind_Resume");
[[noreturn]] void NativeResume(_Unwind_Exception* exception) {
    if (LibcUnwind::HasCleanup(exception)) _Unwind_Resume_nid_postfix(exception);
    using Resume = void (*)(_Unwind_Exception*);
    const auto resume = reinterpret_cast<Resume>(dlsym(RTLD_NEXT, "_Unwind_Resume"));
    if (!resume) std::abort();
    resume(exception);
    std::abort();
}
[[noreturn]] void NativeRethrow() asm("___cxa_rethrow");
[[noreturn]] void NativeRethrow() {
    if (LibcException::HostHoldsGuestException()) LibcException::RethrowHostCatch();
    using Rethrow = void (*)();
    const auto rethrow = reinterpret_cast<Rethrow>(dlsym(RTLD_NEXT, "__cxa_rethrow"));
    if (!rethrow) std::abort();
    rethrow();
    std::abort();
}
}
#endif

#ifdef _WIN32
extern "C" {
void* NativeAllocateException(std::size_t size) asm("__cxa_allocate_exception");
void* NativeAllocateException(std::size_t size) {
    void* object = __cxa_allocate_exception_nid_postfix(size);
    LibcException::FromObject(object)->_pad = 1;
    return object;
}
void NativeFreeException(void* object) asm("__cxa_free_exception");
void NativeFreeException(void* object) { __cxa_free_exception_nid_postfix(object); }
[[noreturn]] void NativeThrow(void* object, std::type_info* type, void (*destructor)(void*)) asm("__cxa_throw");
[[noreturn]] void NativeThrow(void* object, std::type_info* type, void (*destructor)(void*)) {
    ThrowFromSite(object, type, destructor, __builtin_return_address(0));
}
void* NativeBeginCatch(void* exception) asm("__cxa_begin_catch");
void* NativeBeginCatch(void* exception) { return __cxa_begin_catch_nid_postfix(exception); }
void NativeEndCatch() asm("__cxa_end_catch");
void NativeEndCatch() { __cxa_end_catch_nid_postfix(); }
[[noreturn]] void NativeRethrow() asm("__cxa_rethrow");
[[noreturn]] void NativeRethrow() { __cxa_rethrow_nid_postfix(); }
[[noreturn]] void NativeResume(_Unwind_Exception* exception) asm("_Unwind_Resume");
[[noreturn]] void NativeResume(_Unwind_Exception* exception) { _Unwind_Resume_nid_postfix(exception); }
[[noreturn]] void NativeTerminate() asm("_ZSt9terminatev");
[[noreturn]] void NativeTerminate() { LibcException::Terminate(); }
[[noreturn]] void NativeCallTerminate(void* exception) asm("__cxa_call_terminate");
[[noreturn]] void NativeCallTerminate(void* exception) { __cxa_call_terminate_nid_postfix(exception); }
void* NativeExceptionPointer(void* exception) asm("__cxa_get_exception_ptr");
void* NativeExceptionPointer(void* exception) { return __cxa_get_exception_ptr_nid_postfix(exception); }
void* NativeGlobals() asm("__cxa_get_globals");
void* NativeGlobals() { return &LibcException::globals; }
void* NativeGlobalsFast() asm("__cxa_get_globals_fast");
void* NativeGlobalsFast() { return &LibcException::globals; }
unsigned NativeUncaughtExceptions() asm("__cxa_uncaught_exceptions");
unsigned NativeUncaughtExceptions() { return LibcException::globals.uncaught; }
bool NativeUncaughtException() asm("__cxa_uncaught_exception");
bool NativeUncaughtException() { return LibcException::globals.uncaught != 0; }
bool NativeStdUncaughtException() asm("_ZSt18uncaught_exceptionv");
bool NativeStdUncaughtException() { return LibcException::globals.uncaught != 0; }
int NativeStdUncaughtExceptions() asm("_ZSt19uncaught_exceptionsv");
int NativeStdUncaughtExceptions() { return static_cast<int>(LibcException::globals.uncaught); }
void* NativeInitPrimaryException(void* object, std::type_info* type, void (*destructor)(void*)) asm("__cxa_init_primary_exception");
void* NativeInitPrimaryException(void* object, std::type_info* type, void (*destructor)(void*)) {
    return __cxa_init_primary_exception_nid_postfix(object, type, destructor);
}
}
#endif
