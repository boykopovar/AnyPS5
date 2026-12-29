#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libSceLibreSsl/include/OcspResponse.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>

namespace {

constexpr std::int32_t BitStringType = 3;
constexpr std::int64_t BitsLeftFlag = 0x08;
constexpr std::int64_t BitsLeftMask = 0x07;

void CopyGuestBytes(void* destination, const void* source, std::size_t length, const char* caller) {
    if (length == 0) return;
    if (!GuestCopyIn_nid_no_patch(destination, source, length)) NotImplemented_nid_no_patch(caller);
}

constexpr std::size_t ObjectNameLimit = 1 << 16;

constexpr std::int32_t ObjectDynamic = 0x01;
constexpr std::int32_t DynamicStrings = 0x04;
constexpr std::int32_t DynamicData = 0x08;

struct Buffer {
    std::size_t length;
    char* data;
    std::size_t capacity;
};

static_assert(sizeof(LibreSslStack) == 32);
static_assert(offsetof(LibreSslStack, data) == 8);
static_assert(sizeof(LibreSslX509NameEntry) == 24);
static_assert(offsetof(LibreSslX509NameEntry, value) == 8);
static_assert(sizeof(LibreSslX509Name) == 40);
static_assert(offsetof(LibreSslX509Name, bytes) == 16);
static_assert(offsetof(LibreSslX509Name, canonEnc) == 24);
static_assert(sizeof(Buffer) == 24);
static_assert(offsetof(Buffer, data) == 8);

Asn1String* DuplicateString(const Asn1String* source) {
    auto* copy = static_cast<Asn1String*>(calloc_nid_postfix(1, sizeof(Asn1String)));
    if (!copy) return nullptr;
    copy->type = source->type;
    if (source->length < 0) {
        free_nid_postfix(copy);
        throw std::invalid_argument("X509_NAME_dup: negative string length");
    }
    if (source->data) {
        const auto length = static_cast<std::size_t>(source->length);
        auto* data = static_cast<unsigned char*>(malloc_nid_postfix(length + 1));
        if (!data) {
            free_nid_postfix(copy);
            return nullptr;
        }
        data[length] = 0;
        copy->data = data;
        copy->length = source->length;
        try {
            CopyGuestBytes(data, source->data, length, "X509_NAME_dup: unreadable string data");
        } catch (...) {
            free_nid_postfix(data);
            free_nid_postfix(copy);
            throw;
        }
    }
    if (source->type == BitStringType) {
        auto length = static_cast<std::size_t>(copy->length);
        int unused = 0;
        if (source->flags & BitsLeftFlag) {
            if (length > 0) unused = static_cast<int>(source->flags & BitsLeftMask);
        } else {
            while (length > 0 && copy->data[length - 1] == 0) --length;
            if (length > 0) unused = std::countr_zero(static_cast<unsigned>(copy->data[length - 1]));
        }
        copy->length = static_cast<std::int32_t>(length);
        if (length > 0) copy->data[length - 1] &= static_cast<unsigned char>(0xff << unused);
        copy->flags = BitsLeftFlag | unused;
    }
    return copy;
}

char* DuplicateText(const char* source ) {
    std::string text;
    if (CopyGuestString_nid_no_patch(source, ObjectNameLimit, text) != 0)
        NotImplemented_nid_no_patch("X509_NAME_dup: unreadable object name");
    auto* copy = static_cast<char*>(malloc_nid_postfix(text.size() + 1));
    if (!copy) return nullptr;
    std::memcpy(copy, text.c_str(), text.size() + 1);
    return copy;
}

Asn1Object_nid_no_patch* DuplicateObject(const Asn1Object_nid_no_patch* source) {
    auto* copy = static_cast<Asn1Object_nid_no_patch*>(calloc_nid_postfix(1, sizeof(Asn1Object_nid_no_patch)));
    if (!copy) return nullptr;
    Asn1Object_nid_no_patch fields{};
    if (!GuestCopyIn_nid_no_patch(&fields, source, sizeof(fields))) {
        free_nid_postfix(copy);
        NotImplemented_nid_no_patch("X509_NAME_dup: unreadable object");
    }
    *copy = fields;
    copy->flags = ObjectDynamic;
    copy->data = nullptr;
    copy->length = 0;
    if (fields.length < 0) {
        ASN1_OBJECT_free_nid_postfix(copy);
        throw std::invalid_argument("X509_NAME_dup: negative object data length");
    }
    try {
        if (fields.flags & DynamicStrings) {
            copy->flags |= DynamicStrings;
            copy->shortName = nullptr;
            copy->longName = nullptr;
            if (fields.shortName) {
                copy->shortName = DuplicateText(fields.shortName);
                if (!copy->shortName) {
                    ASN1_OBJECT_free_nid_postfix(copy);
                    return nullptr;
                }
            }
            if (fields.longName) {
                copy->longName = DuplicateText(fields.longName);
                if (!copy->longName) {
                    ASN1_OBJECT_free_nid_postfix(copy);
                    return nullptr;
                }
            }
        }
        if (fields.length != 0) {
            auto* data = static_cast<unsigned char*>(malloc_nid_postfix(static_cast<std::size_t>(fields.length)));
            if (!data) {
                ASN1_OBJECT_free_nid_postfix(copy);
                return nullptr;
            }
            copy->data = data;
            copy->length = fields.length;
            copy->flags |= DynamicData;
            CopyGuestBytes(data, fields.data, static_cast<std::size_t>(fields.length),
                "X509_NAME_dup: unreadable object data");
        }
    } catch (...) {
        ASN1_OBJECT_free_nid_postfix(copy);
        throw;
    }
    return copy;
}

void FreeEntry(LibreSslX509NameEntry* entry) {
    if (!entry) return;
    ASN1_OCTET_STRING_free_nid_postfix(static_cast<Asn1String*>(entry->value));
    ASN1_OBJECT_free_nid_postfix(static_cast<Asn1Object_nid_no_patch*>(entry->object));
    free_nid_postfix(entry);
}

LibreSslX509NameEntry* DuplicateEntry(const LibreSslX509NameEntry* source) {
    auto* copy = static_cast<LibreSslX509NameEntry*>(calloc_nid_postfix(1, sizeof(LibreSslX509NameEntry)));
    if (!copy) return nullptr;
    try {
    copy->set = source->set;
    copy->size = source->size;
    if (source->object) {
        copy->object = DuplicateObject(static_cast<const Asn1Object_nid_no_patch*>(source->object));
        if (!copy->object) {
            free_nid_postfix(copy);
            return nullptr;
        }
    }
    if (source->value) {
        copy->value = DuplicateString(static_cast<const Asn1String*>(source->value));
        if (!copy->value) {
            FreeEntry(copy);
            return nullptr;
        }
    }
    return copy;
    } catch (...) {
        FreeEntry(copy);
        throw;
    }
}

LibreSslStack* DuplicateEntries(const LibreSslStack* source) {
    auto* copy = static_cast<LibreSslStack*>(calloc_nid_postfix(1, sizeof(LibreSslStack)));
    if (!copy) return nullptr;
    try {
    copy->sorted = source->sorted;
    copy->comp = source->comp;
    if (source->num < 0) {
        throw std::invalid_argument("X509_NAME_dup: negative entry count");
    }
    copy->num = source->num;
    copy->numAlloc = source->num < 4 ? 4 : source->num;
    if (source->num != 0 && !source->data) {
        throw std::invalid_argument("X509_NAME_dup: null entry array");
    }
    copy->data = static_cast<char**>(calloc_nid_postfix(static_cast<std::size_t>(copy->numAlloc), sizeof(char*)));
    if (!copy->data) {
        free_nid_postfix(copy);
        return nullptr;
    }
    for (int index = 0; index < source->num; ++index) {
        if (!source->data[index]) continue;
        auto* entry = DuplicateEntry(reinterpret_cast<const LibreSslX509NameEntry*>(source->data[index]));
        if (!entry) {
            for (int copied = 0; copied < index; ++copied)
                FreeEntry(reinterpret_cast<LibreSslX509NameEntry*>(copy->data[copied]));
            free_nid_postfix(copy->data);
            free_nid_postfix(copy);
            return nullptr;
        }
        copy->data[index] = reinterpret_cast<char*>(entry);
    }
    return copy;
    } catch (...) {
        if (copy->data) {
            for (int index = 0; index < copy->num; ++index)
                if (copy->data[index]) FreeEntry(reinterpret_cast<LibreSslX509NameEntry*>(copy->data[index]));
            free_nid_postfix(copy->data);
        }
        free_nid_postfix(copy);
        throw;
    }
}

Buffer* DuplicateBuffer(const Buffer* source) {
    auto* copy = static_cast<Buffer*>(calloc_nid_postfix(1, sizeof(Buffer)));
    if (!copy) return nullptr;
    if (!source->data) return copy;
    if (source->capacity < source->length || source->capacity == 0) {
        free_nid_postfix(copy);
        throw std::invalid_argument("X509_NAME_dup: invalid encoded name buffer");
    }
    auto* data = static_cast<char*>(calloc_nid_postfix(source->capacity, 1));
    if (!data) {
        free_nid_postfix(copy);
        return nullptr;
    }
    copy->data = data;
    copy->length = source->length;
    copy->capacity = source->capacity;
    try {
        CopyGuestBytes(data, source->data, static_cast<std::size_t>(source->length),
            "X509_NAME_dup: unreadable encoded name buffer");
    } catch (...) {
        free_nid_postfix(data);
        free_nid_postfix(copy);
        throw;
    }
    return copy;
}

LibreSslX509Name* DuplicateName(const LibreSslX509Name* source) {
    auto* copy = static_cast<LibreSslX509Name*>(calloc_nid_postfix(1, sizeof(LibreSslX509Name)));
    if (!copy) return nullptr;
    try {
    copy->modified = source->modified;
    if (source->canonEnc) {
        if (source->canonEnclen < 0) {
            throw std::invalid_argument("X509_NAME_dup: negative canonical encoding length");
        }
        if (source->canonEnclen != 0) {
            auto* canonical = static_cast<unsigned char*>(malloc_nid_postfix(static_cast<std::size_t>(source->canonEnclen)));
            if (!canonical) {
                X509_NAME_free_nid_no_patch(copy);
                return nullptr;
            }
            copy->canonEnc = canonical;
            copy->canonEnclen = source->canonEnclen;
            CopyGuestBytes(canonical, source->canonEnc, static_cast<std::size_t>(source->canonEnclen),
                "X509_NAME_dup: unreadable canonical encoding");
        }
    }
    if (source->entries) {
        copy->entries = DuplicateEntries(source->entries);
        if (!copy->entries) {
            X509_NAME_free_nid_no_patch(copy);
            return nullptr;
        }
    }
    if (source->bytes) {
        copy->bytes = DuplicateBuffer(static_cast<const Buffer*>(source->bytes));
        if (!copy->bytes) {
            X509_NAME_free_nid_no_patch(copy);
            return nullptr;
        }
    }
    if (copy->modified != 0) {
        if (!copy->bytes) {
            const Buffer empty{};
            copy->bytes = DuplicateBuffer(&empty);
            if (!copy->bytes) {
                X509_NAME_free_nid_no_patch(copy);
                return nullptr;
            }
        }
        if (!LibreSsl3ReencodeX509Name_nid_no_patch(copy)) {
            X509_NAME_free_nid_no_patch(copy);
            return nullptr;
        }
    }
    return copy;
    } catch (...) {
        X509_NAME_free_nid_no_patch(copy);
        throw;
    }
}

}

