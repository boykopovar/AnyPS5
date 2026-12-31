#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <cerrno>
#include <cstdint>
#include <exception>

namespace {

void LoadExceptionPointerObject(void* destination, const void* source, const char* function) {
    const int savedErrno = errno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, sizeof(void*));
    const bool loaded = GuestCopyIn_nid_no_patch(destination, source, sizeof(void*));
    errno = savedErrno;
    if (!loaded) GuestFault_nid_no_patch(function);
}

void StoreExceptionPointerObject(void* destination, const void* source, const char* function) {
    const int savedErrno = errno;
    const bool writable = GuestWritable_nid_no_patch(destination, sizeof(void*));
    const bool stored = writable && GuestCopyOut_nid_no_patch(destination, source, sizeof(void*));
    errno = savedErrno;
    if (!stored) GuestFault_nid_no_patch(function);
}

void* ReadExceptionPointerObject(const void* self, const char* function) {
    void* object = nullptr;
    LoadExceptionPointerObject(&object, self, function);
    return object;
}

void WriteExceptionPointerObject(void* self, void* object, const char* function) {
    StoreExceptionPointerObject(self, &object, function);
}

void ConstructExceptionPointer(void* self, void* exception, const char* function) {
    WriteExceptionPointerObject(self, exception, function);
    __cxa_increment_exception_refcount_nid_postfix(exception);
}

void AddrefExceptionPointer(void* self, const char* function) {
    __cxa_increment_exception_refcount_nid_postfix(ReadExceptionPointerObject(self, function));
}

void ReleaseExceptionPointer(void* self, const char* function) {
    void* const object = ReadExceptionPointerObject(self, function);
    const int savedErrno = errno;
    const bool writable = GuestWritable_nid_no_patch(self, sizeof(void*));
    errno = savedErrno;
    if (!writable) GuestFault_nid_no_patch(function);
    __cxa_decrement_exception_refcount_nid_postfix(object);
    void* empty = nullptr;
    WriteExceptionPointerObject(self, empty, function);
}

void CopyExceptionPointer(void* self, const void* source, const char* function) {
    void* const object = ReadExceptionPointerObject(source, function);
    WriteExceptionPointerObject(self, object, function);
    __cxa_increment_exception_refcount_nid_postfix(object);
}

void* AssignExceptionPointer(void* self, const void* source, const char* function) {
    void* const previous = ReadExceptionPointerObject(self, function);
    void* const assigned = ReadExceptionPointerObject(source, function);
    if (previous == assigned) return self;
    const int savedErrno = errno;
    const bool writable = GuestWritable_nid_no_patch(self, sizeof(void*));
    errno = savedErrno;
    if (!writable) GuestFault_nid_no_patch(function);
    __cxa_increment_exception_refcount_nid_postfix(assigned);
    __cxa_decrement_exception_refcount_nid_postfix(previous);
    WriteExceptionPointerObject(self, assigned, function);
    return self;
}

const std::type_info* ExceptionPointerTypeOf(const void* self, const char* function) {
    if (!self) return nullptr;
    void* const object = ReadExceptionPointerObject(self, function);
    if (!object) return nullptr;
    return LibcException::FromObject(object)->type;
}

}

#ifndef _LIBCPP_VERSION
#include <future>

extern "C" {
void FutureResultDestroy(std::__future_base::_Result_base* self) noexcept asm("_ZNSt13__future_base12_Result_baseD2Ev");

void FutureResultDestroy(std::__future_base::_Result_base* self) noexcept {
    self->_M_error.~exception_ptr();
}

void APS5_VABI _ZNSt13__future_base12_Result_baseD2Ev_nid_postfix(std::__future_base::_Result_base* self) noexcept {
    FutureResultDestroy(self);
}

void APS5_VABI _ZNSt15__exception_ptr13exception_ptr9_M_addrefEv_nid_postfix(std::exception_ptr* self) {
    AddrefExceptionPointer(self, __func__);
}

void APS5_VABI _ZNSt15__exception_ptr13exception_ptr10_M_releaseEv_nid_postfix(std::exception_ptr* self) {
    ReleaseExceptionPointer(self, __func__);
}

void* APS5_VABI _ZNKSt15__exception_ptr13exception_ptr6_M_getEv_nid_postfix(const std::exception_ptr* self) {
    return ReadExceptionPointerObject(self, __func__);
}

void APS5_VABI _ZNSt15__exception_ptr13exception_ptrC1EPv_nid_postfix(std::exception_ptr* self, void* exception) {
    ConstructExceptionPointer(self, exception, __func__);
}

void APS5_VABI _ZNSt15__exception_ptr13exception_ptrC2EPv_nid_postfix(std::exception_ptr* self, void* exception) {
    ConstructExceptionPointer(self, exception, __func__);
}

const std::type_info* APS5_VABI _ZNKSt15__exception_ptr13exception_ptr20__cxa_exception_typeEv_nid_postfix(const std::exception_ptr* self) {
    return ExceptionPointerTypeOf(self, __func__);
}

std::exception_ptr APS5_VABI _ZSt17current_exceptionv_nid_postfix() noexcept {
    return std::current_exception();
}

[[noreturn]] void APS5_VABI _ZSt17rethrow_exceptionNSt15__exception_ptr13exception_ptrE_nid_postfix(std::exception_ptr exception) {
    std::rethrow_exception(exception);
}
}

