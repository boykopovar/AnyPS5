#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libSceLibcInternal/include/InventoryExports6.hpp"
#include "prx/libSceLibcInternal/include/PendingExports.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/SonyCrt.hpp"
#include "SceTypes.hpp"
#include <atomic>
#include <cctype>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>

extern "C" {
extern std::uint64_t _ZNSt5ctypeIcE2idE_nid_postfix;
}

namespace {

const GuestLocale::CharMoneyGetVtable& CharMoneyGet(const GuestLocale::Facet* self) {
    return *reinterpret_cast<const GuestLocale::CharMoneyGetVtable*>(self->vtable);
}

const GuestLocale::WideMoneyGetVtable& WideMoneyGet(const GuestLocale::Facet* self) {
    return *reinterpret_cast<const GuestLocale::WideMoneyGetVtable*>(self->vtable);
}

const GuestLocale::CharMoneyPutVtable& CharMoneyPut(const GuestLocale::Facet* self) {
    return *reinterpret_cast<const GuestLocale::CharMoneyPutVtable*>(self->vtable);
}

const GuestLocale::WideMoneyPutVtable& WideMoneyPut(const GuestLocale::Facet* self) {
    return *reinterpret_cast<const GuestLocale::WideMoneyPutVtable*>(self->vtable);
}

constexpr std::size_t MonetaryCategory = 3;
constexpr std::size_t WideElementSize = sizeof(std::uint16_t);
constexpr std::int32_t IosEofBit = 0x1;
constexpr std::int32_t IosFailBit = 0x2;
constexpr std::int32_t IosShowBase = 0x80;
constexpr short MoneySpaceMask = 0x44;
constexpr char MoneyAtoms[] = "0123456789-";
constexpr std::size_t MoneyAtomCount = sizeof(MoneyAtoms) - 1;
constexpr std::size_t MoneyMinusAtom = 10;

struct InputStreambufVtable {
    const void* reserved[7];
    int (APS5_VABI *underflow)(GuestLocale::Streambuf* self);
    int (APS5_VABI *uflow)(GuestLocale::Streambuf* self);
};

static_assert(offsetof(InputStreambufVtable, underflow) == 0x38);
static_assert(offsetof(InputStreambufVtable, uflow) == 0x40);

struct CharInputIteratorState {
    GuestLocale::Streambuf* buffer;
    bool got;
    char value;
};

static_assert(sizeof(CharInputIteratorState) == sizeof(GuestLocale::InputIterator));

CharInputIteratorState FromGuestIterator(GuestLocale::InputIterator iterator) {
    CharInputIteratorState state{};
    std::memcpy(&state, &iterator, sizeof(state));
    return state;
}

GuestLocale::InputIterator ToGuestIterator(CharInputIteratorState state) {
    GuestLocale::InputIterator iterator{};
    std::memcpy(&iterator, &state, sizeof(iterator));
    return iterator;
}

const InputStreambufVtable& StreambufVirtuals(const GuestLocale::Streambuf* buffer) {
    if (buffer->vtable == nullptr) throw std::invalid_argument("money_get<char>: null streambuf vtable");
    return *reinterpret_cast<const InputStreambufVtable*>(buffer->vtable);
}

char** StreambufGetNext(GuestLocale::Streambuf* buffer) {
    return static_cast<char**>(const_cast<void*>(buffer->reserved[6]));
}

char** StreambufGetEnd(GuestLocale::Streambuf* buffer) {
    return static_cast<char**>(const_cast<void*>(buffer->reservedCounts[2]));
}

bool HasBufferedChar(GuestLocale::Streambuf* buffer, char**& nextSlot) {
    nextSlot = StreambufGetNext(buffer);
    char** endSlot = StreambufGetEnd(buffer);
    if (nextSlot == nullptr || endSlot == nullptr) return false;
    char* next = *nextSlot;
    char* end = *endSlot;
    if (next == nullptr || end == nullptr) return false;
    return reinterpret_cast<std::uintptr_t>(end) > reinterpret_cast<std::uintptr_t>(next);
}

char PeekChar(CharInputIteratorState& in) {
    if (in.got) return in.value;
    if (in.buffer != nullptr) {
        char** nextSlot = nullptr;
        if (HasBufferedChar(in.buffer, nextSlot)) {
            in.value = **nextSlot;
        } else {
            const int ch = StreambufVirtuals(in.buffer).underflow(in.buffer);
            if (ch == -1) in.buffer = nullptr;
            else in.value = static_cast<char>(ch);
        }
    }
    in.got = true;
    return in.value;
}

void AdvanceChar(CharInputIteratorState& in) {
    if (in.buffer != nullptr) {
        char** nextSlot = nullptr;
        if (HasBufferedChar(in.buffer, nextSlot)) {
            ++(*nextSlot);
            in.got = false;
            return;
        }
        if (StreambufVirtuals(in.buffer).uflow(in.buffer) != -1) {
            in.got = false;
            return;
        }
        in.buffer = nullptr;
    }
    in.got = true;
}

bool AtEnd(CharInputIteratorState& first, CharInputIteratorState& last) {
    if (!first.got) PeekChar(first);
    if (!last.got) PeekChar(last);
    return (first.buffer == nullptr) == (last.buffer == nullptr);
}

const GuestLocale::Facet* FindLocaleFacet(GuestLocale::IosBase* stream, std::uint64_t id, GuestLocale::GlobalLocaleHold& hold) {
    if (id == 0 || stream == nullptr || stream->locale == nullptr) return nullptr;
    const GuestLocale::Implementation* locale = *stream->locale;
    if (locale == nullptr) return nullptr;
    if (id < locale->facetCount && locale->facets != nullptr) {
        if (const GuestLocale::Facet* facet = locale->facets[id]) return facet;
    }
    if (locale->transparent) return hold.Find(id);
    return nullptr;
}

bool IsMoneySpace(const GuestLocale::Facet* ctype, char character) {
    if (ctype != nullptr) {
        const auto* facet = reinterpret_cast<const GuestLocale::CtypeFacet*>(ctype);
        if (facet->classification != nullptr) {
            return (facet->classification[static_cast<unsigned char>(character)] & MoneySpaceMask) != 0;
        }
    }
    return std::isspace(static_cast<unsigned char>(character)) != 0;
}

void WidenMoneyAtoms(const GuestLocale::Facet* ctype, char* units) {
    if (ctype != nullptr && ctype->vtable != nullptr) {
        const auto* vtable = reinterpret_cast<const GuestLocale::CtypeVtable*>(ctype->vtable);
        if (vtable->widenRange != nullptr) {
            vtable->widenRange(ctype, MoneyAtoms, MoneyAtoms + MoneyAtomCount, units);
            return;
        }
        if (vtable->widen != nullptr) {
            for (std::size_t index = 0; index < MoneyAtomCount; ++index) units[index] = vtable->widen(ctype, MoneyAtoms[index]);
            return;
        }
    }
    std::memcpy(units, MoneyAtoms, MoneyAtomCount);
}

std::size_t FindMoneyDigit(const char* units, char character) {
    for (std::size_t index = 0; index < 10; ++index) {
        if (units[index] == character) return index;
    }
    return 10;
}

GuestLocale::MoneyPattern MakeNegativeMoneyPattern(bool international, unsigned sepBySpace, unsigned symbolPrecedes, unsigned signPosition) {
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
    GuestLocale::MoneyPattern pattern{};
    std::memcpy(pattern.field, source, sizeof(pattern.field));
    return pattern;
}

std::string ParseCharMoneyField(CharInputIteratorState& first, CharInputIteratorState& last, bool international, GuestLocale::IosBase* stream, char* units) {
    if (stream == nullptr || units == nullptr) throw std::invalid_argument("money_get<char>::_Getmfld: null argument");
    GuestLocale::GlobalLocaleHold hold;
    const GuestLocale::Facet* ctype = FindLocaleFacet(stream, _ZNSt5ctypeIcE2idE_nid_postfix, hold);
    WidenMoneyAtoms(ctype, units);

    const SonyLconv* conventions = localeconv_nid_postfix();
    const auto* chars = reinterpret_cast<const unsigned char*>(conventions->chars);
    const std::string grouping = conventions->monetary[3] != nullptr ? conventions->monetary[3] : "";
    const std::string currency = conventions->monetary[international ? 1 : 0] != nullptr ? conventions->monetary[international ? 1 : 0] : "";
    const std::string posSign = 4 < chars[6] || conventions->monetary[6] == nullptr ? "" : conventions->monetary[6];
    const std::string negSign = 4 < chars[3] ? "-" : (conventions->monetary[5] != nullptr ? conventions->monetary[5] : "");
    const char decimalPoint = conventions->monetary[2] != nullptr ? conventions->monetary[2][0] : '\0';
    const char thousandsSep = conventions->monetary[4] != nullptr ? conventions->monetary[4][0] : '\0';
    const unsigned char rawFrac = chars[international ? 7 : 0];
    const int fractionDigits = rawFrac < CHAR_MAX ? static_cast<int>(rawFrac) : 0;
    const GuestLocale::MoneyPattern pattern = MakeNegativeMoneyPattern(international, chars[2], chars[1], chars[3]);

    std::string sign;
    bool negative = false;
    std::string value;
    bool bad = false;

    for (std::size_t index = 0; !bad && index < 4; ++index) {
        switch (pattern.field[index]) {
            case '$': {
                std::string symbol = currency;
                if (!symbol.empty()) {
                    if (((stream->flags & IosShowBase) == 0 && !AtEnd(first, last) && PeekChar(first) != symbol[0])
                        || (index == 3 && sign.size() <= 1 && (AtEnd(first, last) || PeekChar(first) != symbol[0]))) {
                        symbol.clear();
                    }
                }
                std::size_t matched = 0;
                while (!AtEnd(first, last) && matched != symbol.size() && PeekChar(first) == symbol[matched]) {
                    ++matched;
                    AdvanceChar(first);
                }
                bad = matched != symbol.size();
                break;
            }
            case '+': {
                if (AtEnd(first, last)) break;
                if (!posSign.empty() && posSign[0] == PeekChar(first)) {
                    AdvanceChar(first);
                    sign = posSign;
                } else if (!negSign.empty() && negSign[0] == PeekChar(first)) {
                    AdvanceChar(first);
                    sign = negSign;
                    negative = true;
                } else if (!posSign.empty() && negSign.empty()) {
                    negative = true;
                }
                break;
            }
            case 'v': {
                const char separator = grouping.empty() ? '\0' : thousandsSep;
                if (separator == '\0' || static_cast<unsigned char>(grouping[0]) >= CHAR_MAX) {
                    while (!AtEnd(first, last)) {
                        const std::size_t digit = FindMoneyDigit(units, PeekChar(first));
                        if (digit >= 10) break;
                        value += MoneyAtoms[digit];
                        AdvanceChar(first);
                    }
                } else {
                    std::string groups(1, '\0');
                    std::size_t group = 0;
                    while (!AtEnd(first, last)) {
                        const std::size_t digit = FindMoneyDigit(units, PeekChar(first));
                        if (digit < 10) {
                            value += MoneyAtoms[digit];
                            if (groups[group] != CHAR_MAX) ++groups[group];
                        } else if (groups[group] == '\0' || PeekChar(first) != separator) {
                            break;
                        } else {
                            groups.push_back('\0');
                            ++group;
                        }
                        AdvanceChar(first);
                    }
                    if (group != 0) {
                        if (static_cast<signed char>(groups[group]) > 0) ++group;
                        else bad = true;
                    }
                    for (const char* size = grouping.c_str(); !bad && group > 0;) {
                        if (*size == CHAR_MAX) break;
                        if ((--group > 0 && *size != groups[group])
                            || (group == 0 && static_cast<signed char>(*size) < static_cast<signed char>(groups[group]))) {
                            bad = true;
                        } else if (static_cast<signed char>(size[1]) > 0) {
                            ++size;
                        }
                    }
                    if (bad) break;
                }
                int seen = 0;
                if (decimalPoint != '\0' && !AtEnd(first, last) && PeekChar(first) == decimalPoint) {
                    for (;;) {
                        AdvanceChar(first);
                        if (AtEnd(first, last) || seen >= fractionDigits) break;
                        const std::size_t digit = FindMoneyDigit(units, PeekChar(first));
                        if (digit >= 10) break;
                        value += MoneyAtoms[digit];
                        ++seen;
                    }
                    if (seen < fractionDigits) bad = true;
                }
                if (value.empty()) bad = true;
                else {
                    for (; seen < fractionDigits; ++seen) value += '0';
                }
                break;
            }
            case ' ':
            case 'x': {
                if (index == 3) break;
                bool seen = false;
                while (!AtEnd(first, last) && IsMoneySpace(ctype, PeekChar(first))) {
                    AdvanceChar(first);
                    seen = true;
                }
                if (pattern.field[index] == ' ' && !seen) bad = true;
                break;
            }
            default:
                break;
        }
    }

    if (!bad && sign.size() > 1) {
        std::size_t matched = 1;
        while (!AtEnd(first, last) && PeekChar(first) == sign[matched]) {
            AdvanceChar(first);
            if (++matched == sign.size()) break;
        }
        bad = matched != sign.size();
    }

    if (bad) value.clear();
    else if (negative) value.insert(0, 1, '-');
    return value;
}

void APS5_VABI DestroyMoneyFacet(GuestLocale::Facet*) {}

void APS5_VABI DeleteMoneyFacet(GuestLocale::Facet* self) {
    if (self == nullptr) throw std::invalid_argument("money facet delete: null object");
    _ZdlPv_nid_postfix(self);
}

void APS5_VABI RetainMoneyFacet(GuestLocale::Facet* self) {
    if (self == nullptr) throw std::invalid_argument("money facet retain: null object");
    std::atomic_ref<std::uint32_t>(self->references).fetch_add(1);
}

GuestLocale::Facet* APS5_VABI ReleaseMoneyFacet(GuestLocale::Facet* self) {
    if (self == nullptr) throw std::invalid_argument("money facet release: null object");
    return std::atomic_ref<std::uint32_t>(self->references).fetch_sub(1) == 1 ? self : nullptr;
}

GuestLocale::InputIterator APS5_VABI WideMoneyDoGetLongDouble(const GuestLocale::Facet*, GuestLocale::InputIterator first, GuestLocale::InputIterator, bool, GuestLocale::IosBase*, std::int32_t*, long double*) {
    _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix();
    return first;
}

GuestLocale::InputIterator APS5_VABI WideMoneyDoGetString(const GuestLocale::Facet*, GuestLocale::InputIterator first, GuestLocale::InputIterator, bool, GuestLocale::IosBase*, std::int32_t*, void*) {
    _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERSbIwS2_SaIwEE_nid_postfix();
    return first;
}

GuestLocale::OutputIterator APS5_VABI WideMoneyDoPutLongDouble(const GuestLocale::Facet*, GuestLocale::OutputIterator out, bool, GuestLocale::IosBase*, std::uint16_t, long double) {
    _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE6do_putES3_bRSt8ios_basewe_nid_postfix();
    return out;
}

GuestLocale::OutputIterator APS5_VABI WideMoneyDoPutString(const GuestLocale::Facet*, GuestLocale::OutputIterator out, bool, GuestLocale::IosBase*, std::uint16_t, const void*) {
    _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE6do_putES3_bRSt8ios_basewRKSbIwS2_SaIwEE_nid_postfix();
    return out;
}

const GuestLocale::WideMoneyGetVtable g_wideMoneyGetVtable{
    {DestroyMoneyFacet, DeleteMoneyFacet, RetainMoneyFacet, ReleaseMoneyFacet},
    WideMoneyDoGetLongDouble,
    WideMoneyDoGetString,
};

const GuestLocale::WideMoneyPutVtable g_wideMoneyPutVtable{
    {DestroyMoneyFacet, DeleteMoneyFacet, RetainMoneyFacet, ReleaseMoneyFacet},
    WideMoneyDoPutLongDouble,
    WideMoneyDoPutString,
};

void InitMoneyFacet(GuestLocale::Facet* self, const GuestLocale::FacetVtable* vtable, std::size_t refs) {
    self->vtable = vtable;
    self->references = static_cast<std::uint32_t>(refs);
    self->reserved = static_cast<std::uint32_t>(static_cast<std::uint64_t>(refs) >> 32);
}

void PutWideElement(GuestLocale::OutputIterator& out, std::uint16_t element) {
    if (out.failed) return;
    GuestLocale::Streambuf* buffer = out.buffer;
    if (buffer == nullptr) {
        out.failed = true;
        return;
    }
    char* next = buffer->putNext != nullptr ? *buffer->putNext : nullptr;
    char* end = buffer->putEnd != nullptr ? *buffer->putEnd : nullptr;
    if (next != nullptr && end != nullptr && end >= next && static_cast<std::size_t>(end - next) >= WideElementSize) {
        *buffer->putNext = next + WideElementSize;
        std::memcpy(next, &element, WideElementSize);
        return;
    }
    if (buffer->vtable == nullptr || buffer->vtable->overflow == nullptr || buffer->vtable->overflow(buffer, element) == -1) {
        out.failed = true;
    }
}

}

