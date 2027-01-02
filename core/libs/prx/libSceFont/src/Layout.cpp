// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H

#include "prx/libSceFont/include/FontFreeType.hpp"
#include "prx/libSceFont/include/FontInternal.hpp"

constinit thread_local const char* renderOutputExportName = nullptr;

namespace {

using namespace Font;

struct FloatPair {
    float lo = 0.0f;
    float hi = 0.0f;
};

bool OrderedLess(float a, float b) {
    return !std::isnan(a) && !std::isnan(b) && a < b;
}

float MaxSs(float a, float b) {
    if (std::isnan(a) || std::isnan(b)) return b;
    if (a > b) return a;
    if (a < b) return b;
    if (a == 0.0f && b == 0.0f && std::signbit(a) != std::signbit(b)) return std::signbit(a) ? b : a;
    return a;
}

float FlipSign(float value) {
    return std::bit_cast<float>(std::bit_cast<std::uint32_t>(value) ^ 0x80000000u);
}

void UpdateShiftCache(FontObj* obj) {
    obj->shift_cache_x = obj->shift_units_x;
    obj->shift_cache_y = obj->shift_units_y;
    const auto seedLow = static_cast<std::int32_t>(static_cast<std::uint32_t>(obj->layout_seed_pair & 0xFFFFFFFFu));
    const auto seedHigh = static_cast<std::int32_t>(static_cast<std::uint32_t>(obj->layout_seed_pair >> 32));
    obj->layout_seed_vec[0] = static_cast<std::uint64_t>(static_cast<std::int64_t>(seedLow));
    obj->layout_seed_vec[1] = static_cast<std::uint64_t>(static_cast<std::int64_t>(seedHigh));
    obj->layout_scale_vec[0] = 0x10000;
    obj->layout_scale_vec[1] = 0x10000;
}

int SetDriverCharSize(const SysDriver* driver, FontObj* obj, const StyleStateBlock* style, float& scaleX, float& scaleY) {
    if (style->scale_unit == 0) return driver->set_char_default_dpi(obj, scaleX, scaleY, &scaleX, &scaleY);
    return driver->set_char_with_dpi(obj, style->dpi_x, style->dpi_y, scaleX, scaleY, &scaleX, &scaleY);
}

void ClearHorizontalLayout(std::uint8_t* outWords) {
    if (!outWords) return;
    std::memset(outWords, 0, 0x10);
    std::memset(outWords + 0x18, 0, 0x0C);
}

void ClearVerticalLayout(std::uint8_t* outWords) {
    if (!outWords) return;
    std::memset(outWords, 0, 0x10);
    std::memset(outWords + 0x14, 0, 0x0C);
}

void FillImageMetrics(FontRenderOutput& result, const FontGlyphMetrics& metrics, float x, float y) {
    const float leftF = x + metrics.Horizontal.bearingX;
    const float topF = y + metrics.Horizontal.bearingY;
    const float rightF = leftF + metrics.width;
    const float bottomF = topF - metrics.height;
    const auto left = FloorToInt(leftF);
    const auto top = CeilToInt(topF);
    const auto right = CeilToInt(rightF);
    const auto bottom = FloorToInt(bottomF);
    const float advanceF = x + metrics.Horizontal.advance;
    const auto advance = CeilToInt(advanceF);
    result.ImageMetrics.bearingX = static_cast<float>(left) - x;
    result.ImageMetrics.bearingY = static_cast<float>(top) - y;
    result.ImageMetrics.advance = static_cast<float>(advance) - x;
    auto stride = advance;
    if (advanceF != static_cast<float>(advance)) {
        const auto candidate = static_cast<std::int64_t>((static_cast<float>(right) - rightF) + advanceF);
        stride = right + 1;
        if (advanceF <= rightF) stride = candidate;
        if (stride < candidate) stride = candidate;
    }
    result.ImageMetrics.stride = static_cast<float>(stride) - x;
    result.ImageMetrics.width = static_cast<std::uint32_t>(std::max<std::int64_t>(0, right - left));
    result.ImageMetrics.height = static_cast<std::uint32_t>(std::max<std::int64_t>(0, top - bottom));
}

FT_Error LoadUnhintedGlyph(FT_Face face, FT_UInt glyphIndex, FT_Int32 flags) {
    flags |= FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP;
    return FreeType::RoundsComponentOffsets(face, flags) ? FreeType::LoadRoundedComponents(face, glyphIndex, flags) : FT_Load_Glyph(face, glyphIndex, flags);
}

void FillVerticalMetrics(FT_Face face, FontGlyphMetrics& metrics, float ratioX, float ratioY) {
    const bool vertical = FT_HAS_VERTICAL(face);
    const FT_GlyphSlot slot = face->glyph;
    const FT_Pos vertBearingX = vertical ? slot->metrics.vertBearingX : slot->metrics.horiBearingX - slot->metrics.horiAdvance / 2;
    const FT_Pos vertBearingY = vertical ? slot->metrics.vertBearingY : (slot->metrics.vertAdvance - slot->metrics.height) / 2;
    metrics.Vertical.bearingX = static_cast<float>(vertBearingX) / 64.0f * ratioX;
    metrics.Vertical.bearingY = static_cast<float>(vertBearingY) / 64.0f * ratioY;
    metrics.Vertical.advance = static_cast<float>(slot->metrics.vertAdvance) / 64.0f * ratioY;
}

void ApplyRenderSlant(FT_GlyphSlot slot, float slantRatio, FontGlyphMetrics& metrics, float scaleX) {
    if (slantRatio == 0.0f || slot->format != FT_GLYPH_FORMAT_OUTLINE || slot->outline.n_points == 0) return;
    const FT_Matrix transform{0x10000, TruncateFloatToInt(slantRatio * 65536.0f), 0, 0x10000};
    FT_Outline_Transform(&slot->outline, &transform);
    FT_BBox bounds{};
    FT_Outline_Get_CBox(&slot->outline, &bounds);
    metrics.width = static_cast<float>(static_cast<double>(bounds.xMax) - static_cast<double>(bounds.xMin)) * ONE_OVER_64 * scaleX;
    metrics.Horizontal.bearingX = static_cast<float>(bounds.xMin) * ONE_OVER_64 * scaleX;
}

void UnpackGlyphBitmap(const FT_Bitmap& bitmap, int glyphW, int glyphH, std::vector<std::uint8_t>& outPixels) {
    outPixels.resize(static_cast<std::size_t>(glyphW) * static_cast<std::size_t>(glyphH));
    if (glyphW <= 0 || glyphH <= 0 || !bitmap.buffer) return;
    const int pitch = bitmap.pitch;
    const auto* source = bitmap.buffer;
    for (int row = 0; row < glyphH; ++row) {
        const std::uint8_t* sourceRow = source + static_cast<std::ptrdiff_t>(row) * pitch;
        std::uint8_t* targetRow = outPixels.data() + static_cast<std::size_t>(row) * static_cast<std::size_t>(glyphW);
        if (bitmap.pixel_mode == FT_PIXEL_MODE_MONO) {
            for (int column = 0; column < glyphW; ++column) {
                targetRow[column] = (sourceRow[column >> 3] & (0x80u >> (column & 7))) ? 0xFF : 0x00;
            }
        } else {
            std::memcpy(targetRow, sourceRow, static_cast<std::size_t>(glyphW));
        }
    }
}

void BlitCoverageToSurface(std::uint8_t* targetBase, int widthByte, int bytesPerPixel, const std::uint8_t* blitSource, int blitPitch, bool blitMono, int destX, int destY, int startRow, int endRow, int startColumn, int endColumn) {
    const int srcColStart = startColumn - destX;
    const int cols = endColumn - startColumn;
    if (blitMono) {
        for (int row = startRow; row < endRow; ++row) {
            const std::uint8_t* sourceRow = blitSource + static_cast<std::ptrdiff_t>(row - destY) * blitPitch;
            std::uint8_t* targetRow = targetBase + static_cast<std::size_t>(row) * static_cast<std::size_t>(widthByte);
            if (bytesPerPixel == 1) {
                for (int col = 0; col < cols; ++col) {
                    const int srcCol = srcColStart + col;
                    targetRow[startColumn + col] = (sourceRow[srcCol >> 3] & (0x80u >> (srcCol & 7))) ? 0xFF : 0x00;
                }
            } else {
                std::uint8_t* dstRow = targetRow + static_cast<std::size_t>(startColumn) * 4u;
                for (int col = 0; col < cols; ++col) {
                    const int srcCol = srcColStart + col;
                    const std::uint8_t coverage = (sourceRow[srcCol >> 3] & (0x80u >> (srcCol & 7))) ? 0xFF : 0x00;
                    const std::uint32_t rgba = static_cast<std::uint32_t>(coverage) * 0x01010101u;
                    std::memcpy(dstRow + static_cast<std::size_t>(col) * 4u, &rgba, sizeof(rgba));
                }
            }
        }
        return;
    }
    if (bytesPerPixel == 1) {
        const auto copyBytes = static_cast<std::size_t>(cols);
        for (int row = startRow; row < endRow; ++row) {
            const std::uint8_t* sourceRow = blitSource + static_cast<std::ptrdiff_t>(row - destY) * blitPitch + srcColStart;
            std::uint8_t* targetRow = targetBase + static_cast<std::size_t>(row) * static_cast<std::size_t>(widthByte) + startColumn;
            std::memcpy(targetRow, sourceRow, copyBytes);
        }
        return;
    }
    for (int row = startRow; row < endRow; ++row) {
        const std::uint8_t* sourceRow = blitSource + static_cast<std::ptrdiff_t>(row - destY) * blitPitch + srcColStart;
        std::uint8_t* dstRow = targetBase + static_cast<std::size_t>(row) * static_cast<std::size_t>(widthByte) + static_cast<std::size_t>(startColumn) * 4u;
        for (int col = 0; col < cols; ++col) {
            const std::uint32_t rgba = static_cast<std::uint32_t>(sourceRow[col]) * 0x01010101u;
            std::memcpy(dstRow + static_cast<std::size_t>(col) * 4u, &rgba, sizeof(rgba));
        }
    }
}

int RenderGlyphIndexToSurface(FontObj& obj, std::uint32_t glyphIndex, float slantRatio, const FontRenderSurface& surface, float x, float y, FontGlyphMetrics* metrics, FontRenderOutput* result, FontState* state = nullptr) {
    FontGlyphMetrics localMetrics{};
    FontRenderOutput localResult{};
    if (!surface.buffer || surface.width < 0 || surface.height < 0 || surface.widthByte < 0 || surface.pixelSizeByte <= 0) return SCE_FONT_ERROR_NO_SUPPORT_SURFACE;
    const int bytesPerPixel = surface.pixelSizeByte;
    if (bytesPerPixel != 1 && bytesPerPixel != 4) return SCE_FONT_ERROR_NO_SUPPORT_SURFACE;
    const auto face = static_cast<FT_Face>(obj.ft_face);
    if (!face || !face->size) return SCE_FONT_ERROR_NO_SUPPORT_GLYPH;
    x = std::fmin(std::fmax(x, -0x1p32f), 0x1p32f);
    y = std::fmin(std::fmax(y, -0x1p32f), 0x1p32f);
    FT_Vector delta{};
    delta.x = static_cast<FT_Pos>(static_cast<std::int32_t>((x - std::floor(x)) * 64.0f));
    delta.y = static_cast<FT_Pos>(-static_cast<std::int32_t>((y - std::floor(y)) * 64.0f));
    if (obj.shift_units_x != 0 || obj.shift_units_y != 0) {
        delta.x += static_cast<FT_Pos>(RoundMulFixed(obj.shift_units_x, static_cast<std::int64_t>(face->size->metrics.x_scale)));
        delta.y += static_cast<FT_Pos>(RoundMulFixed(obj.shift_units_y, static_cast<std::int64_t>(face->size->metrics.y_scale)));
    }
    std::uint32_t slantBits = 0;
    std::memcpy(&slantBits, &slantRatio, sizeof(slantBits));
    const FT_Fixed xScale = face->size->metrics.x_scale;
    const FT_Fixed yScale = face->size->metrics.y_scale;
    const FT_UShort xPpem = face->size->metrics.x_ppem;
    const FT_UShort yPpem = face->size->metrics.y_ppem;
    int glyphW = 0;
    int glyphH = 0;
    int bitmapLeft = 0;
    int bitmapTop = 0;
    const std::uint8_t* blitSource = nullptr;
    int blitPitch = 0;
    bool blitMono = false;
    if (const RenderedGlyphCacheEntry* cached = state ? FindRenderedGlyph(*state, face, glyphIndex, xScale, yScale, xPpem, yPpem, slantBits, delta.x, delta.y) : nullptr) {
        localMetrics = cached->metrics;
        glyphW = cached->glyphW;
        glyphH = cached->glyphH;
        bitmapLeft = cached->bitmapLeft;
        bitmapTop = cached->bitmapTop;
        blitSource = cached->pixels.data();
        blitPitch = glyphW;
    } else {
        FT_Set_Transform(face, nullptr, nullptr);
        FT_Error error = LoadUnhintedGlyph(face, glyphIndex, FT_LOAD_VERTICAL_LAYOUT);
        if (error != 0 || !face->glyph) return SCE_FONT_ERROR_NO_SUPPORT_GLYPH;
        const FT_GlyphSlot slot = face->glyph;
        localMetrics.width = static_cast<float>(slot->metrics.width) / 64.0f;
        localMetrics.height = static_cast<float>(slot->metrics.height) / 64.0f;
        localMetrics.Horizontal.bearingX = static_cast<float>(slot->metrics.horiBearingX) / 64.0f;
        localMetrics.Horizontal.bearingY = static_cast<float>(slot->metrics.horiBearingY) / 64.0f;
        localMetrics.Horizontal.advance = static_cast<float>(slot->metrics.horiAdvance) / 64.0f;
        FillVerticalMetrics(face, localMetrics, 1.0f, 1.0f);
        ApplyRenderSlant(slot, slantRatio, localMetrics, 1.0f);
        if (slot->format == FT_GLYPH_FORMAT_OUTLINE) FT_Outline_Translate(&slot->outline, delta.x, delta.y);
        error = FT_Render_Glyph(slot, FT_RENDER_MODE_NORMAL);
        if (error != 0) return SCE_FONT_ERROR_NO_SUPPORT_GLYPH;
        glyphW = static_cast<int>(slot->bitmap.width);
        glyphH = static_cast<int>(slot->bitmap.rows);
        bitmapLeft = slot->bitmap_left;
        bitmapTop = slot->bitmap_top;
        if (state && glyphW >= 0 && glyphH >= 0 && static_cast<std::size_t>(glyphW) * static_cast<std::size_t>(glyphH) <= 4096) {
            RenderedGlyphCacheEntry& entry = AcquireRenderedGlyphSlot(*state, face, glyphIndex, xScale, yScale, xPpem, yPpem, slantBits, delta.x, delta.y);
            entry.glyphW = glyphW;
            entry.glyphH = glyphH;
            entry.bitmapLeft = bitmapLeft;
            entry.bitmapTop = bitmapTop;
            entry.metrics = localMetrics;
            UnpackGlyphBitmap(slot->bitmap, glyphW, glyphH, entry.pixels);
            blitSource = entry.pixels.data();
            blitPitch = glyphW;
        } else {
            blitSource = slot->bitmap.buffer;
            blitPitch = slot->bitmap.pitch;
            blitMono = slot->bitmap.pixel_mode == FT_PIXEL_MODE_MONO;
        }
    }
    if (!OutputWritable(metrics) || !OutputWritable(result)) GuestFault_nid_no_patch(renderOutputExportName);
    const int destX = static_cast<int>(std::clamp<std::int64_t>(static_cast<std::int64_t>(std::floor(x)) + bitmapLeft, -0x40000000, std::numeric_limits<int>::max()));
    const int destY = static_cast<int>(std::clamp<std::int64_t>(static_cast<std::int64_t>(std::floor(y)) - bitmapTop, -0x40000000, std::numeric_limits<int>::max()));
    const int clipX0 = std::clamp(static_cast<int>(surface.sc_x0), 0, surface.width);
    const int clipY0 = std::clamp(static_cast<int>(surface.sc_y0), 0, surface.height);
    const int clipX1 = std::clamp(static_cast<int>(surface.sc_x1), 0, surface.width);
    const int clipY1 = std::clamp(static_cast<int>(surface.sc_y1), 0, surface.height);
    int updateX = destX;
    int updateY = destY;
    int updateW = 0;
    int updateH = 0;
    if (glyphW > 0 && glyphH > 0 && clipX1 > clipX0 && clipY1 > clipY0) {
        auto* targetBase = static_cast<std::uint8_t*>(surface.buffer);
        const int startRow = std::max(destY, clipY0);
        const int endRow = static_cast<int>(std::min<std::int64_t>(std::int64_t{destY} + glyphH, clipY1));
        const int startColumn = std::max(destX, clipX0);
        const int endColumn = static_cast<int>(std::min<std::int64_t>(std::int64_t{destX} + glyphW, clipX1));
        updateX = startColumn;
        updateY = startRow;
        updateW = std::max(0, endColumn - startColumn);
        updateH = std::max(0, endRow - startRow);
        if (updateW > 0 && updateH > 0 && blitSource) {
            BlitCoverageToSurface(targetBase, surface.widthByte, bytesPerPixel, blitSource, blitPitch, blitMono, destX, destY, startRow, endRow, startColumn, endColumn);
        }
    }
    localResult.stage = nullptr;
    localResult.SurfaceImage.widthByte = static_cast<std::uint32_t>(surface.widthByte);
    localResult.SurfaceImage.pixelSizeByte = static_cast<std::uint8_t>(surface.pixelSizeByte);
    localResult.SurfaceImage.pixelFormat = 0;
    localResult.SurfaceImage.pad16 = 0;
    localResult.UpdateRect.x = static_cast<std::uint32_t>(std::max(updateX, 0));
    localResult.UpdateRect.y = static_cast<std::uint32_t>(std::max(updateY, 0));
    localResult.UpdateRect.w = static_cast<std::uint32_t>(std::max(updateW, 0));
    localResult.UpdateRect.h = static_cast<std::uint32_t>(std::max(updateH, 0));
    localResult.SurfaceImage.address = static_cast<std::uint8_t*>(surface.buffer) + static_cast<std::size_t>(localResult.UpdateRect.y) * static_cast<std::size_t>(surface.widthByte) + static_cast<std::size_t>(localResult.UpdateRect.x) * static_cast<std::size_t>(bytesPerPixel);
    FillImageMetrics(localResult, localMetrics, x, y);
    if (!CopyOutGuest(metrics, localMetrics) || !CopyOutGuest(result, localResult)) GuestFault_nid_no_patch(renderOutputExportName);
    return SCE_FONT_OK;
}

}

