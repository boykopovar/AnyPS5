#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <type_traits>
#include "prx/libSceFreeType/include/GuestObjects.hpp"
#include "prx/libharfbuzz/include/InventoryExports.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "IcuScriptNames.hpp"

#include <hb-ft.h>

namespace {

using GuestGetInterface = const void* (APS5_VABI *)(void*, const char*);
using GuestLoadTable = int (APS5_VABI *)(FreeType::GuestFaceRec*, std::uint64_t, std::int64_t, std::uint8_t*, std::uint64_t*);

struct GuestModuleClass {
    std::uint64_t flags;
    std::int64_t size;
    const char* name;
    std::int64_t version;
    std::int64_t requiredVersion;
    const void* moduleInterface;
    void* init;
    void* done;
    GuestGetInterface getInterface;
};

static_assert(sizeof(GuestModuleClass) == 72 && offsetof(GuestModuleClass, getInterface) == 64);

template <typename T>
bool GuestCopyInPreservingErrno(T& out, const void* source) {
    const int savedErrno = errno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, sizeof(T));
    const bool ok = GuestReadable_nid_no_patch(source, sizeof(T)) && GuestCopyIn_nid_no_patch(&out, source, sizeof(T));
    errno = savedErrno;
    return ok;
}

template <typename T>
bool GuestCopyOutPreservingErrno(void* destination, const T& value) {
    const int savedErrno = errno;
    const bool ok = GuestCopyOut_nid_no_patch(destination, &value, sizeof(T));
    errno = savedErrno;
    return ok;
}

struct HostWriteGuard {
    void* pointer{nullptr};
    std::size_t bytes{0};
    bool open{false};
    bool writable{false};

    HostWriteGuard(void* destination, std::size_t size) : pointer(destination), bytes(size) {
        const int savedErrno = errno;
        open = GuestArena::GuestArenaBeginHostWrite_nid_postfix(pointer, bytes);
        writable = open && GuestWritable_nid_no_patch(pointer, bytes);
        errno = savedErrno;
    }

    ~HostWriteGuard() {
        if (!open) return;
        const int savedErrno = errno;
        GuestArena::GuestArenaEndHostWrite_nid_postfix(pointer, bytes);
        errno = savedErrno;
    }

    HostWriteGuard(const HostWriteGuard&) = delete;
    HostWriteGuard& operator=(const HostWriteGuard&) = delete;
};

bool CreatingFromStreamFaults(const void* stream) {
    if (!stream) return true;
    const auto* record = static_cast<const unsigned char*>(stream);
    FreeType::GuestStreamIoFunc read = nullptr;
    if (!GuestCopyInPreservingErrno(read, record + offsetof(FreeType::GuestStreamRec, read))) return true;
    if (read) return false;
    std::uint8_t* base = nullptr;
    std::uint64_t size = 0;
    if (!GuestCopyInPreservingErrno(base, record + offsetof(FreeType::GuestStreamRec, base)) ||
        !GuestCopyInPreservingErrno(size, record + offsetof(FreeType::GuestStreamRec, size))) {
        return true;
    }
    std::array<std::uint8_t, 4> tag{};
    const auto length = static_cast<std::uint32_t>(size);
    if (!base || length < tag.size() || length >= (1u << 31)) return false;
    if (!GuestCopyInPreservingErrno(tag, base)) return true;
    constexpr std::array<std::array<std::uint8_t, 4>, 4> SingleFontTags{{{0, 1, 0, 0}, {'O', 'T', 'T', 'O'}, {'t', 'r', 'u', 'e'}, {'t', 'y', 'p', '1'}}};
    constexpr std::uint32_t OffsetTableBytes = 12;
    std::uint16_t tableCount = 0;
    return length >= OffsetTableBytes && std::ranges::find(SingleFontTags, tag) != SingleFontTags.end() &&
           !GuestCopyInPreservingErrno(tableCount, base + tag.size());
}