extern "C" {

GuestLocale::InputIterator APS5_VABI _ZNKSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE3getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, bool international, GuestLocale::IosBase* stream, std::int32_t* state, long double* value) {
    return CharMoneyGet(self).getLongDouble(self, first, last, international, stream, state, value);
}

GuestLocale::InputIterator APS5_VABI sceLibcInternalMoneyGetString_nid_no_patch(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, bool international, GuestLocale::IosBase* stream, std::int32_t* state, GuestLocale::String* value) {
    return CharMoneyGet(self).getString(self, first, last, international, stream, state, value);
}
APS5_EXPORT("2fxdcyt5tGs", sceLibcInternalMoneyGetString_nid_no_patch);

GuestLocale::InputIterator APS5_VABI _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE3getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, bool international, GuestLocale::IosBase* stream, std::int32_t* state, long double* value) {
    return WideMoneyGet(self).getLongDouble(self, first, last, international, stream, state, value);
}

GuestLocale::InputIterator APS5_VABI _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE3getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERSbIwS2_SaIwEE_nid_postfix(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, bool international, GuestLocale::IosBase* stream, std::int32_t* state, void* value) {
    return WideMoneyGet(self).getString(self, first, last, international, stream, state, value);
}

GuestLocale::OutputIterator APS5_VABI _ZNKSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE3putES3_bRSt8ios_basece_nid_postfix(const GuestLocale::Facet* self, GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, char fill, long double units) {
    return CharMoneyPut(self).putLongDouble(self, out, international, stream, fill, units);
}

