#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl3/include/Pkcs7.hpp"
#include "prx/libSceLibreSsl3/include/X509.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

constexpr int Asn1Library = 13;
constexpr int AnyFunction = 0xfff;
constexpr int MallocFailure = 65;
constexpr int BadObjectHeader = 102;
constexpr int BooleanIsWrongLength = 106;
constexpr int NullIsWrongLength = 144;
constexpr int SequenceLengthMismatch = 148;
constexpr int StringTooShort = 152;
constexpr int TooLong = 155;
constexpr int TypeNotConstructed = 156;
constexpr int WrongTag = 168;
constexpr int BmpStringIsWrongLength = 214;
constexpr int UniversalStringIsWrongLength = 215;
constexpr int InvalidObjectEncoding = 216;
constexpr int NestedTooDeep = 219;
constexpr int InvalidBitStringBitsLeft = 220;

constexpr int BooleanType = 1;
constexpr int IntegerType = 2;
constexpr int BitStringType = 3;
constexpr int OctetStringType = 4;
constexpr int NullType = 5;
constexpr int ObjectType = 6;
constexpr int EnumeratedType = 10;
constexpr int SequenceType = 16;
constexpr int SetType = 17;
constexpr int UniversalStringType = 28;
constexpr int BmpStringType = 30;
constexpr int OtherType = -3;
constexpr int NegativeFlag = 0x100;
constexpr int MaxNesting = 30;

constexpr std::int64_t BitsLeftFlag = 0x08;
constexpr int ObjectDynamic = 0x01;
constexpr int ObjectDynamicData = 0x08;

constexpr unsigned char IntegerTag = 0x02;
constexpr unsigned char OctetStringTag = 0x04;
constexpr unsigned char ObjectTag = 0x06;
constexpr unsigned char SequenceTag = 0x30;
constexpr unsigned char SetTag = 0x31;
constexpr unsigned char ConstructedFlag = 0x20;
constexpr unsigned char ClassMask = 0xc0;
constexpr unsigned char TagNumberMask = 0x1f;
constexpr unsigned char ContextTag0 = 0xa0;
constexpr unsigned char ContextTag1 = 0xa1;
constexpr unsigned char EncDataTag = 0x80;

constexpr unsigned char Pkcs7Prefix[] = {0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x07};
constexpr unsigned char DataType = 1;
constexpr unsigned char SignedType = 2;
constexpr unsigned char EnvelopedType = 3;
constexpr unsigned char SignedAndEnvelopedType = 4;
constexpr unsigned char DigestType = 5;
constexpr unsigned char EncryptedType = 6;

void PutError(int reason) {
    LibreSslPutError_nid_no_patch(Asn1Library, AnyFunction, reason);
}

struct Tlv {
    unsigned char tag;
    std::span<const unsigned char> content;
    std::span<const unsigned char> encoded;
};

enum class HeaderResult { Ok, Bad, Unsupported };

struct Header {
    HeaderResult result = HeaderResult::Bad;
    std::size_t offset = 0;
    std::size_t length = 0;
    std::size_t extent = 0;
};

Header ReadHeader(const unsigned char* data, std::size_t size, bool report) {
    Header header;
    header.extent = std::min<std::size_t>(size, 2);
    if (size < 2) {
        if (report) PutError(BadObjectHeader);
        return header;
    }
    if ((data[0] & TagNumberMask) == TagNumberMask) {
        header.result = HeaderResult::Unsupported;
        return header;
    }
    if (data[1] == 0x80) {
        header.result = HeaderResult::Unsupported;
        return header;
    }
    header.offset = 2;
    header.length = data[1];
    if (header.length & 0x80) {
        const std::size_t count = header.length & 0x7f;
        if (count == 0x7f || size < 2 + count) {
            if (report) PutError(BadObjectHeader);
            return header;
        }
        header.length = 0;
        for (std::size_t index = 0; index < count; ++index) {
            if (header.length > (std::numeric_limits<std::size_t>::max() >> 8)) {
                if (report) PutError(BadObjectHeader);
                header.extent = 2 + index;
                return header;
            }
            header.length = (header.length << 8) | data[2 + index];
        }
        header.offset += count;
        header.extent = 2 + count;
    }
    if (header.length > size - header.offset) {
        if (report) PutError(TooLong);
        header.extent = header.offset;
        return header;
    }
    header.extent = header.offset + header.length;
    header.result = HeaderResult::Ok;
    return header;
}

bool ReadTlv(std::span<const unsigned char>& input, Tlv& value) {
    const Header header = ReadHeader(input.data(), input.size(), true);
    if (header.result == HeaderResult::Unsupported) {
        if ((input[0] & TagNumberMask) == TagNumberMask)
            NotImplemented_nid_no_patch("d2i_PKCS7: high tag number");
        NotImplemented_nid_no_patch("d2i_PKCS7: indefinite length");
    }
    if (header.result != HeaderResult::Ok) return false;
    value.tag = input[0];
    value.content = input.subspan(header.offset, header.length);
    value.encoded = input.first(header.offset + header.length);
    input = input.subspan(header.offset + header.length);
    return true;
}

std::size_t GuestDecodeExtent(const unsigned char* cursor, std::size_t count) {
    unsigned char header[128]{};
    const std::size_t first = std::min<std::size_t>(count, 2);
    if (!GuestCopyIn_nid_no_patch(header, cursor, first))
        throw std::invalid_argument("d2i_PKCS7: unreadable guest pointer");
    if (count >= 2 && (header[1] & 0x80) != 0) {
        const std::size_t bytes = header[1] & 0x7f;
        if (bytes != 0x7f && count >= 2 + bytes && !GuestCopyIn_nid_no_patch(header + 2, cursor + 2, bytes))
            throw std::invalid_argument("d2i_PKCS7: unreadable guest pointer");
    }
    return ReadHeader(header, count, false).extent;
}