template <typename T>
T ReadGuest(const void* source, const char* caller) {
    T value{};
    if (!source || !GuestCopyInPreservingErrno(value, source)) GuestFault_nid_no_patch(caller);
    return value;
}

GuestLoadTable FindTableLoader(const FreeType::GuestFaceRec* face, const char* caller) {
    const auto* record = reinterpret_cast<const unsigned char*>(face);
    const auto flags = ReadGuest<std::int64_t>(record + offsetof(FreeType::GuestFaceRec, face_flags), caller);
    if (!(flags & FT_FACE_FLAG_SFNT)) return nullptr;
    auto* const driver = ReadGuest<void*>(record + offsetof(FreeType::GuestFaceRec, driver), caller);
    const auto* moduleClass = ReadGuest<const unsigned char*>(driver, caller);
    if (!moduleClass) GuestFault_nid_no_patch(caller);
    const auto getInterface = ReadGuest<GuestGetInterface>(moduleClass + offsetof(GuestModuleClass, getInterface), caller);
    if (!getInterface) return nullptr;
    const auto* service = getInterface(driver, "sfnt-table");
    if (!service) return nullptr;
    const auto loadTable = ReadGuest<GuestLoadTable>(service, caller);
    if (!loadTable) GuestFault_nid_no_patch(caller);
    return loadTable;
}

hb_blob_t* ReferenceForeignTable(hb_face_t*, hb_tag_t tag, void* opaque) {
    auto* const face = static_cast<FreeType::GuestFaceRec*>(opaque);
    const auto loadTable = FindTableLoader(face, "hb_ft_face_create_cached_nid_postfix");
    if (!loadTable) return nullptr;
    std::uint64_t length = 0;
    if (loadTable(face, tag, 0, nullptr, &length)) return nullptr;
    auto* const buffer = static_cast<std::uint8_t*>(std::malloc(length));
    if (!buffer) return nullptr;
    if (loadTable(face, tag, 0, buffer, &length)) {
        std::free(buffer);
        return nullptr;
    }
    return hb_blob_create(reinterpret_cast<const char*>(buffer), static_cast<unsigned>(length), HB_MEMORY_MODE_WRITABLE, buffer, std::free);
}

hb_face_t* CreateForeignFace(FreeType::GuestFaceRec* face, const char* caller) {
    const auto record = ReadGuest<FreeType::GuestFaceRec>(face, caller);
    if (CreatingFromStreamFaults(record.stream)) GuestFault_nid_no_patch(caller);
    const auto stream = ReadGuest<FreeType::GuestStreamRec>(record.stream, caller);
    const auto index = static_cast<unsigned>(record.face_index);
    hb_face_t* created = nullptr;
    if (stream.read) {
        created = hb_face_create_for_tables(ReferenceForeignTable, face, nullptr);
    } else {
        auto* const blob = hb_blob_create(reinterpret_cast<const char*>(stream.base), static_cast<unsigned>(stream.size), HB_MEMORY_MODE_READONLY, nullptr, nullptr);
        created = hb_face_create(blob, index);
        hb_blob_destroy(blob);
    }
    hb_face_set_index(created, index);
    hb_face_set_upem(created, record.units_per_EM);
    return created;
}

void APS5_VABI FinalizeCachedFace(void* object) {
    if (!object) return;
    std::remove_reference_t<decltype(FreeType::GuestFaceRec::generic)> generic{};
    const auto* genericAddress = reinterpret_cast<const unsigned char*>(object) + offsetof(FreeType::GuestFaceRec, generic);
    if (!GuestCopyInPreservingErrno(generic, genericAddress)) return;
    hb_face_destroy(static_cast<hb_face_t*>(generic.data));
}

}

