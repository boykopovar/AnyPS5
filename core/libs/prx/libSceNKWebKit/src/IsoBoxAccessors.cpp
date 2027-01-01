#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/IsoBoxExports.hpp"

#include <cerrno>
#include <cstddef>
#include <stdexcept>
#include <string>

namespace {

using namespace NKWebKit::IsoAbi;

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

template<typename T>
T ReadGuest(const T* source, const char* caller) {
    T value{};
    const ErrnoGuard saved;
    if (!GuestCopyIn_nid_no_patch(&value, source, sizeof(value)))
        GuestFault_nid_no_patch(caller);
    return value;
}

template<typename T>
void WriteGuest(T* destination, const T& value, const char* caller) {
    const ErrnoGuard saved;
    if (!GuestCopyOut_nid_no_patch(destination, &value, sizeof(value)))
        GuestFault_nid_no_patch(caller);
}

void RequireReadable(const void* source, std::size_t size, const char* caller) {
    if (!size) return;
    const ErrnoGuard saved;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, size);
    if (!GuestReadable_nid_no_patch(source, size))
        GuestFault_nid_no_patch(caller);
}

void RequireWritable(void* destination, std::size_t size, const char* caller) {
    const ErrnoGuard saved;
    const GuestArena::HostWrite guard(destination, size);
    if (!guard.Open() || !GuestWritable_nid_no_patch(destination, size))
        GuestFault_nid_no_patch(caller);
}

template <typename T>
const T& Checked(const T* self, const char* name, const char* caller) {
    if (!self) throw std::invalid_argument(std::string(name) + ": null this");
    RequireReadable(self, sizeof(*self), caller);
    return *self;
}

LegacyOptionalInt8* StoreOptional(LegacyOptionalInt8* result, const OptionalInt8& source, const char* name, const char* caller) {
    if (!result) throw std::invalid_argument(std::string(name) + ": null result");
    RequireWritable(result, sizeof(*result), caller);
    const OptionalInt8 loaded = ReadGuest(&source, caller);
    const LegacyOptionalInt8 value{loaded.engaged, loaded.engaged ? loaded.value : std::int8_t{0}};
    WriteGuest(result, value, caller);
    return result;
}

}  // namespace

