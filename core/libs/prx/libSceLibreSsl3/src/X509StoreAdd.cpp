#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libSceLibreSsl/include/SslInternal.hpp"

extern "C" int APS5_VABI X509_STORE_add_cert_nid_disambig1_nid_postfix(LibreSslX509Store* store, LibreSslX509* certificate) {
    return LibreSslX509StoreAddCertificate_nid_no_patch(store, certificate);
}

extern "C" int APS5_VABI X509_STORE_add_crl_nid_disambig1_nid_postfix(LibreSslX509Store* store, LibreSslX509Crl* crl) {
    return LibreSslX509StoreAddCrl_nid_no_patch(store, crl);
}
