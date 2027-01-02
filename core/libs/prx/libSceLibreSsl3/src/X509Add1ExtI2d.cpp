#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl3/include/Objects.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libSceLibreSsl/include/OcspResponse.hpp"
#include "prx/libc/libc.hpp"
#include "prx/libc/include/General.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

constexpr int X509V3Library = 34;
constexpr int AnyFunction = 0xfff;
constexpr int MallocFailureReason = 65;
constexpr int ExtensionNotFoundReason = 102;
constexpr int UnsupportedOptionReason = 117;
constexpr int UnknownExtensionReason = 129;
constexpr int ErrorCreatingExtensionReason = 144;
constexpr int ExtensionExistsReason = 145;
constexpr int UnknownObjectPosition = -2;

constexpr int ObjectDynamic = 0x01;
constexpr int ObjectDynamicStrings = 0x04;
constexpr int ObjectDynamicData = 0x08;

constexpr std::int64_t BitsLeftFlag = 0x08;
constexpr int NegativeFlag = 0x100;

constexpr std::uint64_t OperationMask = 0x0f;
constexpr std::uint64_t DefaultOperation = 0;
constexpr std::uint64_t AppendOperation = 1;
constexpr std::uint64_t ReplaceOperation = 2;
constexpr std::uint64_t ReplaceExistingOperation = 3;
constexpr std::uint64_t KeepExistingOperation = 4;
constexpr std::uint64_t DeleteOperation = 5;
constexpr std::uint64_t SilentFlag = 0x10;

constexpr bool IsOperation(std::uint64_t operation) {
    switch (operation) {
    case DefaultOperation:
    case AppendOperation:
    case ReplaceOperation:
    case ReplaceExistingOperation:
    case KeepExistingOperation:
    case DeleteOperation:
        return true;
    }
    return false;
}

constexpr unsigned char BooleanTag = 1;
constexpr unsigned char IntegerTag = 2;
constexpr unsigned char BitStringTag = 3;
constexpr unsigned char OctetStringTag = 4;
constexpr unsigned char ObjectTag = 6;
constexpr unsigned char EnumeratedTag = 10;
constexpr unsigned char Ia5StringTag = 22;
constexpr unsigned char GeneralizedTimeTag = 24;
constexpr unsigned char SequenceTag = 0x30;
constexpr std::int32_t OctetStringType = 4;

constexpr unsigned char ContextPrimitive = 0x80;
constexpr unsigned char ContextConstructed = 0xa0;
constexpr int Rfc822NameType = 1;
constexpr int DnsNameType = 2;
constexpr int X400AddressType = 3;
constexpr int UriType = 6;
constexpr int IpAddressType = 7;
constexpr int RegisteredIdType = 8;

struct AuthorityKeyIdValue {
    const Asn1String* keyId;
    const LibreSslStack* issuer;
    const Asn1String* serial;
};

static_assert(sizeof(AuthorityKeyIdValue) == 24 && offsetof(AuthorityKeyIdValue, serial) == 16);

enum class Encoder {
    Unsupported,
    BitString,
    OctetString,
    Integer,
    Enumerated,
    Ia5String,
    GeneralizedTime,
    Object,
    OcspNonce,
    BasicConstraints,
    ExtendedKeyUsage,
    PrivateKeyUsagePeriod,
    GeneralNames,
    AuthorityKeyIdentifier,
    AccessDescriptions,
};

struct Method {
    int nid;
    Encoder encoder;
};

