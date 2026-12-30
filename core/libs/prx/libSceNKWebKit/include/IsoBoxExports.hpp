#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/DataViewAbi.hpp"
#include "prx/libSceNKWebKit/src/IsoBoxAbi.hpp"

#include <cstddef>
#include <cstdint>

extern "C" {

std::uint64_t APS5_VABI _ZNK7WebCore6ISOBox4sizeEv(const NKWebKit::IsoAbi::Box* self);
const std::uint32_t* APS5_VABI _ZNK7WebCore6ISOBox7boxTypeEv(const NKWebKit::IsoAbi::Box* self);
const NKWebKit::IsoAbi::ByteVector& APS5_VABI _ZNK7WebCore6ISOBox12extendedTypeEv(const NKWebKit::IsoAbi::Box* self);
std::uint8_t APS5_VABI _ZNK7WebCore10ISOFullBox7versionEv(const NKWebKit::IsoAbi::FullBox* self);
std::uint32_t APS5_VABI _ZNK7WebCore10ISOFullBox5flagsEv(const NKWebKit::IsoAbi::FullBox* self);
NKWebKit::IsoAbi::LegacyOptionalInt8* APS5_VABI _ZNK7WebCore21ISOTrackEncryptionBox21defaultCryptByteBlockEv(NKWebKit::IsoAbi::LegacyOptionalInt8* result, const NKWebKit::IsoAbi::TrackEncryptionBox* self);
NKWebKit::IsoAbi::LegacyOptionalInt8* APS5_VABI _ZNK7WebCore21ISOTrackEncryptionBox20defaultSkipByteBlockEv(NKWebKit::IsoAbi::LegacyOptionalInt8* result, const NKWebKit::IsoAbi::TrackEncryptionBox* self);
std::int8_t APS5_VABI _ZNK7WebCore21ISOTrackEncryptionBox18defaultIsProtectedEv(const NKWebKit::IsoAbi::TrackEncryptionBox* self);
std::int8_t APS5_VABI _ZNK7WebCore21ISOTrackEncryptionBox22defaultPerSampleIVSizeEv(const NKWebKit::IsoAbi::TrackEncryptionBox* self);
NKWebKit::IsoAbi::ByteVector APS5_VABI _ZNK7WebCore21ISOTrackEncryptionBox10defaultKIDEv(const NKWebKit::IsoAbi::TrackEncryptionBox* self);
NKWebKit::IsoAbi::ByteVector APS5_VABI _ZNK7WebCore21ISOTrackEncryptionBox17defaultConstantIVEv(const NKWebKit::IsoAbi::TrackEncryptionBox* self);
NKWebKit::IsoAbi::ByteVector APS5_VABI _ZNK7WebCore36ISOProtectionSystemSpecificHeaderBox8systemIDEv(const NKWebKit::IsoAbi::ProtectionSystemSpecificHeaderBox* self);
NKWebKit::WtfAbi::Vector<NKWebKit::IsoAbi::ByteVector> APS5_VABI _ZNK7WebCore36ISOProtectionSystemSpecificHeaderBox6keyIDsEv(const NKWebKit::IsoAbi::ProtectionSystemSpecificHeaderBox* self);
NKWebKit::IsoAbi::ByteVector APS5_VABI _ZNK7WebCore36ISOProtectionSystemSpecificHeaderBox4dataEv(const NKWebKit::IsoAbi::ProtectionSystemSpecificHeaderBox* self);
const NKWebKit::MediaAbi::MediaTime& APS5_VABI _ZNK7WebCore12ISOWebVTTCue16presentationTimeEv(const NKWebKit::IsoAbi::WebVTTCue* self);
const NKWebKit::MediaAbi::MediaTime& APS5_VABI _ZNK7WebCore12ISOWebVTTCue8durationEv(const NKWebKit::IsoAbi::WebVTTCue* self);
const NKWebKit::WtfAbi::String& APS5_VABI _ZNK7WebCore12ISOWebVTTCue8sourceIDEv(const NKWebKit::IsoAbi::WebVTTCue* self);
const NKWebKit::WtfAbi::String& APS5_VABI _ZNK7WebCore12ISOWebVTTCue2idEv(const NKWebKit::IsoAbi::WebVTTCue* self);
const NKWebKit::WtfAbi::String& APS5_VABI _ZNK7WebCore12ISOWebVTTCue17originalStartTimeEv(const NKWebKit::IsoAbi::WebVTTCue* self);
const NKWebKit::WtfAbi::String& APS5_VABI _ZNK7WebCore12ISOWebVTTCue8settingsEv(const NKWebKit::IsoAbi::WebVTTCue* self);
const NKWebKit::WtfAbi::String& APS5_VABI _ZNK7WebCore12ISOWebVTTCue7cueTextEv(const NKWebKit::IsoAbi::WebVTTCue* self);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore12ISOWebVTTCue12toJSONStringEv(const NKWebKit::IsoAbi::WebVTTCue* self);
void APS5_VABI _ZN7WebCore6ISOBoxC1Ev(NKWebKit::IsoAbi::Box* self);
void APS5_VABI _ZN7WebCore6ISOBoxC2Ev(NKWebKit::IsoAbi::Box* self);
void APS5_VABI _ZN7WebCore6ISOBoxC1ERKS0_(NKWebKit::IsoAbi::Box* self, const NKWebKit::IsoAbi::Box& other);
void APS5_VABI _ZN7WebCore6ISOBoxC2ERKS0_(NKWebKit::IsoAbi::Box* self, const NKWebKit::IsoAbi::Box& other);
void APS5_VABI _ZN7WebCore6ISOBoxD0Ev(NKWebKit::IsoAbi::Box* self);
void APS5_VABI _ZN7WebCore6ISOBoxD1Ev(NKWebKit::IsoAbi::Box* self);
void APS5_VABI _ZN7WebCore6ISOBoxD2Ev(NKWebKit::IsoAbi::Box* self);
bool APS5_VABI _ZN7WebCore6ISOBox4readERN3JSC8DataViewE(NKWebKit::IsoAbi::Box* self, NKWebKit::JscAbi::DataView& view);
bool APS5_VABI _ZN7WebCore6ISOBox4readERN3JSC8DataViewERj(NKWebKit::IsoAbi::Box* self, NKWebKit::JscAbi::DataView& view, std::uint32_t& offset);
bool APS5_VABI _ZN7WebCore6ISOBox5parseERN3JSC8DataViewERj(NKWebKit::IsoAbi::Box* self, NKWebKit::JscAbi::DataView& view, std::uint32_t& offset);
void* APS5_VABI _ZN7WebCore6ISOBox7peekBoxERN3JSC8DataViewEj(void* result, const NKWebKit::JscAbi::DataView& view, std::uint32_t offset);
void APS5_VABI _ZN7WebCore10ISOFullBoxC1Ev(NKWebKit::IsoAbi::FullBox* self);
void APS5_VABI _ZN7WebCore10ISOFullBoxC2Ev(NKWebKit::IsoAbi::FullBox* self);
void APS5_VABI _ZN7WebCore10ISOFullBoxC1ERKS0_(NKWebKit::IsoAbi::FullBox* self, const NKWebKit::IsoAbi::FullBox& other);
void APS5_VABI _ZN7WebCore10ISOFullBoxC2ERKS0_(NKWebKit::IsoAbi::FullBox* self, const NKWebKit::IsoAbi::FullBox& other);
NKWebKit::IsoAbi::FullBox& APS5_VABI _ZN7WebCore10ISOFullBoxaSERKS0_(NKWebKit::IsoAbi::FullBox* self, const NKWebKit::IsoAbi::FullBox& other);
void APS5_VABI _ZN7WebCore10ISOFullBoxD0Ev(NKWebKit::IsoAbi::FullBox* self);
void APS5_VABI _ZN7WebCore10ISOFullBoxD1Ev(NKWebKit::IsoAbi::FullBox* self);
void APS5_VABI _ZN7WebCore10ISOFullBoxD2Ev(NKWebKit::IsoAbi::FullBox* self);
bool APS5_VABI _ZN7WebCore10ISOFullBox5parseERN3JSC8DataViewERj(NKWebKit::IsoAbi::FullBox* self, NKWebKit::JscAbi::DataView& view, std::uint32_t& offset);
void APS5_VABI _ZN7WebCore20ISOOriginalFormatBoxC1Ev(NKWebKit::IsoAbi::OriginalFormatBox* self);
void APS5_VABI _ZN7WebCore20ISOOriginalFormatBoxC2Ev(NKWebKit::IsoAbi::OriginalFormatBox* self);
void APS5_VABI _ZN7WebCore20ISOOriginalFormatBoxC1ERKS0_(NKWebKit::IsoAbi::OriginalFormatBox* self, const NKWebKit::IsoAbi::OriginalFormatBox& other);
void APS5_VABI _ZN7WebCore20ISOOriginalFormatBoxC2ERKS0_(NKWebKit::IsoAbi::OriginalFormatBox* self, const NKWebKit::IsoAbi::OriginalFormatBox& other);
NKWebKit::IsoAbi::OriginalFormatBox& APS5_VABI _ZN7WebCore20ISOOriginalFormatBoxaSERKS0_(NKWebKit::IsoAbi::OriginalFormatBox* self, const NKWebKit::IsoAbi::OriginalFormatBox& other);
void APS5_VABI _ZN7WebCore20ISOOriginalFormatBoxD0Ev(NKWebKit::IsoAbi::OriginalFormatBox* self);
void APS5_VABI _ZN7WebCore20ISOOriginalFormatBoxD1Ev(NKWebKit::IsoAbi::OriginalFormatBox* self);
void APS5_VABI _ZN7WebCore20ISOOriginalFormatBoxD2Ev(NKWebKit::IsoAbi::OriginalFormatBox* self);
bool APS5_VABI _ZN7WebCore20ISOOriginalFormatBox5parseERN3JSC8DataViewERj(NKWebKit::IsoAbi::OriginalFormatBox* self, NKWebKit::JscAbi::DataView& view, std::uint32_t& offset);
void APS5_VABI _ZN7WebCore12ISOWebVTTCueC1ERKN3WTF9MediaTimeES4_(NKWebKit::IsoAbi::WebVTTCue* self, const NKWebKit::MediaAbi::MediaTime& presentationTime, const NKWebKit::MediaAbi::MediaTime& duration);
void APS5_VABI _ZN7WebCore12ISOWebVTTCueC2ERKN3WTF9MediaTimeES4_(NKWebKit::IsoAbi::WebVTTCue* self, const NKWebKit::MediaAbi::MediaTime& presentationTime, const NKWebKit::MediaAbi::MediaTime& duration);
void APS5_VABI _ZN7WebCore12ISOWebVTTCueC1EON3WTF9MediaTimeES3_ONS1_6StringES5_S5_S5_S5_(NKWebKit::IsoAbi::WebVTTCue* self, NKWebKit::MediaAbi::MediaTime&& presentationTime, NKWebKit::MediaAbi::MediaTime&& duration, NKWebKit::WtfAbi::String&& first, NKWebKit::WtfAbi::String&& second, NKWebKit::WtfAbi::String&& third, NKWebKit::WtfAbi::String&& fourth, NKWebKit::WtfAbi::String&& fifth);
void APS5_VABI _ZN7WebCore12ISOWebVTTCueC2EON3WTF9MediaTimeES3_ONS1_6StringES5_S5_S5_S5_(NKWebKit::IsoAbi::WebVTTCue* self, NKWebKit::MediaAbi::MediaTime&& presentationTime, NKWebKit::MediaAbi::MediaTime&& duration, NKWebKit::WtfAbi::String&& first, NKWebKit::WtfAbi::String&& second, NKWebKit::WtfAbi::String&& third, NKWebKit::WtfAbi::String&& fourth, NKWebKit::WtfAbi::String&& fifth);
void APS5_VABI _ZN7WebCore12ISOWebVTTCueC1ERKS0_(NKWebKit::IsoAbi::WebVTTCue* self, const NKWebKit::IsoAbi::WebVTTCue& other);
void APS5_VABI _ZN7WebCore12ISOWebVTTCueC2ERKS0_(NKWebKit::IsoAbi::WebVTTCue* self, const NKWebKit::IsoAbi::WebVTTCue& other);
NKWebKit::IsoAbi::WebVTTCue& APS5_VABI _ZN7WebCore12ISOWebVTTCueaSERKS0_(NKWebKit::IsoAbi::WebVTTCue* self, const NKWebKit::IsoAbi::WebVTTCue& other);
bool APS5_VABI _ZN7WebCore12ISOWebVTTCue5parseERN3JSC8DataViewERj(NKWebKit::IsoAbi::WebVTTCue* self, NKWebKit::JscAbi::DataView& view, std::uint32_t& offset);
void APS5_VABI _ZN7WebCore12ISOWebVTTCueD0Ev(NKWebKit::IsoAbi::WebVTTCue* self);
void APS5_VABI _ZN7WebCore12ISOWebVTTCueD2Ev(NKWebKit::IsoAbi::WebVTTCue* self);

}
