#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libSceLibcInternal/include/Moneypunct.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "SceTypes.hpp"
#include <atomic>
#include <cerrno>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <stdexcept>

using GuestLocale::MoneyPattern;
using GuestLocale::MpunctFacet;

namespace {

constexpr std::size_t MonetaryCategory = 3;

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() { errno = saved; }
};

struct GuestWriteScope {
    ErrnoGuard savedErrno;
    GuestArena::HostWrite write;
    bool ok = false;

    GuestWriteScope(void* address, std::size_t size) : write(address, size) {
        ok = address != nullptr && write.Open() && GuestWritable_nid_no_patch(address, size);
    }
};

template<typename T>
bool CopyIn(const void* source, T& out) {
    if (source == nullptr) return false;
    const ErrnoGuard savedErrno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, sizeof(T));
    return GuestReadable_nid_no_patch(source, sizeof(T)) && GuestCopyIn_nid_no_patch(&out, source, sizeof(T));
}

template<typename T>
bool CopyOut(void* destination, const T& value) {
    const GuestWriteScope scope(destination, sizeof(T));
    return scope.ok && GuestCopyOut_nid_no_patch(destination, &value, sizeof(T));
}

template<typename Text> struct MpunctVtable {
    GuestLocale::FacetVtable facet;
    Text (APS5_VABI *decimalPoint)(const MpunctFacet<Text>* self);
    Text (APS5_VABI *thousandsSep)(const MpunctFacet<Text>* self);
    GuestLocale::String* (APS5_VABI *grouping)(GuestLocale::String* result, const MpunctFacet<Text>* self);
    GuestLocale::String* (APS5_VABI *currencySymbol)(GuestLocale::String* result, const MpunctFacet<Text>* self);
    GuestLocale::String* (APS5_VABI *positiveSign)(GuestLocale::String* result, const MpunctFacet<Text>* self);
    GuestLocale::String* (APS5_VABI *negativeSign)(GuestLocale::String* result, const MpunctFacet<Text>* self);
    int (APS5_VABI *fracDigits)(const MpunctFacet<Text>* self);
    MoneyPattern (APS5_VABI *positiveFormat)(const MpunctFacet<Text>* self);
    MoneyPattern (APS5_VABI *negativeFormat)(const MpunctFacet<Text>* self);
};

struct ScopedLocinfo {
    explicit ScopedLocinfo(const char* name) { _ZNSt8_LocinfoC1EPKc_nid_postfix(&storage, name); }
    ~ScopedLocinfo() { _ZNSt8_LocinfoD1Ev_nid_postfix(&storage); }
    ScopedLocinfo(const ScopedLocinfo&) = delete;
    ScopedLocinfo& operator=(const ScopedLocinfo&) = delete;

    GuestLocale::LocinfoStorage storage;
};

template<typename Text> Text* MakeMoneyString(const char* text) {
    const std::size_t count = std::strlen(text) + 1;
    auto* copy = static_cast<Text*>(_Znam_nid_no_patch(count * sizeof(Text)));
    if (copy == nullptr) throw std::bad_alloc();
    for (std::size_t i = 0; i < count; ++i) copy[i] = static_cast<Text>(static_cast<unsigned char>(text[i]));
    return copy;
}

MoneyPattern MakeMoneyPattern(bool international, unsigned sepBySpace, unsigned symbolPrecedes, unsigned signPosition) {
    static constexpr char patterns[] =
        "+v$x" "+v$x" "v$+x" "v+$x" "v$+x"
        "+$vx" "+$vx" "$v+x" "+$vx" "$+vx"
        "+v $" "+v $" "v $+" "v +$" "v $+"
        "+$ v" "+$ v" "$ v+" "+$ v" "$+ v"
        "+xv$" "+ v$" "v$ +" "v+ $" "v$ +"
        "+x$v" "+ $v" "$v +" "+ $v" "$ +v";
    const char* source = international || 2 < sepBySpace || 1 < symbolPrecedes || 4 < signPosition
        ? "$+xv"
        : patterns + signPosition * 4 + symbolPrecedes * 20 + sepBySpace * 40;
    MoneyPattern pattern;
    std::memcpy(pattern.field, source, sizeof(pattern.field));
    return pattern;
}

