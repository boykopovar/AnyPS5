#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include "prx/libSceLibreSsl3/include/Reference.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>

static_assert(sizeof(LibreSsl3X509) <= sizeof(LibreSslX509));
static_assert(sizeof(LibreSslX509) <= sizeof(LibreSsl3Certificate));
static_assert(offsetof(LibreSslX509, certificateInfo) == offsetof(LibreSsl3X509, certInfo));
static_assert(offsetof(LibreSslX509, certificateInfo) == offsetof(LibreSsl3Certificate, certInfo));
static_assert(offsetof(LibreSslX509, signatureAlgorithm) == offsetof(LibreSsl3X509, sigAlg));
static_assert(offsetof(LibreSslX509, signatureAlgorithm) == offsetof(LibreSsl3Certificate, sigAlg));
static_assert(offsetof(LibreSslX509, signature) == offsetof(LibreSsl3X509, signature));
static_assert(offsetof(LibreSslX509, valid) == offsetof(LibreSsl3X509, valid));
static_assert(offsetof(LibreSslX509, references) == offsetof(LibreSsl3X509, references));
static_assert(sizeof(LibreSslX509CertInfo) == sizeof(LibreSsl3X509CertInfo));
static_assert(sizeof(LibreSslX509CertInfo) == sizeof(LibreSsl3CertificateInfo));
static_assert(offsetof(LibreSslX509CertInfo, key) == offsetof(LibreSsl3CertificateInfo, key));
static_assert(sizeof(LibreSslX509PublicKey) == sizeof(LibreSsl3X509Pubkey));
static_assert(offsetof(LibreSslX509PublicKey, algorithm) == offsetof(LibreSsl3X509Pubkey, algor));
static_assert(offsetof(LibreSslX509PublicKey, publicKey) == offsetof(LibreSsl3X509Pubkey, publicKey));
static_assert(offsetof(LibreSslX509PublicKey, key) == offsetof(LibreSsl3X509Pubkey, pkey));

namespace {

constexpr int Asn1Library = 13;
constexpr int AnyFunction = 0xfff;
constexpr int TooLarge = 223;
constexpr int TooSmall = 224;
constexpr int WrongIntegerType = 225;
constexpr std::int32_t IntegerType = 2;
constexpr std::int32_t NegativeIntegerType = 0x102;

std::int64_t Asn1Error(int reason) {
    LibreSslPutError_nid_no_patch(Asn1Library, AnyFunction, reason);
    return -1;
}

std::int64_t IntegerValue(const Asn1String* integer, const char* function) {
    if (!integer) return 0;
    Asn1String local{};
    if (!GuestCopyIn_nid_no_patch(&local, integer, sizeof(local)))
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    if (local.length < 0) return -1;
    if (local.type != IntegerType && local.type != NegativeIntegerType) return Asn1Error(WrongIntegerType);
    if (local.length > 0 && !local.data)
        throw std::invalid_argument("X509_get_version requires integer data");
    std::uint64_t magnitude = 0;
    unsigned char chunk[64];
    for (std::int32_t offset = 0; offset < local.length;) {
        const std::int32_t remaining = local.length - offset;
        const std::size_t step = remaining < static_cast<std::int32_t>(sizeof(chunk)) ? static_cast<std::size_t>(remaining) : sizeof(chunk);
        if (!GuestCopyIn_nid_no_patch(chunk, local.data + offset, step))
            NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
        for (std::size_t index = 0; index < step; ++index) {
            if (magnitude > std::numeric_limits<std::uint64_t>::max() >> 8) return Asn1Error(TooLarge);
            magnitude = (magnitude << 8) | chunk[index];
        }
        offset += static_cast<std::int32_t>(step);
    }
    const auto largest = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
    if (local.type == NegativeIntegerType) {
        if (magnitude > largest + 1) return Asn1Error(TooSmall);
        return static_cast<std::int64_t>(0 - magnitude);
    }
    if (magnitude > largest) return Asn1Error(TooLarge);
    return static_cast<std::int64_t>(magnitude);
}

template <typename T>
bool CopyGuestInPreservingErrno(T& destination, const T* source) {
    return GuestPtr<const T>(source).CopyIn(destination);
}

template <typename T>
bool CopyGuestOutPreservingErrno(T* destination, const T& value) {
    return GuestPtr<T>(destination).CopyOut(value);
}

template <typename T>
T CopyIn(const T* source, const char* function) {
    T value{};
    if (!CopyGuestInPreservingErrno(value, source))
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    return value;
}

template <typename T>
int RetainGuest(T* object, const char* function) {
    std::int32_t* const references = &object->references;
    std::int32_t current{};
    if (!CopyGuestInPreservingErrno(current, references) || !GuestWritable_nid_no_patch(references, sizeof(current)))
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    return Retain_nid_no_patch(*references);
}

void APS5_VABI ReleasePublicKey(void* key) {
    EVP_PKEY_free_nid_disambig1_nid_postfix(static_cast<LibreSsl3EvpPkey*>(key));
}

} // namespace

extern "C" {

void APS5_VABI X509_free_nid_disambig1_nid_postfix(LibreSslX509* certificate) {
    LibreSslX509FreeWithKeyRelease_nid_no_patch(certificate, ReleasePublicKey);
}

void APS5_VABI X509_INFO_free_nid_disambig1_nid_postfix(LibreSslX509Info* info) {
    LibreSslX509InfoFree_nid_no_patch(info, X509_free_nid_disambig1_nid_postfix);
}

void APS5_VABI X509_STORE_free_nid_disambig1_nid_postfix(LibreSslX509Store* store) {
    LibreSslX509StoreFree_nid_no_patch(store, X509_free_nid_disambig1_nid_postfix);
}

int APS5_VABI X509_up_ref_nid_postfix(LibreSsl3X509* certificate) {
    if (!certificate)
        throw std::invalid_argument("X509_up_ref requires a certificate");
    return RetainGuest(certificate, __func__);
}

std::int64_t APS5_VABI X509_get_version_nid_postfix(const LibreSsl3X509* certificate) {
    if (!certificate)
        throw std::invalid_argument("X509_get_version requires certificate info");
    const auto* const info = CopyIn(certificate, __func__).certInfo;
    if (!info)
        throw std::invalid_argument("X509_get_version requires certificate info");
    return IntegerValue(CopyIn(&info->version, __func__), __func__);
}

int APS5_VABI X509_set_version_nid_postfix(LibreSsl3X509* certificate, std::int64_t version) {
    if (!certificate) return 0;
    if (version < 0 || version > 2) return 0;
    auto* const info = CopyIn(certificate, __func__).certInfo;
    if (!info)
        throw std::invalid_argument("X509_set_version requires certificate info");
    auto* integer = CopyIn(&info->version, __func__);
    if (!GuestWritable_nid_no_patch(&info->version, sizeof(info->version)) || !GuestWritable_nid_no_patch(&info->encModified, sizeof(info->encModified)))
        NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    if (!integer) {
        integer = static_cast<Asn1String*>(calloc_nid_postfix(1, sizeof(Asn1String)));
        if (!integer) return 0;
        integer->type = IntegerType;
        if (!CopyGuestOutPreservingErrno(&info->version, integer)) {
            free_nid_postfix(integer);
            NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
        }
    }
    if (!CopyGuestOutPreservingErrno(&info->encModified, std::int32_t{1}))
        NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    return ASN1_INTEGER_set_nid_postfix(integer, version);
}

}
