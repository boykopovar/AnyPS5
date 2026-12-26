#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libSceLibreSsl/libSceLibreSsl.hpp"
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

constexpr int LineLength = 64;
constexpr char Base64Alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

constexpr unsigned char SequenceTag = 0x30;
constexpr unsigned char ObjectTag = 0x06;
constexpr unsigned char NullTag = 0x05;
constexpr unsigned char BitStringTag = 0x03;

constexpr int UndefinedAsn1Type = 0;
constexpr int NullAsn1Type = 5;
constexpr int ObjectAsn1Type = 6;

constexpr std::size_t ChunkBytes = 4096;

const char* const Function = "PEM_write_bio_X509";

struct Asn1Type {
    std::int32_t type;
    std::int32_t padding;
    const void* value;
};

struct X509Algor {
    const LibreSslAsn1Object* algorithm;
    const Asn1Type* parameter;
};

struct CertificateHead {
    const void* certificateInfo;
    const void* signatureAlgorithm;
    const void* signature;
};

static_assert(offsetof(LibreSslX509, certificateInfo) == offsetof(CertificateHead, certificateInfo));
static_assert(offsetof(LibreSslX509, signatureAlgorithm) == offsetof(CertificateHead, signatureAlgorithm));
static_assert(offsetof(LibreSslX509, signature) == offsetof(CertificateHead, signature));

class PreservedErrno {
public:
    PreservedErrno() : saved(errno) {}
    ~PreservedErrno() { errno = saved; }

private:
    int saved;
};

template <typename T>
T CopyIn(const T* source, const char* function) {
    PreservedErrno guard;
    T value{};
    if (!GuestCopyIn_nid_no_patch(&value, source, sizeof(value))) GuestFault_nid_no_patch(function);
    return value;
}

std::vector<unsigned char> CopyBytes(const unsigned char* source, std::size_t count, const char* function) {
    if (count == 0) return {};
    if (!source) throw std::invalid_argument(std::string(function) + ": null guest bytes");
    std::vector<unsigned char> bytes(count);
    for (std::size_t offset = 0; offset < count; offset += ChunkBytes) {
        const std::size_t chunk = count - offset < ChunkBytes ? count - offset : ChunkBytes;
        if (!GuestCopyIn_nid_no_patch(bytes.data() + offset, source + offset, chunk)) GuestFault_nid_no_patch(function);
    }
    return bytes;
}

void AppendLength(std::vector<unsigned char>& out, std::size_t length) {
    if (length < 0x80) {
        out.push_back(static_cast<unsigned char>(length));
        return;
    }
    unsigned char bytes[sizeof(std::size_t)]{};
    std::size_t count = 0;
    while (length != 0) {
        bytes[sizeof(bytes) - ++count] = static_cast<unsigned char>(length & 0xff);
        length >>= 8;
    }
    out.push_back(static_cast<unsigned char>(0x80 | count));
    out.insert(out.end(), bytes + sizeof(bytes) - count, bytes + sizeof(bytes));
}

void AppendElement(std::vector<unsigned char>& out, unsigned char tag, const std::vector<unsigned char>& content) {
    out.push_back(tag);
    AppendLength(out, content.size());
    out.insert(out.end(), content.begin(), content.end());
}

std::vector<unsigned char> ObjectElement(const LibreSslAsn1Object& object, const char* function) {
    if (object.length <= 0 || !object.data)
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    std::vector<unsigned char> element;
    AppendElement(element, ObjectTag, CopyBytes(object.data, static_cast<std::size_t>(object.length), function));
    return element;
}

std::vector<unsigned char> AlgorithmIdentifier(const void* guestAlgorithm, const char* function) {
    if (!guestAlgorithm) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    const X509Algor algorithmIdentifier = CopyIn(static_cast<const X509Algor*>(guestAlgorithm), function);
    if (!algorithmIdentifier.algorithm) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    const LibreSslAsn1Object algorithm = CopyIn(algorithmIdentifier.algorithm, function);

    std::vector<unsigned char> content = ObjectElement(algorithm, function);
    if (algorithmIdentifier.parameter) {
        const Asn1Type parameter = CopyIn(algorithmIdentifier.parameter, function);
        if (parameter.type == NullAsn1Type) {
            content.push_back(NullTag);
            content.push_back(0);
        } else if (parameter.type == ObjectAsn1Type) {
            if (!parameter.value) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
            const LibreSslAsn1Object object = CopyIn(static_cast<const LibreSslAsn1Object*>(parameter.value), function);
            const std::vector<unsigned char> element = ObjectElement(object, function);
            content.insert(content.end(), element.begin(), element.end());
        } else if (parameter.type != UndefinedAsn1Type) {
            NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
        }
    }

    std::vector<unsigned char> element;
    AppendElement(element, SequenceTag, content);
    return element;
}

