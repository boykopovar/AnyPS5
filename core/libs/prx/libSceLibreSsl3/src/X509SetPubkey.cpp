#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libc/libc.hpp"
#include "prx/libc/include/General.hpp"
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace {
struct CertInfo {
    void* version;
    void* serial;
    void* signature;
    void* issuer;
    LibreSsl3X509Validity* validity;
    void* subject;
    LibreSsl3X509Pubkey* key;
};
static_assert(offsetof(CertInfo, key) == 48);

constexpr int ObjectDynamic = 0x01;
constexpr int ObjectDynamicData = 0x08;
constexpr int BitStringType = 3;
constexpr int NullType = 5;
constexpr int ObjectType = 6;

bool ReadTlv(const unsigned char*& cursor, const unsigned char* end, unsigned char& tag,
    const unsigned char*& content, std::size_t& length) {
    if (cursor >= end) return false;
    tag = *cursor++;
    if (cursor >= end) return false;
    if (*cursor < 0x80) {
        length = *cursor++;
    } else {
        const std::size_t count = static_cast<std::size_t>(*cursor++ & 0x7f);
        if (count == 0 || count > sizeof(std::size_t) || static_cast<std::size_t>(end - cursor) < count) return false;
        length = 0;
        for (std::size_t index = 0; index < count; ++index) length = (length << 8) | *cursor++;
    }
    if (static_cast<std::size_t>(end - cursor) < length) return false;
    content = cursor;
    cursor += length;
    return true;
}

LibreSslAsn1Object* NewObject(const unsigned char* bytes, std::size_t length) {
    auto* object = static_cast<LibreSslAsn1Object*>(calloc_nid_postfix(1, sizeof(LibreSslAsn1Object)));
    if (!object) return nullptr;
    if (!bytes || length == 0) return object;
    auto* copy = static_cast<unsigned char*>(malloc_nid_postfix(length));
    if (!copy) {
        free_nid_postfix(object);
        return nullptr;
    }
    std::memcpy(copy, bytes, length);
    object->data = copy;
    object->length = static_cast<int>(length);
    object->flags = ObjectDynamic | ObjectDynamicData;
    return object;
}

bool PopulatePubkey(LibreSsl3EvpPkey* key, LibreSsl3X509Pubkey* stored) {
    unsigned char* encoded = nullptr;
    const int encodedLength = i2d_PUBKEY_nid_postfix(key, &encoded);
    if (encodedLength <= 0 || !encoded) {
        if (encoded) free_nid_postfix(encoded);
        return false;
    }
    struct EncodedGuard {
        unsigned char* pointer;
        ~EncodedGuard() { if (pointer) free_nid_postfix(pointer); }
    } guard{encoded};
    const unsigned char* cursor = encoded;
    const unsigned char* const end = encoded + encodedLength;
    unsigned char tag = 0;
    const unsigned char* spki = nullptr;
    std::size_t spkiLength = 0;
    if (!ReadTlv(cursor, end, tag, spki, spkiLength) || tag != 0x30 || cursor != end) return false;
    const unsigned char* inner = spki;
    const unsigned char* const innerEnd = spki + spkiLength;
    const unsigned char* algorithm = nullptr;
    std::size_t algorithmLength = 0;
    if (!ReadTlv(inner, innerEnd, tag, algorithm, algorithmLength) || tag != 0x30) return false;
    const unsigned char* bits = nullptr;
    std::size_t bitsLength = 0;
    if (!ReadTlv(inner, innerEnd, tag, bits, bitsLength) || tag != 0x03 || inner != innerEnd) return false;
    const unsigned char* algCursor = algorithm;
    const unsigned char* const algEnd = algorithm + algorithmLength;
    const unsigned char* oid = nullptr;
    std::size_t oidLength = 0;
    if (!ReadTlv(algCursor, algEnd, tag, oid, oidLength) || tag != 0x06) return false;
    const unsigned char* parameter = nullptr;
    std::size_t parameterLength = 0;
    unsigned char parameterTag = 0;
    if (algCursor != algEnd) {
        if (!ReadTlv(algCursor, algEnd, parameterTag, parameter, parameterLength) || algCursor != algEnd) return false;
    }
    if (bitsLength == 0) return false;
    const unsigned int unused = bits[0];
    if (unused > 7) return false;
    auto* algor = static_cast<LibreSsl3X509Algor*>(calloc_nid_postfix(1, sizeof(LibreSsl3X509Algor)));
    if (!algor) return false;
    stored->algor = algor;
    algor->algorithm = NewObject(oid, oidLength);
    if (!algor->algorithm) return false;
    if (parameter) {
        auto* type = static_cast<LibreSsl3Asn1Type*>(calloc_nid_postfix(1, sizeof(LibreSsl3Asn1Type)));
        if (!type) return false;
        algor->parameter = type;
        if (parameterTag == 0x05) {
            type->type = NullType;
        } else if (parameterTag == 0x06) {
            type->type = ObjectType;
            type->value = NewObject(parameter, parameterLength);
            if (!type->value) return false;
        } else {
            return false;
        }
    }
    auto* publicKey = static_cast<LibreSsl3Asn1String*>(calloc_nid_postfix(1, sizeof(LibreSsl3Asn1String)));
    if (!publicKey) return false;
    stored->publicKey = publicKey;
    publicKey->type = BitStringType;
    publicKey->flags = static_cast<std::int64_t>(0x08 | unused);
    publicKey->length = static_cast<std::int32_t>(bitsLength - 1);
    if (bitsLength > 1) {
        auto* copy = static_cast<unsigned char*>(malloc_nid_postfix(bitsLength - 1));
        if (!copy) return false;
        std::memcpy(copy, bits + 1, bitsLength - 1);
        publicKey->data = copy;
    }
    return true;
}

}

extern "C" int APS5_VABI X509_set_pubkey_nid_postfix(LibreSsl3X509* certificate, LibreSsl3EvpPkey* key) {
    if (!certificate) return 0;
    decltype(certificate->certInfo) certInfo = nullptr;
    if (!GuestCopyIn_nid_no_patch(&certInfo, &certificate->certInfo, sizeof(certInfo))) GuestFault_nid_no_patch(__func__);
    if (!certInfo) return 0;
    const decltype(certInfo->encModified) modified = 1;
    if (!GuestCopyOut_nid_no_patch(&certInfo->encModified, &modified, sizeof(modified))) GuestFault_nid_no_patch(__func__);
    if (!key) return 0;
    auto* stored = static_cast<LibreSsl3X509Pubkey*>(calloc_nid_postfix(1, sizeof(LibreSsl3X509Pubkey)));
    if (!stored) return 0;
    if (!PopulatePubkey(key, stored)) {
        X509_PUBKEY_free_nid_no_patch(stored);
        return 0;
    }
    EVP_PKEY_up_ref_nid_postfix(key);
    stored->pkey = key;
    auto* info = reinterpret_cast<CertInfo*>(certInfo);
    LibreSsl3X509Pubkey* previous = nullptr;
    if (!GuestCopyIn_nid_no_patch(&previous, &info->key, sizeof(previous)) ||
        !GuestCopyOut_nid_no_patch(&info->key, &stored, sizeof(stored))) {
        GuestFault_nid_no_patch(__func__);
    }
    X509_PUBKEY_free_nid_no_patch(previous);
    return 1;
}
