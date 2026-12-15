#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl3/include/PkeyMethod.hpp"
#include "prx/libSceLibreSsl3/include/PkeyState.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <cerrno>
#include <cstddef>
#include <stdexcept>
#include <string>

namespace {

constexpr int RsaType = 6;
constexpr int RsaPssType = 912;
constexpr int EcType = 408;
constexpr int CmacType = 894;
constexpr int EvpLibrary = 6;
constexpr int AnyFunction = 0xfff;
constexpr int ExpectingRsaKey = 127;
constexpr int UnsupportedAlgorithm = 156;

void PutError(int reason) {
    LibreSslPutError_nid_no_patch(EvpLibrary, AnyFunction, reason);
}

int Asn1BaseType(int type) {
    switch (type) {
    case 6:
    case 19:
        return RsaType;
    case 66:
    case 67:
    case 70:
    case 113:
    case 116:
        return 116;
    case 28:
    case 408:
    case 855:
    case 894:
    case 912:
    case 950:
    case 952:
        return type;
    default:
        return 0;
    }
}

const void* AssignedMethod(int baseType, const void* data) {
    if (baseType == RsaType || baseType == RsaPssType) {
        const void* rsaMethod = nullptr;
        const int savedErrno = errno;
        const bool readable = GuestCopyIn_nid_no_patch(&rsaMethod,
            static_cast<const unsigned char*>(data) + offsetof(LibreSsl3Rsa, method), sizeof(rsaMethod));
        errno = savedErrno;
        if (!readable || rsaMethod) return nullptr;
    }
    return FindNativePkeyAsn1Method_nid_no_patch(baseType);
}

LibreSsl3EvpPkey ReadKey_nid_no_patch(const LibreSsl3EvpPkey* key, const char* function) {
    if (!key)
        throw std::invalid_argument(std::string(function) + ": null EVP_PKEY");
    LibreSsl3EvpPkey guestKey{};
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(&guestKey, key, sizeof(guestKey));
    errno = savedErrno;
    if (!ok)
        throw std::invalid_argument(std::string(function) + ": unreadable EVP_PKEY");
    return guestKey;
}

void EnsureWritableKey_nid_no_patch(LibreSsl3EvpPkey* key, const char* function) {
    const int savedErrno = errno;
    bool writable = false;
    {
        const GuestArena::HostWrite guard(key, sizeof(*key));
        writable = guard.Open() && GuestWritable_nid_no_patch(key, sizeof(*key));
    }
    errno = savedErrno;
    if (!writable)
        throw std::invalid_argument(std::string(function) + ": unwritable EVP_PKEY");
}

void WriteKey_nid_no_patch(LibreSsl3EvpPkey* key, const LibreSsl3EvpPkey& value, const char* function) {
    const int savedErrno = errno;
    const bool ok = GuestCopyOut_nid_no_patch(key, &value, sizeof(value));
    errno = savedErrno;
    if (!ok)
        throw std::invalid_argument(std::string(function) + ": unwritable EVP_PKEY");
}

bool PrepareAssign_nid_no_patch(LibreSsl3EvpPkey* key, void* data, int baseType, LibreSsl3EvpPkey& value, const char* function) {
    value = ReadKey_nid_no_patch(key, function);
    if (PkeyPayloadHasRelease_nid_no_patch(value, function)) {
        EnsureWritableKey_nid_no_patch(key, function);
        ReleasePkeyPayload_nid_no_patch(key, value, function);
        value = ReadKey_nid_no_patch(key, function);
        value.key = nullptr;
        WriteKey_nid_no_patch(key, value, function);
    }
    if (!baseType) {
        PutError(UnsupportedAlgorithm);
        return false;
    }
    EnsureWritableKey_nid_no_patch(key, function);
    value.method = nullptr;
    value.type = baseType;
    if (data)
        return true;
    WriteKey_nid_no_patch(key, value, function);
    return false;
}

}

extern "C" {

LibreSsl3Rsa* APS5_VABI EVP_PKEY_get1_RSA_nid_disambig1_nid_postfix(LibreSsl3EvpPkey* key) {
    const LibreSsl3EvpPkey value = ReadKey_nid_no_patch(key, __func__);
    if (value.type != RsaType && value.type != RsaPssType) {
        PutError(ExpectingRsaKey);
        return nullptr;
    }
    auto* rsa = static_cast<LibreSsl3Rsa*>(value.key);
    if (!rsa) return nullptr;
    RSA_up_ref_nid_postfix(rsa);
    return rsa;
}

int APS5_VABI EVP_PKEY_set1_EC_KEY_nid_postfix(LibreSsl3EvpPkey* key, LibreSsl3EcKey* ec) {
    if (ec) EC_KEY_up_ref_nid_postfix(ec);
    LibreSsl3EvpPkey value{};
    try {
        if (!PrepareAssign_nid_no_patch(key, ec, EcType, value, __func__)) {
            if (ec) EC_KEY_free_nid_postfix(static_cast<EcKey*>(static_cast<void*>(ec)));
            return 0;
        }
    } catch (...) {
        if (ec) EC_KEY_free_nid_postfix(static_cast<EcKey*>(static_cast<void*>(ec)));
        throw;
    }
    value.type = EcType;
    value.key = ec;
    WriteKey_nid_no_patch(key, value, __func__);
    return 1;
}

int APS5_VABI EVP_PKEY_assign_nid_postfix(LibreSsl3EvpPkey* key, int type, void* data) {
    const int baseType = Asn1BaseType(type);
    LibreSsl3EvpPkey value{};
    if (!PrepareAssign_nid_no_patch(key, data, baseType, value, __func__))
        return 0;
    if (baseType != RsaType && baseType != RsaPssType && baseType != EcType && baseType != CmacType && baseType != 855)
        NotImplemented_nid_no_patch("EVP_PKEY_assign of a key type other than RSA, RSA-PSS, EC, CMAC and HMAC");
    value.type = baseType;
    value.method = AssignedMethod(baseType, data);
    value.key = data;
    WriteKey_nid_no_patch(key, value, __func__);
    return 1;
}

}