GuestLocale::OutputIterator APS5_VABI _ZNKSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE3putES3_bRSt8ios_basecRKSs_nid_postfix(const GuestLocale::Facet* self, GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, char fill, const GuestLocale::String* digits) {
    return CharMoneyPut(self).putString(self, out, international, stream, fill, digits);
}

GuestLocale::OutputIterator APS5_VABI _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE3putES3_bRSt8ios_basewe_nid_postfix(const GuestLocale::Facet* self, GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, std::uint16_t fill, long double units) {
    return WideMoneyPut(self).putLongDouble(self, out, international, stream, fill, units);
}

GuestLocale::OutputIterator APS5_VABI _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE3putES3_bRSt8ios_basewRKSbIwS2_SaIwEE_nid_postfix(const GuestLocale::Facet* self, GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, std::uint16_t fill, const void* digits) {
    return WideMoneyPut(self).putString(self, out, international, stream, fill, digits);
}

void APS5_VABI _ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC2Em_nid_postfix(GuestLocale::Facet* self, std::size_t refs) {
    if (self == nullptr) throw std::invalid_argument("money_get<wchar_t>::money_get: null object");
    InitMoneyFacet(self, &g_wideMoneyGetVtable.facet, refs);
}

std::size_t APS5_VABI _ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_postfix(GuestLocale::Facet** facet, const GuestLocale::Implementation* const*) {
    if (facet != nullptr && *facet == nullptr) {
        auto* object = static_cast<GuestLocale::Facet*>(_Znwm_nid_postfix(sizeof(GuestLocale::Facet)));
        _ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC2Em_nid_postfix(object, 0);
        *facet = object;
    }
    return MonetaryCategory;
}

