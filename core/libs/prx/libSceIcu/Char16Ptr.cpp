// Derived from icu4c/source/common/unicode/char16ptr.h@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unicode/char16ptr.h
//
// The upstream file's notice, verbatim:
//   © 2017 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html

#include "prx/libSceIcu/include/Char16Ptr.hpp"
#include "prx/libc/include/General.hpp"
#include <stdexcept>

namespace {

template<typename TPointer>
void Store(TPointer* self, decltype(TPointer::pointer) pointer) {
    const TPointer value{pointer};
    if (!GuestCopyOut_nid_no_patch(self, &value, sizeof(value))) throw std::invalid_argument("ICU Char16Ptr: unwritable object");
}

template<typename TPointer>
decltype(TPointer::pointer) Load(const TPointer* self) {
    TPointer value{};
    if (!GuestCopyIn_nid_no_patch(&value, self, sizeof(value))) throw std::invalid_argument("ICU Char16Ptr: unreadable object");
    return value.pointer;
}

}

extern "C" {

void APS5_VABI _ZN6icu_689Char16PtrC1EPDs_nid_postfix(Icu::Char16Ptr* self, char16_t* pointer) {
    Store(self, pointer);
}

void APS5_VABI _ZN6icu_689Char16PtrC2EPDs_nid_postfix(Icu::Char16Ptr* self, char16_t* pointer) {
    Store(self, pointer);
}

void APS5_VABI _ZN6icu_689Char16PtrC1EPt_nid_postfix(Icu::Char16Ptr* self, std::uint16_t* pointer) {
    Store(self, reinterpret_cast<char16_t*>(pointer));
}

void APS5_VABI _ZN6icu_689Char16PtrC2EPt_nid_postfix(Icu::Char16Ptr* self, std::uint16_t* pointer) {
    Store(self, reinterpret_cast<char16_t*>(pointer));
}

void APS5_VABI _ZN6icu_689Char16PtrC1EDn_nid_postfix(Icu::Char16Ptr* self, std::nullptr_t) {
    Store(self, nullptr);
}

void APS5_VABI _ZN6icu_689Char16PtrC2EDn_nid_postfix(Icu::Char16Ptr* self, std::nullptr_t) {
    Store(self, nullptr);
}

void APS5_VABI _ZN6icu_689Char16PtrD1Ev_nid_postfix(Icu::Char16Ptr*) {}

void APS5_VABI _ZN6icu_689Char16PtrD2Ev_nid_postfix(Icu::Char16Ptr*) {}

char16_t* APS5_VABI _ZNK6icu_689Char16Ptr3getEv_nid_postfix(const Icu::Char16Ptr* self) {
    return Load(self);
}

char16_t* APS5_VABI _ZNK6icu_689Char16PtrcvPDsEv_nid_postfix(const Icu::Char16Ptr* self) {
    return Load(self);
}

void APS5_VABI _ZN6icu_6814ConstChar16PtrC1EPKDs_nid_postfix(Icu::ConstChar16Ptr* self, const char16_t* pointer) {
    Store(self, pointer);
}

void APS5_VABI _ZN6icu_6814ConstChar16PtrC2EPKDs_nid_postfix(Icu::ConstChar16Ptr* self, const char16_t* pointer) {
    Store(self, pointer);
}

void APS5_VABI _ZN6icu_6814ConstChar16PtrC1EPKt_nid_postfix(Icu::ConstChar16Ptr* self, const std::uint16_t* pointer) {
    Store(self, reinterpret_cast<const char16_t*>(pointer));
}

void APS5_VABI _ZN6icu_6814ConstChar16PtrC2EPKt_nid_postfix(Icu::ConstChar16Ptr* self, const std::uint16_t* pointer) {
    Store(self, reinterpret_cast<const char16_t*>(pointer));
}

void APS5_VABI _ZN6icu_6814ConstChar16PtrC1EDn_nid_postfix(Icu::ConstChar16Ptr* self, std::nullptr_t) {
    Store(self, nullptr);
}

void APS5_VABI _ZN6icu_6814ConstChar16PtrC2EDn_nid_postfix(Icu::ConstChar16Ptr* self, std::nullptr_t) {
    Store(self, nullptr);
}

void APS5_VABI _ZN6icu_6814ConstChar16PtrD1Ev_nid_postfix(Icu::ConstChar16Ptr*) {}

void APS5_VABI _ZN6icu_6814ConstChar16PtrD2Ev_nid_postfix(Icu::ConstChar16Ptr*) {}

const char16_t* APS5_VABI _ZNK6icu_6814ConstChar16Ptr3getEv_nid_postfix(const Icu::ConstChar16Ptr* self) {
    return Load(self);
}

const char16_t* APS5_VABI _ZNK6icu_6814ConstChar16PtrcvPKDsEv_nid_postfix(const Icu::ConstChar16Ptr* self) {
    return Load(self);
}

}
