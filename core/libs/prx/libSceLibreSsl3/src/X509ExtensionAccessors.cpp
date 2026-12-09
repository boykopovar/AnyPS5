#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>

namespace {

class PreservedErrno {
public:
    PreservedErrno() : saved(errno) {}
    ~PreservedErrno() { errno = saved; }

private:
    int saved;
};

LibreSsl3X509Extension CopyExtension(const LibreSsl3X509Extension* extension, const char* caller) {
    LibreSsl3X509Extension copy{};
    PreservedErrno guard;
    if (!GuestCopyIn_nid_no_patch(&copy, extension, sizeof(copy)))
        NotImplemented_nid_no_patch(caller);
    return copy;
}

}

extern "C" const LibreSslAsn1Object* APS5_VABI X509_EXTENSION_get_object_nid_disambig1_nid_postfix(
    const LibreSsl3X509Extension* extension) {
    if (!extension) return nullptr;
    return CopyExtension(extension, "X509_EXTENSION_get_object").object;
}

extern "C" Asn1String* APS5_VABI X509_EXTENSION_get_data_nid_disambig1_nid_postfix(
    const LibreSsl3X509Extension* extension) {
    if (!extension) return nullptr;
    return static_cast<Asn1String*>(CopyExtension(extension, "X509_EXTENSION_get_data").value);
}

extern "C" int APS5_VABI X509_EXTENSION_get_critical_nid_disambig1_nid_postfix(
    const LibreSsl3X509Extension* extension) {
    if (!extension) return 0;
    return CopyExtension(extension, "X509_EXTENSION_get_critical").critical > 0 ? 1 : 0;
}

APS5_EXPORT("Iv249kxxuiQ", X509_EXTENSION_get_object_nid_disambig1_nid_postfix);
APS5_EXPORT("li4G2knb-vI", X509_EXTENSION_get_data_nid_disambig1_nid_postfix);
APS5_EXPORT("w+aChZeGKxo", X509_EXTENSION_get_critical_nid_disambig1_nid_postfix);
