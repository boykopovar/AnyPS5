#ifndef CORE_LIBS_PRX_LIBSCEFREETYPE_INCLUDE_GUESTOBJECTS_HPP
#define CORE_LIBS_PRX_LIBSCEFREETYPE_INCLUDE_GUESTOBJECTS_HPP

#include "prx/libSceFreeType/include/GuestFreeType.hpp"
#include "prx/libSceFreeType/include/GuestList.hpp"
#include "prx/libSceFreeType/include/GuestSfntTables.hpp"

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_SYSTEM_H

#include <algorithm>
#include <bit>
#include <cstdint>
#include <list>
#include <map>
#include <memory>
#include <vector>

namespace FreeType {

struct GuestFace;

constexpr bool InGlyphFormatRange(std::uint32_t format) {
    constexpr std::uint32_t largest = std::max({static_cast<std::uint32_t>(FT_GLYPH_FORMAT_NONE), static_cast<std::uint32_t>(FT_GLYPH_FORMAT_COMPOSITE),
                                                static_cast<std::uint32_t>(FT_GLYPH_FORMAT_BITMAP), static_cast<std::uint32_t>(FT_GLYPH_FORMAT_OUTLINE),
                                                static_cast<std::uint32_t>(FT_GLYPH_FORMAT_PLOTTER), static_cast<std::uint32_t>(FT_GLYPH_FORMAT_SVG)});
    return std::bit_width(format) <= std::bit_width(largest);
}

struct GuestLibrary {
    FT_Library host = nullptr;
    std::list<std::unique_ptr<GuestFace>> faces;
    std::uint64_t references = 1;
    GuestMemoryRec* guestMemory = nullptr;
    std::unique_ptr<FT_MemoryRec_> memory;
};

extern "C" void UnregisterBitmap_nid_no_patch(const GuestBitmap* bitmap);

struct GuestSize {
    GuestSizeRec rec{};
    FT_Size host = nullptr;
};

struct RasterTargetSpan {
    unsigned char* begin = nullptr;
    std::size_t bytes = 0;
};

RasterTargetSpan RasterTargetSpan_nid_no_patch(const GuestBitmap& target);

struct GuestStreamBridge {
    GuestStreamRec* guest = nullptr;
    FT_StreamRec_ host{};
    bool closed = false;
};

extern "C" void FreeTypeSyncCharmaps_nid_no_patch(GuestFace& face);

struct CharmapRemoval;

struct CharMapMemory {
    GuestMemoryRec guest{};
    FT_Memory host = nullptr;
};

struct GuestFace {
    GuestFaceRec rec{};
    GuestGlyphSlotRec slot{};
    GuestSizeRec size{};
    GuestLibrary* library = nullptr;
    FT_Face host = nullptr;
    bool finalized = false;
    FT_Size initialSize = nullptr;
    bool sizeInitialized = false;
    std::list<GuestSize> sizes;
    std::vector<unsigned char> bytes;
    std::vector<GuestBitmapSize> fixedSizes;
    std::map<FT_CharMap, GuestCMap> charmaps;
    CharMapMemory charmapMemory{};
    CharmapRemoval* charmapRemoval = nullptr;
    const GuestCMapClass* nativeCharmapClass = nullptr;
    std::map<FT_CharMap, GuestCharMapRec*> customCharmaps;
    std::vector<GuestCharMapRec*> charmapPointers;
    std::vector<GuestVector> outlinePoints;
    GuestSfntTables sfntTables{};
    std::unique_ptr<GuestStreamBridge> stream;

    ~GuestFace() { UnregisterBitmap_nid_no_patch(&slot.bitmap); }
};

void RegisterBitmap_nid_no_patch(GuestFace& face);
extern "C" int FreeTypeNewGlyph_nid_no_patch(GuestLibrary* library, std::uint32_t format, GuestGlyphRec** target);
extern "C" int FreeTypeNewCacheManager_nid_no_patch(GuestLibrary* library, std::uint32_t maxFaces, std::uint32_t maxSizes,
                                                  std::uint64_t maxBytes, GuestFaceRequester requester, void* reqData, void** target, const char* function);
bool RegisterCacheLibrary_nid_no_patch(GuestLibrary* library);
bool DestroyCacheManagers_nid_no_patch(GuestLibrary* library);

GuestFace* FaceOf(const GuestFaceRec* face);
GuestFace* FaceOf(const GuestGlyphSlotRec* slot);
void SyncFace(GuestFace& face);
void SyncFaceMetrics(GuestFace& face);
void SyncSize(GuestFace& face);
void SyncSizePointer_nid_no_patch(GuestFace& face);
void SyncSizeRecord_nid_no_patch(GuestFace& face, GuestSizeRec& rec, FT_Size host);
void SyncSlot(GuestFace& face);

}

extern "C" void FreeTypeSyncFace_nid_no_patch(FreeType::GuestFaceRec* face);
extern "C" void FreeTypeSyncVariation_nid_no_patch(FreeType::GuestFaceRec* face);
extern "C" FT_GlyphSlot FreeTypeGlyphSlotHost_nid_no_patch(FreeType::GuestGlyphSlotRec* slot);
extern "C" void FreeTypeSyncGlyphSlot_nid_no_patch(FreeType::GuestGlyphSlotRec* slot);
extern "C" bool FreeTypeIsRegisteredBitmap_nid_no_patch(const FreeType::GuestBitmap* bitmap);
extern "C" bool FreeTypeSyncBitmap_nid_no_patch(FreeType::GuestBitmap* guest, const FT_Bitmap& bitmap);
extern "C" bool FreeTypeIsRegisteredLibrary_nid_no_patch(const FreeType::GuestLibrary* library);
extern "C" void FreeTypeSyncSize_nid_no_patch(FreeType::GuestFaceRec* face);

#endif