bool RestoreOutput(LibreSsl3Pkcs7** output, LibreSsl3Pkcs7* previous) {
    const int savedErrno = errno;
    bool restored = false;
    try {
        GuestCopyOut_nid_no_patch(output, &previous, sizeof(previous));
        LibreSsl3Pkcs7* current = nullptr;
        if (GuestCopyIn_nid_no_patch(&current, output, sizeof(current)))
            restored = current == previous;
    } catch (...) {
        restored = false;
    }
    errno = savedErrno;
    return restored;
}

bool RestoreCursor(const unsigned char** input, const unsigned char* cursor) {
    const int savedErrno = errno;
    bool restored = false;
    try {
        GuestCopyOut_nid_no_patch(input, &cursor, sizeof(cursor));
        const unsigned char* current = nullptr;
        if (GuestCopyIn_nid_no_patch(&current, input, sizeof(current)))
            restored = current == cursor;
    } catch (...) {
        restored = false;
    }
    errno = savedErrno;
    return restored;
}

bool Next(std::span<const unsigned char>& input, unsigned char tag, Tlv& value) {
    if (!ReadTlv(input, value)) return false;
    if (value.tag == tag) return true;
    PutError(WrongTag);
    return false;
}

bool Peek(std::span<const unsigned char> input, unsigned char tag) {
    return !input.empty() && input[0] == tag;
}

void FreeMemory(void* pointer) {
    free_nid_postfix(pointer);
}

Asn1String* NewString(int type, std::span<const unsigned char> content) {
    if (content.size() > static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max())) {
        PutError(TooLong);
        return nullptr;
    }
    std::unique_ptr<Asn1String, decltype(&FreeMemory)> value(
        static_cast<Asn1String*>(malloc_nid_postfix(sizeof(Asn1String))), FreeMemory);
    if (!value) {
        PutError(MallocFailure);
        return nullptr;
    }
    auto* data = static_cast<unsigned char*>(calloc_nid_postfix(content.size() + 1, 1));
    if (!data) {
        PutError(MallocFailure);
        return nullptr;
    }
    if (!content.empty()) std::memcpy(data, content.data(), content.size());
    *value = {static_cast<std::int32_t>(content.size()), type, data, 0};
    return value.release();
}

Asn1String* NewInteger(std::span<const unsigned char> encoded) {
    const unsigned char* cursor = encoded.data();
    return static_cast<Asn1String*>(
        d2i_ASN1_INTEGER_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(encoded.size())));
}

Asn1String* NewEnumerated(std::span<const unsigned char> encoded) {
    std::vector<unsigned char> integer(encoded.begin(), encoded.end());
    integer[0] = IntegerTag;
    Asn1String* value = NewInteger(integer);
    if (value) value->type = EnumeratedType | (value->type & NegativeFlag);
    return value;
}

Asn1String* NewBitString(std::span<const unsigned char> content) {
    if (content.empty()) {
        PutError(StringTooShort);
        return nullptr;
    }
    if (content.front() > 7) {
        PutError(InvalidBitStringBitsLeft);
        return nullptr;
    }
    const unsigned int unusedBits = content.front();
    Asn1String* value = NewString(BitStringType, content.subspan(1));
    if (!value) return nullptr;
    if (value->length != 0) value->data[value->length - 1] &= static_cast<unsigned char>(0xffu << unusedBits);
    value->flags = BitsLeftFlag | unusedBits;
    return value;
}

bool IsObjectEncoding(std::span<const unsigned char> content) {
    if (content.empty() || (content.back() & 0x80)) return false;
    bool first = true;
    for (const unsigned char byte : content) {
        if (first && byte == 0x80) return false;
        first = !(byte & 0x80);
    }
    return true;
}

Asn1Object_nid_no_patch* NewObject(std::span<const unsigned char> content) {
    if (!IsObjectEncoding(content)) {
        PutError(InvalidObjectEncoding);
        return nullptr;
    }
    if (content.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        PutError(TooLong);
        return nullptr;
    }
    std::unique_ptr<unsigned char, decltype(&FreeMemory)> data(
        static_cast<unsigned char*>(malloc_nid_postfix(content.size())), FreeMemory);
    if (!data) {
        PutError(MallocFailure);
        return nullptr;
    }
    std::memcpy(data.get(), content.data(), content.size());
    auto* object = static_cast<Asn1Object_nid_no_patch*>(calloc_nid_postfix(1, sizeof(Asn1Object_nid_no_patch)));
    if (!object) {
        PutError(MallocFailure);
        return nullptr;
    }
    object->length = static_cast<int>(content.size());
    object->data = data.release();
    object->flags = ObjectDynamic | ObjectDynamicData;
    return object;
}

void FreeString(Asn1String* value) {
    if (!value) return;
    free_nid_postfix(value->data);
    free_nid_postfix(value);
}

void FreeObject(Asn1Object_nid_no_patch* object) {
    ASN1_OBJECT_free_nid_postfix(object);
}

void FreeTypeValue(int type, void* value) {
    if (type == ObjectType) {
        FreeObject(static_cast<Asn1Object_nid_no_patch*>(value));
    } else if (type != BooleanType && type != NullType) {
        FreeString(static_cast<Asn1String*>(value));
    }
}

void FreeType(void* element) {
    auto* type = static_cast<LibreSsl3Asn1Type*>(element);
    if (!type) return;
    FreeTypeValue(type->type, type->value);
    free_nid_postfix(type);
}

