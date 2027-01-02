#include "prx/libSceLibreSsl3/include/Api.hpp"
#include <cstddef>
#include <stdexcept>
#include <string>
#include "prx/libc/include/General.hpp"

static_assert(sizeof(LibreSsl3Stack) == 32);
static_assert(offsetof(LibreSsl3Stack, data) == 8);
static_assert(sizeof(LibreSsl3ExtensionsCertInfo) == 104);
static_assert(offsetof(LibreSsl3ExtensionsCertInfo, extensions) == 72);
static_assert(sizeof(LibreSsl3ExtensionsX509) == 216);

namespace {

template <typename T>
T CopyIn(const T* source, const char* function) {
    T value{};
    if (!GuestCopyIn_nid_no_patch(&value, source, sizeof(value)))
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    return value;
}

const LibreSsl3Stack* Extensions(const LibreSsl3ExtensionsX509* certificate, const char* function) {
    if (!certificate) throw std::invalid_argument(std::string(function) + ": null certificate");
    const auto localCertificate = CopyIn(certificate, function);
    if (!localCertificate.certInfo) throw std::invalid_argument(std::string(function) + ": null certificate info");
    const auto localCertInfo = CopyIn(localCertificate.certInfo, function);
    return localCertInfo.extensions;
}

}

extern "C" {

const LibreSsl3Stack* APS5_VABI X509_get0_extensions_nid_postfix(const LibreSsl3ExtensionsX509* certificate) {
    return Extensions(certificate, __func__);
}

int APS5_VABI X509_get_ext_count_nid_postfix(const LibreSsl3ExtensionsX509* certificate) {
    const LibreSsl3Stack* extensions = Extensions(certificate, __func__);
    if (!extensions) return 0;
    return CopyIn(extensions, __func__).num;
}

void* APS5_VABI X509_get_ext_nid_postfix(const LibreSsl3ExtensionsX509* certificate, int loc) {
    const LibreSsl3Stack* extensions = Extensions(certificate, __func__);
    if (!extensions) return nullptr;
    const auto localStack = CopyIn(extensions, __func__);
    if (loc < 0 || loc >= localStack.num) return nullptr;
    if (!localStack.data) throw std::invalid_argument(std::string(__func__) + ": null extension array");
    return CopyIn(localStack.data + loc, __func__);
}

}
