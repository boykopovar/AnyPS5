// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef CORE_LIBS_PRX_LIBSCEFONT_INCLUDE_FONTINTERNAL_HPP
#define CORE_LIBS_PRX_LIBSCEFONT_INCLUDE_FONTINTERNAL_HPP

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <vector>

#include <ft2build.h>
#include FT_FREETYPE_H

#include "prx/libSceFont/include/FontDriver.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

namespace Font {

template <typename T>
bool CopyOutGuest(T* destination, const T& value) {
    return GuestCopyOut_nid_no_patch(destination, &value, sizeof(T));
}

template <typename T>
bool OutputWritable(T* destination) {
    const int savedErrno = errno;
    bool writable = false;
    {
        const GuestArena::HostWrite guard(destination, sizeof(T));
        writable = guard.Open() && GuestWritable_nid_no_patch(destination, sizeof(T));
    }
    errno = savedErrno;
    return writable;
}

template <typename T>
bool CopyInGuest(T& value, const T* source) {
    return GuestCopyIn_nid_no_patch(&value, source, sizeof(T));
}

constexpr std::uint8_t STYLE_FRAME_FLAG_SCALE = 0x01;
constexpr std::uint8_t STYLE_FRAME_FLAG_SLANT = 0x02;
constexpr std::uint8_t STYLE_FRAME_FLAG_WEIGHT = 0x04;
constexpr float POINTS_PER_INCH = 72.0f;

struct FaceSizeCache {
    bool valid = false;
    FT_F26Dot6 charW = 0;
    FT_F26Dot6 charH = 0;
    FT_UInt dpiX = 0;
    FT_UInt dpiY = 0;
    FT_F26Dot6 usedW = 0;
    FT_F26Dot6 usedH = 0;
    FT_Fixed appliedXScale = 0;
    FT_Fixed appliedYScale = 0;
    FT_UShort appliedXPpem = 0;
    FT_UShort appliedYPpem = 0;
};

struct CmapCacheEntry {
    bool valid = false;
    std::uint32_t code = 0;
    FT_Face face = nullptr;
    FT_UInt glyphIndex = 0;
};

struct GlyphMetricsKey {
    bool useCachedStyle = false;
    std::uint32_t code = 0;
    FT_F26Dot6 charW = 0;
    FT_F26Dot6 charH = 0;
    FT_UInt dpiX = 72;
    FT_UInt dpiY = 72;
    std::uint32_t slantBits = 0;
    bool operator==(const GlyphMetricsKey&) const = default;
};

struct GlyphMetricsCacheEntry {
    bool valid = false;
    GlyphMetricsKey key{};
    FontGlyphMetrics metrics{};
};

struct RenderedGlyphCacheEntry {
    bool valid = false;
    FT_Face face = nullptr;
    std::uint32_t glyphIndex = 0;
    FT_Fixed xScale = 0;
    FT_Fixed yScale = 0;
    FT_UShort xPpem = 0;
    FT_UShort yPpem = 0;
    std::uint32_t slantBits = 0;
    FT_Pos deltaX = 0;
    FT_Pos deltaY = 0;
    int glyphW = 0;
    int glyphH = 0;
    int bitmapLeft = 0;
    int bitmapTop = 0;
    FontGlyphMetrics metrics{};
    std::vector<std::uint8_t> pixels;
};

struct FallbackFace {
    std::shared_ptr<const std::vector<unsigned char>> data;
    FT_Face face = nullptr;
    std::uint32_t subFontIndex = 0;
    FaceSizeCache sizeCache{};
};

struct FontState {
    std::uint64_t generation = 0;
    std::shared_ptr<const std::vector<unsigned char>> faceData;
    FT_Face face = nullptr;
    std::vector<FallbackFace> fallbacks;
    std::map<int, int> scriptLanguages;
    int attribute = 0;
    FaceSizeCache faceSize{};
    std::array<CmapCacheEntry, 256> cmapCache{};
    std::array<GlyphMetricsCacheEntry, 256> metricsCache{};
    std::array<RenderedGlyphCacheEntry, 64> renderCache{};
    std::size_t renderCacheCursor = 0;