void FreeStack(LibreSsl3Stack* stack, void (*release)(void*)) {
    if (!stack) return;
    if (stack->num < 0) throw std::invalid_argument("PKCS7_free: negative stack count");
    for (int index = 0; index < stack->num; ++index) {
        if (!stack->data) throw std::invalid_argument("PKCS7_free: null stack array");
        release(stack->data[index]);
    }
    sk_free_nid_postfix(reinterpret_cast<LibreSslStack*>(stack));
}

struct StackDeleter {
    void (*release)(void*);
    void operator()(LibreSsl3Stack* stack) const { FreeStack(stack, release); }
};

LibreSsl3Stack* NewStack() {
    auto* stack = reinterpret_cast<LibreSsl3Stack*>(sk_new_nid_postfix(nullptr));
    if (!stack) PutError(MallocFailure);
    return stack;
}

bool Push(LibreSsl3Stack* stack, void* element) {
    if (sk_push_nid_postfix(reinterpret_cast<LibreSslStack*>(stack), element)) return true;
    PutError(MallocFailure);
    return false;
}

void FreeAlgorElement(void* element) {
    FreeAlgor_nid_no_patch(static_cast<LibreSsl3X509Algor*>(element));
}

void FreeCertificateElement(void* element) {
    auto* certificate = static_cast<LibreSsl3X509*>(element);
    if (!certificate) return;
    if (certificate->references > 1) {
        --certificate->references;
        return;
    }
    FreeCertificate_nid_no_patch(reinterpret_cast<LibreSsl3Certificate*>(certificate));
}

void FreeCrlElement(void* element) {
    X509_CRL_free_nid_postfix(static_cast<LibreSsl3X509Crl*>(element));
}

void FreeEncContent(LibreSsl3Pkcs7EncContent* data) {
    if (!data) return;
    FreeObject(data->contentType);
    FreeAlgor_nid_no_patch(data->algorithm);
    FreeString(data->encData);
    free_nid_postfix(data);
}

void FreeIssuerAndSerial(LibreSsl3Pkcs7IssuerAndSerial* value) {
    if (!value) return;
    FreeName_nid_no_patch(value->issuer);
    FreeString(value->serial);
    free_nid_postfix(value);
}

void FreeRecipInfo(void* element) {
    auto* info = static_cast<LibreSsl3Pkcs7RecipInfo*>(element);
    if (!info) return;
    FreeString(info->version);
    FreeIssuerAndSerial(info->issuerAndSerial);
    FreeAlgor_nid_no_patch(info->keyEncAlgor);
    FreeString(info->encKey);
    FreeCertificateElement(info->cert);
    free_nid_postfix(info);
}

void FreeAttribute(void* element) {
    auto* attribute = static_cast<LibreSsl3X509Attribute*>(element);
    if (!attribute) return;
    FreeObject(attribute->object);
    FreeStack(attribute->set, FreeType);
    free_nid_postfix(attribute);
}

void FreeSignerInfo(void* element) {
    auto* info = static_cast<LibreSsl3Pkcs7SignerInfo*>(element);
    if (!info) return;
    if (info->pkey) NotImplemented_nid_no_patch("PKCS7_free: signer private key");
    FreeString(info->version);
    FreeIssuerAndSerial(info->issuerAndSerial);
    FreeAlgor_nid_no_patch(info->digestAlg);
    FreeStack(info->authAttr, FreeAttribute);
    FreeAlgor_nid_no_patch(info->digestEncAlg);
    FreeString(info->encDigest);
    FreeStack(info->unauthAttr, FreeAttribute);
    free_nid_postfix(info);
}

void FreePkcs7(LibreSsl3Pkcs7* pkcs7);

void FreeEnvelope(LibreSsl3Pkcs7Envelope* data) {
    if (!data) return;
    FreeString(data->version);
    FreeStack(data->recipientInfo, FreeRecipInfo);
    FreeEncContent(data->encData);
    free_nid_postfix(data);
}

void FreeSignEnvelope(LibreSsl3Pkcs7SignEnvelope* data) {
    if (!data) return;
    FreeString(data->version);
    FreeStack(data->mdAlgs, FreeAlgorElement);
    FreeStack(data->cert, FreeCertificateElement);
    FreeStack(data->crl, FreeCrlElement);
    FreeStack(data->signerInfo, FreeSignerInfo);
    FreeEncContent(data->encData);
    FreeStack(data->recipientInfo, FreeRecipInfo);
    free_nid_postfix(data);
}

void FreeEncrypted(LibreSsl3Pkcs7Encrypt* data) {
    if (!data) return;
    FreeString(data->version);
    FreeEncContent(data->encData);
    free_nid_postfix(data);
}

void FreeSigned(LibreSsl3Pkcs7Signed* data) {
    if (!data) return;
    FreeString(data->version);
    FreeStack(data->mdAlgs, FreeAlgorElement);
    FreeStack(data->cert, FreeCertificateElement);
    FreeStack(data->crl, FreeCrlElement);
    FreeStack(data->signerInfo, FreeSignerInfo);
    FreePkcs7(data->contents);
    free_nid_postfix(data);
}

void FreeDigest(LibreSsl3Pkcs7Digest* data) {
    if (!data) return;
    FreeString(data->version);
    FreeAlgor_nid_no_patch(data->md);
    FreePkcs7(data->contents);
    FreeString(data->digest);
    free_nid_postfix(data);
}