constexpr Method Methods[] = {
    {71, Encoder::BitString},
    {72, Encoder::Ia5String},
    {73, Encoder::Ia5String},
    {74, Encoder::Ia5String},
    {75, Encoder::Ia5String},
    {76, Encoder::Ia5String},
    {77, Encoder::Ia5String},
    {78, Encoder::Ia5String},
    {82, Encoder::OctetString},
    {83, Encoder::BitString},
    {84, Encoder::PrivateKeyUsagePeriod},
    {85, Encoder::GeneralNames},
    {86, Encoder::GeneralNames},
    {87, Encoder::BasicConstraints},
    {88, Encoder::Integer},
    {89, Encoder::Unsupported},
    {90, Encoder::AuthorityKeyIdentifier},
    {103, Encoder::Unsupported},
    {126, Encoder::ExtendedKeyUsage},
    {140, Encoder::Integer},
    {141, Encoder::Enumerated},
    {142, Encoder::GeneralizedTime},
    {143, Encoder::Unsupported},
    {177, Encoder::AccessDescriptions},
    {290, Encoder::Unsupported},
    {291, Encoder::Unsupported},
    {366, Encoder::OcspNonce},
    {367, Encoder::Unsupported},
    {368, Encoder::Unsupported},
    {369, Encoder::Unsupported},
    {370, Encoder::GeneralizedTime},
    {371, Encoder::Unsupported},
    {398, Encoder::AccessDescriptions},
    {401, Encoder::Unsupported},
    {430, Encoder::Object},
    {663, Encoder::Unsupported},
    {666, Encoder::Unsupported},
    {747, Encoder::Unsupported},
    {748, Encoder::Integer},
    {770, Encoder::Unsupported},
    {771, Encoder::Unsupported},
    {857, Encoder::Unsupported},
};

static_assert(sizeof(Methods) / sizeof(Methods[0]) == 42);

void PutError(int reason) {
    LibreSslPutError_nid_no_patch(X509V3Library, AnyFunction, reason);
}

const Method* FindMethod(int nid) {
    for (const Method& method : Methods) {
        if (method.nid == nid) return &method;
    }
    return nullptr;
}

const unsigned char* CheckedData(const void* data, int length) {
    if (length < 0) throw std::invalid_argument("X509_add1_ext_i2d: negative value length");
    if (length > 0 && !data) throw std::invalid_argument("X509_add1_ext_i2d: null value data");
    return static_cast<const unsigned char*>(data);
}

void AppendLength(std::vector<unsigned char>& output, std::size_t length) {
    if (length < 0x80) {
        output.push_back(static_cast<unsigned char>(length));
        return;
    }
    unsigned char bytes[sizeof(std::size_t)];
    std::size_t count = 0;
    for (std::size_t remaining = length; remaining != 0; remaining >>= 8)
        bytes[count++] = static_cast<unsigned char>(remaining & 0xff);
    output.push_back(static_cast<unsigned char>(0x80 | count));
    while (count != 0) output.push_back(bytes[--count]);
}

std::vector<unsigned char> Element(unsigned char tag, const std::vector<unsigned char>& content) {
    std::vector<unsigned char> output;
    output.reserve(content.size() + 1 + sizeof(std::size_t));
    output.push_back(tag);
    AppendLength(output, content.size());
    output.insert(output.end(), content.begin(), content.end());
    return output;
}

std::vector<unsigned char> StringContent(const Asn1String* string) {
    if (!string) throw std::invalid_argument("X509_add1_ext_i2d: null string value");
    const unsigned char* data = CheckedData(string->data, string->length);
    const std::size_t length = static_cast<std::size_t>(string->length);
    if (length == 0) return {};
    return std::vector<unsigned char>(data, data + length);
}

std::vector<unsigned char> BitStringContent(const Asn1String* string) {
    if (!string) throw std::invalid_argument("X509_add1_ext_i2d: null bit string value");
    const unsigned char* data = CheckedData(string->data, string->length);
    std::size_t length = static_cast<std::size_t>(string->length);
    int bits = 0;
    if (length > 0) {
        if ((string->flags & BitsLeftFlag) != 0) {
            bits = static_cast<int>(string->flags) & 0x07;
        } else {
            while (length > 0 && data[length - 1] == 0) --length;
            if (length > 0) {
                const unsigned char last = data[length - 1];
                if (last & 0x01) bits = 0;
                else if (last & 0x02) bits = 1;
                else if (last & 0x04) bits = 2;
                else if (last & 0x08) bits = 3;
                else if (last & 0x10) bits = 4;
                else if (last & 0x20) bits = 5;
                else if (last & 0x40) bits = 6;
                else bits = 7;
            }
        }
    }
    std::vector<unsigned char> content(length + 1);
    content[0] = static_cast<unsigned char>(bits);
    if (length != 0) {
        std::memcpy(content.data() + 1, data, length);
        content[length] &= static_cast<unsigned char>(0xffu << bits);
    }
    return content;
}