LibreSslX509NameEntry* X509_NAME_ENTRY_dup_nid_no_patch(const LibreSslX509NameEntry* entry) {
    if (!entry) return nullptr;
    return DuplicateEntry(entry);
}

extern "C" {

LibreSslX509Name* X509_NAME_dup_nid_no_patch(const LibreSslX509Name* name) {
    if (!name) return nullptr;
    return DuplicateName(name);
}

void X509_NAME_free_nid_no_patch(LibreSslX509Name* name) {
    LibreSslX509NameFree_nid_no_patch(name);
}

int APS5_VABI X509_set_issuer_name_nid_postfix(LibreSsl3Certificate* certificate, LibreSslX509Name* name) {
    if (!certificate) return 0;
    const LibreSsl3CertificateInfo* certInfo = nullptr;
    if (!GuestCopyIn_nid_no_patch(&certInfo, &certificate->certInfo, sizeof(certInfo))) GuestFault_nid_no_patch(__func__);
    if (!certInfo) return 0;
    auto* info = const_cast<LibreSsl3CertificateInfo*>(certInfo);
    auto* x509Info = reinterpret_cast<LibreSsl3X509CertInfo*>(info);
    const decltype(x509Info->encModified) modified = 1;
    if (!GuestCopyOut_nid_no_patch(&x509Info->encModified, &modified, sizeof(modified))) GuestFault_nid_no_patch(__func__);
    if (!name) return 0;
    void* previous = nullptr;
    if (!GuestCopyIn_nid_no_patch(&previous, &info->issuer, sizeof(previous))) GuestFault_nid_no_patch(__func__);
    if (previous == name) return 1;
    LibreSslX509Name localName{};
    if (!GuestCopyIn_nid_no_patch(&localName, name, sizeof(localName))) GuestFault_nid_no_patch(__func__);
    LibreSslX509Name* copy = nullptr;
    try {
        copy = DuplicateName(&localName);
    } catch (...) {
        return 0;
    }
    if (!copy) return 0;
    void* nextIssuer = copy;
    if (!GuestCopyOut_nid_no_patch(&info->issuer, &nextIssuer, sizeof(nextIssuer))) {
        X509_NAME_free_nid_no_patch(copy);
        GuestFault_nid_no_patch(__func__);
    }
    X509_NAME_free_nid_no_patch(static_cast<LibreSslX509Name*>(previous));
    return 1;
}

}
