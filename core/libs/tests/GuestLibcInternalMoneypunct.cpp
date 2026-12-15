#include "SceTypes.hpp"
#include "prx/libSceLibcInternal/include/Moneypunct.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <array>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <stdexcept>
#include <string>
#include <type_traits>

using GuestLocale::MoneyPattern;
using GuestLocale::MpunctFacet;

namespace {

long g_liveAllocations = 0;
int g_allocationsBeforeFailure = -1;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "libc internal moneypunct: %s\n", message);
    std::abort();
}

template<class Fn> void RequireInvalidArgument(Fn fn, const char* message) {
    bool thrown = false;
    try {
        fn();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    Require(thrown, message);
}

void* APS5_VABI HeapAllocate(std::size_t bytes) {
    if (g_allocationsBeforeFailure == 0) return nullptr;
    if (g_allocationsBeforeFailure > 0) --g_allocationsBeforeFailure;
    void* pointer = std::malloc(bytes);
    if (pointer != nullptr) ++g_liveAllocations;
    return pointer;
}
void APS5_VABI HeapFree(void* pointer) {
    if (pointer != nullptr) --g_liveAllocations;
    std::free(pointer);
}
void* APS5_VABI HeapCalloc(std::size_t count, std::size_t bytes) {
    ++g_liveAllocations;
    return std::calloc(count, bytes);
}
void* APS5_VABI HeapReallocate(void* pointer, std::size_t bytes) {
    if (pointer == nullptr) ++g_liveAllocations;
    return std::realloc(pointer, bytes);
}
void* APS5_VABI HeapAlign(std::size_t, std::size_t bytes) {
    ++g_liveAllocations;
    return std::malloc(bytes);
}
void* APS5_VABI HeapRealign(void* pointer, std::size_t bytes, std::size_t) {
    if (pointer == nullptr) ++g_liveAllocations;
    return std::realloc(pointer, bytes);
}
int APS5_VABI HeapPosixAlign(void** pointer, std::size_t, std::size_t bytes) {
    ++g_liveAllocations;
    *pointer = std::malloc(bytes);
    return *pointer == nullptr ? 12 : 0;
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

template<typename Text> const MpunctVtable<Text>& Vtable(const MpunctFacet<Text>* facet) {
    return *reinterpret_cast<const MpunctVtable<Text>*>(facet->base.vtable);
}

template<typename Text> bool Same(const Text* actual, const char* expected) {
    if (actual == nullptr) return false;
    std::size_t i = 0;
    for (; expected[i] != '\0'; ++i) {
        if (actual[i] != static_cast<Text>(static_cast<unsigned char>(expected[i]))) return false;
    }
    return actual[i] == 0;
}

bool Same(const MoneyPattern& pattern, const char* expected) {
    return std::memcmp(pattern.field, expected, sizeof(pattern.field)) == 0;
}

std::u16string ReadWide(const GuestLocale::String& string) {
    const char* data = string.capacity > 7 ? string.pointer : string.buffer;
    std::u16string text(string.size, u'\0');
    std::memcpy(text.data(), data, string.size * sizeof(char16_t));
    return text;
}

struct ScopedMonetaryConventions {
    SonyLconv* conventions = localeconv_nid_postfix();
    SonyLconv saved = *conventions;
    char currency[4]{"EUR"};
    char international[5]{"EUR "};
    char decimalPoint[2]{","};
    char grouping[2]{"\3"};
    char thousandsSep[2]{"."};
    char negativeSign[3]{"CR"};
    char positiveSign[2]{"+"};

    ScopedMonetaryConventions() {
        conventions->monetary[0] = currency;
        conventions->monetary[1] = international;
        conventions->monetary[2] = decimalPoint;
        conventions->monetary[3] = grouping;
        conventions->monetary[4] = thousandsSep;
        conventions->monetary[5] = negativeSign;
        conventions->monetary[6] = positiveSign;
        const char chars[8]{2, 1, 0, 4, 0, 1, 1, 3};
        std::memcpy(conventions->chars, chars, sizeof(chars));
    }
    ~ScopedMonetaryConventions() {
        *conventions = saved;
    }
    ScopedMonetaryConventions(const ScopedMonetaryConventions&) = delete;
    ScopedMonetaryConventions& operator=(const ScopedMonetaryConventions&) = delete;
};

template<typename Text> struct MoneypunctExports {
    bool international;
    void (APS5_VABI *namedComplete)(MpunctFacet<Text>* self, const char* name, std::size_t refs);
    void (APS5_VABI *namedBase)(MpunctFacet<Text>* self, const char* name, std::size_t refs);
    void (APS5_VABI *locinfoComplete)(MpunctFacet<Text>* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t refs, bool isDefault);
    void (APS5_VABI *locinfoBase)(MpunctFacet<Text>* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t refs, bool isDefault);
    void (APS5_VABI *refsComplete)(MpunctFacet<Text>* self, std::size_t refs);
    void (APS5_VABI *refsBase)(MpunctFacet<Text>* self, std::size_t refs);
    void (APS5_VABI *deleting)(MpunctFacet<Text>* self);
    void (APS5_VABI *complete)(MpunctFacet<Text>* self);
    void (APS5_VABI *base)(MpunctFacet<Text>* self);
};

template<typename Text> void RequireClassic(const MpunctFacet<Text>* facet, bool international, const char* message) {
    Require(facet->international == international, message);
    Require(Same(facet->grouping, "") && Same(facet->currency, "") && Same(facet->positiveSign, "") && Same(facet->negativeSign, "-"), message);
    Require(facet->decimalPoint == 0 && facet->thousandsSep == 0 && facet->fractionDigits == 0, message);
    Require(Same(facet->positivePattern, "$+xv") && Same(facet->negativePattern, "$+xv"), message);
}

template<typename Text> MpunctFacet<Text>* NewFacet() {
    return static_cast<MpunctFacet<Text>*>(_Znwm_nid_postfix(sizeof(MpunctFacet<Text>)));
}

template<typename Text> void Destroy(void (APS5_VABI *destructor)(MpunctFacet<Text>*), MpunctFacet<Text>* facet) {
    if (destructor != nullptr) {
        destructor(facet);
    } else {
        facet->base.vtable->destroy(&facet->base);
    }
}

template<typename Text> void CheckMoneypunct(const MoneypunctExports<Text>& exports, const GuestLocale::LocinfoStorage* locinfo) {
    const bool intl = exports.international;

    for (const auto named : {exports.namedComplete, exports.namedBase}) {
        if (named == nullptr) continue;
        MpunctFacet<Text> object{};
        named(&object, "C", 2);
        Require(object.base.vtable != nullptr && object.base.references == 2, "the named constructor installs the vtable and count");
        RequireClassic(&object, intl, "the named constructor reads the C monetary conventions");
        Destroy(exports.base, &object);
        Require(g_liveAllocations == 0, "the base destructor releases the four strings");
        MpunctFacet<Text> rejected{};
        RequireInvalidArgument([&] { named(&rejected, "fr_FR", 0); }, "the named constructor rejects an unsupported locale");
        RequireInvalidArgument([&] { named(nullptr, "C", 0); }, "the named constructor rejects a null facet");
        Require(g_liveAllocations == 0, "a rejected named constructor allocates nothing");
    }

    for (const auto refsOnly : {exports.refsComplete, exports.refsBase}) {
        if (refsOnly == nullptr) continue;
        auto* object = NewFacet<Text>();
        refsOnly(object, 7);
        Require(object->base.vtable != nullptr && object->base.references == 7, "the size_t constructor installs the vtable and count");
        RequireClassic(object, intl, "the size_t constructor reads the C monetary conventions");
        object->base.vtable->retain(&object->base);
        Require(object->base.references == 8, "the size_t facet counts references");
        if (exports.deleting != nullptr) {
            exports.deleting(object);
        } else {
            object->base.vtable->deleteObject(&object->base);
        }
        Require(g_liveAllocations == 0, "the deleting destructor releases the facet and its strings");
    }

    const ScopedMonetaryConventions custom;
    for (const auto fromLocinfo : {exports.locinfoComplete, exports.locinfoBase}) {
        if (fromLocinfo == nullptr) continue;
        for (const bool isDefault : {false, true}) {
            MpunctFacet<Text> object{};
            fromLocinfo(&object, locinfo, 5, isDefault);
            Require(object.base.references == 5 && object.international == intl, "the _Locinfo constructor stores the count and international flag");
            Require(Same(object.grouping, "\3") && object.decimalPoint == ',' && object.thousandsSep == '.', "the _Locinfo constructor reads the monetary separators and grouping");
            Require(Same(object.currency, intl ? "EUR " : "EUR"), "the _Locinfo constructor picks the local or international symbol");
            Require(Same(object.positiveSign, "+") && Same(object.negativeSign, "CR"), "the _Locinfo constructor reads both signs");
            Require(object.fractionDigits == (intl ? 3 : 2), "the _Locinfo constructor picks the local or international fraction digits");
            const bool fixed = intl || isDefault;
            Require(Same(object.positivePattern, fixed ? "$+xv" : "+v $"), "the positive pattern follows _Makpat");
            Require(Same(object.negativePattern, fixed ? "$+xv" : "$+vx"), "the negative pattern follows _Makpat");
            GuestLocale::String symbol{};
            Vtable(&object).currencySymbol(&symbol, &object);
            if constexpr (std::is_same_v<Text, char>) {
                Require(symbol.size == (intl ? 4 : 3) && std::strcmp(symbol.buffer, intl ? "EUR " : "EUR") == 0,
                        "the narrow do_curr_symbol returns the chosen currency");
                Require(Vtable(&object).fracDigits(&object) == (intl ? 3 : 2), "the narrow do_frac_digits returns int");
                Require(Same(Vtable(&object).negativeFormat(&object), fixed ? "$+xv" : "$+vx"),
                        "the narrow do_neg_format follows _Makpat");
            } else {
                Require(ReadWide(symbol) == (intl ? u"EUR " : u"EUR"), "do_curr_symbol returns the widened symbol");
            }
            Destroy(exports.complete, &object);
            Require(g_liveAllocations == 0, "the complete destructor releases the four strings");
        }
        MpunctFacet<Text> untouched{};
        RequireInvalidArgument([&] { fromLocinfo(&untouched, nullptr, 1, false); }, "the _Locinfo constructor rejects a null _Locinfo");
        Require(untouched.base.vtable == nullptr && untouched.base.references == 0, "a rejected _Locinfo constructor leaves the facet untouched");
        RequireInvalidArgument([&] { fromLocinfo(nullptr, locinfo, 1, false); }, "the _Locinfo constructor rejects a null facet");
    }

    if (exports.deleting != nullptr) RequireInvalidArgument([&] { exports.deleting(nullptr); }, "the deleting destructor rejects a null facet");
    if (exports.complete != nullptr) RequireInvalidArgument([&] { exports.complete(nullptr); }, "the complete destructor rejects a null facet");
    if (exports.base != nullptr) RequireInvalidArgument([&] { exports.base(nullptr); }, "the base destructor rejects a null facet");
}

void CheckMakpat(const GuestLocale::LocinfoStorage* locinfo) {
    const ScopedMonetaryConventions custom;
    MpunctFacet<std::uint16_t> object{};
    custom.conventions->chars[0] = CHAR_MAX;
    custom.conventions->chars[2] = 3;
    custom.conventions->chars[6] = 5;
    _ZNSt10moneypunctIwLb0EEC1ERKSt8_Locinfomb_nid_postfix(&object, locinfo, 0, false);
    Require(object.fractionDigits == 0, "CHAR_MAX fraction digits become zero");
    Require(Same(object.positiveSign, "") && Same(object.positivePattern, "$+xv"), "an unknown positive sign position drops the sign");
    Require(Same(object.negativePattern, "$+xv"), "an unknown separator style falls back to $+xv");
    object.base.vtable->destroy(&object.base);

    custom.conventions->chars[0] = -1;
    custom.conventions->chars[4] = 1;
    custom.conventions->chars[5] = 2;
    custom.conventions->chars[6] = 3;
    custom.conventions->chars[3] = 7;
    _ZNSt10moneypunctIwLb0EEC1ERKSt8_Locinfomb_nid_postfix(&object, locinfo, 0, false);
    Require(object.fractionDigits == 0, "negative fraction digits become zero");
    Require(Same(object.positivePattern, "+ $v"), "a space separates sign and symbol");
    Require(Same(object.negativeSign, "-"), "an unknown negative sign position uses a minus sign");
    object.base.vtable->destroy(&object.base);
    Require(g_liveAllocations == 0, "the constructor and destructor balance their allocations");
}

void CheckNarrowAllocationFailure(const GuestLocale::LocinfoStorage* locinfo) {
    MpunctFacet<char> object{};
    g_allocationsBeforeFailure = 2;
    bool failed = false;
    try {
        _ZNSt10moneypunctIcLb1EEC2ERKSt8_Locinfomb_nid_postfix(&object, locinfo, 1, false);
    } catch (const std::bad_alloc&) {
        failed = true;
    }
    g_allocationsBeforeFailure = -1;
    Require(failed, "the narrow constructor reports failure of the third string allocation");
    Require(g_liveAllocations == 0, "the narrow constructor frees partially allocated strings");
}

void CheckNarrowGetcat(bool international, std::size_t (APS5_VABI *getcat)(GuestLocale::Facet**, const GuestLocale::Implementation* const*)) {
    Require(g_liveAllocations == 0, "narrow _Getcat starts with balanced allocations");
    Require(getcat(nullptr, nullptr) == 3, "narrow _Getcat without a facet slot returns the monetary category");
    Require(g_liveAllocations == 0, "narrow _Getcat allocates nothing without a facet slot");

    GuestLocale::Facet existing{};
    GuestLocale::Facet* slot = &existing;
    Require(getcat(&slot, nullptr) == 3 && slot == &existing, "narrow _Getcat preserves an existing facet without reading the locale");
    Require(g_liveAllocations == 0, "narrow _Getcat allocates nothing when the slot is already filled");

    GuestLocale::Implementation classic{};
    classic.name = "C";
    const GuestLocale::Implementation* locale = &classic;
    {
        const ScopedMonetaryConventions custom;
        slot = nullptr;
        Require(getcat(&slot, &locale) == 3 && slot != nullptr, "narrow _Getcat builds the facet for an empty slot");
        Require(g_liveAllocations == 5, "narrow _Getcat allocates the facet and its four strings");
        auto* facet = reinterpret_cast<MpunctFacet<char>*>(slot);
        Require(facet->base.vtable != nullptr && facet->base.references == 0 && facet->base.reserved == 0,
            "narrow _Getcat constructs the facet with zero references");
        Require(facet->international == international, "narrow _Getcat records the policy international flag");
        Require(Same(facet->grouping, "\3") && facet->decimalPoint == ',' && facet->thousandsSep == '.',
            "narrow _Getcat reads the monetary grouping and separators");
        Require(Same(facet->currency, international ? "EUR " : "EUR"),
            "narrow _Getcat picks the local or international currency symbol");
        Require(Same(facet->positiveSign, "+") && Same(facet->negativeSign, "CR"),
            "narrow _Getcat reads both monetary signs");
        Require(facet->fractionDigits == (international ? 3 : 2),
            "narrow _Getcat picks the local or international fraction digits");
        Require(Same(facet->positivePattern, "$+xv") && Same(facet->negativePattern, "$+xv"),
            "narrow _Getcat constructs the facet with _Isdef set");

        GuestLocale::String symbol{};
        Vtable(facet).currencySymbol(&symbol, facet);
        Require(symbol.size == (international ? 4 : 3) && std::strcmp(symbol.buffer, international ? "EUR " : "EUR") == 0,
            "narrow _Getcat installs a vtable whose do_curr_symbol returns the policy currency");
        Require(Vtable(facet).fracDigits(facet) == (international ? 3 : 2),
            "narrow _Getcat installs a vtable whose do_frac_digits returns the policy fraction digits");
        Require(Same(Vtable(facet).positiveFormat(facet), "$+xv") && Same(Vtable(facet).negativeFormat(facet), "$+xv"),
            "narrow _Getcat installs a vtable whose do_pos_format and do_neg_format return the default patterns");
        Require(g_liveAllocations == 5, "narrow _Getcat inline currency string query allocates nothing");

        facet->base.vtable->deleteObject(&facet->base);
        Require(g_liveAllocations == 0, "the facet from narrow _Getcat is released by its own deleting destructor");
    }

    slot = nullptr;
    RequireInvalidArgument([&] { getcat(&slot, nullptr); }, "narrow _Getcat rejects a null locale pointer when building a facet");
    Require(slot == nullptr && g_liveAllocations == 0, "narrow _Getcat leaves the slot unchanged and balanced on null locale");

    RequireInvalidArgument([&] { getcat(reinterpret_cast<GuestLocale::Facet**>(std::uintptr_t{0x10}), nullptr); },
        "narrow _Getcat rejects an unreadable facet slot");
    RequireInvalidArgument([&] { getcat(&slot, reinterpret_cast<const GuestLocale::Implementation* const*>(std::uintptr_t{0x10})); },
        "narrow _Getcat rejects an unreadable locale pointer");
    const GuestLocale::Implementation* unreadableLocale = reinterpret_cast<const GuestLocale::Implementation*>(std::uintptr_t{0x10});
    RequireInvalidArgument([&] { getcat(&slot, &unreadableLocale); }, "narrow _Getcat rejects an unreadable locale implementation");
    Require(slot == nullptr && g_liveAllocations == 0, "narrow _Getcat leaves the slot unchanged and balanced on unreadable pointers");

    const GuestLocale::Implementation* none = nullptr;
    RequireInvalidArgument([&] { getcat(&slot, &none); }, "narrow _Getcat rejects a locale without an implementation via empty name");
    Require(slot == nullptr && g_liveAllocations == 0, "narrow _Getcat frees the facet on an empty locale name");

    classic.name = nullptr;
    RequireInvalidArgument([&] { getcat(&slot, &locale); }, "narrow _Getcat rejects a locale with a null name");
    Require(slot == nullptr && g_liveAllocations == 0, "narrow _Getcat frees the facet on a null locale name");

    classic.name = "fr_FR";
    RequireInvalidArgument([&] { getcat(&slot, &locale); }, "narrow _Getcat rejects an unsupported locale name");
    Require(slot == nullptr && g_liveAllocations == 0, "narrow _Getcat frees the facet on an unsupported locale name");

    classic.name = "C";
    for (const int failAfter : {0, 1, 2, 3, 4}) {
        slot = nullptr;
        g_allocationsBeforeFailure = failAfter;
        bool failed = false;
        try {
            getcat(&slot, &locale);
        } catch (const std::bad_alloc&) {
            failed = true;
        }
        const bool exhausted = g_allocationsBeforeFailure == 0;
        g_allocationsBeforeFailure = -1;
        Require(failed && exhausted, "narrow _Getcat propagates std::bad_alloc from the injected allocation failure");
        Require(slot == nullptr && g_liveAllocations == 0,
            "narrow _Getcat leaves the slot untouched and frees partial allocations on failure");
    }
}

template<typename Text> void CheckMpunct(void (APS5_VABI *refsOnly)(MpunctFacet<Text>*, std::size_t, bool), void (APS5_VABI *deleting)(MpunctFacet<Text>*)) {
    for (const bool international : {false, true}) {
        auto* object = NewFacet<Text>();
        refsOnly(object, 1, international);
        Require(object->base.references == 1, "the _Mpunct size_t constructor stores the reference count");
        RequireClassic(object, international, "the _Mpunct size_t constructor reads the C monetary conventions");
        deleting(object);
        Require(g_liveAllocations == 0, "the _Mpunct deleting destructor releases every allocation");
    }
    RequireInvalidArgument([&] { refsOnly(nullptr, 0, false); }, "the _Mpunct size_t constructor rejects a null facet");
    RequireInvalidArgument([&] { deleting(nullptr); }, "the _Mpunct deleting destructor rejects a null facet");
}

template<typename Text> void CheckMpunctMembers(
    void (APS5_VABI *named)(MpunctFacet<Text>*, const char*, std::size_t, bool, bool),
    void (APS5_VABI *init)(MpunctFacet<Text>*, const GuestLocale::LocinfoStorage*, bool),
    void (APS5_VABI *complete)(MpunctFacet<Text>*),
    void (APS5_VABI *deleting)(MpunctFacet<Text>*),
    const GuestLocale::LocinfoStorage* locinfo) {
    for (const bool international : {false, true}) {
        auto* object = NewFacet<Text>();
        named(object, "C", 4, international, false);
        Require(object->base.vtable != nullptr && object->base.references == 4, "the named _Mpunct constructor installs the vtable and count");
        RequireClassic(object, international, "the named _Mpunct constructor reads the C monetary conventions");
        deleting(object);
        Require(g_liveAllocations == 0, "the named _Mpunct facet is released by the deleting destructor");
    }
    {
        const ScopedMonetaryConventions custom;
        for (const bool international : {false, true}) {
            for (const bool isDefault : {false, true}) {
                MpunctFacet<Text> object{};
                named(&object, "C", 1, international, isDefault);
                Require(object.international == international && Same(object.currency, international ? "EUR " : "EUR"), "the named _Mpunct constructor picks the local or international symbol");
                Require(object.fractionDigits == (international ? 3 : 2), "the named _Mpunct constructor picks the local or international fraction digits");
                const bool fixed = international || isDefault;
                Require(Same(object.positivePattern, fixed ? "$+xv" : "+v $") && Same(object.negativePattern, fixed ? "$+xv" : "$+vx"), "the named _Mpunct constructor applies _Isdef to both patterns");
                complete(&object);
                Require(g_liveAllocations == 0, "the _Mpunct complete destructor releases the four strings");
            }
        }
        for (const bool international : {false, true}) {
            MpunctFacet<Text> object{};
            object.international = international;
            init(&object, locinfo, false);
            Require(object.base.vtable == nullptr && object.base.references == 0, "_Init leaves the facet header alone");
            Require(Same(object.grouping, "\3") && object.decimalPoint == ',' && object.thousandsSep == '.', "_Init reads the monetary separators and grouping");
            Require(Same(object.currency, international ? "EUR " : "EUR") && Same(object.positiveSign, "+") && Same(object.negativeSign, "CR"), "_Init follows the _International member for the symbol");
            Require(object.fractionDigits == (international ? 3 : 2), "_Init follows the _International member for the fraction digits");
            Require(Same(object.positivePattern, international ? "$+xv" : "+v $") && Same(object.negativePattern, international ? "$+xv" : "$+vx"), "_Init builds both patterns with _Makpat");
            complete(&object);
            init(&object, locinfo, true);
            Require(Same(object.positivePattern, "$+xv") && Same(object.negativePattern, "$+xv"), "_Init with _Isdef uses $+xv for both patterns");
            complete(&object);
            Require(g_liveAllocations == 0, "_Init and the complete destructor balance their allocations");
        }
    }
    MpunctFacet<Text> rejected{};
    RequireInvalidArgument([&] { named(&rejected, "fr_FR", 0, false, false); }, "the named _Mpunct constructor rejects an unsupported locale");
    RequireInvalidArgument([&] { named(nullptr, "C", 0, false, false); }, "the named _Mpunct constructor rejects a null facet");
    RequireInvalidArgument([&] { init(&rejected, nullptr, false); }, "_Init rejects a null _Locinfo");
    RequireInvalidArgument([&] { init(nullptr, locinfo, false); }, "_Init rejects a null facet");
    RequireInvalidArgument([&] { complete(nullptr); }, "the _Mpunct complete destructor rejects a null facet");
    Require(g_liveAllocations == 0, "rejected _Mpunct calls allocate nothing");
}

void CheckWideGetcat(bool international, std::size_t (APS5_VABI *getcat)(GuestLocale::Facet**, const GuestLocale::Implementation* const*)) {
    Require(getcat(nullptr, nullptr) == 3, "_Getcat without a facet slot returns the monetary category");
    GuestLocale::Facet existing{};
    GuestLocale::Facet* slot = &existing;
    Require(getcat(&slot, nullptr) == 3 && slot == &existing, "_Getcat keeps a facet that is already there");
    Require(g_liveAllocations == 0, "_Getcat allocates nothing when the slot is filled");

    GuestLocale::Implementation classic{};
    classic.name = "C";
    const GuestLocale::Implementation* locale = &classic;
    {
        const ScopedMonetaryConventions custom;
        slot = nullptr;
        Require(getcat(&slot, &locale) == 3 && slot != nullptr, "_Getcat builds the facet for an empty slot");
        auto* facet = reinterpret_cast<MpunctFacet<std::uint16_t>*>(slot);
        Require(facet->base.vtable != nullptr && facet->base.references == 0 && facet->international == international, "_Getcat builds a facet of its own specialization with no references");
        Require(Same(facet->currency, international ? "EUR " : "EUR") && facet->fractionDigits == (international ? 3 : 2), "_Getcat reads the local or international conventions");
        Require(Same(facet->positivePattern, "$+xv") && Same(facet->negativePattern, "$+xv"), "_Getcat builds the facet with _Isdef set");
        GuestLocale::String symbol{};
        Vtable(facet).currencySymbol(&symbol, facet);
        Require(ReadWide(symbol) == (international ? u"EUR " : u"EUR"), "the facet from _Getcat answers do_curr_symbol");
        facet->base.vtable->deleteObject(&facet->base);
        Require(g_liveAllocations == 0, "the facet from _Getcat is released by its deleting destructor");
    }

    slot = nullptr;
    RequireInvalidArgument([&] { getcat(&slot, nullptr); }, "_Getcat rejects a null locale when it has to build the facet");
    classic.name = "fr_FR";
    RequireInvalidArgument([&] { getcat(&slot, &locale); }, "_Getcat rejects a locale name _Locinfo cannot open");
    const GuestLocale::Implementation* none = nullptr;
    RequireInvalidArgument([&] { getcat(&slot, &none); }, "_Getcat passes the empty name of a locale without an implementation to _Locinfo");
    Require(slot == nullptr && g_liveAllocations == 0, "a failed _Getcat stores no facet and frees the object");
}

void CheckRemainingMembers(const GuestLocale::LocinfoStorage* locinfo) {
    CheckMoneypunct<std::uint16_t>({false,
        _ZNSt10moneypunctIwLb0EEC1EPKcm_nid_postfix, _ZNSt10moneypunctIwLb0EEC2EPKcm_nid_postfix,
        _ZNSt10moneypunctIwLb0EEC1ERKSt8_Locinfomb_nid_postfix, _ZNSt10moneypunctIwLb0EEC2ERKSt8_Locinfomb_nid_postfix,
        _ZNSt10moneypunctIwLb0EEC1Em_nid_postfix, _ZNSt10moneypunctIwLb0EEC2Em_nid_postfix,
        _ZNSt10moneypunctIwLb0EED0Ev_nid_postfix, _ZNSt10moneypunctIwLb0EED1Ev_nid_postfix, _ZNSt10moneypunctIwLb0EED2Ev_nid_postfix}, locinfo);
    CheckMoneypunct<std::uint16_t>({true,
        _ZNSt10moneypunctIwLb1EEC1EPKcm_nid_postfix, _ZNSt10moneypunctIwLb1EEC2EPKcm_nid_postfix,
        _ZNSt10moneypunctIwLb1EEC1ERKSt8_Locinfomb_nid_postfix, _ZNSt10moneypunctIwLb1EEC2ERKSt8_Locinfomb_nid_postfix,
        _ZNSt10moneypunctIwLb1EEC1Em_nid_postfix, _ZNSt10moneypunctIwLb1EEC2Em_nid_postfix,
        _ZNSt10moneypunctIwLb1EED0Ev_nid_postfix, _ZNSt10moneypunctIwLb1EED1Ev_nid_postfix, _ZNSt10moneypunctIwLb1EED2Ev_nid_postfix}, locinfo);
    CheckWideGetcat(false, _ZNSt10moneypunctIwLb0EE7_GetcatEPPKNSt6locale5facetEPKS1__nid_postfix);
    CheckWideGetcat(true, _ZNSt10moneypunctIwLb1EE7_GetcatEPPKNSt6locale5facetEPKS1__nid_postfix);
    CheckMpunctMembers<char>(_ZNSt7_MpunctIcEC2EPKcmbb_nid_postfix, _ZNSt7_MpunctIcE5_InitERKSt8_Locinfob_nid_postfix,
        _ZNSt7_MpunctIcED1Ev_nid_postfix, _ZNSt7_MpunctIcED0Ev_nid_postfix, locinfo);
    CheckMpunctMembers<std::uint16_t>(_ZNSt7_MpunctIwEC2EPKcmbb_nid_postfix, _ZNSt7_MpunctIwE5_InitERKSt8_Locinfob_nid_postfix,
        _ZNSt7_MpunctIwED1Ev_nid_postfix, _ZNSt7_MpunctIwED0Ev_nid_postfix, locinfo);
}

}

int main() {
    std::array<void*, 10> heapApi{};
    heapApi[0] = reinterpret_cast<void*>(&HeapAllocate);
    heapApi[1] = reinterpret_cast<void*>(&HeapFree);
    heapApi[2] = reinterpret_cast<void*>(&HeapCalloc);
    heapApi[3] = reinterpret_cast<void*>(&HeapReallocate);
    heapApi[4] = reinterpret_cast<void*>(&HeapAlign);
    heapApi[5] = reinterpret_cast<void*>(&HeapRealign);
    heapApi[6] = reinterpret_cast<void*>(&HeapPosixAlign);
    ApplicationHeapRegister_nid_no_patch(heapApi.data());

    GuestLocale::LocinfoStorage locinfo{};
    _ZNSt8_LocinfoC1EPKc_nid_postfix(&locinfo, "C");

    CheckMoneypunct<char>({false,
        _ZNSt10moneypunctIcLb0EEC1EPKcm_nid_postfix, _ZNSt10moneypunctIcLb0EEC2EPKcm_nid_postfix,
        _ZNSt10moneypunctIcLb0EEC1ERKSt8_Locinfomb_nid_postfix, _ZNSt10moneypunctIcLb0EEC2ERKSt8_Locinfomb_nid_postfix,
        _ZNSt10moneypunctIcLb0EEC1Em_nid_postfix, _ZNSt10moneypunctIcLb0EEC2Em_nid_postfix,
        _ZNSt10moneypunctIcLb0EED0Ev_nid_postfix, _ZNSt10moneypunctIcLb0EED1Ev_nid_postfix, _ZNSt10moneypunctIcLb0EED2Ev_nid_postfix}, &locinfo);
    CheckMoneypunct<char>({true,
        _ZNSt10moneypunctIcLb1EEC1EPKcm_nid_postfix, _ZNSt10moneypunctIcLb1EEC2EPKcm_nid_postfix,
        _ZNSt10moneypunctIcLb1EEC1ERKSt8_Locinfomb_nid_postfix, _ZNSt10moneypunctIcLb1EEC2ERKSt8_Locinfomb_nid_postfix,
        _ZNSt10moneypunctIcLb1EEC1Em_nid_postfix, _ZNSt10moneypunctIcLb1EEC2Em_nid_postfix,
        _ZNSt10moneypunctIcLb1EED0Ev_nid_postfix, _ZNSt10moneypunctIcLb1EED1Ev_nid_postfix, _ZNSt10moneypunctIcLb1EED2Ev_nid_postfix}, &locinfo);
    CheckMoneypunct<std::uint16_t>({false,
        _ZNSt10moneypunctIwLb0EEC1EPKcm_nid_postfix, nullptr,
        _ZNSt10moneypunctIwLb0EEC1ERKSt8_Locinfomb_nid_postfix, nullptr,
        _ZNSt10moneypunctIwLb0EEC1Em_nid_postfix, nullptr,
        nullptr, nullptr, nullptr}, &locinfo);
    CheckMoneypunct<std::uint16_t>({true, nullptr, nullptr,
        nullptr, _ZNSt10moneypunctIwLb1EEC2ERKSt8_Locinfomb_nid_postfix,
        nullptr, nullptr,
        _ZNSt10moneypunctIwLb1EED0Ev_nid_postfix, nullptr, nullptr}, &locinfo);
    auto* international = NewFacet<std::uint16_t>();
    _ZNSt10moneypunctIwLb1EEC2ERKSt8_Locinfomb_nid_postfix(international, &locinfo, 0, true);
    RequireClassic(international, true, "the international _Locinfo constructor reads the C monetary conventions");
    _ZNSt10moneypunctIwLb1EED0Ev_nid_postfix(international);
    Require(g_liveAllocations == 0, "the international deleting destructor releases the facet and its strings");
    CheckMakpat(&locinfo);
    CheckNarrowAllocationFailure(&locinfo);
    CheckNarrowGetcat(false, _ZNSt10moneypunctIcLb0EE7_GetcatEPPKNSt6locale5facetEPKS1__nid_postfix);
    CheckNarrowGetcat(true, _ZNSt10moneypunctIcLb1EE7_GetcatEPPKNSt6locale5facetEPKS1__nid_postfix);
    CheckMpunct<char>(_ZNSt7_MpunctIcEC2Emb_nid_postfix, _ZNSt7_MpunctIcED0Ev_nid_postfix);
    CheckMpunct<std::uint16_t>(_ZNSt7_MpunctIwEC2Emb_nid_postfix, _ZNSt7_MpunctIwED0Ev_nid_postfix);
    CheckRemainingMembers(&locinfo);

    _ZNSt8_LocinfoD1Ev_nid_postfix(&locinfo);
    Require(g_liveAllocations == 0, "all moneypunct heap allocations were released");
    std::puts("libc internal moneypunct checks passed");
    return 0;
}