void APS5_VABI _ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC2ERKSt8_Locinfom_nid_postfix(GuestLocale::Facet* self, const GuestLocale::LocinfoStorage* info, std::size_t refs) {
    if (self == nullptr) throw std::invalid_argument("money_put<wchar_t>::money_put: null object");
    if (info == nullptr) throw std::invalid_argument("money_put<wchar_t>::money_put: null _Locinfo");
    InitMoneyFacet(self, &g_wideMoneyPutVtable.facet, refs);
}

GuestLocale::InputIterator APS5_VABI _ZNKSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix(const GuestLocale::Facet*, GuestLocale::InputIterator first, GuestLocale::InputIterator last, bool international, GuestLocale::IosBase* stream, std::int32_t* state, long double* value) {
    if (stream == nullptr || state == nullptr || value == nullptr) throw std::invalid_argument("money_get<char>::do_get: null argument");
    CharInputIteratorState firstState = FromGuestIterator(first);
    CharInputIteratorState lastState = FromGuestIterator(last);
    char atoms[MoneyAtomCount]{};
    const std::string digits = ParseCharMoneyField(firstState, lastState, international, stream, atoms);
    if (AtEnd(firstState, lastState)) *state |= IosEofBit;
    if (digits.empty()) {
        *state |= IosFailBit;
        return ToGuestIterator(firstState);
    }
    char* end = nullptr;
    int error = 0;
    const long double parsed = _Stoldx_nid_postfix(digits.c_str(), &end, 0, &error);
    if (end == digits.c_str() || error != 0) *state |= IosFailBit;
    else *value = parsed;
    return ToGuestIterator(firstState);
}

