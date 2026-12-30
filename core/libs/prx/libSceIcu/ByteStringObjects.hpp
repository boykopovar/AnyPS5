#pragma once

#include "prx/libSceIcu/LocaleBuilder.hpp"
#include "prx/libSceIcu/include/LegacyExports.hpp"
#include "prx/libSceIcu/include/StringPiece.hpp"
#include "prx/libSceIcu/EditsObject.hpp"
#include <cstddef>
#include <cstdint>

namespace Icu {

struct GuestAppendable;

struct CharArray {
    char* data;
    std::int32_t capacity;
    std::int8_t needToRelease;
    char stackBuffer[CharStringStackCapacity];
};

struct ByteSink {
    const void* const* methods;
};

struct CharStringByteSink {
    const void* const* methods;
    CharString* destination;
};

struct CheckedArrayByteSink {
    const void* const* methods;
    char* buffer;
    std::int32_t capacity;
    std::int32_t size;
    std::int32_t appended;
    std::int8_t overflowed;
};

static_assert(sizeof(CharArray) == 56 && offsetof(CharArray, stackBuffer) == offsetof(CharString, stackBuffer));
static_assert(sizeof(CharStringByteSink) == 16);
static_assert(offsetof(CheckedArrayByteSink, capacity) == 16 && offsetof(CheckedArrayByteSink, overflowed) == 28 && sizeof(CheckedArrayByteSink) == 32);

}

