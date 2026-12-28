// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include "prx/libc/include/PreciseWait.hpp"
#include "prx/libSceFont/include/FontFreeType.hpp"
#include "prx/libSceFont/include/FontInternal.hpp"

namespace {

std::mutex stateMutex;
std::mutex faceMutex;
std::unordered_map<FontHandle, std::unique_ptr<Font::FontState>> fontStates;
std::mutex glyphMutex;
std::unordered_set<FontGlyph> generatedGlyphs;

FT_Library HostFreeTypeLibrary() {
    static const FT_Library library = [] {
        FT_Library created = nullptr;
        if (FT_Init_FreeType(&created) != 0) return static_cast<FT_Library>(nullptr);
        return created;
    }();
    return library;
}

bool AcquireMagicLock(std::uint32_t& word, const std::uint16_t& magic, std::uint16_t expectedMagic, std::uint32_t& previous) {
    for (;;) {
        const std::uint32_t current = std::atomic_ref<std::uint32_t>(word).load(std::memory_order_acquire);
        if (magic != expectedMagic) return false;
        if (static_cast<std::int32_t>(current) >= 0) {
            std::uint32_t expected = current;
            if (std::atomic_ref<std::uint32_t>(word).compare_exchange_weak(expected, current | Font::LOCK_BIT, std::memory_order_acq_rel)) {
                previous = current;
                return true;
            }
        }
        Font::Backoff();
    }
}

void ReleaseWord(std::uint32_t& word, std::uint32_t previous) {
    std::atomic_ref<std::uint32_t>(word).store(previous & ~Font::LOCK_BIT, std::memory_order_release);
}

}

Font::FontState::~FontState() {
    std::lock_guard lock(faceMutex);
    if (face) FT_Done_Face(face);
    for (const FallbackFace& fallback : fallbacks) FT_Done_Face(fallback.face);
}

void Font::Backoff() {
    PreciseSleepUs(30);
}

std::uint32_t Font::AcquireWordLock(std::uint32_t& word) {
    for (;;) {
        const std::uint32_t current = std::atomic_ref<std::uint32_t>(word).load(std::memory_order_acquire);
        if (static_cast<std::int32_t>(current) >= 0) {
            std::uint32_t expected = current;
            if (std::atomic_ref<std::uint32_t>(word).compare_exchange_weak(expected, current | LOCK_BIT, std::memory_order_acq_rel)) return current;
        }
        Backoff();
    }
}

Font::FontHandleNative* Font::GetNativeFont(FontHandle handle) {
    return reinterpret_cast<FontHandleNative*>(handle);
}

bool Font::AcquireLibraryLock(FontLibNative* library, std::uint32_t& previous) {
    return library && AcquireMagicLock(library->lock_word, library->magic, LIBRARY_MAGIC, previous);
}

void Font::ReleaseLibraryLock(FontLibNative* library, std::uint32_t previous) {
    if (library) ReleaseWord(library->lock_word, previous);
}

bool Font::AcquireFontLock(FontHandleNative* font, std::uint32_t& previous) {
    return font && AcquireMagicLock(font->lock_word, font->magic, HANDLE_MAGIC, previous);
}

void Font::ReleaseFontLock(FontHandleNative* font, std::uint32_t previous) {
    if (font) ReleaseWord(font->lock_word, previous);
}

bool Font::AcquireCachedStyleLock(FontHandleNative* font, std::uint32_t& previous) {
    return font && AcquireMagicLock(font->cached_style.cache_lock_word, font->magic, HANDLE_MAGIC, previous);
}

void Font::ReleaseCachedStyleLock(FontHandleNative* font, std::uint32_t previous) {
    if (font) ReleaseWord(font->cached_style.cache_lock_word, previous);
}

namespace {

FontHandle* AcquireFontList(Font::FontLibNative* library) {
    auto* const busy = reinterpret_cast<FontHandle*>(std::numeric_limits<std::uintptr_t>::max());
    std::atomic_ref<FontHandle*> slot(library->list_head_ptr);
    for (;;) {
        FontHandle* current = slot.load(std::memory_order_acquire);
        if (current != busy && slot.compare_exchange_weak(current, busy, std::memory_order_acq_rel)) return current;
        Font::Backoff();
    }
}

void ReleaseFontList(Font::FontLibNative* library, FontHandle* head) {
    std::atomic_ref<FontHandle*>(library->list_head_ptr).store(head, std::memory_order_release);
}

}