extern "C" {

std::uint64_t APS5_VABI _ZNK7WebCore6ISOBox4sizeEv(const Box* self) {
    const char* const caller = __func__;
    return ReadGuest(&Checked(self, "ISOBox::size", caller).size, caller);
}

const std::uint32_t* APS5_VABI _ZNK7WebCore6ISOBox7boxTypeEv(const Box* self) {
    return &Checked(self, "ISOBox::boxType", __func__).boxType;
}

const ByteVector& APS5_VABI _ZNK7WebCore6ISOBox12extendedTypeEv(const Box* self) {
    return Checked(self, "ISOBox::extendedType", __func__).extendedType;
}

std::uint8_t APS5_VABI _ZNK7WebCore10ISOFullBox7versionEv(const FullBox* self) {
    const char* const caller = __func__;
    return ReadGuest(&Checked(self, "ISOFullBox::version", caller).version, caller);
}

std::uint32_t APS5_VABI _ZNK7WebCore10ISOFullBox5flagsEv(const FullBox* self) {
    const char* const caller = __func__;
    return ReadGuest(&Checked(self, "ISOFullBox::flags", caller).flags, caller);
}

LegacyOptionalInt8* APS5_VABI _ZNK7WebCore21ISOTrackEncryptionBox21defaultCryptByteBlockEv(LegacyOptionalInt8* result, const TrackEncryptionBox* self) {
    const char* const caller = __func__;
    return StoreOptional(result, Checked(self, "ISOTrackEncryptionBox::defaultCryptByteBlock", caller).defaultCryptByteBlock, "ISOTrackEncryptionBox::defaultCryptByteBlock", caller);
}

LegacyOptionalInt8* APS5_VABI _ZNK7WebCore21ISOTrackEncryptionBox20defaultSkipByteBlockEv(LegacyOptionalInt8* result, const TrackEncryptionBox* self) {
    const char* const caller = __func__;
    return StoreOptional(result, Checked(self, "ISOTrackEncryptionBox::defaultSkipByteBlock", caller).defaultSkipByteBlock, "ISOTrackEncryptionBox::defaultSkipByteBlock", caller);
}

std::int8_t APS5_VABI _ZNK7WebCore21ISOTrackEncryptionBox18defaultIsProtectedEv(const TrackEncryptionBox* self) {
    const char* const caller = __func__;
    return ReadGuest(&Checked(self, "ISOTrackEncryptionBox::defaultIsProtected", caller).defaultIsProtected, caller);
}

std::int8_t APS5_VABI _ZNK7WebCore21ISOTrackEncryptionBox22defaultPerSampleIVSizeEv(const TrackEncryptionBox* self) {
    const char* const caller = __func__;
    return ReadGuest(&Checked(self, "ISOTrackEncryptionBox::defaultPerSampleIVSize", caller).defaultPerSampleIVSize, caller);
}

ByteVector APS5_VABI _ZNK7WebCore21ISOTrackEncryptionBox10defaultKIDEv(const TrackEncryptionBox* self) {
    return Checked(self, "ISOTrackEncryptionBox::defaultKID", __func__).defaultKID;
}

ByteVector APS5_VABI _ZNK7WebCore21ISOTrackEncryptionBox17defaultConstantIVEv(const TrackEncryptionBox* self) {
    return Checked(self, "ISOTrackEncryptionBox::defaultConstantIV", __func__).defaultConstantIV;
}

ByteVector APS5_VABI _ZNK7WebCore36ISOProtectionSystemSpecificHeaderBox8systemIDEv(const ProtectionSystemSpecificHeaderBox* self) {
    return Checked(self, "ISOProtectionSystemSpecificHeaderBox::systemID", __func__).systemID;
}

NKWebKit::WtfAbi::Vector<ByteVector> APS5_VABI _ZNK7WebCore36ISOProtectionSystemSpecificHeaderBox6keyIDsEv(const ProtectionSystemSpecificHeaderBox* self) {
    return Checked(self, "ISOProtectionSystemSpecificHeaderBox::keyIDs", __func__).keyIDs;
}

ByteVector APS5_VABI _ZNK7WebCore36ISOProtectionSystemSpecificHeaderBox4dataEv(const ProtectionSystemSpecificHeaderBox* self) {
    return Checked(self, "ISOProtectionSystemSpecificHeaderBox::data", __func__).data;
}

const NKWebKit::MediaAbi::MediaTime& APS5_VABI _ZNK7WebCore12ISOWebVTTCue16presentationTimeEv(const WebVTTCue* self) {
    return Checked(self, "ISOWebVTTCue::presentationTime", __func__).presentationTime;
}

const NKWebKit::MediaAbi::MediaTime& APS5_VABI _ZNK7WebCore12ISOWebVTTCue8durationEv(const WebVTTCue* self) {
    return Checked(self, "ISOWebVTTCue::duration", __func__).duration;
}

const NKWebKit::WtfAbi::String& APS5_VABI _ZNK7WebCore12ISOWebVTTCue8sourceIDEv(const WebVTTCue* self) {
    return Checked(self, "ISOWebVTTCue::sourceID", __func__).sourceID;
}

const NKWebKit::WtfAbi::String& APS5_VABI _ZNK7WebCore12ISOWebVTTCue2idEv(const WebVTTCue* self) {
    return Checked(self, "ISOWebVTTCue::id", __func__).identifier;
}

const NKWebKit::WtfAbi::String& APS5_VABI _ZNK7WebCore12ISOWebVTTCue17originalStartTimeEv(const WebVTTCue* self) {
    return Checked(self, "ISOWebVTTCue::originalStartTime", __func__).originalStartTime;
}

const NKWebKit::WtfAbi::String& APS5_VABI _ZNK7WebCore12ISOWebVTTCue8settingsEv(const WebVTTCue* self) {
    return Checked(self, "ISOWebVTTCue::settings", __func__).settings;
}

const NKWebKit::WtfAbi::String& APS5_VABI _ZNK7WebCore12ISOWebVTTCue7cueTextEv(const WebVTTCue* self) {
    return Checked(self, "ISOWebVTTCue::cueText", __func__).cueText;
}

}