std::vector<unsigned char> IntegerContent(const Asn1String* string) {
    if (!string) throw std::invalid_argument("X509_add1_ext_i2d: null integer value");
    const unsigned char* data = CheckedData(string->data, string->length);
    const std::size_t length = static_cast<std::size_t>(string->length);
    const bool negative = (string->type & NegativeFlag) != 0;
    std::vector<unsigned char> content;
    if (length == 0) {
        content.push_back(0);
        return content;
    }
    bool pad = false;
    unsigned char padByte = 0;
    if (!negative) {
        if (data[0] > 127) {
            pad = true;
            padByte = 0;
        }
    } else if (data[0] > 128) {
        pad = true;
        padByte = 0xff;
    } else if (data[0] == 128) {
        for (std::size_t index = 1; index < length; ++index) {
            if (data[index] != 0) {
                pad = true;
                padByte = 0xff;
                break;
            }
        }
    }
    if (!negative) {
        if (pad) content.push_back(padByte);
        content.insert(content.end(), data, data + length);
        return content;
    }
    content.assign(length + (pad ? 1 : 0), 0);
    if (pad) content[0] = padByte;
    std::size_t position = content.size();
    std::size_t index = length;
    while (index > 0 && data[index - 1] == 0) {
        content[--position] = 0;
        --index;
    }
    if (index == 0) {
        content.assign(1, 0);
        return content;
    }
    content[--position] = static_cast<unsigned char>((data[index - 1] ^ 0xff) + 1);
    --index;
    while (index > 0) {
        content[--position] = static_cast<unsigned char>(data[index - 1] ^ 0xff);
        --index;
    }
    return content;
}

std::vector<unsigned char> ObjectContent(const LibreSslAsn1Object* object) {
    if (!object) throw std::invalid_argument("X509_add1_ext_i2d: null object value");
    const unsigned char* data = CheckedData(object->data, object->length);
    const std::size_t length = static_cast<std::size_t>(object->length);
    if (length == 0) return {};
    return std::vector<unsigned char>(data, data + length);
}

std::vector<unsigned char> BasicConstraintsValue(const LibreSslBasicConstraints* constraints) {
    if (!constraints) throw std::invalid_argument("X509_add1_ext_i2d: null basic constraints value");
    std::vector<unsigned char> content;
    if (constraints->ca != -1 && constraints->ca != 0) {
        const auto boolean = Element(BooleanTag, {static_cast<unsigned char>(constraints->ca)});
        content.insert(content.end(), boolean.begin(), boolean.end());
    }
    if (constraints->pathLength) {
        const auto pathLength = Element(IntegerTag, IntegerContent(constraints->pathLength));
        content.insert(content.end(), pathLength.begin(), pathLength.end());
    }
    return Element(SequenceTag, content);
}

std::vector<unsigned char> ExtendedKeyUsageValue(const LibreSslStack* usages) {
    if (!usages || usages->num < 0 || (usages->num > 0 && !usages->data))
        throw std::invalid_argument("X509_add1_ext_i2d: invalid extended key usage value");
    std::vector<unsigned char> content;
    for (int index = 0; index < usages->num; ++index) {
        const auto* object = reinterpret_cast<const LibreSslAsn1Object*>(usages->data[index]);
        const auto encoded = Element(ObjectTag, ObjectContent(object));
        content.insert(content.end(), encoded.begin(), encoded.end());
    }
    return Element(SequenceTag, content);
}

std::vector<unsigned char> PrivateKeyUsagePeriodValue(const LibreSslPrivateKeyUsagePeriod* period) {
    if (!period) throw std::invalid_argument("X509_add1_ext_i2d: null private key usage period value");
    std::vector<unsigned char> content;
    if (period->notBefore) {
        const auto notBefore = Element(0x80, StringContent(period->notBefore));
        content.insert(content.end(), notBefore.begin(), notBefore.end());
    }
    if (period->notAfter) {
        const auto notAfter = Element(0x81, StringContent(period->notAfter));
        content.insert(content.end(), notAfter.begin(), notAfter.end());
    }
    return Element(SequenceTag, content);
}

