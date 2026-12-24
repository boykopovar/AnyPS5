#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl3/include/X509EncodingInternal.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

constexpr int TypeOther = -3;
constexpr int TypeBoolean = 1;
constexpr int TypeBitString = 3;
constexpr int TypeOctetString = 4;
constexpr int TypeNull = 5;
constexpr int TypeObject = 6;
constexpr int TypeUtf8String = 12;
constexpr int TypeSequence = 16;
constexpr int TypeSet = 17;
constexpr int TypeNumericString = 18;
constexpr int TypeGeneralString = 27;
constexpr int TypeUniversalString = 28;
constexpr int TypeBmpString = 30;
constexpr unsigned char Constructed = 0x20;
constexpr std::int64_t BitsLeftFlag = 0x08;

struct CertificateFields {
    const LibreSsl3CertificateInfo* certInfo;
    const LibreSsl3X509Algor* sigAlg;
    const LibreSsl3Asn1String* signature;
};

struct Encoding {
    const unsigned char* bytes;
    std::int64_t length;
    std::int32_t modified;
    std::int32_t padding;
};

static_assert(sizeof(Encoding) == sizeof(LibreSsl3CertificateInfo::encoding));
static_assert(offsetof(LibreSsl3CertificateInfo, encoding) == 80);
static_assert(offsetof(LibreSsl3Certificate, sigAlg) == 8);
static_assert(sizeof(LibreSslAsn1Object) == 40);
static_assert(offsetof(LibreSslAsn1Object, data) == 24);

template <typename T>
T CopyIn(const T* source, int line) {
    T value{};
    const bool ok = GuestCopyIn_nid_no_patch(&value, source, sizeof(value));
    if (!ok) NotImplementedAt_nid_no_patch("i2d_X509", __FILE__, line);
    return value;
}

std::size_t CheckedElementSize(std::size_t content) {
    std::size_t lengthBytes = 1;
    if (content >= 0x80) {
        for (std::size_t rest = content; rest != 0; rest >>= 8) ++lengthBytes;
    }
    const auto overhead = lengthBytes + 1;
    const auto limit = static_cast<std::size_t>(std::numeric_limits<int>::max());
    if (content > limit - overhead) throw std::overflow_error("i2d_X509: encoding exceeds INT_MAX bytes");
    return content + overhead;
}

void AppendGuestBytes(std::vector<unsigned char>& output, const unsigned char* source, std::int64_t length, const char* what) {
    if (length < 0) throw std::invalid_argument(std::string("i2d_X509: negative ") + what + " length");
    if (length == 0) return;
    const auto limit = static_cast<std::size_t>(std::numeric_limits<int>::max());
    if (static_cast<std::uint64_t>(length) > limit) throw std::overflow_error("i2d_X509: encoding exceeds INT_MAX bytes");
    const auto size = static_cast<std::size_t>(length);
    const auto offset = output.size();
    if (offset > limit || size > limit - offset) throw std::overflow_error("i2d_X509: encoding exceeds INT_MAX bytes");
    static_cast<void>(CheckedElementSize(offset + size));
    if (!source) throw std::invalid_argument(std::string("i2d_X509: null ") + what + " data");
    output.resize(offset + size);
    const bool ok = GuestCopyIn_nid_no_patch(output.data() + offset, source, size);
    if (!ok) NotImplementedAt_nid_no_patch("i2d_X509", __FILE__, __LINE__);
}

void AppendLength(std::vector<unsigned char>& output, std::size_t length) {
    if (length < 0x80) {
        output.push_back(static_cast<unsigned char>(length));
        return;
    }
    unsigned char bytes[sizeof(length)];
    int count = 0;
    for (std::size_t rest = length; rest != 0; rest >>= 8) bytes[count++] = static_cast<unsigned char>(rest);
    output.push_back(static_cast<unsigned char>(0x80 | count));
    while (count > 0) output.push_back(bytes[--count]);
}