void Font::LinkFontToLibrary(FontLibNative* library, FontHandle handle) {
    FontHandle* head = AcquireFontList(library);
    if (head) {
        const FontHandle oldHead = *head;
        auto* font = GetNativeFont(handle);
        font->prevFont = nullptr;
        font->nextFont = oldHead;
        if (oldHead) GetNativeFont(oldHead)->prevFont = handle;
        *head = handle;
    }
    ReleaseFontList(library, head);
}

void Font::UnlinkFontFromLibrary(FontLibNative* library, FontHandle handle) {
    FontHandle* head = AcquireFontList(library);
    auto* font = GetNativeFont(handle);
    if (head) {
        if (font->prevFont) {
            GetNativeFont(font->prevFont)->nextFont = font->nextFont;
        } else if (*head == handle) {
            *head = font->nextFont;
        }
        if (font->nextFont) GetNativeFont(font->nextFont)->prevFont = font->prevFont;
    }
    font->prevFont = nullptr;
    font->nextFont = nullptr;
    ReleaseFontList(library, head);
}

std::uint32_t* Font::EntryLockWord(FontCtxEntry* entry, std::uint32_t modeLow) {
    if (modeLow == 3) return &entry->lock_mode3;
    if (modeLow == 1) return &entry->lock_mode1;
    return &entry->lock_mode2;
}

void** Font::EntryObjectSlot(FontCtxEntry* entry, std::uint32_t modeLow) {
    if (modeLow == 3) return &entry->obj_mode3;
    if (modeLow == 1) return &entry->obj_mode1;
    return &entry->obj_mode2;
}

Font::FontCtxEntry* Font::AcquireFontCtxEntry(void* ctx, std::uint32_t index, std::uint32_t modeLow, FontObj** outObject, std::uint32_t* outLockWord) {
    if (!ctx || !outObject || !outLockWord) return nullptr;
    auto* header = static_cast<FontCtxHeader*>(ctx);
    if (index >= header->max_entries || !header->base) {
        *outLockWord = 0;
        *outObject = nullptr;
        return nullptr;
    }
    auto* entry = static_cast<FontCtxEntry*>(header->base) + index;
    if (modeLow != 1 && modeLow != 2 && modeLow != 3) {
        *outLockWord = 0;
        *outObject = nullptr;
        return entry;
    }
    *outLockWord = AcquireWordLock(*EntryLockWord(entry, modeLow)) | LOCK_BIT;
    *outObject = static_cast<FontObj*>(*EntryObjectSlot(entry, modeLow));
    return entry;
}

void Font::ReleaseFontCtxEntryLock(FontCtxEntry* entry, std::uint32_t modeLow, std::uint32_t lockWord) {
    if (!entry) return;
    if ((lockWord & COUNT_MASK) == 0) *EntryObjectSlot(entry, modeLow) = nullptr;
    if ((lockWord & COUNT_MASK) == 0 && !entry->obj_mode1 && !entry->obj_mode3 && !entry->obj_mode2) {
        entry->unique_id = 0;
        entry->active = 0;
    }
    ReleaseWord(*EntryLockWord(entry, modeLow), lockWord);
}

Font::FontObj* Font::FindSubFont(FontObj* head, std::uint32_t subFontIndex) {
    for (auto* node = head; node; node = node->next) {
        if (node->sub_font_index == subFontIndex) return node;
    }
    return nullptr;
}

void* Font::FontContext(const FontLibNative* library, const FontHandleNative* font) {
    return font->open_info.fontset_flags != 0 ? library->sysfonts_ctx : library->external_fonts_ctx;
}