int ContentType(const Asn1Object_nid_no_patch* object) {
    if (!object || !object->data || object->length != sizeof(Pkcs7Prefix) + 1) return 0;
    if (std::memcmp(object->data, Pkcs7Prefix, sizeof(Pkcs7Prefix)) != 0) return 0;
    const unsigned char type = object->data[sizeof(Pkcs7Prefix)];
    return type >= DataType && type <= EncryptedType ? type : 0;
}

void FreePkcs7(LibreSsl3Pkcs7* pkcs7) {
    if (!pkcs7) return;
    if (pkcs7->d) {
        const int type = ContentType(pkcs7->type);
        if (type == DataType) {
            FreeString(static_cast<Asn1String*>(pkcs7->d));
        } else if (type == SignedType) {
            FreeSigned(static_cast<LibreSsl3Pkcs7Signed*>(pkcs7->d));
        } else if (type == EnvelopedType) {
            FreeEnvelope(static_cast<LibreSsl3Pkcs7Envelope*>(pkcs7->d));
        } else if (type == SignedAndEnvelopedType) {
            FreeSignEnvelope(static_cast<LibreSsl3Pkcs7SignEnvelope*>(pkcs7->d));
        } else if (type == EncryptedType) {
            FreeEncrypted(static_cast<LibreSsl3Pkcs7Encrypt*>(pkcs7->d));
        } else if (type == DigestType) {
            FreeDigest(static_cast<LibreSsl3Pkcs7Digest*>(pkcs7->d));
        } else if (type == 0) {
            FreeType(pkcs7->d);
        } else {
            NotImplemented_nid_no_patch("PKCS7_free: unsupported content");
        }
    }
    FreeObject(pkcs7->type);
    free_nid_postfix(pkcs7->asn1);
    free_nid_postfix(pkcs7);
}

LibreSsl3Asn1Type* DecodeAny(const Tlv& value) {
    const bool universal = (value.tag & ClassMask) == 0;
    const bool constructed = (value.tag & ConstructedFlag) != 0;
    const int number = value.tag & TagNumberMask;
    const int type = universal ? number : OtherType;
    if ((type == SequenceType || type == SetType) && !constructed) {
        PutError(TypeNotConstructed);
        return nullptr;
    }
    if (universal && constructed && type != SequenceType && type != SetType)
        NotImplemented_nid_no_patch("d2i_PKCS7: constructed string");
    void* decoded = nullptr;
    if (type == BooleanType) {
        if (value.content.size() != 1) {
            PutError(BooleanIsWrongLength);
            return nullptr;
        }
    } else if (type == NullType) {
        if (!value.content.empty()) {
            PutError(NullIsWrongLength);
            return nullptr;
        }
    } else if (type == ObjectType) {
        decoded = NewObject(value.content);
    } else if (type == IntegerType) {
        decoded = NewInteger(value.encoded);
    } else if (type == EnumeratedType) {
        decoded = NewEnumerated(value.encoded);
    } else if (type == BitStringType) {
        decoded = NewBitString(value.content);
    } else if (type == SequenceType || type == SetType || type == OtherType) {
        decoded = NewString(type, value.encoded);
    } else if (type == BmpStringType && (value.content.size() & 1)) {
        PutError(BmpStringIsWrongLength);
        return nullptr;
    } else if (type == UniversalStringType && (value.content.size() & 3)) {
        PutError(UniversalStringIsWrongLength);
        return nullptr;
    } else {
        decoded = NewString(type, value.content);
    }
    if (type != BooleanType && type != NullType && !decoded) return nullptr;
    struct DecodedValueGuard {
        int typeId;
        void* data;
        ~DecodedValueGuard() { FreeTypeValue(typeId, data); }
    } guard{type, decoded};
    auto* result = static_cast<LibreSsl3Asn1Type*>(calloc_nid_postfix(1, sizeof(LibreSsl3Asn1Type)));
    if (!result) {
        PutError(MallocFailure);
        return nullptr;
    }
    result->type = type;
    if (type == BooleanType) {
        *reinterpret_cast<int*>(&result->value) = value.content[0];
    } else {
        result->value = guard.data;
        guard.data = nullptr;
    }
    return result;
}

template <typename Element, typename Decode>
LibreSsl3Stack* DecodeList(std::span<const unsigned char> content, Decode decode, void (*release)(void*)) {
    std::unique_ptr<LibreSsl3Stack, StackDeleter> stack(NewStack(), StackDeleter{release});
    if (!stack) return nullptr;
    while (!content.empty()) {
        std::unique_ptr<Element, void (*)(void*)> element(decode(content), release);
        if (!element || !Push(stack.get(), element.get())) return nullptr;
        element.release();
    }
    return stack.release();
}

LibreSsl3X509Attribute* DecodeAttribute(std::span<const unsigned char>& input) {
    Tlv sequence;
    if (!Next(input, SequenceTag, sequence)) return nullptr;
    std::span<const unsigned char> body = sequence.content;
    std::unique_ptr<LibreSsl3X509Attribute, decltype(&FreeAttribute)> attribute(
        static_cast<LibreSsl3X509Attribute*>(calloc_nid_postfix(1, sizeof(LibreSsl3X509Attribute))), FreeAttribute);
    if (!attribute) {
        PutError(MallocFailure);
        return nullptr;
    }
    Tlv object;
    Tlv values;
    bool ok = Next(body, ObjectTag, object) && (attribute->object = NewObject(object.content)) != nullptr &&
              Next(body, SetTag, values);
    if (ok) {
        attribute->set = DecodeList<LibreSsl3Asn1Type>(values.content, [](std::span<const unsigned char>& rest) {
            Tlv value;
            return ReadTlv(rest, value) ? DecodeAny(value) : nullptr;
        }, FreeType);
        ok = attribute->set != nullptr;
    }
    if (ok && !body.empty()) {
        PutError(SequenceLengthMismatch);
        ok = false;
    }
    if (ok) return attribute.release();
    return nullptr;
}

