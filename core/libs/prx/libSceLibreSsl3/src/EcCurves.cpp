#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libSceLibreSsl3/include/Objects.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"

namespace {

constexpr int ErrorLibraryEc = 16;
constexpr int EcUnknownGroup = 129;

void PutUnknownGroup() {
    LibreSslPutError_nid_no_patch(ErrorLibraryEc, 0xfff, EcUnknownGroup, __FILE__, __LINE__);
}

}

extern "C" EcGroup* APS5_VABI EC_GROUP_new_by_curve_name_nid_disambig1_nid_postfix(int nid) {
    if (nid <= 0) return nullptr;
    if (LibreSsl3::IsNamedCurve(nid)) return LibreSslEcGroupNewByCurveName_nid_no_patch(nid);
    PutUnknownGroup();
    return nullptr;
}

extern "C" EcKey* APS5_VABI EC_KEY_new_by_curve_name_nid_disambig1_nid_postfix(int nid) {
    if (nid <= 0) return nullptr;
    if (LibreSsl3::IsNamedCurve(nid)) return LibreSslEcKeyNewByCurveName_nid_no_patch(nid);
    PutUnknownGroup();
    return nullptr;
}
