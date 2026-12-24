#pragma once

#include "SceTypes.hpp"
#include <cstddef>
#include <cstdint>

namespace Icu {

struct Char16Ptr {
    char16_t* pointer;
};

struct ConstChar16Ptr {
    const char16_t* pointer;
};

static_assert(sizeof(Char16Ptr) == 8 && alignof(Char16Ptr) == 8);
static_assert(sizeof(ConstChar16Ptr) == 8 && alignof(ConstChar16Ptr) == 8);

}

extern "C" {

void APS5_VABI _ZN6icu_689Char16PtrC1EPDs_nid_postfix(Icu::Char16Ptr* self, char16_t* pointer);
void APS5_VABI _ZN6icu_689Char16PtrC2EPDs_nid_postfix(Icu::Char16Ptr* self, char16_t* pointer);
void APS5_VABI _ZN6icu_689Char16PtrC1EPt_nid_postfix(Icu::Char16Ptr* self, std::uint16_t* pointer);
void APS5_VABI _ZN6icu_689Char16PtrC2EPt_nid_postfix(Icu::Char16Ptr* self, std::uint16_t* pointer);
void APS5_VABI _ZN6icu_689Char16PtrC1EDn_nid_postfix(Icu::Char16Ptr* self, std::nullptr_t pointer);
void APS5_VABI _ZN6icu_689Char16PtrC2EDn_nid_postfix(Icu::Char16Ptr* self, std::nullptr_t pointer);
void APS5_VABI _ZN6icu_689Char16PtrD1Ev_nid_postfix(Icu::Char16Ptr* self);
void APS5_VABI _ZN6icu_689Char16PtrD2Ev_nid_postfix(Icu::Char16Ptr* self);
char16_t* APS5_VABI _ZNK6icu_689Char16Ptr3getEv_nid_postfix(const Icu::Char16Ptr* self);
char16_t* APS5_VABI _ZNK6icu_689Char16PtrcvPDsEv_nid_postfix(const Icu::Char16Ptr* self);

void APS5_VABI _ZN6icu_6814ConstChar16PtrC1EPKDs_nid_postfix(Icu::ConstChar16Ptr* self, const char16_t* pointer);
void APS5_VABI _ZN6icu_6814ConstChar16PtrC2EPKDs_nid_postfix(Icu::ConstChar16Ptr* self, const char16_t* pointer);
void APS5_VABI _ZN6icu_6814ConstChar16PtrC1EPKt_nid_postfix(Icu::ConstChar16Ptr* self, const std::uint16_t* pointer);
void APS5_VABI _ZN6icu_6814ConstChar16PtrC2EPKt_nid_postfix(Icu::ConstChar16Ptr* self, const std::uint16_t* pointer);
void APS5_VABI _ZN6icu_6814ConstChar16PtrC1EDn_nid_postfix(Icu::ConstChar16Ptr* self, std::nullptr_t pointer);
void APS5_VABI _ZN6icu_6814ConstChar16PtrC2EDn_nid_postfix(Icu::ConstChar16Ptr* self, std::nullptr_t pointer);
void APS5_VABI _ZN6icu_6814ConstChar16PtrD1Ev_nid_postfix(Icu::ConstChar16Ptr* self);
void APS5_VABI _ZN6icu_6814ConstChar16PtrD2Ev_nid_postfix(Icu::ConstChar16Ptr* self);
const char16_t* APS5_VABI _ZNK6icu_6814ConstChar16Ptr3getEv_nid_postfix(const Icu::ConstChar16Ptr* self);
const char16_t* APS5_VABI _ZNK6icu_6814ConstChar16PtrcvPKDsEv_nid_postfix(const Icu::ConstChar16Ptr* self);

}