LibreSsl3Stack* DecodeAttributes(std::span<const unsigned char> content) {
    return DecodeList<LibreSsl3X509Attribute>(content, DecodeAttribute, FreeAttribute);
}

LibreSsl3Pkcs7IssuerAndSerial* DecodeIssuerAndSerial(std::span<const unsigned char>& input) {
    Tlv sequence;
    if (!Next(input, SequenceTag, sequence)) return nullptr;
    std::span<const unsigned char> body = sequence.content;
    std::unique_ptr<LibreSsl3Pkcs7IssuerAndSerial, decltype(&FreeIssuerAndSerial)> value(
        static_cast<LibreSsl3Pkcs7IssuerAndSerial*>(calloc_nid_postfix(1, sizeof(LibreSsl3Pkcs7IssuerAndSerial))),
        FreeIssuerAndSerial);
    if (!value) {
        PutError(MallocFailure);
        return nullptr;
    }
    Tlv issuer;
    Tlv serial;
    bool ok = Next(body, SequenceTag, issuer) && (value->issuer = DecodeName_nid_no_patch(issuer.content)) != nullptr &&
              Next(body, IntegerTag, serial) && (value->serial = NewInteger(serial.encoded)) != nullptr;
    if (ok && !body.empty()) {
        PutError(SequenceLengthMismatch);
        ok = false;
    }
    if (ok) return value.release();
    return nullptr;
}

LibreSsl3Pkcs7RecipInfo* DecodeRecipInfo(std::span<const unsigned char>& input) {
    Tlv sequence;
    if (!Next(input, SequenceTag, sequence)) return nullptr;
    std::span<const unsigned char> body = sequence.content;
    std::unique_ptr<LibreSsl3Pkcs7RecipInfo, decltype(&FreeRecipInfo)> info(
        static_cast<LibreSsl3Pkcs7RecipInfo*>(calloc_nid_postfix(1, sizeof(LibreSsl3Pkcs7RecipInfo))), FreeRecipInfo);
    if (!info) {
        PutError(MallocFailure);
        return nullptr;
    }
    Tlv version;
    Tlv key;
    bool ok = Next(body, IntegerTag, version) && (info->version = NewInteger(version.encoded)) != nullptr &&
              (info->issuerAndSerial = DecodeIssuerAndSerial(body)) != nullptr &&
              (info->keyEncAlgor = DecodeAlgor_nid_no_patch(body)) != nullptr && Next(body, OctetStringTag, key) &&
              (info->encKey = NewString(OctetStringType, key.content)) != nullptr;
    if (ok && !body.empty()) {
        PutError(SequenceLengthMismatch);
        ok = false;
    }
    if (ok) return info.release();
    return nullptr;
}

LibreSsl3Pkcs7EncContent* DecodeEncContent(std::span<const unsigned char>& input) {
    Tlv sequence;
    if (!Next(input, SequenceTag, sequence)) return nullptr;
    std::span<const unsigned char> body = sequence.content;
    auto* data = static_cast<LibreSsl3Pkcs7EncContent*>(calloc_nid_postfix(1, sizeof(LibreSsl3Pkcs7EncContent)));
    if (!data) {
        PutError(MallocFailure);
        return nullptr;
    }
    try {
        Tlv object;
        Tlv encrypted;
        bool ok = Next(body, ObjectTag, object) && (data->contentType = NewObject(object.content)) != nullptr &&
                  (data->algorithm = DecodeAlgor_nid_no_patch(body)) != nullptr;
        if (ok && Peek(body, ContextTag0))
            NotImplemented_nid_no_patch("d2i_PKCS7: constructed OCTET STRING");
        if (ok && Peek(body, EncDataTag))
            ok = ReadTlv(body, encrypted) && (data->encData = NewString(OctetStringType, encrypted.content)) != nullptr;
        if (ok && !body.empty()) {
            PutError(SequenceLengthMismatch);
            ok = false;
        }
        if (ok) return data;
        FreeEncContent(data);
        return nullptr;
    } catch (...) {
        FreeEncContent(data);
        throw;
    }
}

LibreSsl3Pkcs7SignerInfo* DecodeSignerInfo(std::span<const unsigned char>& input) {
    Tlv sequence;
    if (!Next(input, SequenceTag, sequence)) return nullptr;
    std::span<const unsigned char> body = sequence.content;
    std::unique_ptr<LibreSsl3Pkcs7SignerInfo, decltype(&FreeSignerInfo)> info(
        static_cast<LibreSsl3Pkcs7SignerInfo*>(calloc_nid_postfix(1, sizeof(LibreSsl3Pkcs7SignerInfo))), FreeSignerInfo);
    if (!info) {
        PutError(MallocFailure);
        return nullptr;
    }
    Tlv version;
    Tlv attributes;
    Tlv digest;
    bool ok = Next(body, IntegerTag, version) && (info->version = NewInteger(version.encoded)) != nullptr &&
              (info->issuerAndSerial = DecodeIssuerAndSerial(body)) != nullptr &&
              (info->digestAlg = DecodeAlgor_nid_no_patch(body)) != nullptr;
    if (ok && Peek(body, ContextTag0))
        ok = ReadTlv(body, attributes) && (info->authAttr = DecodeAttributes(attributes.content)) != nullptr;
    ok = ok && (info->digestEncAlg = DecodeAlgor_nid_no_patch(body)) != nullptr && Next(body, OctetStringTag, digest) &&
         (info->encDigest = NewString(OctetStringType, digest.content)) != nullptr;
    if (ok && Peek(body, ContextTag1))
        ok = ReadTlv(body, attributes) && (info->unauthAttr = DecodeAttributes(attributes.content)) != nullptr;
    if (ok && !body.empty()) {
        PutError(SequenceLengthMismatch);
        ok = false;
    }
    if (ok) return info.release();
    return nullptr;
}