int Font::ComputeHorizontalLayout(FontHandle handle, const StyleStateBlock* style, std::uint8_t* outWords) {
    ClearHorizontalLayout(outWords);
    const auto fail = [&] {
        ClearHorizontalLayout(outWords);
        return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    };
    auto* font = GetNativeFont(handle);
    if (!font) return fail();
    auto* library = static_cast<FontLibNative*>(font->library);
    if (!library || !FontContext(library, font)) return fail();
    const SysDriver* driver = library->sys_driver;
    if (!driver || !driver->set_char_with_dpi || !driver->set_char_default_dpi || !driver->compute_layout || !style) return fail();
    const std::uint32_t modeLow = font->flags & 0x0Fu;
    const std::uint32_t fontId = font->open_info.ctx_entry_index;
    float baselineMax = 0.0f;
    float deltaMax = 0.0f;
    float effectForBaseline = 0.0f;
    float effectForDelta = 0.0f;
    FloatPair accumulatedAdjust{};
    FloatPair accumulatedBounds{};
    if (static_cast<std::int32_t>(fontId) >= 0) {
        FontObj* head = nullptr;
        std::uint32_t lockWord = 0;
        auto* entry = AcquireFontCtxEntry(FontContext(library, font), fontId, modeLow, &head, &lockWord);
        if (!entry) return fail();
        FontObj* match = FindSubFont(head, font->open_info.sub_font_index);
        int rc = SCE_FONT_ERROR_FATAL;
        std::uint8_t layout[HORIZONTAL_LAYOUT_SIZE] = {};
        if ((lockWord & OPEN_BIT) != 0 && (lockWord & COUNT_MASK) != 0 && match) {
            float scaleX = style->scale_w;
            float scaleY = style->scale_h;
            match->font_handle = handle;
            match->shift_units_x = 0;
            match->shift_units_y = 0;
            rc = SetDriverCharSize(driver, match, style, scaleX, scaleY);
            if (rc == SCE_FONT_OK) {
                UpdateShiftCache(match);
                rc = driver->compute_layout(match, style, layout);
            }
        }
        ReleaseFontCtxEntryLock(entry, modeLow, lockWord);
        if (rc != SCE_FONT_OK) return fail();
        const float lineAdvance = LoadFloat(layout, HORIZONTAL_LINE_ADVANCE);
        const float baseline = LoadFloat(layout, HORIZONTAL_BASELINE);
        const float effectHeight = LoadFloat(layout, HORIZONTAL_EFFECT_HEIGHT);
        const FloatPair bounds{LoadFloat(layout, HORIZONTAL_X_BOUND_LO), LoadFloat(layout, HORIZONTAL_X_BOUND_HI)};
        const FloatPair adjust{LoadFloat(layout, HORIZONTAL_HALF_EFFECT_WIDTH), LoadFloat(layout, HORIZONTAL_LEFT_ADJUST)};
        const FloatPair previousAdjust = accumulatedAdjust;
        const FloatPair previousBounds = accumulatedBounds;
        const bool baselineUpdate = OrderedLess(baselineMax, baseline);
        baselineMax = MaxSs(baseline, baselineMax);
        if (baselineUpdate) effectForBaseline = effectHeight;
        const float delta = lineAdvance - baseline;
        const bool deltaUpdate = OrderedLess(deltaMax, delta);
        deltaMax = MaxSs(delta, deltaMax);
        if (deltaUpdate) effectForDelta = effectHeight;
        const FloatPair difference{bounds.lo - adjust.hi, bounds.hi - adjust.lo};
        const FloatPair sum{previousAdjust.lo + previousBounds.lo, previousAdjust.hi + previousBounds.hi};
        if (OrderedLess(difference.lo, sum.lo)) {
            accumulatedBounds.lo = bounds.lo;
            accumulatedAdjust.lo = FlipSign(adjust.hi);
        }
        if (OrderedLess(difference.hi, sum.hi)) {
            accumulatedBounds.hi = bounds.hi;
            accumulatedAdjust.hi = adjust.lo;
        }
    }
    if (!outWords) return fail();
    StoreFloat(outWords, HORIZONTAL_BASELINE, baselineMax);
    StoreFloat(outWords, HORIZONTAL_LINE_ADVANCE, baselineMax + deltaMax);
    StoreFloat(outWords, HORIZONTAL_X_BOUND_LO, accumulatedBounds.lo);
    StoreFloat(outWords, HORIZONTAL_X_BOUND_HI, accumulatedBounds.hi);
    StoreFloat(outWords, HORIZONTAL_EFFECT_HEIGHT, MaxSs(effectForBaseline, effectForDelta));
    StoreFloat(outWords, HORIZONTAL_LEFT_ADJUST, accumulatedAdjust.lo);
    StoreFloat(outWords, HORIZONTAL_HALF_EFFECT_WIDTH, accumulatedAdjust.hi);
    return SCE_FONT_OK;
}

