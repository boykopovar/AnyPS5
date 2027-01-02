#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libSceLibcInternal/include/PendingExports.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace {

constexpr std::size_t MonetaryCategory = 3;

void APS5_VABI DestroyCharMoneyFacet(GuestLocale::Facet*) {}

void APS5_VABI DeleteCharMoneyFacet(GuestLocale::Facet* self) {
    if (self == nullptr) GuestFault_nid_no_patch(__func__);
    _ZdlPv_nid_no_patch(self);
}

void APS5_VABI RetainCharMoneyFacet(GuestLocale::Facet* self) {
    if (self == nullptr) GuestFault_nid_no_patch(__func__);
    std::atomic_ref<std::uint32_t>(self->references).fetch_add(1);
}

GuestLocale::Facet* APS5_VABI ReleaseCharMoneyFacet(GuestLocale::Facet* self) {
    if (self == nullptr) GuestFault_nid_no_patch(__func__);
    return std::atomic_ref<std::uint32_t>(self->references).fetch_sub(1) == 1 ? self : nullptr;
}

const GuestLocale::CharMoneyGetVtable g_charMoneyGetVtable{
    {DestroyCharMoneyFacet, DeleteCharMoneyFacet, RetainCharMoneyFacet, ReleaseCharMoneyFacet},
    LibcInternalCharMoneyGetLongDouble_nid_no_patch,
    LibcInternalCharMoneyGetString_nid_no_patch,
};

const GuestLocale::CharMoneyPutVtable g_charMoneyPutVtable{
    {DestroyCharMoneyFacet, DeleteCharMoneyFacet, RetainCharMoneyFacet, ReleaseCharMoneyFacet},
    LibcInternalCharMoneyPutLongDouble_nid_no_patch,
    LibcInternalCharMoneyPutString_nid_no_patch,
};

void Construct(GuestLocale::Facet* self, const GuestLocale::FacetVtable* vtable, std::size_t refs, const char* caller) {
    if (self == nullptr) GuestFault_nid_no_patch(caller);
    const GuestArena::HostWrite write(self, sizeof(GuestLocale::Facet));
    const GuestLocale::Facet value{vtable, static_cast<std::uint32_t>(refs), static_cast<std::uint32_t>(static_cast<std::uint64_t>(refs) >> 32)};
    if (!GuestCopyOut_nid_no_patch(self, &value, sizeof(value))) GuestFault_nid_no_patch(caller);
}

std::size_t GetCategory(GuestLocale::Facet** facet, const GuestLocale::FacetVtable* vtable, const char* caller) {
    if (facet == nullptr) return MonetaryCategory;
    GuestLocale::Facet* existing = nullptr;
    if (!GuestCopyIn_nid_no_patch(&existing, facet, sizeof(existing))) GuestFault_nid_no_patch(caller);
    if (existing != nullptr) return MonetaryCategory;
    auto* const object = static_cast<GuestLocale::Facet*>(_Znwm_nid_no_patch(sizeof(GuestLocale::Facet)));
    *object = {vtable, 0, 0};
    const GuestArena::HostWrite write(facet, sizeof(*facet));
    if (!GuestCopyOut_nid_no_patch(facet, &object, sizeof(object))) {
        _ZdlPv_nid_no_patch(object);
        GuestFault_nid_no_patch(caller);
    }
    return MonetaryCategory;
}

}

extern "C" {

void APS5_VABI _ZNSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC1ERKSt8_Locinfom_nid_postfix(GuestLocale::Facet* self, const GuestLocale::LocinfoStorage* info, std::size_t refs) {
    if (info == nullptr) GuestFault_nid_no_patch(__func__);
    Construct(self, &g_charMoneyGetVtable.facet, refs, __func__);
}

void APS5_VABI _ZNSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC1Em_nid_postfix(GuestLocale::Facet* self, std::size_t refs) {
    Construct(self, &g_charMoneyGetVtable.facet, refs, __func__);
}

void APS5_VABI _ZNSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC2ERKSt8_Locinfom_nid_postfix(GuestLocale::Facet* self, const GuestLocale::LocinfoStorage* info, std::size_t refs) {
    if (info == nullptr) GuestFault_nid_no_patch(__func__);
    Construct(self, &g_charMoneyGetVtable.facet, refs, __func__);
}

void APS5_VABI _ZNSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC2Em_nid_postfix(GuestLocale::Facet* self, std::size_t refs) {
    Construct(self, &g_charMoneyGetVtable.facet, refs, __func__);
}

std::size_t APS5_VABI _ZNSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_postfix(GuestLocale::Facet** facet, const GuestLocale::Implementation* const* locale) {
    return GetCategory(facet, &g_charMoneyGetVtable.facet, __func__);
}

void APS5_VABI _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEEC1ERKSt8_Locinfom_nid_postfix(GuestLocale::Facet* self, const GuestLocale::LocinfoStorage* info, std::size_t refs) {
    if (info == nullptr) GuestFault_nid_no_patch(__func__);
    Construct(self, &g_charMoneyPutVtable.facet, refs, __func__);
}

void APS5_VABI _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEEC1Em_nid_postfix(GuestLocale::Facet* self, std::size_t refs) {
    Construct(self, &g_charMoneyPutVtable.facet, refs, __func__);
}

void APS5_VABI _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEEC2ERKSt8_Locinfom_nid_postfix(GuestLocale::Facet* self, const GuestLocale::LocinfoStorage* info, std::size_t refs) {
    if (info == nullptr) GuestFault_nid_no_patch(__func__);
    Construct(self, &g_charMoneyPutVtable.facet, refs, __func__);
}

void APS5_VABI _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEEC2Em_nid_postfix(GuestLocale::Facet* self, std::size_t refs) {
    Construct(self, &g_charMoneyPutVtable.facet, refs, __func__);
}

std::size_t APS5_VABI _ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_postfix(GuestLocale::Facet** facet, const GuestLocale::Implementation* const* locale) {
    return GetCategory(facet, &g_charMoneyPutVtable.facet, __func__);
}

}