template<typename Text> void TidyMpunct(MpunctFacet<Text>* self) {
    _ZdaPv_nid_no_patch(const_cast<char*>(self->grouping));
    _ZdaPv_nid_no_patch(const_cast<Text*>(self->currency));
    _ZdaPv_nid_no_patch(const_cast<Text*>(self->positiveSign));
    _ZdaPv_nid_no_patch(const_cast<Text*>(self->negativeSign));
}

template<typename Text> void InitMpunct(MpunctFacet<Text>* self, const GuestLocale::LocinfoStorage* locinfo, bool isDefault) {
    if (self == nullptr) throw std::invalid_argument("_Mpunct::_Init: null object");
    if (locinfo == nullptr) throw std::invalid_argument("_Mpunct::_Init: null _Locinfo");
    const SonyLconv* conventions = localeconv_nid_no_patch();
    const auto* chars = reinterpret_cast<const unsigned char*>(conventions->chars);
    self->grouping = nullptr;
    self->currency = nullptr;
    self->positiveSign = nullptr;
    self->negativeSign = nullptr;
    try {
        self->grouping = MakeMoneyString<char>(conventions->monetary[3]);
        self->currency = MakeMoneyString<Text>(conventions->monetary[self->international ? 1 : 0]);
        self->positiveSign = MakeMoneyString<Text>(4 < chars[6] ? "" : conventions->monetary[6]);
        self->negativeSign = MakeMoneyString<Text>(4 < chars[3] ? "-" : conventions->monetary[5]);
    } catch (...) {
        TidyMpunct(self);
        throw;
    }
    self->decimalPoint = static_cast<Text>(static_cast<unsigned char>(conventions->monetary[2][0]));
    self->thousandsSep = static_cast<Text>(static_cast<unsigned char>(conventions->monetary[4][0]));
    const unsigned char digits = chars[self->international ? 7 : 0];
    self->fractionDigits = digits < CHAR_MAX ? digits : 0;
    self->positivePattern = MakeMoneyPattern(self->international, chars[5], chars[4], chars[6]);
    self->negativePattern = MakeMoneyPattern(self->international, chars[2], chars[1], chars[3]);
    if (isDefault) {
        std::memcpy(self->positivePattern.field, "$+xv", sizeof(self->positivePattern.field));
        std::memcpy(self->negativePattern.field, "$+xv", sizeof(self->negativePattern.field));
    }
}

template<typename Text> void APS5_VABI DestroyMpunct(GuestLocale::Facet* self) {
    if (self == nullptr) throw std::invalid_argument("_Mpunct destructor: null object");
    TidyMpunct(reinterpret_cast<MpunctFacet<Text>*>(self));
}

template<typename Text> void APS5_VABI DeleteMpunct(GuestLocale::Facet* self) {
    DestroyMpunct<Text>(self);
    _ZdlPv_nid_no_patch(self);
}

void APS5_VABI RetainMpunct(GuestLocale::Facet* self) {
    if (self == nullptr) throw std::invalid_argument("_Mpunct retain: null object");
    std::atomic_ref<std::uint32_t>(self->references).fetch_add(1);
}

GuestLocale::Facet* APS5_VABI ReleaseMpunct(GuestLocale::Facet* self) {
    if (self == nullptr) throw std::invalid_argument("_Mpunct release: null object");
    return std::atomic_ref<std::uint32_t>(self->references).fetch_sub(1) == 1 ? self : nullptr;
}

const MpunctVtable<char> g_charMpunctVtable{
    {DestroyMpunct<char>, DeleteMpunct<char>, RetainMpunct, ReleaseMpunct},
    _ZNKSt7_MpunctIcE16do_decimal_pointEv_nid_postfix,
    _ZNKSt7_MpunctIcE16do_thousands_sepEv_nid_postfix,
    _ZNKSt7_MpunctIcE11do_groupingEv_nid_postfix,
    _ZNKSt7_MpunctIcE14do_curr_symbolEv_nid_postfix,
    _ZNKSt7_MpunctIcE16do_positive_signEv_nid_postfix,
    _ZNKSt7_MpunctIcE16do_negative_signEv_nid_postfix,
    _ZNKSt7_MpunctIcE14do_frac_digitsEv_nid_postfix,
    _ZNKSt7_MpunctIcE13do_pos_formatEv_nid_postfix,
    _ZNKSt7_MpunctIcE13do_neg_formatEv_nid_postfix,
};