int Font::ComputeVerticalLayout(FontHandle handle, const StyleStateBlock* style, std::uint8_t* outWords) {
    const auto fail = [&](int rc) {
        ClearVerticalLayout(outWords);
        return rc;
    };
    auto* font = GetNativeFont(handle);
    auto* library = font ? static_cast<FontLibNative*>(font->library) : nullptr;
    if (!library || !FontContext(library, font) || !library->sys_driver) return fail(SCE_FONT_ERROR_INVALID_FONT_HANDLE);
    const SysDriver* driver = library->sys_driver;
    const std::uint32_t modeLow = font->flags & 0x0Fu;
    const std::uint32_t fontId = font->open_info.ctx_entry_index;
    float accNegOffsetMax = 0.0f;
    float accSumMax = 0.0f;
    float spanForNegOffset = 0.0f;
    float spanForSum = 0.0f;
    float accMetrics08Max = 0.0f;
    float accMetrics0CMax = 0.0f;
    float accDiffMin = 0.0f;
    float accTempMin = 0.0f;
    if (static_cast<std::int32_t>(fontId) >= 0) {
        FontObj* head = nullptr;
        std::uint32_t lockWord = 0;
        auto* entry = AcquireFontCtxEntry(FontContext(library, font), fontId, modeLow, &head, &lockWord);
        FontObj* obj = FindSubFont(head, font->open_info.sub_font_index);
        if (!entry || !obj) {
            if (entry) ReleaseFontCtxEntryLock(entry, modeLow, lockWord);
            return fail(SCE_FONT_ERROR_FATAL);
        }
        int rc = SCE_FONT_ERROR_FATAL;
        if ((lockWord & OPEN_BIT) != 0 && (lockWord & COUNT_MASK) != 0) {
            float scaleX = style ? style->scale_w : 0.0f;
            float scaleY = style ? style->scale_h : 0.0f;
            obj->font_handle = handle;
            obj->shift_units_x = 0;
            obj->shift_units_y = 0;
            int callRc = SCE_FONT_ERROR_FATAL;
            if (style && style->scale_unit == 0) {
                if (driver->set_char_default_dpi) callRc = driver->set_char_default_dpi(obj, scaleX, scaleY, &scaleX, &scaleY);
            } else if (driver->set_char_with_dpi) {
                callRc = driver->set_char_with_dpi(obj, style ? style->dpi_x : 0u, style ? style->dpi_y : 0u, scaleX, scaleY, &scaleX, &scaleY);
            }
            std::uint8_t layout[VERTICAL_LAYOUT_SIZE] = {};
            if (callRc == SCE_FONT_OK) {
                UpdateShiftCache(obj);
                callRc = driver->compute_layout_alt ? driver->compute_layout_alt(obj, style, layout) : SCE_FONT_ERROR_FATAL;
            }
            if (callRc == SCE_FONT_OK) {
                const float metrics00 = LoadFloat(layout, VERTICAL_COLUMN_ADVANCE);
                const float offsetCandidate = LoadFloat(layout, VERTICAL_BASELINE_OFFSET_X);
                const float metrics08 = LoadFloat(layout, VERTICAL_METRICS_0X08);
                const float metrics0C = LoadFloat(layout, VERTICAL_METRICS_0X0C);
                const float spanCandidate = LoadFloat(layout, VERTICAL_DECORATION_SPAN);
                const float extra08 = LoadFloat(layout, VERTICAL_DECORATION_0X08);
                const float extra0C = LoadFloat(layout, VERTICAL_DECORATION_0X0C);
                const float negOffset = -offsetCandidate;
                const float sum = offsetCandidate + metrics00;
                if (accNegOffsetMax < negOffset) spanForNegOffset = spanCandidate;
                accNegOffsetMax = std::max(accNegOffsetMax, negOffset);
                if (accSumMax < sum) spanForSum = spanCandidate;
                accSumMax = std::max(accSumMax, sum);
                accDiffMin = std::min(extra08 - offsetCandidate, accDiffMin);
                accMetrics08Max = std::max(metrics08, accMetrics08Max);
                accTempMin = std::min(sum + extra0C, accDiffMin);
                accMetrics0CMax = std::max(metrics0C, accMetrics0CMax);
                rc = SCE_FONT_OK;
            } else {
                rc = callRc;
            }
        }
        ReleaseFontCtxEntryLock(entry, modeLow, lockWord);
        if (rc != SCE_FONT_OK) return fail(rc);
    }
    if (outWords) {
        StoreFloat(outWords, VERTICAL_COLUMN_ADVANCE, accNegOffsetMax + accSumMax);
        StoreFloat(outWords, VERTICAL_BASELINE_OFFSET_X, -accNegOffsetMax);
        StoreFloat(outWords, VERTICAL_METRICS_0X08, accMetrics08Max);
        StoreFloat(outWords, VERTICAL_METRICS_0X0C, accMetrics0CMax);
        StoreFloat(outWords, VERTICAL_DECORATION_SPAN, std::max(spanForSum, spanForNegOffset));
        StoreFloat(outWords, VERTICAL_DECORATION_0X08, accTempMin - accNegOffsetMax);
        StoreFloat(outWords, VERTICAL_DECORATION_0X0C, -accSumMax);
    }
    return SCE_FONT_OK;
}

