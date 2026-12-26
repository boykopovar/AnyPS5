#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libSceLibreSsl3/include/Objects.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include <cerrno>
#include <cstddef>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>

namespace {

struct GuestFree {
    void operator()(unsigned char* text) const { free_nid_postfix(text); }
};

}

extern "C" {

int APS5_VABI X509_NAME_get_index_by_NID_nid_disambig1_nid_postfix(const LibreSslX509Name* name, int nid, int lastpos) {
    const LibreSslAsn1Object* object = LibreSsl3::ObjectByNid(nid);
    if (!object) return -2;
    return LibreSslX509NameIndex_nid_no_patch(name, object, lastpos, __func__);
}

int APS5_VABI X509_NAME_get_text_by_NID_nid_disambig1_nid_postfix(const LibreSslX509Name* name, int nid, char* buffer, int length) {
    const LibreSslAsn1Object* object = LibreSsl3::ObjectByNid(nid);
    if (!object) return -1;
    const int index = LibreSslX509NameIndex_nid_no_patch(name, object, -1, __func__);
    if (index < 0) return -1;
    auto* value = static_cast<Asn1String*>(X509_NAME_ENTRY_get_data_nid_postfix(X509_NAME_get_entry_nid_postfix(name, index)));
    unsigned char* converted = nullptr;
    const int textLength = ASN1_STRING_to_UTF8_nid_disambig1_nid_postfix(&converted, value);
    if (textLength < 0) return -1;
    const std::unique_ptr<unsigned char, GuestFree> text(converted);
    if (std::memchr(text.get(), 0, static_cast<std::size_t>(textLength))) return -1;
    if (buffer) {
        if (length <= 0 || textLength > length - 1) return -1;
        const int savedErrno = errno;
        const bool written = GuestCopyOut_nid_no_patch(buffer, text.get(), static_cast<std::size_t>(textLength) + 1);
        errno = savedErrno;
        if (!written) throw std::invalid_argument(std::string(__func__) + ": unwritable buffer");
    }
    return textLength;
}

}