extern "C" {

hb_face_t* APS5_VABI hb_ft_face_create_cached_nid_postfix(FreeType::GuestFaceRec* face) {
    if (!face) GuestFault_nid_no_patch(__func__);
    FreeType::GuestFaceRec guestFace{};
    if (!GuestCopyInPreservingErrno(guestFace, face)) GuestFault_nid_no_patch(__func__);
    auto* const genericAddress = reinterpret_cast<unsigned char*>(face) + offsetof(FreeType::GuestFaceRec, generic);
    const auto* owner = static_cast<const FreeType::GuestFace*>(guestFace.internal);
    const bool foreign = !owner || &owner->rec != face;
    FT_Face host = nullptr;
    if (!foreign) {
        bool finalized = true;
        if (!GuestCopyInPreservingErrno(host, &owner->host) ||
            !GuestCopyInPreservingErrno(finalized, &owner->finalized) ||
            !host || finalized) {
            GuestFault_nid_no_patch(__func__);
        }
    }

    auto generic = guestFace.generic;
    if (!generic.data || generic.finalizer != FinalizeCachedFace) {
        const HostWriteGuard writeGuard(genericAddress, sizeof(generic));
        if (!writeGuard.writable) GuestFault_nid_no_patch(__func__);
        if (generic.finalizer) generic.finalizer(face);
        generic = {foreign ? CreateForeignFace(face, __func__) : hb_ft_face_create(host, nullptr), FinalizeCachedFace};
        if (!GuestCopyOutPreservingErrno(genericAddress, generic)) {
            hb_face_destroy(static_cast<hb_face_t*>(generic.data));
            GuestFault_nid_no_patch(__func__);
        }
    }
    return hb_face_reference(static_cast<hb_face_t*>(generic.data));
}

std::uint32_t APS5_VABI hb_icu_script_to_script_nid_postfix(std::int32_t scriptCode) {
    if (scriptCode < 0 || static_cast<std::size_t>(scriptCode) >= HarfBuzz::IcuScriptNames.size()) return HB_SCRIPT_INVALID;
    static const std::array<std::uint32_t, HarfBuzz::IcuScriptNames.size()> table = [] {
        std::array<std::uint32_t, HarfBuzz::IcuScriptNames.size()> values{};
        for (std::size_t i = 0; i < HarfBuzz::IcuScriptNames.size(); ++i) {
            const auto name = HarfBuzz::IcuScriptNames[i];
            values[i] = hb_script_from_string(name.data(), static_cast<int>(name.size()));
        }
        return values;
    }();
    return table[static_cast<std::size_t>(scriptCode)];
}

std::uint32_t APS5_VABI hb_ot_tag_to_script_nid_postfix(std::uint32_t tag) {
    const auto digit = static_cast<std::uint8_t>(tag & 0xFFu);
    if (digit == '2' || digit == '3') {
        switch (tag & 0xFFFFFF32u) {
        case 0x626E6732u:
            return 0x42656E67u;
        case 0x64657632u:
            return 0x44657661u;
        case 0x676A7232u:
            return 0x47756A72u;
        case 0x67757232u:
            return 0x47757275u;
        case 0x6B6E6432u:
            return 0x4B6E6461u;
        case 0x6D6C6D32u:
            return 0x4D6C796Du;
        case 0x6F727932u:
            return 0x4F727961u;
        case 0x746D6C32u:
            return 0x54616D6Cu;
        case 0x74656C32u:
            return 0x54656C75u;
        case 0x6D796D32u:
            return 0x4D796D72u;
        default:
            return 0x5A7A7A7Au;
        }
    }

    if (tag == 0x44464C54u) {
        return 0;
    }
    if (tag == 0x6D617468u) {
        return 0x5A6D7468u;
    }

    if ((tag & 0x0000FF00u) == 0x00002000u) {
        tag |= (tag >> 8) & 0x0000FF00u;
    }
    if ((tag & 0x000000FFu) == 0x00000020u) {
        tag |= (tag >> 8) & 0x000000FFu;
    }

    return tag & ~0x20000000u;
}

}