int Font::GetCharGlyphMetrics(FontHandle handle, std::uint32_t code, FontGlyphMetrics* metrics, bool useCachedStyle, float* usedScaleW, float* usedScaleH) {
    const auto clearMetrics = [&] {
        if (metrics) CopyOutGuest(metrics, FontGlyphMetrics{});
    };
    auto* font = GetNativeFont(handle);
    if (!font || font->magic != HANDLE_MAGIC) {
        clearMetrics();
        return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    }
    if (code == 0) {
        clearMetrics();
        return SCE_FONT_ERROR_NO_SUPPORT_CODE;
    }
    if (!metrics || !CopyOutGuest(metrics, FontGlyphMetrics{})) return SCE_FONT_ERROR_INVALID_PARAMETER;
    std::uint32_t previousFontLock = 0;
    if (!AcquireFontLock(font, previousFontLock)) {
        clearMetrics();
        return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    }
    std::uint32_t previousCachedLock = 0;
    if (useCachedStyle && !AcquireCachedStyleLock(font, previousCachedLock)) {
        ReleaseFontLock(font, previousFontLock);
        clearMetrics();
        return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    }
    const auto finish = [&](int rc) {
        if (useCachedStyle) ReleaseCachedStyleLock(font, previousCachedLock);
        ReleaseFontLock(font, previousFontLock);
        if (rc != SCE_FONT_OK) clearMetrics();
        return rc;
    };
    FontState* state = TryGetState(handle);
    if (!state) return finish(SCE_FONT_ERROR_INVALID_FONT_HANDLE);
    if (useCachedStyle && !font->renderer) return finish(SCE_FONT_ERROR_NOT_BOUND_RENDERER);
    const StyleStateBlock* style = useCachedStyle ? &font->cached_style.state : &font->style;
    float scaleW = 0.0f;
    float scaleH = 0.0f;
    const int scaleRc = StyleStateGetScalePixel(style, &scaleW, &scaleH);
    if (scaleRc != SCE_FONT_OK) return finish(scaleRc);
    if (!state->face) return finish(SCE_FONT_ERROR_NO_SUPPORT_FUNCTION);
    const bool renderPoints = useCachedStyle && style->scale_unit != 0;
    GlyphMetricsKey key{};
    key.useCachedStyle = useCachedStyle;
    key.code = code;
    key.charW = static_cast<std::int32_t>((renderPoints ? style->scale_w : scaleW) * 64.0f);
    key.charH = static_cast<std::int32_t>((renderPoints ? style->scale_h : scaleH) * 64.0f);
    if (renderPoints && style->dpi_x) key.dpiX = style->dpi_x;
    if (renderPoints && style->dpi_y) key.dpiY = style->dpi_y;
    if (useCachedStyle) key.slantBits = std::bit_cast<std::uint32_t>(style->slant_ratio);
    FontGlyphMetrics localMetrics{};
    if (LookupGlyphMetrics(*state, key, &localMetrics)) {
        if (!CopyOutGuest(metrics, localMetrics)) return finish(SCE_FONT_ERROR_INVALID_PARAMETER);
        if (usedScaleW) *usedScaleW = scaleW;
        if (usedScaleH) *usedScaleH = scaleH;
        return finish(SCE_FONT_OK);
    }
    FT_UInt glyphIndex = 0;
    const FT_Face face = FaceForCode(*state, code, &glyphIndex);
    if (!face) return finish(SCE_FONT_ERROR_NO_SUPPORT_GLYPH);
    FT_F26Dot6 usedW = key.charW;
    FT_F26Dot6 usedH = key.charH;
    if (SetStateFaceCharSize(*state, face, key.charW, key.charH, key.dpiX, key.dpiY, &usedW, &usedH) != 0) return finish(SCE_FONT_ERROR_NO_SUPPORT_GLYPH);
    FT_Set_Transform(face, nullptr, nullptr);
    if (LoadUnhintedGlyph(face, glyphIndex, FT_LOAD_VERTICAL_LAYOUT) != 0) return finish(SCE_FONT_ERROR_NO_SUPPORT_GLYPH);
    const auto ratio = [](FT_F26Dot6 requested, FT_F26Dot6 applied) {
        if (requested == 0 || applied == 0) return 1.0f;
        const double value = static_cast<double>(std::llabs(static_cast<long long>(requested))) / static_cast<double>(std::llabs(static_cast<long long>(applied)));
        return std::isfinite(value) && value > 0.0 ? static_cast<float>(value) : 1.0f;
    };
    const bool scaledByDpi = key.dpiX != 72 || key.dpiY != 72;
    const float ratioX = scaledByDpi ? 1.0f : ratio(key.charW, usedW);
    const float ratioY = scaledByDpi ? 1.0f : ratio(key.charH, usedH);
    const FT_GlyphSlot slot = face->glyph;
    localMetrics.width = static_cast<float>(slot->metrics.width) / 64.0f * ratioX;
    localMetrics.height = static_cast<float>(slot->metrics.height) / 64.0f * ratioY;
    localMetrics.Horizontal.bearingX = static_cast<float>(slot->metrics.horiBearingX) / 64.0f * ratioX;
    localMetrics.Horizontal.bearingY = static_cast<float>(slot->metrics.horiBearingY) / 64.0f * ratioY;
    localMetrics.Horizontal.advance = static_cast<float>(slot->metrics.horiAdvance) / 64.0f * ratioX;
    FillVerticalMetrics(face, localMetrics, ratioX, ratioY);
    if (useCachedStyle) ApplyRenderSlant(slot, style->slant_ratio, localMetrics, ratioX);
    StoreGlyphMetrics(*state, key, localMetrics);
    if (!CopyOutGuest(metrics, localMetrics)) return finish(SCE_FONT_ERROR_INVALID_PARAMETER);
    if (usedScaleW) *usedScaleW = scaleW;
    if (usedScaleH) *usedScaleH = scaleH;
    return finish(SCE_FONT_OK);
}