GuestLocale::InputIterator APS5_VABI _ZNKSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERSs_nid_postfix(const GuestLocale::Facet*, GuestLocale::InputIterator first, GuestLocale::InputIterator last, bool international, GuestLocale::IosBase* stream, std::int32_t* state, GuestLocale::String* value) {
    if (stream == nullptr || state == nullptr || value == nullptr) throw std::invalid_argument("money_get<char>::do_get: null argument");
    CharInputIteratorState firstState = FromGuestIterator(first);
    CharInputIteratorState lastState = FromGuestIterator(last);
    char atoms[MoneyAtomCount]{};
    const std::string digits = ParseCharMoneyField(firstState, lastState, international, stream, atoms);
    if (AtEnd(firstState, lastState)) *state |= IosEofBit;
    if (digits.empty()) {
        *state |= IosFailBit;
        return ToGuestIterator(firstState);
    }
    std::string mapped(digits.size(), '\0');
    std::size_t index = 0;
    if (digits[0] == '-') mapped[index++] = atoms[MoneyMinusAtom];
    for (; index < digits.size(); ++index) mapped[index] = atoms[static_cast<std::size_t>(digits[index] - '0')];
    _ZNSs6assignEPKcm_nid_postfix(value, mapped.data(), mapped.size());
    return ToGuestIterator(firstState);
}