LibreSsl3X509Crl* DecodeCrl(std::span<const unsigned char>& input) {
    const unsigned char* cursor = input.data();
    LibreSsl3X509Crl* crl = d2i_X509_CRL_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(input.size()));
    if (crl) input = input.subspan(static_cast<std::size_t>(cursor - input.data()));
    return crl;
}

LibreSsl3Pkcs7Envelope* DecodeEnvelope(std::span<const unsigned char>& input) {
    Tlv sequence;
    if (!Next(input, SequenceTag, sequence)) return nullptr;
    std::span<const unsigned char> body = sequence.content;
    auto* data = static_cast<LibreSsl3Pkcs7Envelope*>(calloc_nid_postfix(1, sizeof(LibreSsl3Pkcs7Envelope)));
    if (!data) {
        PutError(MallocFailure);
        return nullptr;
    }
    try {
        Tlv version;
        Tlv list;
        bool ok = Next(body, IntegerTag, version) && (data->version = NewInteger(version.encoded)) != nullptr &&
                  Next(body, SetTag, list) &&
                  (data->recipientInfo = DecodeList<LibreSsl3Pkcs7RecipInfo>(list.content, DecodeRecipInfo, FreeRecipInfo)) != nullptr &&
                  (data->encData = DecodeEncContent(body)) != nullptr;
        if (ok && !body.empty()) {
            PutError(SequenceLengthMismatch);
            ok = false;
        }
        if (ok) return data;
        FreeEnvelope(data);
        return nullptr;
    } catch (...) {
        FreeEnvelope(data);
        throw;
    }
}

LibreSsl3Pkcs7SignEnvelope* DecodeSignEnvelope(std::span<const unsigned char>& input) {
    Tlv sequence;
    if (!Next(input, SequenceTag, sequence)) return nullptr;
    std::span<const unsigned char> body = sequence.content;
    auto* data = static_cast<LibreSsl3Pkcs7SignEnvelope*>(calloc_nid_postfix(1, sizeof(LibreSsl3Pkcs7SignEnvelope)));
    if (!data) {
        PutError(MallocFailure);
        return nullptr;
    }
    try {
        Tlv version;
        Tlv list;
        bool ok = Next(body, IntegerTag, version) && (data->version = NewInteger(version.encoded)) != nullptr &&
                  Next(body, SetTag, list) &&
                  (data->recipientInfo = DecodeList<LibreSsl3Pkcs7RecipInfo>(list.content, DecodeRecipInfo, FreeRecipInfo)) != nullptr &&
                  Next(body, SetTag, list) &&
                  (data->mdAlgs = DecodeList<LibreSsl3X509Algor>(list.content, DecodeAlgor_nid_no_patch, FreeAlgorElement)) != nullptr &&
                  (data->encData = DecodeEncContent(body)) != nullptr;
        if (ok && Peek(body, ContextTag0))
            ok = ReadTlv(body, list) &&
                 (data->cert = DecodeList<LibreSsl3Certificate>(list.content, DecodeCertificate_nid_no_patch, FreeCertificateElement)) != nullptr;
        if (ok && Peek(body, ContextTag1))
            ok = ReadTlv(body, list) && (data->crl = DecodeList<LibreSsl3X509Crl>(list.content, DecodeCrl, FreeCrlElement)) != nullptr;
        ok = ok && Next(body, SetTag, list) &&
             (data->signerInfo = DecodeList<LibreSsl3Pkcs7SignerInfo>(list.content, DecodeSignerInfo, FreeSignerInfo)) != nullptr;
        if (ok && !body.empty()) {
            PutError(SequenceLengthMismatch);
            ok = false;
        }
        if (ok) return data;
        FreeSignEnvelope(data);
        return nullptr;
    } catch (...) {
        FreeSignEnvelope(data);
        throw;
    }
}

LibreSsl3Pkcs7* DecodePkcs7(std::span<const unsigned char>& input, int depth);

LibreSsl3Pkcs7Signed* DecodeSigned(std::span<const unsigned char>& input, int depth) {
    if (depth > MaxNesting) {
        PutError(NestedTooDeep);
        return nullptr;
    }
    Tlv sequence;
    if (!Next(input, SequenceTag, sequence)) return nullptr;
    std::span<const unsigned char> body = sequence.content;
    std::unique_ptr<LibreSsl3Pkcs7Signed, decltype(&FreeSigned)> data(
        static_cast<LibreSsl3Pkcs7Signed*>(calloc_nid_postfix(1, sizeof(LibreSsl3Pkcs7Signed))), FreeSigned);
    if (!data) {
        PutError(MallocFailure);
        return nullptr;
    }
    Tlv version;
    Tlv list;
    bool ok = Next(body, IntegerTag, version) && (data->version = NewInteger(version.encoded)) != nullptr &&
              Next(body, SetTag, list) &&
              (data->mdAlgs = DecodeList<LibreSsl3X509Algor>(list.content, DecodeAlgor_nid_no_patch, FreeAlgorElement)) != nullptr &&
              (data->contents = DecodePkcs7(body, depth + 1)) != nullptr;
    if (ok && Peek(body, ContextTag0))
        ok = ReadTlv(body, list) &&
             (data->cert = DecodeList<LibreSsl3Certificate>(list.content, DecodeCertificate_nid_no_patch, FreeCertificateElement)) != nullptr;
    if (ok && Peek(body, ContextTag1))
        ok = ReadTlv(body, list) && (data->crl = DecodeList<LibreSsl3X509Crl>(list.content, DecodeCrl, FreeCrlElement)) != nullptr;
    ok = ok && Next(body, SetTag, list) &&
         (data->signerInfo = DecodeList<LibreSsl3Pkcs7SignerInfo>(list.content, DecodeSignerInfo, FreeSignerInfo)) != nullptr;
    if (ok && !body.empty()) {
        PutError(SequenceLengthMismatch);
        ok = false;
    }
    if (ok) return data.release();
    return nullptr;
}

