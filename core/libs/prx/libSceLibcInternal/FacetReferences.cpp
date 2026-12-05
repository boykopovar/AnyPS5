#include "prx/libSceLibcInternal/include/FacetReferences.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace {

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() { errno = savedErrno; }
};

class GuestWriteScope {
public:
    GuestWriteScope(void* pointer, std::size_t bytes, const char* message)
        : savedErrno(), guard(pointer ? pointer : nullptr, pointer ? bytes : 0) {
        if (!bytes) return;
        if (!pointer || !guard.Open() || !GuestWritable_nid_no_patch(pointer, bytes))
            throw std::invalid_argument(message);
    }
    GuestWriteScope(const GuestWriteScope&) = delete;
    GuestWriteScope& operator=(const GuestWriteScope&) = delete;

private:
    ErrnoGuard savedErrno;
    GuestArena::HostWrite guard;
};

std::uint32_t* ReferencesPointer(GuestLocale::Facet* self, const char* message) {
    if (self == nullptr)
        throw std::invalid_argument(message);
    const auto base = reinterpret_cast<std::uintptr_t>(self);
    constexpr std::size_t refOffset = offsetof(GuestLocale::Facet, references);
    if (refOffset > std::numeric_limits<std::uintptr_t>::max() - base)
        throw std::invalid_argument(message);
    const std::uintptr_t refAddr = base + refOffset;
    if (sizeof(std::uint32_t) - 1 > std::numeric_limits<std::uintptr_t>::max() - refAddr ||
        refAddr % alignof(std::uint32_t) != 0)
        throw std::invalid_argument(message);
    auto* pointer = reinterpret_cast<std::uint32_t*>(refAddr);
    ErrnoGuard guard;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(pointer, sizeof(std::uint32_t));
    if (!GuestReadable_nid_no_patch(pointer, sizeof(std::uint32_t)))
        throw std::invalid_argument(message);
    return pointer;
}

}

extern "C" {

void APS5_VABI _ZNSt6locale5facet7_IncrefEv_nid_postfix(GuestLocale::Facet* self) {
    constexpr const char* message = "std::locale::facet::_Incref: invalid facet";
    std::uint32_t* references = ReferencesPointer(self, message);
    GuestWriteScope writeScope(references, sizeof(std::uint32_t), message);
    std::atomic_ref<std::uint32_t>(*references).fetch_add(1);
}

GuestLocale::Facet* APS5_VABI _ZNSt6locale5facet7_DecrefEv_nid_postfix(GuestLocale::Facet* self) {
    constexpr const char* message = "std::locale::facet::_Decref: invalid facet";
    std::uint32_t* references = ReferencesPointer(self, message);
    GuestWriteScope writeScope(references, sizeof(std::uint32_t), message);
    return std::atomic_ref<std::uint32_t>(*references).fetch_sub(1) == 1 ? self : nullptr;
}

}
