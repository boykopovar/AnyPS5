#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl/include/Ec.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libc/include/General.hpp"

#include <memory>
#include <new>

namespace {

constexpr int EcLibrary = 16;
constexpr int AnyFunction = 0xfff;
constexpr int ErrRPassedNullParameter = 67;
constexpr int EcRIncompatibleObjects = 101;

struct PointDeleter {
    void operator()(EcPoint* point) const {
        EC_POINT_free_nid_postfix(point);
    }
};

} // namespace

extern "C" {

EcPoint* APS5_VABI EC_POINT_dup_nid_postfix(const EcPoint* source, const EcGroup* group) {
    if (source == nullptr) return nullptr;
    if (group == nullptr) {
        LibreSslPutError_nid_no_patch(EcLibrary, AnyFunction, ErrRPassedNullParameter);
        return nullptr;
    }
    int sourceNid = 0;
    int groupNid = 0;
    if (!GuestCopyIn_nid_no_patch(&sourceNid, &source->curve.nid, sizeof(sourceNid)) ||
        !GuestCopyIn_nid_no_patch(&groupNid, &group->curve.nid, sizeof(groupNid)) ||
        !GuestReadable_nid_no_patch(source, sizeof(*source)))
        GuestFault_nid_no_patch("libSceLibreSsl3: unreadable EC_POINT or EC_GROUP");
    std::unique_ptr<EcPoint, PointDeleter> copy(EC_POINT_new_nid_postfix(group));
    if (!copy) return nullptr;
    if (sourceNid != groupNid) {
        LibreSslPutError_nid_no_patch(EcLibrary, AnyFunction, EcRIncompatibleObjects);
        return nullptr;
    }
    const int status = mbedtls_ecp_copy(&copy->point, &source->point);
    if (status == MBEDTLS_ERR_MPI_ALLOC_FAILED) throw std::bad_alloc();
    if (status != 0) return nullptr;
    return copy.release();
}

}