int Font::ReleaseFontObjectsForHandle(FontHandleNative* font) {
    auto* library = static_cast<FontLibNative*>(font->library);
    if (!library || library->magic != LIBRARY_MAGIC || !library->sys_driver || !library->sys_driver->close) return SCE_FONT_ERROR_FATAL;
    const std::uint32_t fontId = font->open_info.ctx_entry_index;
    if (static_cast<std::int32_t>(fontId) < 0) return SCE_FONT_ERROR_FATAL;
    const std::uint32_t modeLow = font->flags & 0x0Fu;
    FontObj* head = nullptr;
    std::uint32_t lockWord = 0;
    auto* entry = AcquireFontCtxEntry(FontContext(library, font), fontId, modeLow, &head, &lockWord);
    if (!entry) return SCE_FONT_ERROR_FATAL;
    FontObj* match = FindSubFont(head, font->open_info.sub_font_index);
    const std::uint32_t openFlag = lockWord & OPEN_BIT;
    const std::uint32_t countBits = lockWord & COUNT_MASK;
    if (openFlag != 0 && countBits != 0 && match) {
        const std::uint32_t refcount = match->refcount;
        if (refcount != 0) {
            FontObj* next = match->next;
            FontObj* prev = match->prev;
            const int rc = library->sys_driver->close(match, 0);
            if (rc != SCE_FONT_OK) {
                ReleaseFontCtxEntryLock(entry, modeLow, lockWord);
                return rc;
            }
            if (refcount == 1 && !prev) *EntryObjectSlot(entry, modeLow) = next;
        }
        const std::uint32_t decremented = lockWord - 1;
        lockWord = decremented;
        if (countBits == 1) lockWord = ~openFlag & decremented;
    }
    ReleaseFontCtxEntryLock(entry, modeLow, lockWord);
    return SCE_FONT_OK;
}

Font::FontState* Font::TryGetState(FontHandle handle, std::uint64_t* generation) {
    if (!handle) return nullptr;
    std::lock_guard lock(stateMutex);
    const auto it = fontStates.find(handle);
    if (it == fontStates.end()) return nullptr;
    if (generation) *generation = it->second->generation;
    return it->second.get();
}

Font::FontState* Font::TryGetGlyphOwner(const GeneratedGlyph& glyph) {
    std::uint64_t generation = 0;
    auto* state = TryGetState(glyph.owner, &generation);
    return generation == glyph.ownerGeneration ? state : nullptr;
}

Font::FontState& Font::ResetState(FontHandle handle) {
    std::lock_guard lock(stateMutex);
    static std::uint64_t nextGeneration = 1;
    auto& slot = fontStates[handle];
    slot = std::make_unique<FontState>();
    slot->generation = nextGeneration++;
    return *slot;
}

void Font::RemoveState(FontHandle handle) {
    if (!handle) return;
    std::lock_guard lock(stateMutex);
    fontStates.erase(handle);
}

namespace {

Font::FaceSizeCache* FindFaceSizeCache(Font::FontState& state, FT_Face face) {
    if (!face) return nullptr;
    if (state.face == face) return &state.faceSize;
    for (Font::FallbackFace& fallback : state.fallbacks) {
        if (fallback.face == face) return &fallback.sizeCache;
    }
    return nullptr;
}

std::size_t GlyphMetricsCacheIndex(std::uint32_t code, FT_F26Dot6 charW, FT_F26Dot6 charH, std::uint32_t slantBits, bool useCachedStyle) {
    const std::size_t hash = static_cast<std::size_t>(code) ^
                             (static_cast<std::size_t>(static_cast<std::uint32_t>(charW)) * 31u) ^
                             (static_cast<std::size_t>(static_cast<std::uint32_t>(charH)) * 131u) ^
                             static_cast<std::size_t>(slantBits) ^
                             (useCachedStyle ? 0x9e3779b9u : 0u);
    return hash & 255u;
}

void ClearStateCaches(Font::FontState& state) {
    state.faceSize = {};
    for (Font::FallbackFace& fallback : state.fallbacks) fallback.sizeCache = {};
    state.cmapCache.fill({});
    state.metricsCache.fill({});
    for (Font::RenderedGlyphCacheEntry& entry : state.renderCache) {
        entry.valid = false;
        entry.face = nullptr;
    }
    state.renderCacheCursor = 0;
}

}