std::vector<unsigned char> SignatureElement(const void* guestSignature, const char* function) {
    if (!guestSignature) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    const Asn1String signature = CopyIn(static_cast<const Asn1String*>(guestSignature), function);
    if (signature.length < 0) throw std::invalid_argument(std::string(function) + ": negative signature length");
    if (signature.length > 0 && !signature.data)
        throw std::invalid_argument(std::string(function) + ": null signature bytes");
    std::vector<unsigned char> content(1, 0);
    const std::vector<unsigned char> bytes =
        CopyBytes(signature.data, static_cast<std::size_t>(signature.length), function);
    content.insert(content.end(), bytes.begin(), bytes.end());

    std::vector<unsigned char> element;
    AppendElement(element, BitStringTag, content);
    return element;
}

std::size_t SequenceContentSize(const std::vector<unsigned char>& bytes, const char* function) {
    if (bytes.size() < 2 || bytes[0] != SequenceTag)
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    std::size_t length = bytes[1];
    std::size_t header = 2;
    if ((length & 0x80) != 0) {
        const std::size_t count = length & 0x7f;
        if (count == 0 || count > sizeof(std::size_t) || bytes.size() - header < count)
            NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
        length = 0;
        for (std::size_t index = 0; index < count; ++index) length = (length << 8) | bytes[header + index];
        header += count;
    }
    if (length != bytes.size() - header)
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    return length;
}

std::vector<unsigned char> CertificateDer(const LibreSslX509* certificate) {
    const CertificateHead head = CopyIn(reinterpret_cast<const CertificateHead*>(certificate), Function);
    if (!head.certificateInfo)
        NotImplemented_nid_no_patch("PEM_write_bio_X509: a certificate without a cached TBSCertificate");
    const LibreSslX509CertInfo info = CopyIn(static_cast<const LibreSslX509CertInfo*>(head.certificateInfo), Function);
    if (!info.enc.enc || info.enc.len <= 0 || info.enc.modified)
        NotImplemented_nid_no_patch("PEM_write_bio_X509: a certificate without a cached TBSCertificate");
    if (static_cast<std::uint64_t>(info.enc.len) > std::numeric_limits<std::size_t>::max())
        NotImplemented_nid_no_patch("PEM_write_bio_X509: a TBSCertificate longer than a host allocation");
    const std::vector<unsigned char> tbs =
        CopyBytes(info.enc.enc, static_cast<std::size_t>(info.enc.len), Function);
    SequenceContentSize(tbs, Function);

    std::vector<unsigned char> content = tbs;
    const std::vector<unsigned char> algorithm = AlgorithmIdentifier(head.signatureAlgorithm, Function);
    content.insert(content.end(), algorithm.begin(), algorithm.end());
    const std::vector<unsigned char> signature = SignatureElement(head.signature, Function);
    content.insert(content.end(), signature.begin(), signature.end());

    std::vector<unsigned char> der;
    AppendElement(der, SequenceTag, content);
    return der;
}

std::string Encode(const unsigned char* data, std::size_t length) {
    std::string text;
    text.reserve((length + 2) / 3 * 4);
    for (std::size_t offset = 0; offset < length; offset += 3) {
        const std::size_t remaining = length - offset;
        const std::uint32_t first = data[offset];
        const std::uint32_t second = remaining > 1 ? data[offset + 1] : 0;
        const std::uint32_t third = remaining > 2 ? data[offset + 2] : 0;
        const std::uint32_t value = (first << 16) | (second << 8) | third;
        text.push_back(Base64Alphabet[(value >> 18) & 0x3f]);
        text.push_back(Base64Alphabet[(value >> 12) & 0x3f]);
        text.push_back(remaining > 1 ? Base64Alphabet[(value >> 6) & 0x3f] : '=');
        text.push_back(remaining > 2 ? Base64Alphabet[value & 0x3f] : '=');
    }
    return text;
}

std::string Wrap(const std::string& text) {
    std::string wrapped;
    for (std::size_t offset = 0; offset < text.size(); offset += LineLength) {
        const std::size_t count = text.size() - offset < static_cast<std::size_t>(LineLength) ? text.size() - offset : static_cast<std::size_t>(LineLength);
        wrapped.append(text, offset, count);
        wrapped.push_back('\n');
    }

    return wrapped;
}

}

extern "C" {

int APS5_VABI PEM_write_bio_X509_nid_postfix(LibreSsl::Bio* bio, LibreSslX509* certificate) {
    if (!bio) throw std::invalid_argument("PEM_write_bio_X509: null BIO");
    if (!certificate) throw std::invalid_argument("PEM_write_bio_X509: null certificate");
    const std::vector<unsigned char> der = CertificateDer(certificate);
    std::string text("-----BEGIN CERTIFICATE-----\n");
    text += Wrap(Encode(der.data(), der.size()));
    text += "-----END CERTIFICATE-----\n";
    auto* buffer = static_cast<char*>(malloc_nid_postfix(text.size()));
    if (!buffer) {
        LibreSslPutError_nid_no_patch(9, 0xfff, 65, __FILE__, __LINE__);
        return 0;
    }
    std::memcpy(buffer, text.data(), text.size());
    const int result = LibreSslBioWrite_nid_no_patch(bio, buffer, static_cast<int>(text.size()));
    free_nid_postfix(buffer);
    if (result == static_cast<int>(text.size())) return 1;
    LibreSslPutError_nid_no_patch(9, 0xfff, 7, __FILE__, __LINE__);
    return 0;
}

}
