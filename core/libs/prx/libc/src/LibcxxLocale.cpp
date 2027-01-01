#include "prx/libc/include/CodecvtUtf.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include "prx/libc/include/LibcxxIosInit.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace GuestLocale {
LibcxxFacet* LibcxxClassicCtype_nid_no_patch();
std::size_t LibcxxClassicFacetIndex_nid_no_patch(LibcxxLocaleId& facet);
LibcxxFacet* LibcxxClassicFacet_nid_no_patch(LibcxxLocaleId* id);
LibcxxFacet* LibcxxNamedCollate_nid_no_patch();
}

struct GuestLocale::LibcxxLocaleImp {
    std::atomic<std::int64_t> sharedOwners;
    std::vector<GuestLocale::LibcxxFacet*> facets;
    const char* name;
};

namespace {

using GuestLocale::LibcxxFacet;
using GuestLocale::LibcxxLocale;
using GuestLocale::LibcxxLocaleId;
using GuestLocale::LibcxxLocaleImp;

LibcxxFacet* ClassicTimePut();

bool IsStaticFacet(const LibcxxFacet* facet) {
    return facet == ClassicTimePut() || facet == LibcxxNumPutFacet_nid_no_patch() || facet == LibcxxWideNumPutFacet_nid_no_patch();
}

LibcxxLocaleId* const classicFacetIds[] {
    &_ZNSt3__15ctypeIcE2idE_nid_postfix,
    &_ZNSt3__17codecvtIcc11__mbstate_tE2idE_nid_postfix,
    &_ZNSt3__17codecvtIDic11__mbstate_tE2idE_nid_postfix,
    &_ZNSt3__17collateIcE2idE_nid_postfix,
    &_ZNSt3__18messagesIcE2idE_nid_postfix,
    &_ZNSt3__18numpunctIcE2idE_nid_postfix,
    &_ZNSt3__18numpunctIwE2idE_nid_postfix,
    &_ZNSt3__18time_putIcNS_19ostreambuf_iteratorIcNS_11char_traitsIcEEEEE2idE_nid_postfix,
    &_ZNSt3__17num_putIcNS_19ostreambuf_iteratorIcNS_11char_traitsIcEEEEE2idE_nid_postfix,
    &_ZNSt3__15ctypeIwE2idE_nid_postfix,
    &_ZNSt3__17collateIwE2idE_nid_postfix,
    &_ZNSt3__17num_putIwNS_19ostreambuf_iteratorIwNS_11char_traitsIwEEEEE2idE_nid_postfix,
};

bool IsInstallableFacet(const LibcxxFacet* facet) {
    if (facet == nullptr || reinterpret_cast<std::uintptr_t>(facet) % alignof(std::int64_t) != 0) return false;
    const GuestLocale::LibcxxFacetVtable* vtable = nullptr;
    if (!GuestPtr<const GuestLocale::LibcxxFacetVtable* const>(&facet->vtable).CopyIn(vtable) || vtable == nullptr) return false;
    decltype(GuestLocale::LibcxxFacetVtable::onZeroShared) onZeroShared = nullptr;
    return GuestPtr<const decltype(onZeroShared)>(&vtable->onZeroShared).CopyIn(onZeroShared) && onZeroShared != nullptr;
}

void AddShared(LibcxxFacet* facet) {
    if (IsStaticFacet(facet)) return;
    std::atomic_ref<std::int64_t>(facet->sharedOwners).fetch_add(1, std::memory_order_relaxed);
}

void ReleaseShared(LibcxxFacet* facet) {
    if (IsStaticFacet(facet)) return;
    if (std::atomic_ref<std::int64_t>(facet->sharedOwners).fetch_sub(1, std::memory_order_acq_rel) == 0)
        facet->vtable->onZeroShared(facet);
}

void Acquire(LibcxxLocaleImp* imp) {
    imp->sharedOwners.fetch_add(1, std::memory_order_relaxed);
}

void Release(LibcxxLocaleImp* imp) {
    if (imp->sharedOwners.fetch_sub(1, std::memory_order_acq_rel) != 0) return;
    std::unique_ptr<LibcxxLocaleImp> owned(imp);
    for (LibcxxFacet* facet : owned->facets)
        if (facet != nullptr) ReleaseShared(facet);
}

void APS5_VABI DeleteCharCodecvt(LibcxxFacet* facet) {
    _ZNSt3__17codecvtIcc11__mbstate_tED2Ev_nid_postfix(facet);
    _ZdlPv_nid_postfix(facet);
}

bool APS5_VABI CharCodecvtAlwaysNoconv(const void*) { return true; }

struct CharCodecvtVtable {
    std::intptr_t offsetToTop;
    const LibcException::MultipleTypeRecord<2>* type;
    GuestLocale::LibcxxFacetVtable facet;
    decltype(&_ZNKSt3__17codecvtIcc11__mbstate_tE6do_outERS1_PKcS5_RS5_PcS7_RS7__nid_postfix) out;
    decltype(&_ZNKSt3__17codecvtIcc11__mbstate_tE5do_inERS1_PKcS5_RS5_PcS7_RS7__nid_postfix) in;
    decltype(&_ZNKSt3__17codecvtIcc11__mbstate_tE10do_unshiftERS1_PcS4_RS4__nid_postfix) unshift;
    decltype(&_ZNKSt3__17codecvtIcc11__mbstate_tE11do_encodingEv_nid_postfix) encoding;
    decltype(&CharCodecvtAlwaysNoconv) alwaysNoconv;
    decltype(&_ZNKSt3__17codecvtIcc11__mbstate_tE9do_lengthERS1_PKcS5_m_nid_postfix) length;
    decltype(&_ZNKSt3__17codecvtIcc11__mbstate_tE13do_max_lengthEv_nid_postfix) maxLength;
};
static_assert(offsetof(CharCodecvtVtable, facet) == 0x10);
static_assert(offsetof(CharCodecvtVtable, alwaysNoconv) == 0x48);
static_assert(sizeof(CharCodecvtVtable) == 0x60);

LibcxxFacet* ClassicCharCodecvt() {
    static const CharCodecvtVtable vtable{
        0, &_ZTINSt3__17codecvtIcc11__mbstate_tEE_nid_postfix,
        {_ZNSt3__17codecvtIcc11__mbstate_tED2Ev_nid_postfix, DeleteCharCodecvt,
         _ZNSt3__16locale5facet16__on_zero_sharedEv_nid_postfix},
        _ZNKSt3__17codecvtIcc11__mbstate_tE6do_outERS1_PKcS5_RS5_PcS7_RS7__nid_postfix,
        _ZNKSt3__17codecvtIcc11__mbstate_tE5do_inERS1_PKcS5_RS5_PcS7_RS7__nid_postfix,
        _ZNKSt3__17codecvtIcc11__mbstate_tE10do_unshiftERS1_PcS4_RS4__nid_postfix,
        _ZNKSt3__17codecvtIcc11__mbstate_tE11do_encodingEv_nid_postfix, CharCodecvtAlwaysNoconv,
        _ZNKSt3__17codecvtIcc11__mbstate_tE9do_lengthERS1_PKcS5_m_nid_postfix,
        _ZNKSt3__17codecvtIcc11__mbstate_tE13do_max_lengthEv_nid_postfix,
    };
    static LibcxxFacet codecvt{&vtable.facet, 0};
    return &codecvt;
}

LibcxxLocaleImp* MakeClassic() {
    auto imp = std::make_unique<LibcxxLocaleImp>(0, std::vector<LibcxxFacet*>{}, "C");
    for (LibcxxLocaleId* id : classicFacetIds) {
        const auto index = GuestLocale::LibcxxClassicFacetIndex_nid_no_patch(*id);
        if (index >= imp->facets.size()) imp->facets.resize(index + 1);
        if (id == &_ZNSt3__15ctypeIcE2idE_nid_postfix) {
            imp->facets[index] = GuestLocale::LibcxxClassicCtype_nid_no_patch();
        } else if (id == &_ZNSt3__18time_putIcNS_19ostreambuf_iteratorIcNS_11char_traitsIcEEEEE2idE_nid_postfix) {
            imp->facets[index] = ClassicTimePut();
        } else if (id == &_ZNSt3__17num_putIcNS_19ostreambuf_iteratorIcNS_11char_traitsIcEEEEE2idE_nid_postfix) {
            imp->facets[index] = LibcxxNumPutFacet_nid_no_patch();
        } else if (id == &_ZNSt3__17num_putIwNS_19ostreambuf_iteratorIwNS_11char_traitsIwEEEEE2idE_nid_postfix) {
            imp->facets[index] = LibcxxWideNumPutFacet_nid_no_patch();
        } else {
            imp->facets[index] = GuestLocale::LibcxxClassicFacet_nid_no_patch(id);
        }
    }
    const auto codecvtIndex = GuestLocale::LibcxxClassicFacetIndex_nid_no_patch(
        _ZNSt3__17codecvtIcc11__mbstate_tE2idE_nid_postfix);
    imp->facets[codecvtIndex] = ClassicCharCodecvt();
    const auto utf32CodecvtIndex = GuestLocale::LibcxxClassicFacetIndex_nid_no_patch(
        _ZNSt3__17codecvtIDic11__mbstate_tE2idE_nid_postfix);
    imp->facets[utf32CodecvtIndex] = GuestLocale::LibcxxClassicUtf32Codecvt_nid_no_patch();
    return imp.release();
}

const LibcxxLocale& Classic() {
    static const LibcxxLocale classic {MakeClassic()};
    return classic;
}

constexpr int NameTooLong = 63;

std::mutex globalMutex;

LibcxxLocale& Global() {
    static LibcxxLocale global = [] {
        Acquire(Classic().imp);
        return Classic();
    }();
    return global;
}

LibcxxLocaleImp* AcquireGlobal() {
    const std::lock_guard lock(globalMutex);
    LibcxxLocaleImp* imp = Global().imp;
    Acquire(imp);
    return imp;
}

LibcxxLocaleImp* MakeNamed(const std::string& name) {
    if (!name.empty() && name != "C")
        _ZSt15_Xruntime_errorPKc_nid_postfix(("collate_byname<char>::collate_byname failed to construct for " + name).c_str());
    auto imp = std::make_unique<LibcxxLocaleImp>(0, Classic().imp->facets, name.empty() ? "" : "C");
    for (LibcxxFacet* facet : imp->facets)
        if (facet != nullptr) AddShared(facet);
    LibcxxFacet* const collate = GuestLocale::LibcxxNamedCollate_nid_no_patch();
    AddShared(collate);
    const auto index = GuestLocale::LibcxxClassicFacetIndex_nid_no_patch(_ZNSt3__17collateIcE2idE_nid_postfix);
    ReleaseShared(std::exchange(imp->facets[index], collate));
    return imp.release();
}

std::string ReadLibcxxString(const void* string) {
    std::array<unsigned char, 24> representation{};
    if (!GuestCopyIn_nid_no_patch(representation.data(), string, representation.size())) APS5_INVALID_ARG_EX;
    if ((representation[0] & 1) == 0) {
        const std::size_t size = representation[0] >> 1;
        if (size > representation.size() - 2) APS5_INVALID_ARG_EX;
        return {reinterpret_cast<const char*>(representation.data()) + 1, size};
    }
    std::uint64_t size = 0;
    std::uintptr_t data = 0;
    std::memcpy(&size, representation.data() + 8, sizeof(size));
    std::memcpy(&data, representation.data() + 16, sizeof(data));
    std::string text;
    std::array<char, 1024> block{};
    while (text.size() < size) {
        const auto count = std::min<std::uint64_t>(block.size(), size - text.size());
        if (!GuestCopyIn_nid_no_patch(block.data(), reinterpret_cast<const void*>(data + text.size()), count)) APS5_INVALID_ARG_EX;
        text.append(block.data(), count);
    }
    return text;
}

LibcxxLocaleImp* ImpOf(const LibcxxLocale* locale) {
    if (locale == nullptr) APS5_INVALID_ARG_EX;
    LibcxxLocaleImp* imp = nullptr;
    if (!GuestPtr<LibcxxLocaleImp* const>(&locale->imp).CopyIn(imp) || imp == nullptr) APS5_INVALID_ARG_EX;
    return imp;
}

void WriteImp(LibcxxLocale* locale, LibcxxLocaleImp* imp) {
    if (locale == nullptr || !GuestPtr<LibcxxLocaleImp*>(&locale->imp).CopyOut(imp)) APS5_INVALID_ARG_EX;
}

LibcxxFacet* FacetAt(const LibcxxLocale* locale, LibcxxLocaleId* id) {
    const LibcxxLocaleImp* imp = ImpOf(locale);
    const auto index = static_cast<std::size_t>(_ZNSt3__16locale2id5__getEv_nid_postfix(id));
    return index < imp->facets.size() ? imp->facets[index] : nullptr;
}

using NarrowChar = char (APS5_VABI*)(const LibcxxFacet*, char, char);
using FormatTime = void* (APS5_VABI*)(const LibcxxFacet*, void*, void*, char, const GuestTm*, char, char);
using Overflow = int (APS5_VABI*)(void*, int);

struct TimeOutputBuffer {
    const void* vtable;
    std::byte prefix[0x28];
    char* current;
    char* end;
};

static_assert(offsetof(TimeOutputBuffer, current) == 0x30);
static_assert(offsetof(TimeOutputBuffer, end) == 0x38);

template <typename T>
T Read(const T* address) {
    T value{};
    if (!GuestPtr<const T>(address).CopyIn(value)) APS5_INVALID_ARG_EX;
    return value;
}

template <typename TMethod>
TMethod Virtual(const void* vtable, std::size_t offset) {
    if (vtable == nullptr) APS5_INVALID_ARG_EX;
    const auto method = Read(reinterpret_cast<const TMethod*>(static_cast<const std::byte*>(vtable) + offset));
    if (method == nullptr) APS5_INVALID_ARG_EX;
    return method;
}

void* Emit(void* output, char value) {
    if (output == nullptr) return nullptr;
    auto* const buffer = static_cast<TimeOutputBuffer*>(output);
    auto* const current = Read(&buffer->current);
    if (current == Read(&buffer->end)) {
        const auto overflow = Virtual<Overflow>(Read(&buffer->vtable), 0x68);
        return overflow(buffer, static_cast<unsigned char>(value)) == -1 ? nullptr : output;
    }
    if (!GuestPtr<char>(current).CopyOut(value) || !GuestPtr<char*>(&buffer->current).CopyOut(current + 1))
        APS5_INVALID_ARG_EX;
    return output;
}

void* APS5_VABI FormatClassicTime(const LibcxxFacet*, void* output, void*, char, const GuestTm* time,
                                 char conversion, char modifier) {
    if (output == nullptr) return nullptr;
    const char format[]{'%', modifier == 0 ? conversion : modifier, modifier == 0 ? '\0' : conversion, '\0'};
    const auto formatted = GuestLocale::FormatTimeConversion(Read(time), format, conversion);
    for (char character : formatted) {
        output = Emit(output, character);
        if (output == nullptr) break;
    }
    return output;
}

LibcxxFacet* ClassicTimePut() {
    static const LibcException::TypeRecord type{
        _ZTINSt3__16locale5facetE_nid_postfix.vtable,
        "NSt3__18time_putIcNS_19ostreambuf_iteratorIcNS_11char_traitsIcEEEEEE",
        &_ZTINSt3__16locale5facetE_nid_postfix,
    };
    struct Vtable {
        std::ptrdiff_t offset;
        const LibcException::TypeRecord* type;
        GuestLocale::LibcxxFacetVtable facet;
        FormatTime put;
    };
    static_assert(offsetof(Vtable, put) - offsetof(Vtable, facet) == 0x18);

    static const Vtable vtable{
        0, &type,
        {_ZNSt3__16locale5facetD2Ev_nid_postfix, _ZNSt3__16locale5facetD2Ev_nid_postfix,
         _ZNSt3__16locale5facet16__on_zero_sharedEv_nid_postfix},
        FormatClassicTime,
    };
    static LibcxxFacet facet{&vtable.facet, 0};
    return &facet;
}

}

