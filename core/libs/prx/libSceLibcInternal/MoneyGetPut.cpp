#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libSceLibcInternal/include/InventoryExports6.hpp"
#include "prx/libSceLibcInternal/include/PendingExports.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "SceTypes.hpp"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>

namespace {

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

void APS5_VABI DestroyMoneyFacet(GuestLocale::Facet*) {}

void APS5_VABI DeleteMoneyFacet(GuestLocale::Facet* self) {
    if (self == nullptr) throw std::invalid_argument("money facet delete: null object");
    _ZdlPv_nid_no_patch(self);
}

void APS5_VABI RetainMoneyFacet(GuestLocale::Facet* self) {
    if (self == nullptr) throw std::invalid_argument("money facet retain: null object");
    std::atomic_ref<std::uint32_t>(self->references).fetch_add(1);
}

GuestLocale::Facet* APS5_VABI ReleaseMoneyFacet(GuestLocale::Facet* self) {
    if (self == nullptr) throw std::invalid_argument("money facet release: null object");
    return std::atomic_ref<std::uint32_t>(self->references).fetch_sub(1) == 1 ? self : nullptr;
}

GuestLocale::InputIterator APS5_VABI WideMoneyDoGetLongDouble(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, bool international, GuestLocale::IosBase* stream, std::int32_t* state, long double* value) {
    return _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix(self, first, last, international, stream, state, value);
}

GuestLocale::InputIterator APS5_VABI WideMoneyDoGetString(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, bool international, GuestLocale::IosBase* stream, std::int32_t* state, void* value) {
    return _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERSbIwS2_SaIwEE_nid_postfix(self, first, last, international, stream, state, static_cast<GuestLocale::String*>(value));
}

GuestLocale::OutputIterator APS5_VABI WideMoneyDoPutLongDouble(const GuestLocale::Facet* self, GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, std::uint16_t fill, long double value) {
    return _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE6do_putES3_bRSt8ios_basewe_nid_postfix(self, out, international, stream, fill, value);
}

GuestLocale::OutputIterator APS5_VABI WideMoneyDoPutString(const GuestLocale::Facet* self, GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, std::uint16_t fill, const void* value) {
    return _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE6do_putES3_bRSt8ios_basewRKSbIwS2_SaIwEE_nid_postfix(self, out, international, stream, fill, static_cast<const GuestLocale::String*>(value));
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

void InitMoneyFacet(GuestLocale::Facet* self, const GuestLocale::FacetVtable* vtable, std::size_t refs, const char* function) {
    const GuestLocale::Facet facet{vtable, static_cast<std::uint32_t>(refs), static_cast<std::uint32_t>(static_cast<std::uint64_t>(refs) >> 32)};
    const int savedErrno = errno;
    const bool copied = GuestWritable_nid_no_patch(self, sizeof(facet)) && GuestCopyOut_nid_no_patch(self, &facet, sizeof(facet));
    errno = savedErrno;
    if (!copied) GuestFault_nid_no_patch(function);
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

void CreateWideMoneyFacet(GuestLocale::Facet** facet, const GuestLocale::FacetVtable* vtable, const char* function) {
    if (facet != nullptr) {
        GuestLocale::Facet* existing = nullptr;
        if (!CopyIn(facet, existing)) throw std::invalid_argument(std::string(function) + ": unreadable facet pointer");
        if (existing == nullptr) {
            const GuestWriteScope facetWrite(facet, sizeof(*facet));
            if (!facetWrite.ok) throw std::invalid_argument(std::string(function) + ": unwritable facet pointer");
            struct FacetGuard {
                void* ptr;
                ~FacetGuard() noexcept {
                    if (ptr != nullptr) {
                        try {
                            _ZdlPv_nid_no_patch(ptr);
                        } catch (...) {
                        }
                    }
                }
            } guard{_Znwm_nid_no_patch(sizeof(GuestLocale::Facet))};
            const GuestLocale::Facet value{vtable, 0, 0};
            if (!CopyOut(guard.ptr, value)) throw std::invalid_argument(std::string(function) + ": unwritable facet object");
            auto* object = static_cast<GuestLocale::Facet*>(guard.ptr);
            if (!CopyOut(facet, object)) throw std::invalid_argument(std::string(function) + ": unwritable facet pointer");
            guard.ptr = nullptr;
        }
    }
}

void ConstructWideMoneyFacet(GuestLocale::Facet* self, const GuestLocale::LocinfoStorage* info, const GuestLocale::FacetVtable* vtable, std::size_t refs, const char* function) {
    if (self == nullptr) throw std::invalid_argument(std::string(function) + ": null object");
    if (info == nullptr) throw std::invalid_argument(std::string(function) + ": null _Locinfo");
    InitMoneyFacet(self, vtable, refs, function);
}

void ConstructDefaultWideMoneyPut(GuestLocale::Facet* self, std::size_t refs, const char* function) {
    if (self == nullptr) throw std::invalid_argument(std::string(function) + ": null object");
    InitMoneyFacet(self, &g_wideMoneyPutVtable.facet, refs, function);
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
    InitMoneyFacet(self, &g_wideMoneyGetVtable.facet, refs, __func__);
}

std::size_t APS5_VABI _ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_postfix(GuestLocale::Facet** facet, const GuestLocale::Implementation* const*) {
    CreateWideMoneyFacet(facet, &g_wideMoneyGetVtable.facet, "money_get<wchar_t>::_Getcat");
    return MonetaryCategory;
}

void APS5_VABI _ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC2ERKSt8_Locinfom_nid_postfix(GuestLocale::Facet* self, const GuestLocale::LocinfoStorage* info, std::size_t refs) {
    if (self == nullptr) throw std::invalid_argument("money_put<wchar_t>::money_put: null object");
    if (info == nullptr) throw std::invalid_argument("money_put<wchar_t>::money_put: null _Locinfo");
    InitMoneyFacet(self, &g_wideMoneyPutVtable.facet, refs, __func__);
}

GuestLocale::OutputIterator APS5_VABI _ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE4_PutES3_St22_String_const_iteratorISt11_String_valISt13_Simple_typesIwEEEm_nid_postfix(GuestLocale::OutputIterator out, const std::uint16_t* source, std::size_t count) {
    if (count != 0 && source == nullptr) throw std::invalid_argument("money_put<wchar_t>::_Put: null source");
    constexpr std::size_t Chunk = 256;
    std::uint16_t elements[Chunk];
    std::size_t offset = 0;
    while (offset < count && !out.failed) {
        const std::size_t size = std::min(count - offset, Chunk);
        if (!GuestCopyIn_nid_no_patch(elements, source + offset, size * sizeof(std::uint16_t)))
            throw std::invalid_argument("money_put<wchar_t>::_Put: an unreadable source");
        for (std::size_t index = 0; index < size && !out.failed; ++index) PutWideElement(out, elements[index]);
        offset += size;
    }
    return out;
}

void APS5_VABI _ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC1ERKSt8_Locinfom_nid_postfix(GuestLocale::Facet* self, const GuestLocale::LocinfoStorage* info, std::size_t refs) {
    ConstructWideMoneyFacet(self, info, &g_wideMoneyGetVtable.facet, refs, __func__);
}

void APS5_VABI _ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC2ERKSt8_Locinfom_nid_postfix(GuestLocale::Facet* self, const GuestLocale::LocinfoStorage* info, std::size_t refs) {
    ConstructWideMoneyFacet(self, info, &g_wideMoneyGetVtable.facet, refs, __func__);
}

void APS5_VABI _ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC1Em_nid_postfix(GuestLocale::Facet* self, std::size_t refs) {
    if (self == nullptr) throw std::invalid_argument("money_get<wchar_t>::money_get: null object");
    InitMoneyFacet(self, &g_wideMoneyGetVtable.facet, refs, __func__);
}

void APS5_VABI _ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC1ERKSt8_Locinfom_nid_postfix(GuestLocale::Facet* self, const GuestLocale::LocinfoStorage* info, std::size_t refs) {
    ConstructWideMoneyFacet(self, info, &g_wideMoneyPutVtable.facet, refs, __func__);
}

void APS5_VABI _ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC1Em_nid_postfix(GuestLocale::Facet* self, std::size_t refs) {
    ConstructDefaultWideMoneyPut(self, refs, __func__);
}

void APS5_VABI _ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC2Em_nid_postfix(GuestLocale::Facet* self, std::size_t refs) {
    ConstructDefaultWideMoneyPut(self, refs, __func__);
}

std::size_t APS5_VABI _ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_postfix(GuestLocale::Facet** facet, const GuestLocale::Implementation* const*) {
    CreateWideMoneyFacet(facet, &g_wideMoneyPutVtable.facet, "money_put<wchar_t>::_Getcat");
    return MonetaryCategory;
}

GuestLocale::OutputIterator APS5_VABI _ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE4_RepES3_wm_nid_postfix(GuestLocale::OutputIterator out, std::uint16_t element, std::size_t count) {
    for (std::size_t index = 0; index < count && !out.failed; ++index) PutWideElement(out, element);
    return out;
}

}