bool Font::ReadStyleFramePrefix(const FontStyleFrame* frame, FontStyleFrame& out) {
    if (!frame) return false;
    out = {};
    constexpr std::size_t PrefixSize = offsetof(FontStyleFrame, slantRatio) + sizeof(frame->slantRatio);
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&out, frame, PrefixSize);
    errno = savedErrno;
    return copied;
}

void Font::ApplyStyleFrameCopy(const StyleStateBlock* base, const FontStyleFrame& localFrame, StyleStateBlock& temporary) {
    temporary = *base;
    if ((localFrame.flags1 & STYLE_FRAME_FLAG_SCALE) != 0) {
        temporary.scale_unit = localFrame.scaleUnit;
        temporary.scale_w = localFrame.scalePixelW;
        temporary.scale_h = localFrame.scalePixelH;
        temporary.dpi_x = localFrame.hDpi ? localFrame.hDpi : 0x48;
        temporary.dpi_y = localFrame.vDpi ? localFrame.vDpi : 0x48;
    } else {
        const std::uint32_t wantX = localFrame.hDpi == 0 ? temporary.dpi_x : localFrame.hDpi;
        const std::uint32_t wantY = localFrame.vDpi == 0 ? temporary.dpi_y : localFrame.vDpi;
        temporary.dpi_x = wantX;
        temporary.dpi_y = wantY;
    }
    if ((localFrame.flags1 & STYLE_FRAME_FLAG_SLANT) != 0) temporary.slant_ratio = localFrame.slantRatio;
    if ((localFrame.flags1 & STYLE_FRAME_FLAG_WEIGHT) != 0) {
        temporary.effect_weight_x = localFrame.effectWeightX;
        temporary.effect_weight_y = localFrame.effectWeightY;
    }
}

