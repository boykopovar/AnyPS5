#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "SceTypes.hpp"
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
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

void APS5_VABI DestroyWideMessages_nid_no_patch(GuestLocale::Facet*) {}

void APS5_VABI DeleteWideMessages_nid_no_patch(GuestLocale::Facet* self) {
    if (self == nullptr) throw std::invalid_argument("messages<wchar_t> delete: null facet");
    _ZdlPv_nid_no_patch(self);
}

void APS5_VABI RetainWideMessages_nid_no_patch(GuestLocale::Facet* self) {
    if (self == nullptr) throw std::invalid_argument("messages<wchar_t> retain: null facet");
    std::atomic_ref<std::uint32_t>(self->references).fetch_add(1);
}

GuestLocale::Facet* APS5_VABI ReleaseWideMessages_nid_no_patch(GuestLocale::Facet* self) {
    if (self == nullptr) throw std::invalid_argument("messages<wchar_t> release: null facet");
    return std::atomic_ref<std::uint32_t>(self->references).fetch_sub(1) == 1 ? self : nullptr;
}

std::int32_t APS5_VABI OpenWideMessages_nid_no_patch(const GuestLocale::Facet*, const GuestLocale::String*, const void*) {
    return -1;
}

GuestLocale::String* APS5_VABI GetWideMessages_nid_no_patch(GuestLocale::String* result, const GuestLocale::Facet*, std::int32_t, std::int32_t, std::int32_t, const GuestLocale::String* fallback) {
    return LibcCopyWideString_nid_no_patch(result, fallback);
}

void APS5_VABI CloseWideMessages_nid_no_patch(const GuestLocale::Facet*, std::int32_t) {}

const GuestLocale::MessagesVtable g_wideMessagesVtable{
    {DestroyWideMessages_nid_no_patch, DeleteWideMessages_nid_no_patch, RetainWideMessages_nid_no_patch, ReleaseWideMessages_nid_no_patch},
    OpenWideMessages_nid_no_patch, GetWideMessages_nid_no_patch, CloseWideMessages_nid_no_patch};

const GuestLocale::FacetVtable* NarrowVtable() {
    return reinterpret_cast<const GuestLocale::FacetVtable*>(&_ZTVSt8messagesIcE_nid_postfix[2]);
}

void Construct(void* self, const GuestLocale::FacetVtable* vtable, std::size_t references, const char* function) {
    if (self == nullptr) throw std::invalid_argument(std::string(function) + ": null object");
    auto* facet = static_cast<GuestLocale::Facet*>(self);
    facet->vtable = vtable;
    facet->references = static_cast<std::uint32_t>(references);
    facet->reserved = static_cast<std::uint32_t>(static_cast<std::uint64_t>(references) >> 32);
}

void ConstructNamed(void* self, const char* localeName, const GuestLocale::FacetVtable* vtable, std::size_t references, const char* function) {
    if (self == nullptr) throw std::invalid_argument(std::string(function) + ": null object");
    GuestLocale::LocinfoStorage locinfo;
    _ZNSt8_LocinfoC1EPKc_nid_postfix(&locinfo, localeName);
    _ZNSt8_LocinfoD1Ev_nid_postfix(&locinfo);
    Construct(self, vtable, references, function);
}

void ConstructFrom(void* self, const GuestLocale::LocinfoStorage* locinfo, const GuestLocale::FacetVtable* vtable, std::size_t references, const char* function) {
    if (locinfo == nullptr) throw std::invalid_argument(std::string(function) + ": null _Locinfo");
    Construct(self, vtable, references, function);
}

