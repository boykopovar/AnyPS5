#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libSceLibreSsl3/include/Objects.hpp"
#include "prx/libc/include/General.hpp"

#include <cerrno>
#include <limits>
#include <stdexcept>
#include <string>

namespace {

template <typename Object, typename Field>
Field CopyFieldIn(const Object* object, Field Object::*field, const char* function) {
    Field value{};
    const bool ok = GuestCopyIn_nid_no_patch(&value, &(object->*field), sizeof(value));
    if (!ok) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    return value;
}

template <typename T>
T CopyIn(const T* source, const char* function) {
    T value{};
    if (!GuestCopyIn_nid_no_patch(&value, source, sizeof(value)))
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    return value;
}

const LibreSsl3CertificateInfo* CertificateInfo(const LibreSsl3Certificate* certificate, const char* function) {
    if (!certificate) throw std::invalid_argument(std::string(function) + ": null certificate");
    const auto* certInfo = CopyFieldIn(certificate, &LibreSsl3Certificate::certInfo, function);
    if (!certInfo) throw std::invalid_argument(std::string(function) + ": null certificate info");
    return certInfo;
}

} // namespace

extern "C" {

LibreSsl3X509Pubkey* APS5_VABI X509_get_X509_PUBKEY_nid_postfix(const LibreSsl3Certificate* certificate) {
    const auto* certInfo = CertificateInfo(certificate, __func__);
    return CopyFieldIn(certInfo, &LibreSsl3CertificateInfo::key, __func__);
}

int APS5_VABI X509_get_signature_nid_nid_postfix(const LibreSsl3Certificate* certificate) {
    if (!certificate) throw std::invalid_argument(std::string(__func__) + ": null certificate");
    const auto* const algorithm = CopyFieldIn(certificate, &LibreSsl3Certificate::sigAlg, __func__);
    if (!algorithm) throw std::invalid_argument(std::string(__func__) + ": null signature algorithm");
    return LibreSsl3::ObjectNid(static_cast<const LibreSslAsn1Object*>(CopyFieldIn(algorithm, &LibreSsl3X509Algor::algorithm, __func__)));
}

int APS5_VABI X509_get_ext_by_NID_nid_postfix(const LibreSsl3Certificate* certificate, int nid, int lastpos) {
    const auto* certInfo = CertificateInfo(certificate, __func__);
    const LibreSsl3Stack* extensions = CopyFieldIn(certInfo, &LibreSsl3CertificateInfo::extensions, __func__);
    const LibreSslAsn1Object* object = LibreSsl3::ObjectByNid(nid);
    if (!object) return -2;
    if (lastpos == std::numeric_limits<int>::max()) throw std::overflow_error(std::string(__func__) + ": last position overflows");
    int position = lastpos + 1;
    if (position < 0) position = 0;
    if (!extensions) return -1;
    const auto localStack = CopyIn(extensions, __func__);
    for (; position < localStack.num; ++position) {
        if (!localStack.data) throw std::invalid_argument(std::string(__func__) + ": null extension array");
        const auto* extension = reinterpret_cast<const LibreSsl3X509Extension*>(CopyIn(localStack.data + position, __func__));
        if (!extension) throw std::invalid_argument(std::string(__func__) + ": null extension");
        const auto* extensionObject = CopyFieldIn(extension, &LibreSsl3X509Extension::object, __func__);
        if (LibreSsl3::CompareObjects(extensionObject, object) == 0) return position;
    }
    return -1;
}

}
