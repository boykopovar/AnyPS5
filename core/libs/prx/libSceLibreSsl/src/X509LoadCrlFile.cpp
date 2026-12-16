#include "prx/libSceLibreSsl/libSceLibreSsl.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libSceLibreSsl/include/Bio.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libc/include/General.hpp"
#include "PemReadBio.hpp"

namespace {

constexpr int X509Library = 11;
constexpr int AnyFunction = 0xfff;
constexpr int SysLib = 2;
constexpr int PemLib = 9;
constexpr int BadFileType = 100;
constexpr int FileTypePem = 1;
constexpr int FileTypeAsn1 = 2;
constexpr int BioControlSetFilename = 108;
constexpr int BioClose = 0x01;
constexpr int BioFileRead = 0x02;

}

extern "C" {

int APS5_VABI X509_load_crl_file_nid_postfix(LibreSslX509Lookup* ctx, const char* file, int type) {
    if (file == nullptr) return 1;

    LibreSsl::Bio* input = BIO_new_nid_postfix(BIO_s_file_nid_postfix());
    if (input == nullptr) {
        LibreSslPutError_nid_no_patch(X509Library, AnyFunction, SysLib);
        return 0;
    }
    struct BioGuard {
        LibreSsl::Bio* bio;
        ~BioGuard() { BIO_free_nid_postfix(bio); }
    } guard{input};

    if (BIO_ctrl_nid_postfix(input, BioControlSetFilename, BioClose | BioFileRead, const_cast<char*>(file)) <= 0) {
        LibreSslPutError_nid_no_patch(X509Library, AnyFunction, SysLib);
        return 0;
    }

    if (type == FileTypePem) {
        LibreSsl::PemBuffers record;
        long length = 0;
        if (!LibreSsl::ReadPemBytes(input, "X509 CRL", record, length, __func__)) {
            LibreSslPutError_nid_no_patch(X509Library, AnyFunction, PemLib);
            return 0;
        }
        static_cast<void>(ctx);
        NotImplemented_nid_no_patch(__func__);
    }

    if (type == FileTypeAsn1) {
        static_cast<void>(ctx);
        NotImplemented_nid_no_patch(__func__);
    }

    LibreSslPutError_nid_no_patch(X509Library, AnyFunction, BadFileType);
    return 0;
}

}