int Font::RenderCharGlyphImageCore(FontHandle handle, std::uint32_t code, FontRenderSurface* surface, float x, float y, FontGlyphMetrics* metrics, FontRenderOutput* result) {
    const auto fail = [&](int rc) {
        ClearRenderOutputs(metrics, result);
        return rc;
    };
    if (!handle) return fail(SCE_FONT_ERROR_INVALID_FONT_HANDLE);
    if (code == 0) return fail(SCE_FONT_ERROR_NO_SUPPORT_CODE);
    if (!surface || !metrics || !result) return fail(SCE_FONT_ERROR_INVALID_PARAMETER);
    auto* font = GetNativeFont(handle);
    if (font->magic != HANDLE_MAGIC) return fail(SCE_FONT_ERROR_INVALID_FONT_HANDLE);
    if (!font->renderer) return fail(SCE_FONT_ERROR_NOT_BOUND_RENDERER);
    FontRenderSurface localSurface{};
    if (!CopyInGuest(localSurface, surface)) return fail(SCE_FONT_ERROR_INVALID_PARAMETER);
    const StyleStateBlock* style = &font->cached_style.state;
    StyleStateBlock surfaceStyle{};
    if ((localSurface.styleFlag & 0x1) != 0) {
        const auto* systemUse = reinterpret_cast<const RenderSurfaceSystemUse*>(localSurface.reserved_q);
        if (systemUse->styleframe != nullptr) {
            FontStyleFrame localFrame{};
            if (!ReadStyleFramePrefix(systemUse->styleframe, localFrame)) return fail(SCE_FONT_ERROR_INVALID_PARAMETER);
            if (localFrame.magic == STYLE_FRAME_MAGIC) {
                ApplyStyleFrameCopy(&font->cached_style.state, localFrame, surfaceStyle);
                style = &surfaceStyle;
            }
        }
    }
    return RenderCodeWithStyle(handle, code, style, localSurface, x, y, metrics, result);
}