void Font::LoadStateFace(FontState& state, std::shared_ptr<const std::vector<unsigned char>> bytes, std::uint32_t subFontIndex) {
    std::lock_guard lock(faceMutex);
    ClearStateCaches(state);
    if (state.face) {
        FT_Done_Face(state.face);
        state.face = nullptr;
    }
    state.faceData = std::move(bytes);
    const FT_Library library = HostFreeTypeLibrary();
    if (!library || !state.faceData || state.faceData->empty()) return;
    FT_Face face = nullptr;
    if (FT_New_Memory_Face(library, state.faceData->data(), static_cast<FT_Long>(state.faceData->size()), static_cast<FT_Long>(subFontIndex), &face) != 0) return;
    FT_Select_Charmap(face, FT_ENCODING_UNICODE);
    state.face = face;
}

void Font::AddStateFallbackFace(FontState& state, std::shared_ptr<const std::vector<unsigned char>> bytes, std::uint32_t subFontIndex) {
    std::lock_guard lock(faceMutex);
    const FT_Library library = HostFreeTypeLibrary();
    if (!library || !bytes || bytes->empty()) return;
    FT_Face face = nullptr;
    if (FT_New_Memory_Face(library, bytes->data(), static_cast<FT_Long>(bytes->size()), static_cast<FT_Long>(subFontIndex), &face) != 0) return;
    FT_Select_Charmap(face, FT_ENCODING_UNICODE);
    state.fallbacks.push_back({std::move(bytes), face, subFontIndex, {}});
    state.cmapCache.fill({});
    state.metricsCache.fill({});
}

FT_Face Font::FallbackFaceForCode(const FontState& state, std::uint32_t code, FT_UInt* glyphIndex) {
    for (const FallbackFace& fallback : state.fallbacks) {
        const FT_UInt index = ResolveGlyphIndexWithFallback(fallback.face, code);
        if (index == 0) continue;
        *glyphIndex = index;
        return fallback.face;
    }
    *glyphIndex = 0;
    return nullptr;
}

FT_Face Font::FaceForCode(FontState& state, std::uint32_t code, FT_UInt* glyphIndex) {
    CmapCacheEntry& entry = state.cmapCache[code & 255u];
    if (entry.valid && entry.code == code) {
        *glyphIndex = entry.glyphIndex;
        return entry.face;
    }
    FT_Face face = nullptr;
    FT_UInt index = ResolveGlyphIndexWithFallback(state.face, code);
    if (index != 0) {
        face = state.face;
    } else {
        face = FallbackFaceForCode(state, code, &index);
    }
    entry.valid = true;
    entry.code = code;
    entry.face = face;
    entry.glyphIndex = index;
    *glyphIndex = index;
    return face;
}

FT_Face Font::FaceForCode(const FontState& state, std::uint32_t code, FT_UInt* glyphIndex) {
    const CmapCacheEntry& entry = state.cmapCache[code & 255u];
    if (entry.valid && entry.code == code) {
        *glyphIndex = entry.glyphIndex;
        return entry.face;
    }
    const FT_UInt index = ResolveGlyphIndexWithFallback(state.face, code);
    if (index != 0) {
        *glyphIndex = index;
        return state.face;
    }
    return FallbackFaceForCode(state, code, glyphIndex);
}

int Font::SetStateFaceCharSize(FontState& state, FT_Face face, FT_F26Dot6 charW, FT_F26Dot6 charH, FT_UInt dpiX, FT_UInt dpiY, FT_F26Dot6* usedW, FT_F26Dot6* usedH) {
    FaceSizeCache* cache = FindFaceSizeCache(state, face);
    if (cache && cache->valid &&
        cache->charW == charW && cache->charH == charH && cache->dpiX == dpiX && cache->dpiY == dpiY &&
        face->size &&
        face->size->metrics.x_scale == cache->appliedXScale &&
        face->size->metrics.y_scale == cache->appliedYScale &&
        face->size->metrics.x_ppem == cache->appliedXPpem &&
        face->size->metrics.y_ppem == cache->appliedYPpem) {
        if (usedW) *usedW = cache->usedW;
        if (usedH) *usedH = cache->usedH;
        return 0;
    }
    FT_F26Dot6 localUsedW = charW;
    FT_F26Dot6 localUsedH = charH;
    const FT_Error error = SetCharSizeCompat(face, charW, charH, dpiX, dpiY, &localUsedW, &localUsedH);
    if (error != 0) {
        if (cache) cache->valid = false;
        return error;
    }
    if (cache && face->size) {
        cache->valid = true;
        cache->charW = charW;
        cache->charH = charH;
        cache->dpiX = dpiX;
        cache->dpiY = dpiY;
        cache->usedW = localUsedW;
        cache->usedH = localUsedH;
        cache->appliedXScale = face->size->metrics.x_scale;
        cache->appliedYScale = face->size->metrics.y_scale;
        cache->appliedXPpem = face->size->metrics.x_ppem;
        cache->appliedYPpem = face->size->metrics.y_ppem;
    }
    if (usedW) *usedW = localUsedW;
    if (usedH) *usedH = localUsedH;
    return 0;
}