extern "C" {

void APS5_VABI _ZNSt3__16localeC1Ev_nid_postfix(LibcxxLocale* self) {
    if (self == nullptr) APS5_INVALID_ARG_EX;
    LibcxxLocaleImp* imp = AcquireGlobal();
    try {
        WriteImp(self, imp);
    } catch (...) {
        Release(imp);
        throw;
    }
}

void APS5_VABI _ZNSt3__16localeC1EPKc_nid_postfix(LibcxxLocale* self, const char* name) {
    if (self == nullptr) APS5_INVALID_ARG_EX;
    if (name == nullptr) _ZSt15_Xruntime_errorPKc_nid_postfix("locale constructed with null");
    std::string text;
    int error = 0;
    std::size_t maximum = 1024;
    do {
        error = CopyGuestString_nid_no_patch(name, maximum, text);
        maximum *= 2;
    } while (error == NameTooLong);
    if (error != 0) APS5_INVALID_ARG_EX;
    LibcxxLocaleImp* imp = MakeNamed(text);
    try {
        WriteImp(self, imp);
    } catch (...) {
        Release(imp);
        throw;
    }
}

void APS5_VABI _ZNSt3__16localeC1ERKNS_12basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix(LibcxxLocale* self, const void* name) {
    if (self == nullptr) APS5_INVALID_ARG_EX;
    const std::string text = ReadLibcxxString(name);
    if (text.find('\0') != std::string::npos) NotImplemented_nid_no_patch(__func__);
    LibcxxLocaleImp* imp = MakeNamed(text);
    try {
        WriteImp(self, imp);
    } catch (...) {
        Release(imp);
        throw;
    }
}

LibcxxLocale* APS5_VABI _ZNSt3__16locale6globalERKS0__nid_postfix(LibcxxLocale* result, const LibcxxLocale* locale) {
    if (result == nullptr) APS5_INVALID_ARG_EX;
    LibcxxLocaleImp* const imp = ImpOf(locale);
    Acquire(imp);
    LibcxxLocaleImp* previous = nullptr;
    {
        const std::lock_guard lock(globalMutex);
        previous = std::exchange(Global().imp, imp);
    }
    try {
        WriteImp(result, previous);
    } catch (...) {
        Release(previous);
        throw;
    }
    if (std::strcmp(imp->name, "*") != 0) setlocale_nid_postfix(0, imp->name);
    return result;
}

void APS5_VABI _ZNSt3__16localeC1ERKS0__nid_postfix(LibcxxLocale* self, const LibcxxLocale* other) {
    if (self == nullptr) APS5_INVALID_ARG_EX;
    LibcxxLocaleImp* imp = ImpOf(other);
    WriteImp(self, imp);
    Acquire(imp);
}

void APS5_VABI _ZNSt3__16localeD1Ev_nid_postfix(LibcxxLocale* self) {
    Release(ImpOf(self));
}

const LibcxxLocale* APS5_VABI _ZNSt3__16localeaSERKS0__nid_postfix(LibcxxLocale* self, const LibcxxLocale* other) {
    LibcxxLocaleImp* previous = ImpOf(self);
    LibcxxLocaleImp* imp = ImpOf(other);
    Acquire(imp);
    try {
        WriteImp(self, imp);
    } catch (...) {
        Release(imp);
        throw;
    }
    Release(previous);
    return self;
}

void APS5_VABI _ZNSt3__16locale14__install_ctorERKS0_PNS0_5facetEl_nid_postfix(
    LibcxxLocale* self, const LibcxxLocale* other, LibcxxFacet* facet, std::int64_t id
) {
    if (self == nullptr) APS5_INVALID_ARG_EX;
    LibcxxLocaleImp* source = ImpOf(other);
    if (facet == nullptr) {
        WriteImp(self, source);
        Acquire(source);
        return;
    }
    if (!IsInstallableFacet(facet) || id < 0) APS5_INVALID_ARG_EX;
    const auto index = static_cast<std::size_t>(id);
    std::unique_ptr<LibcxxLocaleImp> imp;
    try {
        imp = std::make_unique<LibcxxLocaleImp>(0, source->facets, "*");
        imp->facets.resize(std::max(imp->facets.size(), index + 1));
    } catch (...) {
        AddShared(facet);
        ReleaseShared(facet);
        throw;
    }
    for (LibcxxFacet* installed : imp->facets)
        if (installed != nullptr) AddShared(installed);
    AddShared(facet);
    LibcxxFacet* replaced = std::exchange(imp->facets[index], facet);
    if (replaced != nullptr) ReleaseShared(replaced);
    LibcxxLocaleImp* raw = imp.release();
    try {
        WriteImp(self, raw);
    } catch (...) {
        Release(raw);
        throw;
    }
}

const LibcxxLocale* APS5_VABI _ZNSt3__16locale7classicEv_nid_postfix() {
    return &Classic();
}

void* APS5_VABI _ZNKSt3__16locale4nameEv_nid_postfix(void* result, const LibcxxLocale* self) {
    const char* name = ImpOf(self)->name;
    const std::size_t size = std::strlen(name);
    std::array<char, 24> representation{};
    representation[0] = static_cast<char>(2 * size);
    std::memcpy(representation.data() + 1, name, size);
    if (!GuestCopyOut_nid_no_patch(result, representation.data(), representation.size())) APS5_INVALID_ARG_EX;
    return result;
}

bool APS5_VABI _ZNKSt3__16localeeqERKS0__nid_postfix(const LibcxxLocale* self, const LibcxxLocale* other) {
    const LibcxxLocaleImp* left = ImpOf(self);
    const LibcxxLocaleImp* right = ImpOf(other);
    return left == right || (std::strcmp(left->name, "*") != 0 && std::strcmp(left->name, right->name) == 0);
}

bool APS5_VABI _ZNKSt3__16locale9has_facetERNS0_2idE_nid_postfix(const LibcxxLocale* self, LibcxxLocaleId* id) {
    return FacetAt(self, id) != nullptr;
}

LibcxxFacet* APS5_VABI _ZNKSt3__16locale9use_facetERNS0_2idE_nid_postfix(const LibcxxLocale* self, LibcxxLocaleId* id) {
    LibcxxFacet* facet = FacetAt(self, id);
    if (facet == nullptr) __cxa_bad_cast_nid_postfix();
    return facet;
}

void* APS5_VABI _ZNKSt3__18time_putIcNS_19ostreambuf_iteratorIcNS_11char_traitsIcEEEEE3putES4_RNS_8ios_baseEcPK2tmPKcSC__nid_postfix(
    const LibcxxFacet* self, void* output, void* stream, char fill, const GuestTm* time,
    const char* first, const char* last) {
    LibcxxLocale locale{};
    _ZNKSt3__18ios_base6getlocEv_nid_postfix(&locale, stream);
    const std::unique_ptr<LibcxxLocale, decltype(&_ZNSt3__16localeD1Ev_nid_postfix)> owned(
        &locale, _ZNSt3__16localeD1Ev_nid_postfix);
    const auto* const ctype = _ZNKSt3__16locale9use_facetERNS0_2idE_nid_postfix(owned.get(), &_ZNSt3__15ctypeIcE2idE_nid_postfix);
    const auto narrow = [ctype](char value) -> char {
        return Virtual<NarrowChar>(Read(&ctype->vtable), 0x48)(ctype, value, '\0');
    };

    auto cursor = reinterpret_cast<std::uintptr_t>(first);
    const auto end = reinterpret_cast<std::uintptr_t>(last);
    if (cursor > end) APS5_INVALID_ARG_EX;
    while (cursor < end) {
        const auto* literal = reinterpret_cast<const char*>(cursor++);
        if (narrow(Read(literal)) != '%' || cursor == end) {
            output = Emit(output, Read(literal));
            continue;
        }

        const auto* next = reinterpret_cast<const char*>(cursor++);
        char conversion = narrow(Read(next));
        char modifier = 0;
        if (conversion == 'E' || conversion == 'O') {
            if (cursor == end) {
                output = Emit(output, Read(literal));
                output = Emit(output, Read(next));
                break;
            }
            modifier = conversion;
            conversion = narrow(Read(reinterpret_cast<const char*>(cursor++)));
        }
        if (self == nullptr) APS5_INVALID_ARG_EX;
        output = Virtual<FormatTime>(Read(&self->vtable), 0x18)(self, output, stream, fill, time, conversion, modifier);
    }
    return output;
}

}