    FontState() = default;
    FontState(const FontState&) = delete;
    FontState& operator=(const FontState&) = delete;
    ~FontState();
};

struct GeneratedGlyph {
    FontGlyphOpaque glyph{};
    FontGlyphMetrics metrics{};
    FontGlyphMetricsHorizontal metricsHorizontal{};
    FontGlyphMetricsHorizontalX metricsHorizontalX{};
    FontGlyphMetricsHorizontalAdvance metricsHorizontalAdvance{};
    std::uint32_t codepoint = 0;
    FontHandle owner = nullptr;
    std::uint64_t ownerGeneration = 0;
    FontGlyphOutline outline{};
    std::vector<FontGlyphOutlinePoint> outlinePoints;
    std::vector<std::uint8_t> outlineTags;
    std::vector<std::uint16_t> outlineContours;
    bool metricsInitialized = false;
    bool outlineInitialized = false;
    int attribute = 0;
};

struct SystemFontFile {
    std::filesystem::path path;
    std::uint32_t subFontIndex = 0;
};

struct RenderSurfaceSystemUse {
    FontStyleFrame* styleframe;
    float catchedScale;
};

void Backoff();
std::uint32_t AcquireWordLock(std::uint32_t& word);
FontHandleNative* GetNativeFont(FontHandle handle);
bool AcquireLibraryLock(FontLibNative* library, std::uint32_t& previous);
void ReleaseLibraryLock(FontLibNative* library, std::uint32_t previous);
bool AcquireFontLock(FontHandleNative* font, std::uint32_t& previous);
void ReleaseFontLock(FontHandleNative* font, std::uint32_t previous);
bool AcquireCachedStyleLock(FontHandleNative* font, std::uint32_t& previous);
void ReleaseCachedStyleLock(FontHandleNative* font, std::uint32_t previous);
void LinkFontToLibrary(FontLibNative* library, FontHandle handle);
void UnlinkFontFromLibrary(FontLibNative* library, FontHandle handle);

std::uint32_t* EntryLockWord(FontCtxEntry* entry, std::uint32_t modeLow);
void** EntryObjectSlot(FontCtxEntry* entry, std::uint32_t modeLow);
FontCtxEntry* AcquireFontCtxEntry(void* ctx, std::uint32_t index, std::uint32_t modeLow, FontObj** outObject, std::uint32_t* outLockWord);
void ReleaseFontCtxEntryLock(FontCtxEntry* entry, std::uint32_t modeLow, std::uint32_t lockWord);
FontObj* FindSubFont(FontObj* head, std::uint32_t subFontIndex);
void* FontContext(const FontLibNative* library, const FontHandleNative* font);
int ReleaseFontObjectsForHandle(FontHandleNative* font);

FontState* TryGetState(FontHandle handle, std::uint64_t* generation = nullptr);
FontState* TryGetGlyphOwner(const GeneratedGlyph& glyph);
FontState& ResetState(FontHandle handle);
void RemoveState(FontHandle handle);
void LoadStateFace(FontState& state, std::shared_ptr<const std::vector<unsigned char>> bytes, std::uint32_t subFontIndex);
void AddStateFallbackFace(FontState& state, std::shared_ptr<const std::vector<unsigned char>> bytes, std::uint32_t subFontIndex);
FT_Face FallbackFaceForCode(const FontState& state, std::uint32_t code, FT_UInt* glyphIndex);
FT_Face FaceForCode(FontState& state, std::uint32_t code, FT_UInt* glyphIndex);
FT_Face FaceForCode(const FontState& state, std::uint32_t code, FT_UInt* glyphIndex);
int SetStateFaceCharSize(FontState& state, FT_Face face, FT_F26Dot6 charW, FT_F26Dot6 charH, FT_UInt dpiX, FT_UInt dpiY, FT_F26Dot6* usedW = nullptr, FT_F26Dot6* usedH = nullptr);
void InvalidateStateFaceSizeCache(FontState& state, FT_Face face);
bool LookupGlyphMetrics(const FontState& state, const GlyphMetricsKey& key, FontGlyphMetrics* metrics);
void StoreGlyphMetrics(FontState& state, const GlyphMetricsKey& key, const FontGlyphMetrics& metrics);
const RenderedGlyphCacheEntry* FindRenderedGlyph(const FontState& state, FT_Face face, std::uint32_t glyphIndex, FT_Fixed xScale, FT_Fixed yScale, FT_UShort xPpem, FT_UShort yPpem, std::uint32_t slantBits, FT_Pos deltaX, FT_Pos deltaY);
RenderedGlyphCacheEntry& AcquireRenderedGlyphSlot(FontState& state, FT_Face face, std::uint32_t glyphIndex, FT_Fixed xScale, FT_Fixed yScale, FT_UShort xPpem, FT_UShort yPpem, std::uint32_t slantBits, FT_Pos deltaX, FT_Pos deltaY);

bool IsSystemFontSet(std::uint32_t fontSetType);
std::filesystem::path SystemFontDirectory();
std::optional<SystemFontFile> FindSystemFontFile(std::uint32_t fontSetType);
std::vector<SystemFontFile> FindSystemFontFallbackFiles(std::uint32_t fontSetType);

void TrackGeneratedGlyph(FontGlyph glyph);
bool ForgetGeneratedGlyph(FontGlyph glyph);
GeneratedGlyph* TryGetGeneratedGlyph(FontGlyph glyph);
void PopulateGlyphMetricVariants(GeneratedGlyph& glyph);
void BuildBoundingOutline(GeneratedGlyph& glyph);
bool BuildTrueOutline(GeneratedGlyph& glyph);

int StyleStateSetScalePixel(StyleStateBlock* style, float w, float h);
int StyleStateSetScalePoint(StyleStateBlock* style, float w, float h);
int StyleStateGetScalePixel(const StyleStateBlock* style, float* w, float* h);
int StyleStateGetScalePoint(const StyleStateBlock* style, float* w, float* h);
int StyleStateSetDpi(StyleStateBlock* style, std::uint32_t hDpi, std::uint32_t vDpi);
int StyleStateSetSlantRatio(StyleStateBlock* style, float slantRatio);
int StyleStateGetSlantRatio(const StyleStateBlock* style, float* slantRatio);
int StyleStateSetWeightScale(StyleStateBlock* style, float weightXScale, float weightYScale);
int StyleStateGetWeightScale(const StyleStateBlock* style, float* weightXScale, float* weightYScale, std::uint32_t* mode);
bool ValidStyleFrame(const FontStyleFrame* frame);
bool ReadStyleFramePrefix(const FontStyleFrame* frame, FontStyleFrame& out);
void ApplyStyleFrameCopy(const StyleStateBlock* base, const FontStyleFrame& frame, StyleStateBlock& temporary);
int RenderCodeWithStyle(FontHandle handle, std::uint32_t code, const StyleStateBlock* style, const FontRenderSurface& surface, float x, float y, FontGlyphMetrics* metrics, FontRenderOutput* result);

std::uint8_t CachedStyleCacheFlags(const CachedStyle& style);
void CachedStyleSetCacheFlags(CachedStyle& style, std::uint8_t flags);
void CachedStyleSetDirectionWord(CachedStyle& style, std::uint16_t word);
float CachedStyleGetScalar(const CachedStyle& style);
void CachedStyleSetScalar(CachedStyle& style, float value);

void ClearRenderOutputs(FontGlyphMetrics* metrics, FontRenderOutput* result);
int ComputeHorizontalLayout(FontHandle handle, const StyleStateBlock* style, std::uint8_t* outWords);
int ComputeVerticalLayout(FontHandle handle, const StyleStateBlock* style, std::uint8_t* outWords);
int GetCharGlyphMetrics(FontHandle handle, std::uint32_t code, FontGlyphMetrics* metrics, bool useCachedStyle, float* usedScaleW = nullptr, float* usedScaleH = nullptr);
int RenderCharGlyphImageCore(FontHandle handle, std::uint32_t code, FontRenderSurface* surface, float x, float y, FontGlyphMetrics* metrics, FontRenderOutput* result);
int ComputeFontMetrics(FontHandle handle, std::uint32_t form, FontMetrics* metrics);
int ComputeFontStyleInformation(FontHandle handle, FontStyleInformation* information);
int ComputeFontGlyphsOutlineProfile(FontHandle handle, FontOutlineProfile* profile);

}

#endif