void Font::InvalidateStateFaceSizeCache(FontState& state, FT_Face face) {
    if (FaceSizeCache* cache = FindFaceSizeCache(state, face)) cache->valid = false;
}

bool Font::LookupGlyphMetrics(const FontState& state, std::uint32_t code, FT_F26Dot6 charW, FT_F26Dot6 charH, std::uint32_t slantBits, bool useCachedStyle, FontGlyphMetrics* metrics) {
    const GlyphMetricsCacheEntry& entry = state.metricsCache[GlyphMetricsCacheIndex(code, charW, charH, slantBits, useCachedStyle)];
    if (!entry.valid || entry.useCachedStyle != useCachedStyle || entry.code != code || entry.charW != charW || entry.charH != charH || entry.slantBits != slantBits) {
        return false;
    }
    *metrics = entry.metrics;
    return true;
}

void Font::StoreGlyphMetrics(FontState& state, std::uint32_t code, FT_F26Dot6 charW, FT_F26Dot6 charH, std::uint32_t slantBits, bool useCachedStyle, const FontGlyphMetrics& metrics) {
    GlyphMetricsCacheEntry& entry = state.metricsCache[GlyphMetricsCacheIndex(code, charW, charH, slantBits, useCachedStyle)];
    entry.valid = true;
    entry.useCachedStyle = useCachedStyle;
    entry.code = code;
    entry.charW = charW;
    entry.charH = charH;
    entry.slantBits = slantBits;
    entry.metrics = metrics;
}

const Font::RenderedGlyphCacheEntry* Font::FindRenderedGlyph(const FontState& state, FT_Face face, std::uint32_t glyphIndex, FT_Fixed xScale, FT_Fixed yScale, FT_UShort xPpem, FT_UShort yPpem, std::uint32_t slantBits, FT_Pos deltaX, FT_Pos deltaY) {
    for (const RenderedGlyphCacheEntry& entry : state.renderCache) {
        if (entry.valid &&
            entry.glyphIndex == glyphIndex &&
            entry.face == face &&
            entry.xScale == xScale &&
            entry.yScale == yScale &&
            entry.xPpem == xPpem &&
            entry.yPpem == yPpem &&
            entry.slantBits == slantBits &&
            entry.deltaX == deltaX &&
            entry.deltaY == deltaY) {
            return &entry;
        }
    }
    return nullptr;
}

Font::RenderedGlyphCacheEntry& Font::AcquireRenderedGlyphSlot(FontState& state, FT_Face face, std::uint32_t glyphIndex, FT_Fixed xScale, FT_Fixed yScale, FT_UShort xPpem, FT_UShort yPpem, std::uint32_t slantBits, FT_Pos deltaX, FT_Pos deltaY) {
    RenderedGlyphCacheEntry& entry = state.renderCache[state.renderCacheCursor];
    state.renderCacheCursor = (state.renderCacheCursor + 1u) % state.renderCache.size();
    entry.valid = true;
    entry.face = face;
    entry.glyphIndex = glyphIndex;
    entry.xScale = xScale;
    entry.yScale = yScale;
    entry.xPpem = xPpem;
    entry.yPpem = yPpem;
    entry.slantBits = slantBits;
    entry.deltaX = deltaX;
    entry.deltaY = deltaY;
    return entry;
}