extern "C" {

std::int8_t APS5_VABI _ZN6icu_6810Appendable12appendStringEPKDsi_nid_postfix(Icu::GuestAppendable* self, const char16_t* text, std::int32_t length);
std::int8_t APS5_VABI _ZN6icu_6810Appendable15appendCodePointEi_nid_postfix(Icu::GuestAppendable* self, std::int32_t codePoint);
char16_t* APS5_VABI _ZN6icu_6810Appendable15getAppendBufferEiiPDsiPi_nid_postfix(Icu::GuestAppendable*, std::int32_t minimum, std::int32_t, char16_t* scratch, std::int32_t scratchCapacity, std::int32_t* resultCapacity);
std::int8_t APS5_VABI _ZN6icu_6810Appendable21reserveAppendCapacityEi_nid_postfix(Icu::GuestAppendable*, std::int32_t);
void APS5_VABI _ZN6icu_6810AppendableD0Ev_nid_postfix(Icu::GuestAppendable* self);
void APS5_VABI _ZN6icu_6810AppendableD1Ev_nid_postfix(Icu::GuestAppendable*);
void APS5_VABI _ZN6icu_6810AppendableD2Ev_nid_postfix(Icu::GuestAppendable*);
Icu::CharString* APS5_VABI _ZN6icu_6810CharString14appendPathPartENS_11StringPieceER10UErrorCode_nid_postfix(Icu::CharString* self, Icu::StringPiece text, std::int32_t* status);
std::int8_t APS5_VABI _ZN6icu_6810CharString14ensureCapacityEiiR10UErrorCode_nid_postfix(Icu::CharString* self, std::int32_t capacity, std::int32_t hint, std::int32_t* status);
char* APS5_VABI _ZN6icu_6810CharString15getAppendBufferEiiRiR10UErrorCode_nid_postfix(Icu::CharString* self, std::int32_t minimum, std::int32_t hint, std::int32_t* resultCapacity, std::int32_t* status);
Icu::CharString* APS5_VABI _ZN6icu_6810CharString20appendInvariantCharsEPKDsiR10UErrorCode_nid_postfix(Icu::CharString* self, const char16_t* text, std::int32_t length, std::int32_t* status);
Icu::CharString* APS5_VABI _ZN6icu_6810CharString20appendInvariantCharsERKNS_13UnicodeStringER10UErrorCode_nid_postfix(Icu::CharString* self, const void* text, std::int32_t* status);
Icu::CharString* APS5_VABI _ZN6icu_6810CharString27ensureEndsWithFileSeparatorER10UErrorCode_nid_postfix(Icu::CharString* self, std::int32_t* status);
Icu::CharString* APS5_VABI _ZN6icu_6810CharString6appendEPKciR10UErrorCode_nid_postfix(Icu::CharString* self, const char* text, std::int32_t length, std::int32_t* status);
Icu::CharString* APS5_VABI _ZN6icu_6810CharString6appendERKS0_R10UErrorCode_nid_postfix(Icu::CharString* self, const Icu::CharString* other, std::int32_t* status);
Icu::CharString* APS5_VABI _ZN6icu_6810CharString6appendEcR10UErrorCode_nid_postfix(Icu::CharString* self, char byte, std::int32_t* status);
Icu::CharString* APS5_VABI _ZN6icu_6810CharString8copyFromERKS0_R10UErrorCode_nid_postfix(Icu::CharString* self, const Icu::CharString* other, std::int32_t* status);
Icu::CharString* APS5_VABI _ZN6icu_6810CharString8truncateEi_nid_postfix(Icu::CharString* self, std::int32_t length);
void APS5_VABI _ZN6icu_6810CharStringC1EOS0__nid_postfix(Icu::CharString* self, Icu::CharString* source);
void APS5_VABI _ZN6icu_6810CharStringC1ERKS0_R10UErrorCode_nid_postfix(Icu::CharString* self, const Icu::CharString* other, std::int32_t* status);
void APS5_VABI _ZN6icu_6810CharStringC1Ev_nid_postfix(Icu::CharString* self);
void APS5_VABI _ZN6icu_6811StringPieceC1EPKc_nid_postfix(Icu::StringPiece* self, const char* text);
void APS5_VABI _ZN6icu_6811StringPieceC1ERKS0_i_nid_postfix(Icu::StringPiece* self, const Icu::StringPiece* other, std::int32_t start);
void APS5_VABI _ZN6icu_6811StringPieceC1ERKS0_ii_nid_postfix(Icu::StringPiece* self, const Icu::StringPiece* other, std::int32_t start, std::int32_t length);
void APS5_VABI _ZN6icu_6815MaybeStackArrayIcLi40EEC1EOS1__nid_postfix(Icu::CharArray* self, Icu::CharArray* source);
void APS5_VABI _ZN6icu_6815MaybeStackArrayIcLi40EEC1Ei10UErrorCode_nid_postfix(Icu::CharArray* self, std::int32_t capacity, std::int32_t status);
void APS5_VABI _ZN6icu_6815MaybeStackArrayIcLi40EEC1Ev_nid_postfix(Icu::CharArray* self);
void APS5_VABI _ZN6icu_6815MaybeStackArrayIcLi40EED1Ev_nid_postfix(Icu::CharArray* self);
void APS5_VABI _ZN6icu_6818CharStringByteSinkC1EPNS_10CharStringE_nid_postfix(Icu::CharStringByteSink* self, Icu::CharString* destination);
void APS5_VABI _ZN6icu_6818CharStringByteSinkD1Ev_nid_postfix(Icu::CharStringByteSink*);
void APS5_VABI _ZN6icu_6820CheckedArrayByteSinkC1EPci_nid_postfix(Icu::CheckedArrayByteSink* self, char* buffer, std::int32_t capacity);
void APS5_VABI _ZN6icu_6820CheckedArrayByteSinkD1Ev_nid_postfix(Icu::CheckedArrayByteSink*);
void APS5_VABI _ZN6icu_688ByteSinkD1Ev_nid_postfix(Icu::ByteSink*);
void APS5_VABI _ZN6icu_6810CharStringC2EOS0__nid_postfix(Icu::CharString* self, Icu::CharString* source);
void APS5_VABI _ZN6icu_6810CharStringC2ERKS0_R10UErrorCode_nid_postfix(Icu::CharString* self, const Icu::CharString* other, std::int32_t* status);
void APS5_VABI _ZN6icu_6810CharStringC2Ev_nid_postfix(Icu::CharString* self);
void APS5_VABI _ZN6icu_6811StringPieceC2EPKc_nid_postfix(Icu::StringPiece* self, const char* text);
void APS5_VABI _ZN6icu_6811StringPieceC2ERKS0_i_nid_postfix(Icu::StringPiece* self, const Icu::StringPiece* other, std::int32_t start);
void APS5_VABI _ZN6icu_6811StringPieceC2ERKS0_ii_nid_postfix(Icu::StringPiece* self, const Icu::StringPiece* other, std::int32_t start, std::int32_t length);
void APS5_VABI _ZN6icu_6815MaybeStackArrayIcLi40EEC2EOS1__nid_postfix(Icu::CharArray* self, Icu::CharArray* source);
void APS5_VABI _ZN6icu_6815MaybeStackArrayIcLi40EEC2Ei10UErrorCode_nid_postfix(Icu::CharArray* self, std::int32_t capacity, std::int32_t status);
void APS5_VABI _ZN6icu_6815MaybeStackArrayIcLi40EEC2Ev_nid_postfix(Icu::CharArray* self);
void APS5_VABI _ZN6icu_6815MaybeStackArrayIcLi40EED2Ev_nid_postfix(Icu::CharArray* self);
void APS5_VABI _ZN6icu_6818CharStringByteSinkC2EPNS_10CharStringE_nid_postfix(Icu::CharStringByteSink* self, Icu::CharString* destination);
void APS5_VABI _ZN6icu_6818CharStringByteSinkD2Ev_nid_postfix(Icu::CharStringByteSink*);
void APS5_VABI _ZN6icu_6820CheckedArrayByteSinkC2EPci_nid_postfix(Icu::CheckedArrayByteSink* self, char* buffer, std::int32_t capacity);
void APS5_VABI _ZN6icu_6820CheckedArrayByteSinkD2Ev_nid_postfix(Icu::CheckedArrayByteSink*);
void APS5_VABI _ZN6icu_688ByteSinkD2Ev_nid_postfix(Icu::ByteSink*);
void APS5_VABI _ZN6icu_6811StringPiece3setEPKc_nid_postfix(Icu::StringPiece* self, const char* text);
std::int32_t APS5_VABI _ZN6icu_6811StringPiece7compareES0__nid_postfix(Icu::StringPiece* self, Icu::StringPiece other);
std::int8_t APS5_VABI _ZN6icu_6812ByteSinkUtil12appendChangeEPKhS2_PKDsiRNS_8ByteSinkEPNS_5EditsER10UErrorCode_nid_postfix(const std::uint8_t* text, const std::uint8_t* limit, const char16_t* change, std::int32_t changeLength, Icu::ByteSink* sink, UEditsObject* edits, std::int32_t* status);
std::int8_t APS5_VABI _ZN6icu_6812ByteSinkUtil12appendChangeEiPKDsiRNS_8ByteSinkEPNS_5EditsER10UErrorCode_nid_postfix(std::int32_t length, const char16_t* change, std::int32_t changeLength, Icu::ByteSink* sink, UEditsObject* edits, std::int32_t* status);
void APS5_VABI _ZN6icu_6812ByteSinkUtil14appendTwoBytesEiRNS_8ByteSinkE_nid_postfix(std::int32_t codePoint, Icu::ByteSink* sink);
void APS5_VABI _ZN6icu_6812ByteSinkUtil15appendCodePointEPKhS2_iRNS_8ByteSinkEPNS_5EditsE_nid_postfix(const std::uint8_t* text, const std::uint8_t* limit, std::int32_t codePoint, Icu::ByteSink* sink, UEditsObject* edits);
void APS5_VABI _ZN6icu_6812ByteSinkUtil15appendCodePointEiiRNS_8ByteSinkEPNS_5EditsE_nid_postfix(std::int32_t length, std::int32_t codePoint, Icu::ByteSink* sink, UEditsObject* edits);
std::int8_t APS5_VABI _ZN6icu_6812ByteSinkUtil15appendUnchangedEPKhS2_RNS_8ByteSinkEjPNS_5EditsER10UErrorCode_nid_postfix(const std::uint8_t* text, const std::uint8_t* limit, Icu::ByteSink* sink, std::uint32_t options, UEditsObject* edits, std::int32_t* status);
void APS5_VABI _ZN6icu_6812ByteSinkUtil23appendNonEmptyUnchangedEPKhiRNS_8ByteSinkEjPNS_5EditsE_nid_postfix(const std::uint8_t* text, std::int32_t length, Icu::ByteSink* sink, std::uint32_t options, UEditsObject* edits);
void APS5_VABI _ZN6icu_6815MaybeStackArrayIcLi40EE12aliasInsteadEPci_nid_postfix(Icu::CharArray* self, char* data, std::int32_t capacity);
void APS5_VABI _ZN6icu_6815MaybeStackArrayIcLi40EE12releaseArrayEv_nid_postfix(Icu::CharArray* self);
char* APS5_VABI _ZN6icu_6815MaybeStackArrayIcLi40EE13orphanOrCloneEiRi_nid_postfix(Icu::CharArray* self, std::int32_t length, std::int32_t* resultCapacity);
void APS5_VABI _ZN6icu_6815MaybeStackArrayIcLi40EE17resetToStackArrayEv_nid_postfix(Icu::CharArray* self);
char* APS5_VABI _ZN6icu_6815MaybeStackArrayIcLi40EE6resizeEii_nid_postfix(Icu::CharArray* self, std::int32_t capacity, std::int32_t length);
void APS5_VABI _ZN6icu_6815MaybeStackArrayIcLi40EE8copyFromERKS1_R10UErrorCode_nid_postfix(Icu::CharArray* self, const Icu::CharArray* other, std::int32_t* status);
Icu::CharArray* APS5_VABI _ZN6icu_6815MaybeStackArrayIcLi40EEaSEOS1__nid_postfix(Icu::CharArray* self, Icu::CharArray* source);
char* APS5_VABI _ZN6icu_6815MaybeStackArrayIcLi40EEixEl_nid_postfix(Icu::CharArray* self, std::int64_t index);
const char* APS5_VABI _ZNK6icu_6815MaybeStackArrayIcLi40EEixEl_nid_postfix(const Icu::CharArray* self, std::int64_t index);
std::int32_t APS5_VABI _ZNK6icu_6815MaybeStackArrayIcLi40EE11getCapacityEv_nid_postfix(const Icu::CharArray* self);
char* APS5_VABI _ZNK6icu_6815MaybeStackArrayIcLi40EE13getArrayLimitEv_nid_postfix(const Icu::CharArray* self);
char* APS5_VABI _ZNK6icu_6815MaybeStackArrayIcLi40EE8getAliasEv_nid_postfix(const Icu::CharArray* self);
char* APS5_VABI _ZN6icu_6818CharStringByteSink15GetAppendBufferEiiPciPi_nid_postfix(Icu::CharStringByteSink* self, std::int32_t minimum, std::int32_t hint, char* scratch, std::int32_t scratchCapacity, std::int32_t* resultCapacity);
void APS5_VABI _ZN6icu_6818CharStringByteSink6AppendEPKci_nid_postfix(Icu::CharStringByteSink* self, const char* bytes, std::int32_t length);
void APS5_VABI _ZN6icu_6818CharStringByteSinkD0Ev_nid_postfix(Icu::CharStringByteSink* self);
char* APS5_VABI _ZN6icu_6820CheckedArrayByteSink15GetAppendBufferEiiPciPi_nid_postfix(Icu::CheckedArrayByteSink* self, std::int32_t minimum, std::int32_t, char* scratch, std::int32_t scratchCapacity, std::int32_t* resultCapacity);
Icu::CheckedArrayByteSink* APS5_VABI _ZN6icu_6820CheckedArrayByteSink5ResetEv_nid_postfix(Icu::CheckedArrayByteSink* self);
void APS5_VABI _ZN6icu_6820CheckedArrayByteSink6AppendEPKci_nid_postfix(Icu::CheckedArrayByteSink* self, const char* bytes, std::int32_t length);
void APS5_VABI _ZN6icu_6820CheckedArrayByteSinkD0Ev_nid_postfix(Icu::CheckedArrayByteSink* self);
char* APS5_VABI _ZN6icu_688ByteSink15GetAppendBufferEiiPciPi_nid_postfix(Icu::ByteSink*, std::int32_t minimum, std::int32_t, char* scratch, std::int32_t scratchCapacity, std::int32_t* resultCapacity);
void APS5_VABI _ZN6icu_688ByteSink5FlushEv_nid_postfix(Icu::ByteSink*);
void APS5_VABI _ZN6icu_688ByteSinkC2Ev_nid_postfix(Icu::ByteSink* self);
void APS5_VABI _ZN6icu_688ByteSinkD0Ev_nid_postfix(Icu::ByteSink* self);
std::int32_t APS5_VABI _ZNK6icu_6810CharString11lastIndexOfEc_nid_postfix(const Icu::CharString* self, char byte);
char APS5_VABI _ZNK6icu_6810CharString13getDirSepCharEv_nid_postfix(const Icu::CharString*);
const char* APS5_VABI _ZNK6icu_6810CharString4dataEv_nid_postfix(const Icu::CharString* self);
std::int32_t APS5_VABI _ZNK6icu_6810CharString6lengthEv_nid_postfix(const Icu::CharString* self);
std::int32_t APS5_VABI _ZNK6icu_6810CharString7extractEPciR10UErrorCode_nid_postfix(const Icu::CharString* self, char* target, std::int32_t capacity, std::int32_t* status);
bool APS5_VABI _ZNK6icu_6810CharString8containsENS_11StringPieceE_nid_postfix(const Icu::CharString* self, Icu::StringPiece text);
char* APS5_VABI _ZNK6icu_6810CharString9cloneDataER10UErrorCode_nid_postfix(const Icu::CharString* self, std::int32_t* status);
std::int32_t APS5_VABI _ZNK6icu_6820CheckedArrayByteSink21NumberOfBytesAppendedEv_nid_postfix(const Icu::CheckedArrayByteSink* self);

}