LibreSsl3Pkcs7Encrypt* DecodeEncrypted(std::span<const unsigned char>& input, int depth) {
    if (depth > MaxNesting) {
        PutError(NestedTooDeep);
        return nullptr;
    }
    Tlv sequence;
    if (!Next(input, SequenceTag, sequence)) return nullptr;
    std::span<const unsigned char> body = sequence.content;
    auto* data = static_cast<LibreSsl3Pkcs7Encrypt*>(calloc_nid_postfix(1, sizeof(LibreSsl3Pkcs7Encrypt)));
    if (!data) {
        PutError(MallocFailure);
        return nullptr;
    }
    try {
        Tlv version;
        bool ok = Next(body, IntegerTag, version) && (data->version = NewInteger(version.encoded)) != nullptr &&
                  (data->encData = DecodeEncContent(body)) != nullptr;
        if (ok && !body.empty()) {
            PutError(SequenceLengthMismatch);
            ok = false;
        }
        if (ok) return data;
        FreeEncrypted(data);
        return nullptr;
    } catch (...) {
        FreeEncrypted(data);
        throw;
    }
}

LibreSsl3Pkcs7Digest* DecodeDigest(std::span<const unsigned char>& input, int depth) {
    if (depth > MaxNesting) {
        PutError(NestedTooDeep);
        return nullptr;
    }
    Tlv sequence;
    if (!Next(input, SequenceTag, sequence)) return nullptr;
    std::span<const unsigned char> body = sequence.content;
    std::unique_ptr<LibreSsl3Pkcs7Digest, decltype(&FreeDigest)> data(
        static_cast<LibreSsl3Pkcs7Digest*>(calloc_nid_postfix(1, sizeof(LibreSsl3Pkcs7Digest))), FreeDigest);
    if (!data) {
        PutError(MallocFailure);
        return nullptr;
    }
    Tlv version;
    Tlv digest;
    bool ok = Next(body, IntegerTag, version) && (data->version = NewInteger(version.encoded)) != nullptr &&
              (data->md = DecodeAlgor_nid_no_patch(body)) != nullptr &&
              (data->contents = DecodePkcs7(body, depth + 1)) != nullptr &&
              Next(body, OctetStringTag, digest) &&
              (data->digest = NewString(OctetStringType, digest.content)) != nullptr;
    if (ok && !body.empty()) {
        PutError(SequenceLengthMismatch);
        ok = false;
    }
    if (ok) return data.release();
    return nullptr;
}

void* DecodeContent(int type, std::span<const unsigned char> content, int depth) {
    if (type == SignedType) {
        LibreSsl3Pkcs7Signed* data = DecodeSigned(content, depth + 1);
        if (data && !content.empty()) {
            PutError(SequenceLengthMismatch);
            FreeSigned(data);
            return nullptr;
        }
        return data;
    }
    if (type == EnvelopedType) {
        LibreSsl3Pkcs7Envelope* data = DecodeEnvelope(content);
        if (data && !content.empty()) {
            PutError(SequenceLengthMismatch);
            FreeEnvelope(data);
            return nullptr;
        }
        return data;
    }
    if (type == SignedAndEnvelopedType) {
        LibreSsl3Pkcs7SignEnvelope* data = DecodeSignEnvelope(content);
        if (data && !content.empty()) {
            PutError(SequenceLengthMismatch);
            FreeSignEnvelope(data);
            return nullptr;
        }
        return data;
    }
    if (type == EncryptedType) {
        LibreSsl3Pkcs7Encrypt* data = DecodeEncrypted(content, depth + 1);
        if (data && !content.empty()) {
            PutError(SequenceLengthMismatch);
            FreeEncrypted(data);
            return nullptr;
        }
        return data;
    }
    if (type == DigestType) {
        LibreSsl3Pkcs7Digest* data = DecodeDigest(content, depth + 1);
        if (data && !content.empty()) {
            PutError(SequenceLengthMismatch);
            FreeDigest(data);
            return nullptr;
        }
        return data;
    }
    Tlv value;
    if (!ReadTlv(content, value)) return nullptr;
    if (!content.empty()) {
        PutError(SequenceLengthMismatch);
        return nullptr;
    }
    if (type == 0) return DecodeAny(value);
    if (type != DataType) NotImplemented_nid_no_patch("d2i_PKCS7: unsupported content");
    if (value.tag == (OctetStringTag | ConstructedFlag)) NotImplemented_nid_no_patch("d2i_PKCS7: constructed OCTET STRING");
    if (value.tag != OctetStringTag) {
        PutError(WrongTag);
        return nullptr;
    }
    return NewString(OctetStringType, value.content);
}