const MpunctVtable<std::uint16_t> g_wideMpunctVtable{
    {DestroyMpunct<std::uint16_t>, DeleteMpunct<std::uint16_t>, RetainMpunct, ReleaseMpunct},
    _ZNKSt7_MpunctIwE16do_decimal_pointEv_nid_postfix,
    _ZNKSt7_MpunctIwE16do_thousands_sepEv_nid_postfix,
    _ZNKSt7_MpunctIwE11do_groupingEv_nid_postfix,
    _ZNKSt7_MpunctIwE14do_curr_symbolEv_nid_postfix,
    _ZNKSt7_MpunctIwE16do_positive_signEv_nid_postfix,
    _ZNKSt7_MpunctIwE16do_negative_signEv_nid_postfix,
    _ZNKSt7_MpunctIwE14do_frac_digitsEv_nid_postfix,
    _ZNKSt7_MpunctIwE13do_pos_formatEv_nid_postfix,
    _ZNKSt7_MpunctIwE13do_neg_formatEv_nid_postfix,
};

const GuestLocale::FacetVtable* MpunctVtableFor(const MpunctFacet<char>*) {
    return &g_charMpunctVtable.facet;
}

const GuestLocale::FacetVtable* MpunctVtableFor(const MpunctFacet<std::uint16_t>*) {
    return &g_wideMpunctVtable.facet;
}

template<typename Text> void ConstructFromLocinfo(MpunctFacet<Text>* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t refs, bool international, bool isDefault) {
    if (self == nullptr) throw std::invalid_argument("_Mpunct constructor: null object");
    if (locinfo == nullptr) throw std::invalid_argument("_Mpunct constructor: null _Locinfo");
    self->base.vtable = MpunctVtableFor(self);
    self->base.references = static_cast<std::uint32_t>(refs);
    self->base.reserved = static_cast<std::uint32_t>(static_cast<std::uint64_t>(refs) >> 32);
    self->international = international;
    InitMpunct(self, locinfo, isDefault);
}

template<typename Text> void ConstructNamed(MpunctFacet<Text>* self, const char* name, std::size_t refs, bool international, bool isDefault) {
    if (self == nullptr) throw std::invalid_argument("_Mpunct constructor: null object");
    const ScopedLocinfo locinfo(name);
    ConstructFromLocinfo(self, &locinfo.storage, refs, international, isDefault);
}

template<typename Text, bool International> std::size_t GetcatMpunct(GuestLocale::Facet** facet, const GuestLocale::Implementation* const* locale, const char* nullLocaleMessage) {
    if (facet != nullptr) {
        GuestLocale::Facet* existing = nullptr;
        if (!CopyIn(facet, existing)) throw std::invalid_argument("moneypunct::_Getcat: unreadable facet pointer");
        if (existing == nullptr) {
            if (locale == nullptr) throw std::invalid_argument(nullLocaleMessage);
            const GuestLocale::Implementation* implementation = nullptr;
            if (!CopyIn(locale, implementation)) throw std::invalid_argument("moneypunct::_Getcat: unreadable locale pointer");
            const char* name = "";
            if (implementation != nullptr) {
                if (!CopyIn(&implementation->name, name)) throw std::invalid_argument("moneypunct::_Getcat: unreadable locale name");
                if (name == nullptr) name = "";
            }
            const GuestWriteScope facetWrite(facet, sizeof(*facet));
            if (!facetWrite.ok) throw std::invalid_argument("moneypunct::_Getcat: unwritable facet pointer");
            auto* object = static_cast<MpunctFacet<Text>*>(_Znwm_nid_no_patch(sizeof(MpunctFacet<Text>)));
            try {
                ConstructNamed(object, name, 0, International, true);
            } catch (...) {
                _ZdlPv_nid_no_patch(object);
                throw;
            }
            struct FacetGuard {
                MpunctFacet<Text>* object;
                ~FacetGuard() {
                    if (object != nullptr) {
                        TidyMpunct(object);
                        _ZdlPv_nid_no_patch(object);
                    }
                }
            } guard{object};
            GuestLocale::Facet* pointer = &object->base;
            if (!CopyOut(facet, pointer)) throw std::invalid_argument("moneypunct::_Getcat: unwritable facet pointer");
            guard.object = nullptr;
        }
    }
    return MonetaryCategory;
}

}