int Font::RenderCodeWithStyle(FontHandle handle, std::uint32_t code, const StyleStateBlock* style, const FontRenderSurface& surface, float x, float y, FontGlyphMetrics* metrics, FontRenderOutput* result) {
    const auto fail = [&](int rc) {
        ClearRenderOutputs(metrics, result);
        return rc;
    };
    auto* font = GetNativeFont(handle);
    auto* library = static_cast<FontLibNative*>(font->library);
    if (!library || library->magic != LIBRARY_MAGIC) return fail(SCE_FONT_ERROR_INVALID_FONT_HANDLE);
    const SysDriver* driver = library->sys_driver;
    if (!driver || !driver->glyph_index || !driver->set_char_with_dpi || !driver->set_char_default_dpi) return fail(SCE_FONT_ERROR_FATAL);
    const std::uint32_t modeLow = font->flags & 0x0Fu;
    FontObj* obj = nullptr;
    std::uint32_t lockWord = 0;
    auto* entry = AcquireFontCtxEntry(FontContext(library, font), font->open_info.ctx_entry_index, modeLow, &obj, &lockWord);
    obj = FindSubFont(obj, font->open_info.sub_font_index);
    if (!entry || !obj) {
        if (entry) ReleaseFontCtxEntryLock(entry, modeLow, lockWord);
        return fail(SCE_FONT_ERROR_FATAL);
    }
    struct HeldCtxLock {
        FontCtxEntry* entry;
        std::uint32_t modeLow;
        std::uint32_t lockWord;
        ~HeldCtxLock() { ReleaseFontCtxEntryLock(entry, modeLow, lockWord); }
    };
    const HeldCtxLock heldCtxLock{entry, modeLow, lockWord};
    const auto finish = [&](int rc) {
        if (rc != SCE_FONT_OK) ClearRenderOutputs(metrics, result);
        return rc;
    };
    if ((lockWord & OPEN_BIT) == 0 || (lockWord & COUNT_MASK) == 0) return finish(SCE_FONT_ERROR_FATAL);
    obj->reserved_0x04 = static_cast<std::uint32_t>(font->flags >> 15);
    obj->font_handle = handle;
    obj->shift_units_x = 0;
    obj->shift_units_y = 0;
    obj->layout_seed_pair = 0;
    StyleStateGetScalePixel(style, &obj->scale_x_0x50, &obj->scale_y_0x54);
    const auto setCharSize = [&](FontObj* target) {
        float outScaleX = 0.0f;
        float outScaleY = 0.0f;
        if (style->scale_unit == 0) return driver->set_char_default_dpi(target, style->scale_w, style->scale_h, &outScaleX, &outScaleY);
        return driver->set_char_with_dpi(target, style->dpi_x ? style->dpi_x : 0x48, style->dpi_y ? style->dpi_y : 0x48, style->scale_w, style->scale_h, &outScaleX, &outScaleY);
    };
    if (setCharSize(obj) != SCE_FONT_OK) return finish(SCE_FONT_ERROR_NO_SUPPORT_GLYPH);
    FontState* state = TryGetState(handle);
    if (state) InvalidateStateFaceSizeCache(*state, static_cast<FT_Face>(obj->ft_face));
    std::uint32_t glyphIndex = 0;
    if (driver->glyph_index(obj, code, &glyphIndex) == SCE_FONT_OK && glyphIndex != 0) return finish(RenderGlyphIndexToSurface(*obj, glyphIndex, style->slant_ratio, surface, x, y, metrics, result, state));
    FT_UInt fallbackIndex = 0;
    const FT_Face fallbackFace = state ? FallbackFaceForCode(*state, code, &fallbackIndex) : nullptr;
    if (!fallbackFace) return finish(SCE_FONT_ERROR_NO_SUPPORT_GLYPH);
    FontObj fallback = *obj;
    fallback.ft_face = fallbackFace;
    if (setCharSize(&fallback) != SCE_FONT_OK) return finish(SCE_FONT_ERROR_NO_SUPPORT_GLYPH);
    InvalidateStateFaceSizeCache(*state, fallbackFace);
    return finish(RenderGlyphIndexToSurface(fallback, fallbackIndex, style->slant_ratio, surface, x, y, metrics, result, state));
}

bool Font::BuildTrueOutline(GeneratedGlyph& glyph) {
    if (!TryGetGlyphOwner(glyph)) return false;
    auto* font = GetNativeFont(glyph.owner);
    std::uint32_t previousFontLock = 0;
    if (!AcquireFontLock(font, previousFontLock)) return false;
    struct FontLock {
        FontHandleNative* font;
        std::uint32_t previous;
        ~FontLock() { ReleaseFontLock(font, previous); }
    };
    const FontLock fontLock{font, previousFontLock};

    FontState* state = TryGetGlyphOwner(glyph);
    if (!state || !state->face) return false;
    FT_UInt glyphIndex = 0;
    const FT_Face face = FaceForCode(*state, glyph.codepoint, &glyphIndex);
    if (!face) return false;
    const auto charW = static_cast<FT_F26Dot6>(static_cast<std::int32_t>(glyph.glyph.scale_x * 64.0f));
    const auto charH = static_cast<FT_F26Dot6>(static_cast<std::int32_t>(glyph.glyph.base_scale * 64.0f));
    FT_F26Dot6 usedW = charW;
    FT_F26Dot6 usedH = charH;
    if (SetStateFaceCharSize(*state, face, charW, charH, 72, 72, &usedW, &usedH) != 0 || usedW != charW || usedH != charH) return false;
    FT_Set_Transform(face, nullptr, nullptr);
    if (LoadUnhintedGlyph(face, glyphIndex, FT_LOAD_DEFAULT) != 0) return false;
    const FT_GlyphSlot slot = face->glyph;
    if (!slot || slot->format != FT_GLYPH_FORMAT_OUTLINE) return false;
    const FT_Outline& outline = slot->outline;
    if (outline.n_points <= 0 || outline.n_contours <= 0 || !outline.points || !outline.tags || !outline.contours) return false;
    glyph.outlinePoints.clear();
    glyph.outlineTags.clear();
    glyph.outlineContours.clear();
    glyph.outlinePoints.reserve(static_cast<std::size_t>(outline.n_points));
    glyph.outlineTags.reserve(static_cast<std::size_t>(outline.n_points));
    glyph.outlineContours.reserve(static_cast<std::size_t>(outline.n_contours));
    for (int i = 0; i < outline.n_points; ++i) {
        glyph.outlinePoints.push_back({static_cast<float>(outline.points[i].x) / 64.0f, static_cast<float>(outline.points[i].y) / 64.0f});
        glyph.outlineTags.push_back(FT_CURVE_TAG(outline.tags[i]) == FT_CURVE_TAG_ON ? 1 : 0);
    }
    for (int i = 0; i < outline.n_contours; ++i) glyph.outlineContours.push_back(static_cast<std::uint16_t>(outline.contours[i]));
    glyph.outline.points_ptr = glyph.outlinePoints.data();
    glyph.outline.tags_ptr = glyph.outlineTags.data();
    glyph.outline.contour_end_idx = glyph.outlineContours.data();
    glyph.outline.points_cnt = static_cast<std::int16_t>(glyph.outlinePoints.size());
    glyph.outline.contours_cnt = static_cast<std::int16_t>(glyph.outlineContours.size());
    glyph.outlineInitialized = true;
    return true;
}