std::vector<unsigned char> GeneralNameElement(const LibreSslGeneralName* name) {
    if (!name) throw std::invalid_argument("X509_add1_ext_i2d: null general name");
    const auto tag = static_cast<unsigned char>(ContextPrimitive | name->type);
    switch (name->type) {
    case Rfc822NameType:
    case DnsNameType:
    case UriType:
    case IpAddressType:
        return Element(tag, StringContent(static_cast<const Asn1String*>(name->value)));
    case RegisteredIdType:
        return Element(tag, ObjectContent(static_cast<const LibreSslAsn1Object*>(name->value)));
    case X400AddressType:
        return StringContent(static_cast<const Asn1String*>(name->value));
    }
    NotImplemented_nid_no_patch("X509_add1_ext_i2d: otherName, directoryName and ediPartyName");
}

std::vector<unsigned char> GeneralNamesContent(const LibreSslStack* names) {
    if (!names || names->num < 0 || (names->num > 0 && !names->data))
        throw std::invalid_argument("X509_add1_ext_i2d: invalid general names value");
    std::vector<unsigned char> content;
    for (int index = 0; index < names->num; ++index) {
        const auto encoded = GeneralNameElement(reinterpret_cast<const LibreSslGeneralName*>(names->data[index]));
        content.insert(content.end(), encoded.begin(), encoded.end());
    }
    return content;
}

std::vector<unsigned char> AuthorityKeyIdentifierValue(const AuthorityKeyIdValue* identifier) {
    if (!identifier) throw std::invalid_argument("X509_add1_ext_i2d: null authority key identifier value");
    std::vector<unsigned char> content;
    const auto append = [&content](unsigned char tag, const std::vector<unsigned char>& field) {
        const auto encoded = Element(tag, field);
        content.insert(content.end(), encoded.begin(), encoded.end());
    };
    if (identifier->keyId) append(ContextPrimitive, StringContent(identifier->keyId));
    if (identifier->issuer) append(ContextConstructed | 1, GeneralNamesContent(identifier->issuer));
    if (identifier->serial) append(ContextPrimitive | 2, IntegerContent(identifier->serial));
    return Element(SequenceTag, content);
}

std::vector<unsigned char> AccessDescriptionsValue(const LibreSslStack* descriptions) {
    if (!descriptions || descriptions->num < 0 || (descriptions->num > 0 && !descriptions->data))
        throw std::invalid_argument("X509_add1_ext_i2d: invalid access descriptions value");
    std::vector<unsigned char> content;
    for (int index = 0; index < descriptions->num; ++index) {
        const auto* description = reinterpret_cast<const LibreSslAccessDescription*>(descriptions->data[index]);
        if (!description) throw std::invalid_argument("X509_add1_ext_i2d: null access description");
        auto fields = Element(ObjectTag, ObjectContent(description->method));
        const auto location = GeneralNameElement(description->location);
        fields.insert(fields.end(), location.begin(), location.end());
        const auto encoded = Element(SequenceTag, fields);
        content.insert(content.end(), encoded.begin(), encoded.end());
    }
    return Element(SequenceTag, content);
}

std::vector<unsigned char> EncodeValue(Encoder encoder, void* value) {
    switch (encoder) {
    case Encoder::BitString:
        return Element(BitStringTag, BitStringContent(static_cast<const Asn1String*>(value)));
    case Encoder::OctetString:
        return Element(OctetStringTag, StringContent(static_cast<const Asn1String*>(value)));
    case Encoder::Integer:
        return Element(IntegerTag, IntegerContent(static_cast<const Asn1String*>(value)));
    case Encoder::Enumerated:
        return Element(EnumeratedTag, IntegerContent(static_cast<const Asn1String*>(value)));
    case Encoder::Ia5String:
        return Element(Ia5StringTag, StringContent(static_cast<const Asn1String*>(value)));
    case Encoder::GeneralizedTime:
        return Element(GeneralizedTimeTag, StringContent(static_cast<const Asn1String*>(value)));
    case Encoder::Object:
        return Element(ObjectTag, ObjectContent(static_cast<const LibreSslAsn1Object*>(value)));
    case Encoder::OcspNonce:
        return StringContent(static_cast<const Asn1String*>(value));
    case Encoder::BasicConstraints:
        return BasicConstraintsValue(static_cast<const LibreSslBasicConstraints*>(value));
    case Encoder::ExtendedKeyUsage:
        return ExtendedKeyUsageValue(static_cast<const LibreSslStack*>(value));
    case Encoder::PrivateKeyUsagePeriod:
        return PrivateKeyUsagePeriodValue(static_cast<const LibreSslPrivateKeyUsagePeriod*>(value));
    case Encoder::GeneralNames:
        return Element(SequenceTag, GeneralNamesContent(static_cast<const LibreSslStack*>(value)));
    case Encoder::AuthorityKeyIdentifier:
        return AuthorityKeyIdentifierValue(static_cast<const AuthorityKeyIdValue*>(value));
    case Encoder::AccessDescriptions:
        return AccessDescriptionsValue(static_cast<const LibreSslStack*>(value));
    case Encoder::Unsupported:
        break;
    }
    throw std::invalid_argument("X509_add1_ext_i2d: unsupported extension encoder");
}