LibreSsl3Pkcs7* DecodePkcs7(std::span<const unsigned char>& input, int depth) {
    if (depth > MaxNesting) {
        PutError(NestedTooDeep);
        return nullptr;
    }
    Tlv sequence;
    if (!Next(input, SequenceTag, sequence)) return nullptr;
    std::span<const unsigned char> body = sequence.content;
    std::unique_ptr<LibreSsl3Pkcs7, decltype(&FreePkcs7)> pkcs7(
        static_cast<LibreSsl3Pkcs7*>(calloc_nid_postfix(1, sizeof(LibreSsl3Pkcs7))), FreePkcs7);
    if (!pkcs7) {
        PutError(MallocFailure);
        return nullptr;
    }
    Tlv object;
    bool ok = Next(body, ObjectTag, object) && (pkcs7->type = NewObject(object.content)) != nullptr;
    if (ok && !body.empty()) {
        Tlv content;
        ok = Next(body, ContextTag0, content) && (pkcs7->d = DecodeContent(ContentType(pkcs7->type), content.content, depth)) != nullptr;
    }
    if (ok && !body.empty()) {
        PutError(SequenceLengthMismatch);
        ok = false;
    }
    if (ok) return pkcs7.release();
    return nullptr;
}

}

extern "C" {

LibreSsl3Pkcs7* APS5_VABI d2i_PKCS7_nid_postfix(LibreSsl3Pkcs7** output, const unsigned char** input, std::int64_t length) {
    if (!input) throw std::invalid_argument(std::string(__func__) + ": null input");
    if (length < 0) return nullptr;
    const unsigned char* cursor = nullptr;
    int savedErrno = errno;
    const bool cursorReadable = GuestCopyIn_nid_no_patch(&cursor, input, sizeof(cursor));
    errno = savedErrno;
    if (!cursorReadable) throw std::invalid_argument("d2i_PKCS7: unreadable guest pointer");
    if (!cursor && length > 0) throw std::invalid_argument(std::string(__func__) + ": null input data");
    const std::size_t count = static_cast<std::size_t>(length);
    std::size_t extent = 0;
    if (count != 0) {
        extent = GuestDecodeExtent(cursor, count);
        if (!GuestReadable_nid_no_patch(cursor, extent))
            throw std::invalid_argument("d2i_PKCS7: unreadable guest pointer");
    }
    LibreSsl3Pkcs7* previous = nullptr;
    if (output) {
        savedErrno = errno;
        const bool outputReadable = GuestCopyIn_nid_no_patch(&previous, output, sizeof(previous));
        errno = savedErrno;
        if (!outputReadable) throw std::invalid_argument("d2i_PKCS7: unreadable guest pointer");
        savedErrno = errno;
        const bool outputWritable = GuestCopyOut_nid_no_patch(output, &previous, sizeof(previous));
        errno = savedErrno;
        if (!outputWritable) throw std::invalid_argument("d2i_PKCS7: unwritable guest pointer");
    }
    std::span<const unsigned char> remaining(cursor, extent);
    LibreSsl3Pkcs7* pkcs7 = DecodePkcs7(remaining, 1);
    if (!pkcs7) {
        if (output) {
            LibreSsl3Pkcs7* cleared = nullptr;
            try {
                savedErrno = errno;
                const bool clearedStored = GuestCopyOut_nid_no_patch(output, &cleared, sizeof(cleared));
                errno = savedErrno;
                if (!clearedStored) throw std::invalid_argument("d2i_PKCS7: unwritable guest pointer");
            } catch (...) {
                if (!RestoreOutput(output, previous))
                    throw std::runtime_error("d2i_PKCS7: the output slot could not be restored");
                throw;
            }
            FreePkcs7(previous);
        }
        return nullptr;
    }
    const unsigned char* advanced = cursor + (extent - remaining.size());
    if (output) {
        try {
            savedErrno = errno;
            const bool stored = GuestCopyOut_nid_no_patch(output, &pkcs7, sizeof(pkcs7));
            errno = savedErrno;
            if (!stored) throw std::invalid_argument("d2i_PKCS7: unwritable guest pointer");
            savedErrno = errno;
            const bool advancedStored = GuestCopyOut_nid_no_patch(input, &advanced, sizeof(advanced));
            errno = savedErrno;
            if (!advancedStored) throw std::invalid_argument("d2i_PKCS7: unwritable guest pointer");
        } catch (...) {
            const bool restored = RestoreOutput(output, previous);
            const bool cursorRestored = RestoreCursor(input, cursor);
            if (!restored) throw std::runtime_error("d2i_PKCS7: the output slot could not be restored");
            FreePkcs7(pkcs7);
            if (!cursorRestored) throw std::runtime_error("d2i_PKCS7: the input cursor could not be restored");
            throw;
        }
        FreePkcs7(previous);
    } else {
        try {
            savedErrno = errno;
            const bool advancedStored = GuestCopyOut_nid_no_patch(input, &advanced, sizeof(advanced));
            errno = savedErrno;
            if (!advancedStored) throw std::invalid_argument("d2i_PKCS7: unwritable guest pointer");
        } catch (...) {
            const bool cursorRestored = RestoreCursor(input, cursor);
            FreePkcs7(pkcs7);
            if (!cursorRestored) throw std::runtime_error("d2i_PKCS7: the input cursor could not be restored");
            throw;
        }
    }
    return pkcs7;
}

void APS5_VABI PKCS7_free_nid_postfix(LibreSsl3Pkcs7* pkcs7) {
    if (!pkcs7) return;
    LibreSsl3Pkcs7 header{};
    const bool readable = GuestCopyIn_nid_no_patch(&header, pkcs7, sizeof(header));
    if (!readable) throw std::invalid_argument(std::string(__func__) + ": unreadable PKCS7");
    FreePkcs7(pkcs7);
}

}