void Font::TrackGeneratedGlyph(FontGlyph glyph) {
    std::lock_guard lock(glyphMutex);
    generatedGlyphs.insert(glyph);
}

bool Font::ForgetGeneratedGlyph(FontGlyph glyph) {
    std::lock_guard lock(glyphMutex);
    return generatedGlyphs.erase(glyph) > 0;
}

Font::GeneratedGlyph* Font::TryGetGeneratedGlyph(FontGlyph glyph) {
    if (!glyph || glyph->magic != GLYPH_MAGIC) return nullptr;
    std::lock_guard lock(glyphMutex);
    if (!generatedGlyphs.contains(glyph)) return nullptr;
    return reinterpret_cast<GeneratedGlyph*>(glyph);
}

void Font::PopulateGlyphMetricVariants(GeneratedGlyph& glyph) {
    if (glyph.metricsInitialized) return;
    glyph.metricsHorizontal.width = glyph.metrics.width;
    glyph.metricsHorizontal.height = glyph.metrics.height;
    glyph.metricsHorizontal.horizontal.bearing_x = glyph.metrics.Horizontal.bearingX;
    glyph.metricsHorizontal.horizontal.bearing_y = glyph.metrics.Horizontal.bearingY;
    glyph.metricsHorizontal.horizontal.advance = glyph.metrics.Horizontal.advance;
    glyph.metricsHorizontalX.width = glyph.metrics.width;
    glyph.metricsHorizontalX.horizontal.bearing_x = glyph.metrics.Horizontal.bearingX;
    glyph.metricsHorizontalX.horizontal.advance = glyph.metrics.Horizontal.advance;
    glyph.metricsHorizontalAdvance.horizontal.advance = glyph.metrics.Horizontal.advance;
    glyph.metricsInitialized = true;
}

void Font::BuildBoundingOutline(GeneratedGlyph& glyph) {
    const float left = glyph.metrics.Horizontal.bearingX;
    const float top = glyph.metrics.Horizontal.bearingY;
    const float right = left + glyph.metrics.width;
    const float bottom = top - glyph.metrics.height;
    glyph.outlinePoints = {{left, top}, {right, top}, {right, bottom}, {left, bottom}};
    glyph.outlineTags.assign(glyph.outlinePoints.size(), 1);
    glyph.outlineContours = {static_cast<std::uint16_t>(glyph.outlinePoints.size() - 1)};
    glyph.outline.points_ptr = glyph.outlinePoints.data();
    glyph.outline.tags_ptr = glyph.outlineTags.data();
    glyph.outline.contour_end_idx = glyph.outlineContours.data();
    glyph.outline.points_cnt = static_cast<std::int16_t>(glyph.outlinePoints.size());
    glyph.outline.contours_cnt = static_cast<std::int16_t>(glyph.outlineContours.size());
    glyph.outlineInitialized = true;
}

bool Font::ValidStyleFrame(const FontStyleFrame* frame) {
    return frame && frame->magic == STYLE_FRAME_MAGIC;
}

int Font::StyleStateSetScalePixel(StyleStateBlock* style, float w, float h) {
    if (!style) return 0;
    if (style->scale_w == w && style->scale_h == h && style->scale_unit == 0) return 0;
    style->scale_unit = 0;
    style->scale_w = w;
    style->scale_h = h;
    return 1;
}

int Font::StyleStateSetScalePoint(StyleStateBlock* style, float w, float h) {
    if (!style) return 0;
    if (style->scale_w == w && style->scale_h == h && style->scale_unit == 1) return 0;
    style->scale_unit = 1;
    style->scale_w = w;
    style->scale_h = h;
    return 1;
}