char* CopyText(const char* text) {
    const std::size_t length = std::strlen(text) + 1;
    auto* copy = static_cast<char*>(malloc_nid_postfix(length));
    if (!copy) return nullptr;
    std::memcpy(copy, text, length);
    return copy;
}

LibreSslAsn1Object* DuplicateObject(const LibreSslAsn1Object* source) {
    auto* copy = static_cast<LibreSslAsn1Object*>(calloc_nid_postfix(1, sizeof(LibreSslAsn1Object)));
    if (!copy) return nullptr;
    copy->shortName = source->shortName;
    copy->longName = source->longName;
    copy->nid = source->nid;
    copy->length = 0;
    copy->data = nullptr;
    copy->flags = ObjectDynamic;
    if ((source->flags & ObjectDynamicStrings) != 0) {
        char* shortName = source->shortName ? CopyText(source->shortName) : nullptr;
        char* longName = source->longName ? CopyText(source->longName) : nullptr;
        if ((source->shortName && !shortName) || (source->longName && !longName)) {
            free_nid_postfix(shortName);
            free_nid_postfix(longName);
            free_nid_postfix(copy);
            return nullptr;
        }
        copy->shortName = shortName;
        copy->longName = longName;
        copy->flags |= ObjectDynamicStrings;
    }
    if (source->data) {
        if (source->length < 0) {
            ASN1_OBJECT_free_nid_postfix(reinterpret_cast<Asn1Object_nid_no_patch*>(copy));
            throw std::invalid_argument("X509_add1_ext_i2d: negative object length");
        }
        if (source->length != 0) {
            auto* data = static_cast<unsigned char*>(malloc_nid_postfix(static_cast<std::size_t>(source->length)));
            if (!data) {
                ASN1_OBJECT_free_nid_postfix(reinterpret_cast<Asn1Object_nid_no_patch*>(copy));
                return nullptr;
            }
            std::memcpy(data, source->data, static_cast<std::size_t>(source->length));
            copy->data = data;
            copy->length = source->length;
        }
        copy->flags |= ObjectDynamicData;
    }
    return copy;
}

LibreSsl3X509Extension* NewExtension(const LibreSslAsn1Object* source, int crit,
                                     const std::vector<unsigned char>& encoded) {
    auto* object = DuplicateObject(source);
    if (!object) return nullptr;
    auto* extension = static_cast<LibreSsl3X509Extension*>(calloc_nid_postfix(1, sizeof(LibreSsl3X509Extension)));
    if (!extension) {
        ASN1_OBJECT_free_nid_postfix(reinterpret_cast<Asn1Object_nid_no_patch*>(const_cast<LibreSslAsn1Object*>(object)));
        return nullptr;
    }
    auto* value = static_cast<Asn1String*>(calloc_nid_postfix(1, sizeof(Asn1String)));
    if (!value) {
        ASN1_OBJECT_free_nid_postfix(reinterpret_cast<Asn1Object_nid_no_patch*>(const_cast<LibreSslAsn1Object*>(object)));
        free_nid_postfix(extension);
        return nullptr;
    }
    auto* data = static_cast<unsigned char*>(calloc_nid_postfix(encoded.size() + 1, 1));
    if (!data) {
        ASN1_OCTET_STRING_free_nid_postfix(value);
        ASN1_OBJECT_free_nid_postfix(reinterpret_cast<Asn1Object_nid_no_patch*>(const_cast<LibreSslAsn1Object*>(object)));
        free_nid_postfix(extension);
        return nullptr;
    }
    if (!encoded.empty()) std::memcpy(data, encoded.data(), encoded.size());
    value->length = static_cast<int>(encoded.size());
    value->type = OctetStringType;
    value->data = data;
    value->flags = 0;
    extension->object = object;
    extension->critical = crit ? 0xff : -1;
    extension->value = value;
    return extension;
}

