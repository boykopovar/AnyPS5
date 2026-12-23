#include "prx/libSceLibcInternal/include/FacetReferences.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

extern "C" {

void APS5_VABI _ZNSt6locale5facet7_IncrefEv_nid_postfix(GuestLocale::Facet* self) {
    if (self == nullptr) GuestFault_nid_no_patch(__func__);
    auto* references = reinterpret_cast<std::uint32_t*>(reinterpret_cast<unsigned char*>(self) + offsetof(GuestLocale::Facet, references));
    const int savedErrno = errno;
    const GuestArena::HostWrite write(references, sizeof(*references));
    const bool writable = write.Open() && GuestWritable_nid_no_patch(references, sizeof(*references));
    errno = savedErrno;
    if (!writable) GuestFault_nid_no_patch(__func__);
    std::atomic_ref<std::uint32_t>(*references).fetch_add(1);
}

GuestLocale::Facet* APS5_VABI _ZNSt6locale5facet7_DecrefEv_nid_postfix(GuestLocale::Facet* self) {
    if (self == nullptr) GuestFault_nid_no_patch(__func__);
    auto* references = reinterpret_cast<std::uint32_t*>(reinterpret_cast<unsigned char*>(self) + offsetof(GuestLocale::Facet, references));
    const int savedErrno = errno;
    const GuestArena::HostWrite write(references, sizeof(*references));
    const bool writable = write.Open() && GuestWritable_nid_no_patch(references, sizeof(*references));
    errno = savedErrno;
    if (!writable) GuestFault_nid_no_patch(__func__);
    return std::atomic_ref<std::uint32_t>(*references).fetch_sub(1) == 1 ? self : nullptr;
}

}