int Font::StyleStateGetScalePixel(const StyleStateBlock* style, float* w, float* h) {
    if (!style || (!w && !h)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    const bool points = style->scale_unit != 0;
    if (w) {
        float value = style->scale_w;
        if (points && style->dpi_x != 0) value *= static_cast<float>(style->dpi_x) / POINTS_PER_INCH;
        *w = value;
    }
    if (h) {
        float value = style->scale_h;
        if (points && style->dpi_y != 0) value *= static_cast<float>(style->dpi_y) / POINTS_PER_INCH;
        *h = value;
    }
    return SCE_FONT_OK;
}

int Font::StyleStateGetScalePoint(const StyleStateBlock* style, float* w, float* h) {
    if (!style || (!w && !h)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    const bool pixels = style->scale_unit == 0;
    if (w) {
        float value = style->scale_w;
        if (pixels && style->dpi_x != 0) value *= POINTS_PER_INCH / static_cast<float>(style->dpi_x);
        *w = value;
    }
    if (h) {
        float value = style->scale_h;
        if (pixels && style->dpi_y != 0) value *= POINTS_PER_INCH / static_cast<float>(style->dpi_y);
        *h = value;
    }
    return SCE_FONT_OK;
}

int Font::StyleStateSetDpi(StyleStateBlock* style, std::uint32_t hDpi, std::uint32_t vDpi) {
    if (!style) return 0;
    if (hDpi == 0) hDpi = 0x48;
    if (vDpi == 0) vDpi = 0x48;
    if (style->dpi_x == hDpi && style->dpi_y == vDpi) return 0;
    style->dpi_x = hDpi;
    style->dpi_y = vDpi;
    return 1;
}

int Font::StyleStateSetSlantRatio(StyleStateBlock* style, float slantRatio) {
    if (!style || style->slant_ratio == slantRatio) return 0;
    style->slant_ratio = std::clamp(slantRatio, -1.0f, 1.0f);
    return 1;
}

int Font::StyleStateGetSlantRatio(const StyleStateBlock* style, float* slantRatio) {
    if (!style || !slantRatio) return SCE_FONT_ERROR_INVALID_PARAMETER;
    *slantRatio = style->slant_ratio;
    return SCE_FONT_OK;
}

int Font::StyleStateSetWeightScale(StyleStateBlock* style, float weightXScale, float weightYScale) {
    if (!style) return 0;
    const float deltaX = std::clamp(weightXScale - 1.0f, -0.04f, 0.04f);
    const float deltaY = std::clamp(weightYScale - 1.0f, -0.04f, 0.04f);
    bool changed = false;
    if (style->effect_weight_x != deltaX) {
        style->effect_weight_x = deltaX;
        changed = true;
    }
    if (style->effect_weight_y != deltaY) {
        style->effect_weight_y = deltaY;
        changed = true;
    }
    return changed ? 1 : 0;
}

int Font::StyleStateGetWeightScale(const StyleStateBlock* style, float* weightXScale, float* weightYScale, std::uint32_t* mode) {
    if (!weightXScale && !weightYScale && !mode) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (!style) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (weightXScale) *weightXScale = style->effect_weight_x + 1.0f;
    if (weightYScale) *weightYScale = style->effect_weight_y + 1.0f;
    if (mode) *mode = 0;
    return SCE_FONT_OK;
}

std::uint8_t Font::CachedStyleCacheFlags(const CachedStyle& style) {
    return static_cast<std::uint8_t>(style.cache_flags_and_direction & 0xFFu);
}

void Font::CachedStyleSetCacheFlags(CachedStyle& style, std::uint8_t flags) {
    style.cache_flags_and_direction = (style.cache_flags_and_direction & 0xFFFFFF00u) | flags;
}

void Font::CachedStyleSetDirectionWord(CachedStyle& style, std::uint16_t word) {
    style.cache_flags_and_direction = (style.cache_flags_and_direction & 0x0000FFFFu) | (static_cast<std::uint32_t>(word) << 16);
}

float Font::CachedStyleGetScalar(const CachedStyle& style) {
    float value;
    std::memcpy(&value, &style.cached_scalar_bits, sizeof(value));
    return value;
}

void Font::CachedStyleSetScalar(CachedStyle& style, float value) {
    std::memcpy(&style.cached_scalar_bits, &value, sizeof(value));
}

void Font::ClearRenderOutputs(FontGlyphMetrics* metrics, FontRenderOutput* result) {
    if (metrics) CopyOutGuest(metrics, FontGlyphMetrics{});
    if (result) CopyOutGuest(result, FontRenderOutput{});
}