void AppendElement(std::vector<unsigned char>& output, int tag, bool constructed, const std::vector<unsigned char>& content) {
    const auto elementSize = CheckedElementSize(content.size());
    const auto limit = static_cast<std::size_t>(std::numeric_limits<int>::max());
    if (output.size() > limit - elementSize) throw std::overflow_error("i2d_X509: encoding exceeds INT_MAX bytes");
    output.push_back(static_cast<unsigned char>(tag | (constructed ? Constructed : 0)));
    AppendLength(output, content.size());
    output.insert(output.end(), content.begin(), content.end());
}

void AppendObject(std::vector<unsigned char>& output, const void* guestObject) {
    if (!guestObject) return;
    const auto object = CopyIn(static_cast<const LibreSslAsn1Object*>(guestObject), __LINE__);
    std::vector<unsigned char> content;
    AppendGuestBytes(content, object.data, object.length, "object");
    AppendElement(output, TypeObject, false, content);
}

std::vector<unsigned char> BitStringContent(const LibreSsl3Asn1String& bits) {
    if (bits.length < 0) throw std::invalid_argument("i2d_X509: negative signature length");
    std::vector<unsigned char> data;
    AppendGuestBytes(data, bits.data, bits.length, "signature");
    std::size_t used = data.size();
    int unused = 0;
    if (bits.length > 0 && (bits.flags & BitsLeftFlag) != 0) {
        unused = static_cast<int>(bits.flags & 0x07);
    } else {
        while (used > 0 && data[used - 1] == 0) --used;
        if (used > 0) {
            const unsigned char last = data[used - 1];
            while (((last >> unused) & 1) == 0) ++unused;
        }
    }
    std::vector<unsigned char> content;
    content.reserve(data.size() + 1);
    content.push_back(static_cast<unsigned char>(unused));
    content.insert(content.end(), data.begin(), data.begin() + static_cast<std::ptrdiff_t>(used));
    if (used > 0) content.back() &= static_cast<unsigned char>(0xff << unused);
    content.resize(data.size() + 1, 0);
    return content;
}

void AppendBitString(std::vector<unsigned char>& output, const LibreSsl3Asn1String* guestBits) {
    if (!guestBits) return;
    const auto bits = CopyIn(guestBits, __LINE__);
    if (bits.length < 0) throw std::invalid_argument("i2d_X509: negative signature length");
    const auto elementSize = CheckedElementSize(static_cast<std::size_t>(bits.length) + 1);
    const auto limit = static_cast<std::size_t>(std::numeric_limits<int>::max());
    if (output.size() > limit - elementSize) throw std::overflow_error("i2d_X509: encoding exceeds INT_MAX bytes");
    static_cast<void>(CheckedElementSize(output.size() + elementSize));
    AppendElement(output, TypeBitString, false, BitStringContent(bits));
}

bool IsStringType(int type) {
    return type == TypeOctetString || type == TypeUtf8String || (type >= TypeNumericString && type <= TypeUniversalString) || type == TypeBmpString;
}

void AppendAny(std::vector<unsigned char>& output, const LibreSsl3Asn1Type* guestParameter) {
    if (!guestParameter) return;
    const auto parameter = CopyIn(guestParameter, __LINE__);
    switch (parameter.type) {
    case TypeNull:
        AppendElement(output, TypeNull, false, {});
        return;
    case TypeObject:
        if (!parameter.value) throw std::invalid_argument("i2d_X509: null object parameter");
        AppendObject(output, parameter.value);
        return;
    case TypeBoolean: {
        const auto value = static_cast<std::int32_t>(reinterpret_cast<std::uintptr_t>(parameter.value));
        if (value == -1) return;
        AppendElement(output, TypeBoolean, false, {static_cast<unsigned char>(value)});
        return;
    }
    case TypeBitString:
        if (!parameter.value) throw std::invalid_argument("i2d_X509: null bit string parameter");
        AppendBitString(output, static_cast<const LibreSsl3Asn1String*>(parameter.value));
        return;
    default:
        break;
    }
    if (parameter.type != TypeSequence && parameter.type != TypeSet && parameter.type != TypeOther && !IsStringType(parameter.type))
        NotImplementedAt_nid_no_patch(("i2d_X509: algorithm parameter of ASN.1 type " + std::to_string(parameter.type)).c_str(), __FILE__, __LINE__);
    if (!parameter.value) throw std::invalid_argument("i2d_X509: null string parameter");
    const auto string = CopyIn(static_cast<const LibreSsl3Asn1String*>(parameter.value), __LINE__);
    std::vector<unsigned char> content;
    AppendGuestBytes(content, string.data, string.length, "parameter");
    if (parameter.type == TypeSequence || parameter.type == TypeSet || parameter.type == TypeOther)
        output.insert(output.end(), content.begin(), content.end());
    else
        AppendElement(output, parameter.type, false, content);
}

