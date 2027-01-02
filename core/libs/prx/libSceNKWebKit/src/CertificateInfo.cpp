#include "prx/libSceNKWebKit/src/Types.hpp"
#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

namespace NKWebKit {

void CertificateInfo::RequireEmptyChain(const void* certificateInfoRef, const char* function) {
    if (ProgramWebKitVersion() == WebKitVersion::V616) return;
    const auto* certificateInfo = CastOrNull<CertificateInfo>(certificateInfoRef, function);
    if (certificateInfo && certificateInfo->hasServerCertificates) NotImplemented_nid_no_patch((std::string(function) + ": the certificates of an https page").c_str());
}

}  // namespace NKWebKit

extern "C" {
const void* APS5_VABI WKCertificateInfoCreateWithCertficateChain(const void* certificateChainRef) {
    return nullptr;
}

int APS5_VABI WKCertificateInfoGetVerificationError(const void* certificateInfoRef) {
    return 0;
}

const void* APS5_VABI WKCertificateInfoCopyVerificationErrorDescription(const void* certificateInfoRef) {
    return nullptr;
}

std::size_t APS5_VABI WKCertificateInfoGetCertificateChainSize(const void* certificateInfoRef) {
    NKWebKit::CertificateInfo::RequireEmptyChain(certificateInfoRef, __func__);
    return 0;
}

const void* APS5_VABI WKCertificateInfoCopyCertificateAtIndex(const void* certificateInfoRef, std::size_t index) {
    NKWebKit::CertificateInfo::RequireEmptyChain(certificateInfoRef, __func__);
    return nullptr;
}

}