int Font::ComputeFontMetrics(FontHandle handle, std::uint32_t form, FontMetrics* metrics) {
    auto* font = GetNativeFont(handle);
    auto* library = font ? static_cast<FontLibNative*>(font->library) : nullptr;
    if (!library || !FontContext(library, font)) return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    const SysDriver* driver = library->sys_driver;
    if (!driver || !driver->set_char_with_dpi || !driver->set_char_default_dpi || !driver->font_metrics) return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    const std::uint32_t fontId = font->open_info.ctx_entry_index;
    if (static_cast<std::int32_t>(fontId) < 0) {
        metrics->form = form;
        metrics->ascender = 0.0f;
        metrics->descender = 0.0f;
        metrics->lineGap = 0.0f;
        metrics->maxAdvance = 0.0f;
        metrics->verticalDescender = 0.0f;
        metrics->verticalAscender = 0.0f;
        return SCE_FONT_OK;
    }
    const std::uint32_t modeLow = font->flags & 0x0Fu;
    FontObj* head = nullptr;
    std::uint32_t lockWord = 0;
    auto* entry = AcquireFontCtxEntry(FontContext(library, font), fontId, modeLow, &head, &lockWord);
    if (!entry) return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    FontObj* match = FindSubFont(head, font->open_info.sub_font_index);
    int rc = SCE_FONT_ERROR_FATAL;
    if ((lockWord & OPEN_BIT) != 0 && (lockWord & COUNT_MASK) != 0 && match) {
        float scaleX = font->style.scale_w;
        float scaleY = font->style.scale_h;
        match->font_handle = handle;
        match->shift_units_x = 0;
        match->shift_units_y = 0;
        rc = SetDriverCharSize(driver, match, &font->style, scaleX, scaleY);
        if (rc == SCE_FONT_OK) rc = driver->font_metrics(match, form, metrics);
    }
    ReleaseFontCtxEntryLock(entry, modeLow, lockWord);
    return rc == SCE_FONT_OK ? rc : SCE_FONT_ERROR_INVALID_FONT_HANDLE;
}

int Font::ComputeFontStyleInformation(FontHandle handle, FontStyleInformation* information) {
    auto* font = GetNativeFont(handle);
    auto* library = static_cast<FontLibNative*>(font->library);
    if (!library) return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    if (!information) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (const auto* record = static_cast<const std::uint8_t*>(font->open_info.fontset_record)) {
        std::memcpy(&information->familyName, record + 8, sizeof(information->familyName));
        std::memcpy(&information->styleName, record + 16, sizeof(information->styleName));
        information->styleFlags = record[4];
        information->weight = static_cast<std::uint16_t>(record[5] * 100);
        information->width = record[6];
        information->layoutFlags = record[7];
        return SCE_FONT_OK;
    }
    const SysDriver* driver = library->sys_driver;
    auto* context = FontContext(library, font);
    if (!driver || !driver->style_information || !context) return SCE_FONT_ERROR_FATAL;
    const std::uint32_t modeLow = font->flags & 0x0Fu;
    FontObj* head = nullptr;
    std::uint32_t lockWord = 0;
    auto* entry = AcquireFontCtxEntry(context, font->open_info.ctx_entry_index, modeLow, &head, &lockWord);
    if (!entry) return SCE_FONT_ERROR_FATAL;
    FontObj* match = FindSubFont(head, font->open_info.sub_font_index);
    int rc = SCE_FONT_ERROR_FATAL;
    if ((lockWord & OPEN_BIT) != 0 && (lockWord & COUNT_MASK) != 0 && match) {
        match->font_handle = handle;
        rc = driver->style_information(match, information);
        information->weight = static_cast<std::uint16_t>(information->weight * 100);
    }
    ReleaseFontCtxEntryLock(entry, modeLow, lockWord);
    return rc;
}

int Font::ComputeFontGlyphsOutlineProfile(FontHandle handle, FontOutlineProfile* profile) {
    auto* font = GetNativeFont(handle);
    if (!font || font->magic != HANDLE_MAGIC) {
        if (profile) *profile = {};
        return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    }
    if (!profile) return SCE_FONT_ERROR_INVALID_PARAMETER;
    *profile = {};
    auto* library = static_cast<FontLibNative*>(font->library);
    auto* context = library ? FontContext(library, font) : nullptr;
    if (!context) return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    const std::uint32_t fontId = font->open_info.ctx_entry_index;
    if (static_cast<std::int32_t>(fontId) < 0) return SCE_FONT_OK;
    const SysDriver* driver = library->sys_driver;
    if (!driver || !driver->outline_profile) return SCE_FONT_ERROR_FATAL;
    const std::uint32_t modeLow = font->flags & 0x0Fu;
    FontObj* head = nullptr;
    std::uint32_t lockWord = 0;
    auto* entry = AcquireFontCtxEntry(context, fontId, modeLow, &head, &lockWord);
    if (!entry) return SCE_FONT_ERROR_FATAL;
    FontObj* match = FindSubFont(head, font->open_info.sub_font_index);
    int rc = SCE_FONT_ERROR_FATAL;
    FontOutlineProfile faceProfile{};
    if ((lockWord & OPEN_BIT) != 0 && (lockWord & COUNT_MASK) != 0 && match) {
        match->font_handle = handle;
        rc = driver->outline_profile(match, &faceProfile);
    }
    ReleaseFontCtxEntryLock(entry, modeLow, lockWord);
    if (rc != SCE_FONT_OK) return rc;
    profile->maxContours = std::max(profile->maxContours, faceProfile.maxContours);
    profile->maxPoints = std::max(profile->maxPoints, faceProfile.maxPoints);
    profile->maxCompositeContours = std::max(profile->maxCompositeContours, faceProfile.maxCompositeContours);
    profile->maxCompositePoints = std::max(profile->maxCompositePoints, faceProfile.maxCompositePoints);
    return SCE_FONT_OK;
}