namespace std {

exception_ptr current_exception() noexcept {
    exception_ptr result;
    result._M_exception_object = __cxa_current_primary_exception_nid_postfix();
    return result;
}

void rethrow_exception(exception_ptr exception) {
    __cxa_rethrow_primary_exception_nid_postfix(exception._M_exception_object);

    LibcException::Terminate();
}

namespace __exception_ptr {

exception_ptr::exception_ptr(void* exception) noexcept : _M_exception_object(exception) {
    _M_addref();
}

void exception_ptr::_M_addref() noexcept {
    __cxa_increment_exception_refcount_nid_postfix(_M_exception_object);

}

void exception_ptr::_M_release() noexcept {
    __cxa_decrement_exception_refcount_nid_postfix(_M_exception_object);

    _M_exception_object = nullptr;
}

void* exception_ptr::_M_get() const noexcept {
    return _M_exception_object;
}

const type_info* exception_ptr::__cxa_exception_type() const noexcept {
    if (!_M_exception_object) return nullptr;
    return LibcException::FromObject(_M_exception_object)->type;
}

}

}

#else

extern "C" {
void APS5_VABI _ZNSt15__exception_ptr13exception_ptr9_M_addrefEv_nid_postfix(GuestExceptionPointer* self) {
    AddrefExceptionPointer(self, __func__);
}

void APS5_VABI _ZNSt15__exception_ptr13exception_ptr10_M_releaseEv_nid_postfix(GuestExceptionPointer* self) {
    ReleaseExceptionPointer(self, __func__);
}

void* APS5_VABI _ZNKSt15__exception_ptr13exception_ptr6_M_getEv_nid_postfix(const GuestExceptionPointer* self) {
    return ReadExceptionPointerObject(self, __func__);
}

void APS5_VABI _ZNSt15__exception_ptr13exception_ptrC1EPv_nid_postfix(GuestExceptionPointer* self, void* exception) {
    ConstructExceptionPointer(self, exception, __func__);
}

void APS5_VABI _ZNSt15__exception_ptr13exception_ptrC2EPv_nid_postfix(GuestExceptionPointer* self, void* exception) {
    ConstructExceptionPointer(self, exception, __func__);
}

const std::type_info* APS5_VABI _ZNKSt15__exception_ptr13exception_ptr20__cxa_exception_typeEv_nid_postfix(const GuestExceptionPointer* self) {
    return ExceptionPointerTypeOf(self, __func__);
}

GuestExceptionPointer APS5_VABI _ZSt17current_exceptionv_nid_postfix() noexcept {
    return GuestExceptionPointer(__cxa_current_primary_exception_nid_postfix());
}

[[noreturn]] void APS5_VABI _ZSt17rethrow_exceptionNSt15__exception_ptr13exception_ptrE_nid_postfix(GuestExceptionPointer& exception) {
    __cxa_rethrow_primary_exception_nid_postfix(ReadExceptionPointerObject(&exception, __func__));

    LibcException::Terminate();
}
}

#endif

extern "C" {

void APS5_VABI _ZNSt13exception_ptrC1ERKS__nid_postfix(GuestLibcxxExceptionPointer* self, const GuestLibcxxExceptionPointer* source) {
    CopyExceptionPointer(self, source, __func__);
}

GuestLibcxxExceptionPointer* APS5_VABI _ZNSt13exception_ptraSERKS__nid_postfix(GuestLibcxxExceptionPointer* self, const GuestLibcxxExceptionPointer* source) {
    return static_cast<GuestLibcxxExceptionPointer*>(AssignExceptionPointer(self, source, __func__));
}

GuestLibcxxExceptionPointer* APS5_VABI _ZNSt13exception_ptr31__from_native_exception_pointerEPv_nid_postfix(GuestLibcxxExceptionPointer* result, void* exception) {
    ConstructExceptionPointer(result, exception, __func__);
    return result;
}

void APS5_VABI _ZNSt13exception_ptrD1Ev_nid_postfix(GuestLibcxxExceptionPointer* self) {
    __cxa_decrement_exception_refcount_nid_postfix(ReadExceptionPointerObject(self, __func__));
}

[[noreturn]] void APS5_VABI _ZSt17rethrow_exceptionSt13exception_ptr_nid_postfix(const GuestLibcxxExceptionPointer* exception) {
    __cxa_rethrow_primary_exception_nid_postfix(ReadExceptionPointerObject(exception, __func__));
    LibcException::Terminate();
}

}