template <typename T>
T ReadGuest(const T* source, const char* function) {
    T value{};
    const int savedErrno = errno;
    const bool ok = source && GuestCopyIn_nid_no_patch(&value, source, sizeof(T));
    errno = savedErrno;
    if (!ok) GuestFault_nid_no_patch(function);
    return value;
}

template <typename T>
void WriteGuest(T* destination, const T& value, const char* function) {
    const int savedErrno = errno;
    const bool ok = destination && GuestCopyOut_nid_no_patch(destination, &value, sizeof(T));
    errno = savedErrno;
    if (!ok) GuestFault_nid_no_patch(function);
}

LibreSslStack* StackOf(LibreSsl3ExtensionsX509* certificate, const char* function) {
    auto* info = const_cast<LibreSsl3ExtensionsCertInfo*>(ReadGuest(
        reinterpret_cast<const LibreSsl3ExtensionsCertInfo* const*>(reinterpret_cast<const std::byte*>(certificate) + offsetof(LibreSsl3ExtensionsX509, certInfo)), function));
    auto* stack = reinterpret_cast<LibreSslStack*>(const_cast<LibreSsl3Stack*>(ReadGuest(
        reinterpret_cast<const LibreSsl3Stack* const*>(reinterpret_cast<const std::byte*>(info) + offsetof(LibreSsl3ExtensionsCertInfo, extensions)), function)));
    if (stack && ReadGuest(&stack->num, function) < 0) throw std::invalid_argument("X509_add1_ext_i2d: negative extension count");
    return stack;
}

bool RemoveExtensionAt(LibreSslStack* stack, int position, const char* function) {
    if (!stack) return false;
    const LibreSslStack local = ReadGuest(stack, function);
    if (!local.data || position < 0 || position >= local.num) return false;
    auto* removed = reinterpret_cast<LibreSsl3X509Extension*>(ReadGuest(local.data + position, function));
    if (position + 1 < local.num) {
        std::vector<char*> tail(static_cast<std::size_t>(local.num - position - 1));
        const int savedErrno = errno;
        const bool copiedIn = GuestCopyIn_nid_no_patch(tail.data(), local.data + position + 1, tail.size() * sizeof(char*));
        errno = savedErrno;
        if (!copiedIn) GuestFault_nid_no_patch(function);
        const int savedWriteErrno = errno;
        const bool copiedOut = GuestCopyOut_nid_no_patch(local.data + position, tail.data(), tail.size() * sizeof(char*));
        errno = savedWriteErrno;
        if (!copiedOut) GuestFault_nid_no_patch(function);
    }
    const int nextNum = local.num - 1;
    char* const nullEntry = nullptr;
    WriteGuest(&stack->num, nextNum, function);
    WriteGuest(local.data + nextNum, nullEntry, function);
    X509_EXTENSION_free_nid_postfix(removed);
    return true;
}

void MarkModified(LibreSsl3ExtensionsCertInfo* info, const char* function) {
    const int modified = 1;
    WriteGuest(reinterpret_cast<int*>(reinterpret_cast<std::byte*>(info) + offsetof(LibreSsl3X509CertInfo, encModified)), modified, function);
}

}