extern "C" {

std::size_t APS5_VABI _ZNSt10moneypunctIcLb0EE7_GetcatEPPKNSt6locale5facetEPKS1__nid_postfix(GuestLocale::Facet** facet, const GuestLocale::Implementation* const* locale) {
    return GetcatMpunct<char, false>(facet, locale, "moneypunct<char, false>::_Getcat: null locale");
}

void APS5_VABI _ZNSt10moneypunctIcLb0EEC1EPKcm_nid_postfix(MpunctFacet<char>* self, const char* name, std::size_t refs) {
    ConstructNamed(self, name, refs, false, false);
}

void APS5_VABI _ZNSt10moneypunctIcLb0EEC1ERKSt8_Locinfomb_nid_postfix(MpunctFacet<char>* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t refs, bool isDefault) {
    ConstructFromLocinfo(self, locinfo, refs, false, isDefault);
}

void APS5_VABI _ZNSt10moneypunctIcLb0EEC1Em_nid_postfix(MpunctFacet<char>* self, std::size_t refs) {
    ConstructNamed(self, "C", refs, false, false);
}

void APS5_VABI _ZNSt10moneypunctIcLb0EEC2EPKcm_nid_postfix(MpunctFacet<char>* self, const char* name, std::size_t refs) {
    ConstructNamed(self, name, refs, false, false);
}

void APS5_VABI _ZNSt10moneypunctIcLb0EEC2ERKSt8_Locinfomb_nid_postfix(MpunctFacet<char>* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t refs, bool isDefault) {
    ConstructFromLocinfo(self, locinfo, refs, false, isDefault);
}

void APS5_VABI _ZNSt10moneypunctIcLb0EEC2Em_nid_postfix(MpunctFacet<char>* self, std::size_t refs) {
    ConstructNamed(self, "C", refs, false, false);
}

void APS5_VABI _ZNSt10moneypunctIcLb0EED0Ev_nid_postfix(MpunctFacet<char>* self) {
    DeleteMpunct<char>(reinterpret_cast<GuestLocale::Facet*>(self));
}

void APS5_VABI _ZNSt10moneypunctIcLb0EED1Ev_nid_postfix(MpunctFacet<char>* self) {
    DestroyMpunct<char>(reinterpret_cast<GuestLocale::Facet*>(self));
}

void APS5_VABI _ZNSt10moneypunctIcLb0EED2Ev_nid_postfix(MpunctFacet<char>* self) {
    DestroyMpunct<char>(reinterpret_cast<GuestLocale::Facet*>(self));
}

std::size_t APS5_VABI _ZNSt10moneypunctIcLb1EE7_GetcatEPPKNSt6locale5facetEPKS1__nid_postfix(GuestLocale::Facet** facet, const GuestLocale::Implementation* const* locale) {
    return GetcatMpunct<char, true>(facet, locale, "moneypunct<char, true>::_Getcat: null locale");
}

void APS5_VABI _ZNSt10moneypunctIcLb1EEC1EPKcm_nid_postfix(MpunctFacet<char>* self, const char* name, std::size_t refs) {
    ConstructNamed(self, name, refs, true, false);
}

void APS5_VABI _ZNSt10moneypunctIcLb1EEC1ERKSt8_Locinfomb_nid_postfix(MpunctFacet<char>* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t refs, bool isDefault) {
    ConstructFromLocinfo(self, locinfo, refs, true, isDefault);
}

void APS5_VABI _ZNSt10moneypunctIcLb1EEC1Em_nid_postfix(MpunctFacet<char>* self, std::size_t refs) {
    ConstructNamed(self, "C", refs, true, false);
}

void APS5_VABI _ZNSt10moneypunctIcLb1EEC2EPKcm_nid_postfix(MpunctFacet<char>* self, const char* name, std::size_t refs) {
    ConstructNamed(self, name, refs, true, false);
}

void APS5_VABI _ZNSt10moneypunctIcLb1EEC2ERKSt8_Locinfomb_nid_postfix(MpunctFacet<char>* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t refs, bool isDefault) {
    ConstructFromLocinfo(self, locinfo, refs, true, isDefault);
}

void APS5_VABI _ZNSt10moneypunctIcLb1EEC2Em_nid_postfix(MpunctFacet<char>* self, std::size_t refs) {
    ConstructNamed(self, "C", refs, true, false);
}

void APS5_VABI _ZNSt10moneypunctIcLb1EED0Ev_nid_postfix(MpunctFacet<char>* self) {
    DeleteMpunct<char>(reinterpret_cast<GuestLocale::Facet*>(self));
}

void APS5_VABI _ZNSt10moneypunctIcLb1EED1Ev_nid_postfix(MpunctFacet<char>* self) {
    DestroyMpunct<char>(reinterpret_cast<GuestLocale::Facet*>(self));
}

void APS5_VABI _ZNSt10moneypunctIcLb1EED2Ev_nid_postfix(MpunctFacet<char>* self) {
    DestroyMpunct<char>(reinterpret_cast<GuestLocale::Facet*>(self));
}

std::size_t APS5_VABI _ZNSt10moneypunctIwLb0EE7_GetcatEPPKNSt6locale5facetEPKS1__nid_postfix(GuestLocale::Facet** facet, const GuestLocale::Implementation* const* locale) {
    return GetcatMpunct<std::uint16_t, false>(facet, locale, "moneypunct<wchar_t, false>::_Getcat: null locale");
}

void APS5_VABI _ZNSt10moneypunctIwLb0EEC1EPKcm_nid_postfix(MpunctFacet<std::uint16_t>* self, const char* name, std::size_t refs) {
    ConstructNamed(self, name, refs, false, false);
}

void APS5_VABI _ZNSt10moneypunctIwLb0EEC1ERKSt8_Locinfomb_nid_postfix(MpunctFacet<std::uint16_t>* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t refs, bool isDefault) {
    ConstructFromLocinfo(self, locinfo, refs, false, isDefault);
}

void APS5_VABI _ZNSt10moneypunctIwLb0EEC1Em_nid_postfix(MpunctFacet<std::uint16_t>* self, std::size_t refs) {
    ConstructNamed(self, "C", refs, false, false);
}

void APS5_VABI _ZNSt10moneypunctIwLb0EEC2EPKcm_nid_postfix(MpunctFacet<std::uint16_t>* self, const char* name, std::size_t refs) {
    ConstructNamed(self, name, refs, false, false);
}

void APS5_VABI _ZNSt10moneypunctIwLb0EEC2ERKSt8_Locinfomb_nid_postfix(MpunctFacet<std::uint16_t>* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t refs, bool isDefault) {
    ConstructFromLocinfo(self, locinfo, refs, false, isDefault);
}

void APS5_VABI _ZNSt10moneypunctIwLb0EEC2Em_nid_postfix(MpunctFacet<std::uint16_t>* self, std::size_t refs) {
    ConstructNamed(self, "C", refs, false, false);
}

void APS5_VABI _ZNSt10moneypunctIwLb0EED0Ev_nid_postfix(MpunctFacet<std::uint16_t>* self) {
    DeleteMpunct<std::uint16_t>(reinterpret_cast<GuestLocale::Facet*>(self));
}

void APS5_VABI _ZNSt10moneypunctIwLb0EED1Ev_nid_postfix(MpunctFacet<std::uint16_t>* self) {
    DestroyMpunct<std::uint16_t>(reinterpret_cast<GuestLocale::Facet*>(self));
}

void APS5_VABI _ZNSt10moneypunctIwLb0EED2Ev_nid_postfix(MpunctFacet<std::uint16_t>* self) {
    DestroyMpunct<std::uint16_t>(reinterpret_cast<GuestLocale::Facet*>(self));
}

std::size_t APS5_VABI _ZNSt10moneypunctIwLb1EE7_GetcatEPPKNSt6locale5facetEPKS1__nid_postfix(GuestLocale::Facet** facet, const GuestLocale::Implementation* const* locale) {
    return GetcatMpunct<std::uint16_t, true>(facet, locale, "moneypunct<wchar_t, true>::_Getcat: null locale");
}

void APS5_VABI _ZNSt10moneypunctIwLb1EEC1EPKcm_nid_postfix(MpunctFacet<std::uint16_t>* self, const char* name, std::size_t refs) {
    ConstructNamed(self, name, refs, true, false);
}

void APS5_VABI _ZNSt10moneypunctIwLb1EEC1ERKSt8_Locinfomb_nid_postfix(MpunctFacet<std::uint16_t>* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t refs, bool isDefault) {
    ConstructFromLocinfo(self, locinfo, refs, true, isDefault);
}

void APS5_VABI _ZNSt10moneypunctIwLb1EEC1Em_nid_postfix(MpunctFacet<std::uint16_t>* self, std::size_t refs) {
    ConstructNamed(self, "C", refs, true, false);
}

void APS5_VABI _ZNSt10moneypunctIwLb1EEC2EPKcm_nid_postfix(MpunctFacet<std::uint16_t>* self, const char* name, std::size_t refs) {
    ConstructNamed(self, name, refs, true, false);
}

void APS5_VABI _ZNSt10moneypunctIwLb1EEC2ERKSt8_Locinfomb_nid_postfix(MpunctFacet<std::uint16_t>* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t refs, bool isDefault) {
    ConstructFromLocinfo(self, locinfo, refs, true, isDefault);
}

void APS5_VABI _ZNSt10moneypunctIwLb1EEC2Em_nid_postfix(MpunctFacet<std::uint16_t>* self, std::size_t refs) {
    ConstructNamed(self, "C", refs, true, false);
}

void APS5_VABI _ZNSt10moneypunctIwLb1EED0Ev_nid_postfix(MpunctFacet<std::uint16_t>* self) {
    DeleteMpunct<std::uint16_t>(reinterpret_cast<GuestLocale::Facet*>(self));
}

void APS5_VABI _ZNSt10moneypunctIwLb1EED1Ev_nid_postfix(MpunctFacet<std::uint16_t>* self) {
    DestroyMpunct<std::uint16_t>(reinterpret_cast<GuestLocale::Facet*>(self));
}

void APS5_VABI _ZNSt10moneypunctIwLb1EED2Ev_nid_postfix(MpunctFacet<std::uint16_t>* self) {
    DestroyMpunct<std::uint16_t>(reinterpret_cast<GuestLocale::Facet*>(self));
}

void APS5_VABI _ZNSt7_MpunctIcE5_InitERKSt8_Locinfob_nid_postfix(MpunctFacet<char>* self, const GuestLocale::LocinfoStorage* locinfo, bool isDefault) {
    InitMpunct(self, locinfo, isDefault);
}

void APS5_VABI _ZNSt7_MpunctIcEC2EPKcmbb_nid_postfix(MpunctFacet<char>* self, const char* name, std::size_t refs, bool international, bool isDefault) {
    ConstructNamed(self, name, refs, international, isDefault);
}

void APS5_VABI _ZNSt7_MpunctIcEC2Emb_nid_postfix(MpunctFacet<char>* self, std::size_t refs, bool international) {
    ConstructNamed(self, "C", refs, international, false);
}

void APS5_VABI _ZNSt7_MpunctIcED0Ev_nid_postfix(MpunctFacet<char>* self) {
    DeleteMpunct<char>(reinterpret_cast<GuestLocale::Facet*>(self));
}

void APS5_VABI _ZNSt7_MpunctIcED1Ev_nid_postfix(MpunctFacet<char>* self) {
    DestroyMpunct<char>(reinterpret_cast<GuestLocale::Facet*>(self));
}

void APS5_VABI _ZNSt7_MpunctIwE5_InitERKSt8_Locinfob_nid_postfix(MpunctFacet<std::uint16_t>* self, const GuestLocale::LocinfoStorage* locinfo, bool isDefault) {
    InitMpunct(self, locinfo, isDefault);
}

void APS5_VABI _ZNSt7_MpunctIwEC2EPKcmbb_nid_postfix(MpunctFacet<std::uint16_t>* self, const char* name, std::size_t refs, bool international, bool isDefault) {
    ConstructNamed(self, name, refs, international, isDefault);
}

void APS5_VABI _ZNSt7_MpunctIwEC2Emb_nid_postfix(MpunctFacet<std::uint16_t>* self, std::size_t refs, bool international) {
    ConstructNamed(self, "C", refs, international, false);
}

void APS5_VABI _ZNSt7_MpunctIwED0Ev_nid_postfix(MpunctFacet<std::uint16_t>* self) {
    DeleteMpunct<std::uint16_t>(reinterpret_cast<GuestLocale::Facet*>(self));
}

void APS5_VABI _ZNSt7_MpunctIwED1Ev_nid_postfix(MpunctFacet<std::uint16_t>* self) {
    DestroyMpunct<std::uint16_t>(reinterpret_cast<GuestLocale::Facet*>(self));
}

}