std::size_t Getcat(GuestLocale::Facet** facet, const GuestLocale::Implementation* const* locale, const GuestLocale::FacetVtable* vtable, const char* function) {
    if (facet != nullptr) {
        GuestLocale::Facet* existing = nullptr;
        if (!CopyIn(facet, existing)) throw std::invalid_argument(std::string(function) + ": unreadable facet pointer");
        if (existing == nullptr) {
            if (locale == nullptr) throw std::invalid_argument(std::string(function) + ": null locale");
            const GuestLocale::Implementation* implementation = nullptr;
            if (!CopyIn(locale, implementation)) throw std::invalid_argument(std::string(function) + ": unreadable locale pointer");
            if (implementation == nullptr) throw std::invalid_argument(std::string(function) + ": null locale");
            const char* name = "";
            if (!CopyIn(&implementation->name, name)) throw std::invalid_argument(std::string(function) + ": unreadable locale name");
            if (name == nullptr) name = "";
            const GuestWriteScope facetWrite(facet, sizeof(*facet));
            if (!facetWrite.ok) throw std::invalid_argument(std::string(function) + ": unwritable facet pointer");
            struct FacetGuard {
                void* pointer;
                ~FacetGuard() noexcept {
                    if (pointer != nullptr) {
                        try {
                            _ZdlPv_nid_no_patch(pointer);
                        } catch (...) {
                        }
                    }
                }
            } guard{_Znwm_nid_no_patch(sizeof(GuestLocale::Facet))};
            ConstructNamed(guard.pointer, name, vtable, 0, function);
            auto* object = static_cast<GuestLocale::Facet*>(guard.pointer);
            if (!CopyOut(facet, object)) throw std::invalid_argument(std::string(function) + ": unwritable facet pointer");
            guard.pointer = nullptr;
        }
    }
    return 6;
}

}

extern "C" {

void APS5_VABI _ZNSt8messagesIcEC1EPKcm_nid_postfix(void* self, const char* localeName, std::size_t references) {
    ConstructNamed(self, localeName, NarrowVtable(), references, "messages<char>::messages");
}

void APS5_VABI _ZNSt8messagesIcEC1ERKSt8_Locinfom_nid_postfix(void* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t references) {
    ConstructFrom(self, locinfo, NarrowVtable(), references, "messages<char>::messages");
}

void APS5_VABI _ZNSt8messagesIcEC2ERKSt8_Locinfom_nid_postfix(void* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t references) {
    ConstructFrom(self, locinfo, NarrowVtable(), references, "messages<char>::messages");
}

void APS5_VABI _ZNSt8messagesIcEC2Em_nid_postfix(void* self, std::size_t references) {
    Construct(self, NarrowVtable(), references, "messages<char>::messages");
}

void APS5_VABI _ZNSt8messagesIcEC1Em_nid_postfix(void* self, std::size_t references) {
    Construct(self, NarrowVtable(), references, "messages<char>::messages");
}

void APS5_VABI _ZNSt8messagesIcEC2EPKcm_nid_postfix(void* self, const char* localeName, std::size_t references) {
    ConstructNamed(self, localeName, NarrowVtable(), references, "messages<char>::messages");
}

void APS5_VABI _ZNSt8messagesIwEC1EPKcm_nid_postfix(void* self, const char* localeName, std::size_t references) {
    ConstructNamed(self, localeName, &g_wideMessagesVtable.facet, references, "messages<wchar_t>::messages");
}

void APS5_VABI _ZNSt8messagesIwEC1ERKSt8_Locinfom_nid_postfix(void* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t references) {
    ConstructFrom(self, locinfo, &g_wideMessagesVtable.facet, references, "messages<wchar_t>::messages");
}

void APS5_VABI _ZNSt8messagesIwEC2Em_nid_postfix(void* self, std::size_t references) {
    Construct(self, &g_wideMessagesVtable.facet, references, "messages<wchar_t>::messages");
}

void APS5_VABI _ZNSt8messagesIwEC1Em_nid_postfix(void* self, std::size_t references) {
    Construct(self, &g_wideMessagesVtable.facet, references, "messages<wchar_t>::messages");
}

void APS5_VABI _ZNSt8messagesIwEC2EPKcm_nid_postfix(void* self, const char* localeName, std::size_t references) {
    ConstructNamed(self, localeName, &g_wideMessagesVtable.facet, references, "messages<wchar_t>::messages");
}

void APS5_VABI _ZNSt8messagesIwEC2ERKSt8_Locinfom_nid_postfix(void* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t references) {
    ConstructFrom(self, locinfo, &g_wideMessagesVtable.facet, references, "messages<wchar_t>::messages");
}

std::size_t APS5_VABI _ZNSt8messagesIcE7_GetcatEPPKNSt6locale5facetEPKS1__nid_postfix(GuestLocale::Facet** facet, const GuestLocale::Implementation* const* locale) {
    return Getcat(facet, locale, NarrowVtable(), "messages<char>::_Getcat");
}

std::size_t APS5_VABI _ZNSt8messagesIwE7_GetcatEPPKNSt6locale5facetEPKS1__nid_postfix(GuestLocale::Facet** facet, const GuestLocale::Implementation* const* locale) {
    return Getcat(facet, locale, &g_wideMessagesVtable.facet, "messages<wchar_t>::_Getcat");
}

}