extern "C" {

int APS5_VABI X509_add1_ext_i2d_nid_postfix(LibreSsl3ExtensionsX509* certificate, int nid, void* value,
                                             int crit, std::uint64_t flags) {
    if (!certificate) throw std::invalid_argument(std::string(__func__) + ": null certificate");
    auto* info = const_cast<LibreSsl3ExtensionsCertInfo*>(ReadGuest(
        reinterpret_cast<const LibreSsl3ExtensionsCertInfo* const*>(reinterpret_cast<const std::byte*>(certificate) + offsetof(LibreSsl3ExtensionsX509, certInfo)), __func__));
    if (!info) throw std::invalid_argument(std::string(__func__) + ": null certificate info");

    LibreSslStack* stack = StackOf(certificate, __func__);
    const std::uint64_t operation = flags & OperationMask;
    if (!IsOperation(operation)) {
        if ((flags & SilentFlag) == 0) PutError(UnsupportedOptionReason);
        return -1;
    }
    int position = -1;
    if (operation != AppendOperation) {
        position = X509_get_ext_by_NID_nid_postfix(reinterpret_cast<const LibreSsl3Certificate*>(certificate), nid, -1);
        if (position == UnknownObjectPosition) {
            if ((flags & SilentFlag) == 0) PutError(UnknownExtensionReason);
            return 0;
        }
    }

    switch (operation) {
    case DefaultOperation:
        if (position >= 0) {
            if ((flags & SilentFlag) == 0) PutError(ExtensionExistsReason);
            return 0;
        }
        break;
    case AppendOperation:
        break;
    case ReplaceOperation:
        break;
    case ReplaceExistingOperation:
        if (position < 0) {
            if ((flags & SilentFlag) == 0) PutError(ExtensionNotFoundReason);
            return 0;
        }
        break;
    case KeepExistingOperation:
        if (position >= 0) return 1;
        break;
    case DeleteOperation:
        if (position < 0) {
            if ((flags & SilentFlag) == 0) PutError(ExtensionNotFoundReason);
            return 0;
        }
        if (!RemoveExtensionAt(stack, position, __func__)) return -1;
        MarkModified(info, __func__);
        return 1;
    }

    const Method* method = FindMethod(nid);
    if (!method) {
        PutError(UnknownExtensionReason);
        PutError(ErrorCreatingExtensionReason);
        return 0;
    }
    if (method->encoder == Encoder::Unsupported) NotImplemented_nid_no_patch(__func__);
    if (!value) {
        PutError(ErrorCreatingExtensionReason);
        return 0;
    }

    std::vector<unsigned char> encoded = EncodeValue(method->encoder, value);
    if (method->encoder == Encoder::OcspNonce && encoded.empty()) {
        PutError(MallocFailureReason);
        PutError(ErrorCreatingExtensionReason);
        return 0;
    }
    if (encoded.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        PutError(MallocFailureReason);
        PutError(ErrorCreatingExtensionReason);
        return 0;
    }

    const LibreSslAsn1Object* object = LibreSsl3::ObjectByNid(nid);
    if (!object) {
        PutError(MallocFailureReason);
        PutError(ErrorCreatingExtensionReason);
        return 0;
    }
    auto* extension = NewExtension(object, crit, encoded);
    if (!extension) {
        PutError(MallocFailureReason);
        PutError(ErrorCreatingExtensionReason);
        return 0;
    }

    if (position >= 0) {
        char** const data = ReadGuest(&stack->data, __func__);
        auto* replaced = reinterpret_cast<LibreSsl3X509Extension*>(ReadGuest(data + position, __func__));
        char* const nextEntry = reinterpret_cast<char*>(extension);
        WriteGuest(data + position, nextEntry, __func__);
        X509_EXTENSION_free_nid_postfix(replaced);
        MarkModified(info, __func__);
        return 1;
    }

    bool created = false;
    if (!stack) {
        stack = sk_new_nid_postfix(nullptr);
        if (!stack) {
            X509_EXTENSION_free_nid_postfix(extension);
            return -1;
        }
        const LibreSsl3Stack* const guestStack = reinterpret_cast<const LibreSsl3Stack*>(stack);
        WriteGuest(reinterpret_cast<const LibreSsl3Stack**>(reinterpret_cast<std::byte*>(info) + offsetof(LibreSsl3ExtensionsCertInfo, extensions)), guestStack, __func__);
        created = true;
    }
    if (!sk_push_nid_postfix(stack, extension)) {
        X509_EXTENSION_free_nid_postfix(extension);
        if (created) {
            sk_free_nid_postfix(stack);
            const LibreSsl3Stack* const nullStack = nullptr;
            WriteGuest(reinterpret_cast<const LibreSsl3Stack**>(reinterpret_cast<std::byte*>(info) + offsetof(LibreSsl3ExtensionsCertInfo, extensions)), nullStack, __func__);
        }
        return -1;
    }
    MarkModified(info, __func__);
    return 1;
}

}