void AppendAlgorithm(std::vector<unsigned char>& output, const LibreSsl3X509Algor* guestAlgorithm) {
    if (!guestAlgorithm) return;
    const auto algorithm = CopyIn(guestAlgorithm, __LINE__);
    std::vector<unsigned char> content;
    AppendObject(content, algorithm.algorithm);
    AppendAny(content, algorithm.parameter);
    AppendElement(output, TypeSequence, true, content);
}

void AppendCertificateInfo(std::vector<unsigned char>& output, const LibreSsl3CertificateInfo* guestInfo) {
    if (!guestInfo) return;
    const auto info = CopyIn(guestInfo, __LINE__);
    const auto encoding = CopyIn(reinterpret_cast<const Encoding*>(info.encoding), __LINE__);
    if (encoding.modified != 0) {
        std::vector<unsigned char> algorithm;
        AppendAlgorithm(algorithm, static_cast<const LibreSsl3X509Algor*>(info.signature));
        const auto encoded = LibreSsl3Internal::EncodeCertificateInfo_nid_no_patch(guestInfo, algorithm);
        output.insert(output.end(), encoded.begin(), encoded.end());
        return;
    }
    AppendGuestBytes(output, encoding.bytes, encoding.length, "cached certificate info");
}

std::vector<unsigned char> EncodeCertificate(const LibreSsl3Certificate* guestCertificate) {
    const auto certificate = CopyIn(reinterpret_cast<const CertificateFields*>(guestCertificate), __LINE__);
    std::vector<unsigned char> content;
    AppendCertificateInfo(content, certificate.certInfo);
    AppendAlgorithm(content, certificate.sigAlg);
    AppendBitString(content, certificate.signature);
    std::vector<unsigned char> encoded;
    AppendElement(encoded, TypeSequence, true, content);
    if (encoded.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
        throw std::overflow_error("i2d_X509: encoding exceeds INT_MAX bytes");
    return encoded;
}

}

extern "C" int APS5_VABI i2d_X509_nid_postfix(const LibreSsl3Certificate* certificate, unsigned char** output) {
    if (!certificate) return 0;
    const auto encoded = EncodeCertificate(certificate);
    const auto length = static_cast<int>(encoded.size());
    if (!output) return length;
    unsigned char* target = CopyIn(output, __LINE__);
    unsigned char* allocated = nullptr;
    if (!target) {
        allocated = static_cast<unsigned char*>(calloc_nid_postfix(1, encoded.size()));
        if (!allocated) return -1;
        std::memcpy(allocated, encoded.data(), encoded.size());
    } else {
        const int savedErrno = errno;
        const bool written = GuestCopyOut_nid_no_patch(target, encoded.data(), encoded.size());
        errno = savedErrno;
        if (!written) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    }
    unsigned char* const next = allocated ? allocated : target + encoded.size();
    const bool stored = GuestCopyOut_nid_no_patch(output, &next, sizeof(next));
    if (!stored) {
        if (allocated) free_nid_postfix(allocated);
        NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    }
    return length;
}
