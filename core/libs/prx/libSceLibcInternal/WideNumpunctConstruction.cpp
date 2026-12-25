#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace {

struct ClassicLocinfo {
    explicit ClassicLocinfo(const char* name) { _ZNSt8_LocinfoC1EPKc_nid_postfix(&storage, name); }
    ~ClassicLocinfo() { _ZNSt8_LocinfoD1Ev_nid_postfix(&storage); }
    ClassicLocinfo(const ClassicLocinfo&) = delete;
    ClassicLocinfo& operator=(const ClassicLocinfo&) = delete;

    GuestLocale::LocinfoStorage storage;
};

char* CopyGrouping(const char* text) {
    const std::size_t count = std::strlen(text) + 1;
    auto* copy = static_cast<char*>(_Znam_nid_postfix(count));
    std::memcpy(copy, text, count);
    return copy;
}

std::uint16_t* CopyName(const char16_t* text) {
    std::size_t count = 1;
    while (text[count - 1] != 0) ++count;
    auto* copy = static_cast<std::uint16_t*>(_Znam_nid_postfix(count * sizeof(std::uint16_t)));
    std::memcpy(copy, text, count * sizeof(std::uint16_t));
    return copy;
}

std::uint16_t Widen(char character) {
    return static_cast<unsigned char>(character);
}

void InitWideNumpunct(GuestLocale::WideNumpunctFacet* self, const GuestLocale::LocinfoStorage* locinfo, bool isDefault, const char* function) {
    if (self == nullptr || locinfo == nullptr) GuestFault_nid_no_patch(function);
    const SonyLconv* conventions = localeconv_nid_postfix();
    self->grouping = nullptr;
    self->falsename = nullptr;
    self->truename = nullptr;
    try {
        self->grouping = CopyGrouping(isDefault ? "" : conventions->grouping);
        self->falsename = CopyName(u"false");
        self->truename = CopyName(u"true");
    } catch (...) {
        WideNumpunctDestroy_nid_no_patch(self);
        throw;
    }
    self->decimalPoint = isDefault ? u'.' : Widen(conventions->decimal_point[0]);
    self->thousandsSep = isDefault ? u',' : Widen(conventions->thousands_sep[0]);
}

void ConstructWideNumpunct(GuestLocale::WideNumpunctFacet* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t references, bool isDefault, const char* function) {
    if (self == nullptr || locinfo == nullptr) GuestFault_nid_no_patch(function);
    self->base.vtable = reinterpret_cast<const GuestLocale::FacetVtable*>(&_ZTVSt8numpunctIwE_nid_postfix[2]);
    self->base.references = static_cast<std::uint32_t>(references);
    self->base.reserved = static_cast<std::uint32_t>(static_cast<std::uint64_t>(references) >> 32);
    InitWideNumpunct(self, locinfo, isDefault, function);
}

void ConstructNamedWideNumpunct(GuestLocale::WideNumpunctFacet* self, const char* name, std::size_t references, bool isDefault, const char* function) {
    if (self == nullptr) GuestFault_nid_no_patch(function);
    const ClassicLocinfo locinfo(name);
    ConstructWideNumpunct(self, &locinfo.storage, references, isDefault, function);
}

void ConstructClassicWideNumpunct(GuestLocale::WideNumpunctFacet* self, std::size_t references, const char* function) {
    ConstructNamedWideNumpunct(self, "C", references, false, function);
    if (self->thousandsSep == 0) self->thousandsSep = u',';
}

}

extern "C" {

void APS5_VABI _ZNSt8numpunctIwE5_InitERKSt8_Locinfob_nid_postfix(GuestLocale::WideNumpunctFacet* self, const GuestLocale::LocinfoStorage* locinfo, bool isDefault) {
    InitWideNumpunct(self, locinfo, isDefault, __func__);
}

void APS5_VABI _ZNSt8numpunctIwEC1Em_nid_postfix(GuestLocale::WideNumpunctFacet* self, std::size_t references) {
    ConstructClassicWideNumpunct(self, references, __func__);
}

void APS5_VABI _ZNSt8numpunctIwEC1EPKcmb_nid_postfix(GuestLocale::WideNumpunctFacet* self, const char* name, std::size_t references, bool isDefault) {
    ConstructNamedWideNumpunct(self, name, references, isDefault, __func__);
}

void APS5_VABI _ZNSt8numpunctIwEC1ERKSt8_Locinfomb_nid_postfix(GuestLocale::WideNumpunctFacet* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t references, bool isDefault) {
    ConstructWideNumpunct(self, locinfo, references, isDefault, __func__);
}

void APS5_VABI _ZNSt8numpunctIwEC2Em_nid_postfix(GuestLocale::WideNumpunctFacet* self, std::size_t references) {
    ConstructClassicWideNumpunct(self, references, __func__);
}

void APS5_VABI _ZNSt8numpunctIwEC2EPKcmb_nid_postfix(GuestLocale::WideNumpunctFacet* self, const char* name, std::size_t references, bool isDefault) {
    ConstructNamedWideNumpunct(self, name, references, isDefault, __func__);
}

void APS5_VABI _ZNSt8numpunctIwEC2ERKSt8_Locinfomb_nid_postfix(GuestLocale::WideNumpunctFacet* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t references, bool isDefault) {
    ConstructWideNumpunct(self, locinfo, references, isDefault, __func__);
}

void APS5_VABI _ZNSt8numpunctIwED0Ev_nid_postfix(GuestLocale::WideNumpunctFacet* self) {
    WideNumpunctDelete_nid_no_patch(self);
}

void APS5_VABI _ZNSt8numpunctIwED1Ev_nid_postfix(GuestLocale::WideNumpunctFacet* self) {
    WideNumpunctDestroy_nid_no_patch(self);
}

void APS5_VABI _ZNSt8numpunctIwED2Ev_nid_postfix(GuestLocale::WideNumpunctFacet* self) {
    WideNumpunctDestroy_nid_no_patch(self);
}

}