GuestLocale::String* APS5_VABI _ZNKSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE8_GetmfldERS3_S5_bRSt8ios_basePc_nid_postfix(GuestLocale::String* result, const GuestLocale::Facet*, GuestLocale::InputIterator* first, GuestLocale::InputIterator* last, bool international, GuestLocale::IosBase* stream, char* units) {
    if (result == nullptr || first == nullptr || last == nullptr || stream == nullptr || units == nullptr) {
        throw std::invalid_argument("money_get<char>::_Getmfld: null argument");
    }
    CharInputIteratorState firstState = FromGuestIterator(*first);
    CharInputIteratorState lastState = FromGuestIterator(*last);
    const std::string digits = ParseCharMoneyField(firstState, lastState, international, stream, units);
    *first = ToGuestIterator(firstState);
    *last = ToGuestIterator(lastState);
    return LibcAssignCString_nid_no_patch(result, digits.c_str());
}

GuestLocale::OutputIterator APS5_VABI _ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE4_PutES3_St22_String_const_iteratorISt11_String_valISt13_Simple_typesIwEEEm_nid_postfix(GuestLocale::OutputIterator out, const std::uint16_t* source, std::size_t count) {
    if (count != 0 && source == nullptr) throw std::invalid_argument("money_put<wchar_t>::_Put: null source");
    for (std::size_t index = 0; index < count && !out.failed; ++index) PutWideElement(out, source[index]);
    return out;
}

}
