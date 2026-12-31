#include "prx/libSceFont/include/Api.hpp"
// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <new>
#include <optional>

#include <ft2build.h>
#include FT_FREETYPE_H

#include "prx/libSceFont/include/FontInternal.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

extern constinit thread_local const char* renderOutputExportName;

namespace {

using namespace Font;

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

std::uintptr_t FieldAddress(const void* base, std::size_t offset, std::size_t bytes) {
    if (!base) return 0;
    const auto baseAddress = reinterpret_cast<std::uintptr_t>(base);
    if (offset > std::numeric_limits<std::uintptr_t>::max() - baseAddress) return 0;
    const auto address = baseAddress + offset;
    if (address == 0) return 0;
    if (bytes != 0 && bytes - 1 > std::numeric_limits<std::uintptr_t>::max() - address) return 0;
    return address;
}

bool ReadFieldBytes(void* destination, const void* base, std::size_t offset, std::size_t bytes) {
    const auto address = FieldAddress(base, offset, bytes);
    if (address == 0) return false;
    const ErrnoGuard savedErrno;
    return GuestCopyIn_nid_no_patch(destination, reinterpret_cast<const void*>(address), bytes);
}

struct CheckedField {
    std::uintptr_t address = 0;
    std::size_t bytes = 0;
    std::optional<GuestArena::HostWrite> writeGuard;

    bool Open(void* base, std::size_t offset, std::size_t size) {
        address = FieldAddress(base, offset, size);
        if (address == 0) return false;
        bytes = size;
        const ErrnoGuard savedErrno;
        writeGuard.emplace(reinterpret_cast<void*>(address), bytes);
        return writeGuard->Open() && GuestWritable_nid_no_patch(reinterpret_cast<void*>(address), bytes);
    }

    bool Write(const void* source) const {
        if (address == 0 || !writeGuard || !writeGuard->Open()) return false;
        const ErrnoGuard savedErrno;
        return GuestCopyOut_nid_no_patch(reinterpret_cast<void*>(address), source, bytes);
    }
};

constexpr std::uint16_t GENERATE_GLYPH_DETAIL_ID = 0x0FD3;

std::uint16_t ClampToU16(float value) {
    if (value <= 0.0f) return 0;
    return static_cast<std::uint16_t>(std::lround(std::min(value, static_cast<float>(std::numeric_limits<std::uint16_t>::max()))));
}

std::uint8_t* LayoutCacheBytes(FontHandleNative* font) {
    return reinterpret_cast<std::uint8_t*>(&font->cached_style) + offsetof(CachedStyle, layout_cache_bytes);
}

struct HeldFontLock {
    FontHandleNative* font;
    std::uint32_t previous;
    ~HeldFontLock() { ReleaseFontLock(font, previous); }
};

struct HeldRenderExportName {
    const char* previous;
    explicit HeldRenderExportName(const char* name) : previous(renderOutputExportName) { renderOutputExportName = name; }
    ~HeldRenderExportName() { renderOutputExportName = previous; }
};

bool SurfaceScaleFrame(const FontStyleFrame* frame, const StyleStateBlock& base, StyleStateBlock& state, int& rc) {
    if (!frame) return false;
    StyleStateBlock frameScale{};
    if ((frame->flags1 & STYLE_FRAME_FLAG_SCALE) != 0) {
        frameScale.dpi_x = frame->hDpi;
        frameScale.dpi_y = frame->vDpi;
        frameScale.scale_unit = frame->scaleUnit;
        frameScale.scale_w = frame->scalePixelW;
        frameScale.scale_h = frame->scalePixelH;
    } else {
        if (base.scale_unit == 0) return false;
        ApplyStyleFrameCopy(&base, *frame, frameScale);
        if (frameScale.dpi_x == base.dpi_x && frameScale.dpi_y == base.dpi_y) return false;
    }
    state = {};
    state.dpi_x = frameScale.dpi_x;
    state.dpi_y = frameScale.dpi_y;
    if ((frame->flags1 & STYLE_FRAME_FLAG_SLANT) != 0) state.slant_ratio = frame->slantRatio;
    if ((frame->flags1 & STYLE_FRAME_FLAG_WEIGHT) != 0) {
        state.effect_weight_x = frame->effectWeightX;
        state.effect_weight_y = frame->effectWeightY;
    }
    rc = StyleStateGetScalePixel(&frameScale, &state.scale_w, &state.scale_h);
    return true;
}

int CachedBaseline(FontHandle handle, FontHandleNative* font, float& baseline) {
    int rc = SCE_FONT_OK;
    const std::uint8_t flags = CachedStyleCacheFlags(font->cached_style);
    if ((flags & 0x1) == 0) {
        rc = ComputeHorizontalLayout(handle, &font->cached_style.state, LayoutCacheBytes(font));
        if (rc == SCE_FONT_OK) CachedStyleSetCacheFlags(font->cached_style, static_cast<std::uint8_t>(flags | 0x1));
    }
    if (rc == SCE_FONT_OK) baseline = LoadFloat(LayoutCacheBytes(font), HORIZONTAL_BASELINE);
    return rc;
}

int CachedColumnOffset(FontHandle handle, FontHandleNative* font, float& offset) {
    int rc = SCE_FONT_OK;
    const std::uint8_t flags = CachedStyleCacheFlags(font->cached_style);
    if ((flags & 0x2) == 0) {
        std::uint8_t layout[VERTICAL_LAYOUT_SIZE] = {};
        rc = ComputeVerticalLayout(handle, &font->cached_style.state, layout);
        if (rc == SCE_FONT_OK) {
            offset = LoadFloat(layout, VERTICAL_BASELINE_OFFSET_X);
            CachedStyleSetScalar(font->cached_style, offset);
            CachedStyleSetCacheFlags(font->cached_style, static_cast<std::uint8_t>(flags | 0x2));
        }
    }
    if (rc == SCE_FONT_OK && (CachedStyleCacheFlags(font->cached_style) & 0x2) != 0) offset = CachedStyleGetScalar(font->cached_style);
    return rc;
}

void LoadKerning(FontState& state, float scaleW, float scaleH, std::uint32_t preCode, std::uint32_t code, FontKerning* kerning) {
    FT_UInt previousGlyph = 0;
    FT_UInt glyph = 0;
    const FT_Face face = FaceForCode(state, preCode, &previousGlyph);
    if (!face || FaceForCode(state, code, &glyph) != face) return;
    const auto charW = static_cast<FT_F26Dot6>(static_cast<std::int32_t>(scaleW * 64.0f));
    const auto charH = static_cast<FT_F26Dot6>(static_cast<std::int32_t>(scaleH * 64.0f));
    FT_Set_Char_Size(face, charW, charH, 72, 72);
    InvalidateStateFaceSizeCache(state, face);
    FT_Vector delta{};
    FT_Get_Kerning(face, previousGlyph, glyph, FT_KERNING_DEFAULT, &delta);
    kerning->offsetX = static_cast<float>(delta.x) / 64.0f;
}

int RenderDirectional(FontHandle fontHandle, std::uint32_t code, FontRenderSurface* surface, float x, float y, FontGlyphMetrics* metrics, FontRenderOutput* result, std::uint16_t direction) {
    auto* font = GetNativeFont(fontHandle);
    if (!font || font->magic != HANDLE_MAGIC) {
        ClearRenderOutputs(metrics, result);
        return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    }
    if (code == 0) {
        ClearRenderOutputs(metrics, result);
        return SCE_FONT_ERROR_NO_SUPPORT_CODE;
    }
    if (!surface || !metrics || !result) {
        ClearRenderOutputs(metrics, result);
        return SCE_FONT_ERROR_INVALID_PARAMETER;
    }
    std::uint32_t fontLock = 0;
    if (!AcquireFontLock(font, fontLock)) {
        ClearRenderOutputs(metrics, result);
        return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    }
    const HeldFontLock heldFontLock{font, fontLock};
    CachedStyleSetDirectionWord(font->cached_style, direction);
    const int rc = RenderCharGlyphImageCore(fontHandle, code, surface, x, y, metrics, result);
    if (rc != SCE_FONT_OK) ClearRenderOutputs(metrics, result);
    return rc;
}

int RenderGlyph(FontGlyph glyph, const FontStyleFrame* styleFrame, FontRenderer renderer, FontRenderSurface* surface, float x, float y, FontGlyphMetrics* metrics, FontRenderOutput* result, std::uint16_t direction) {
    const auto fail = [&](int rc) {
        ClearRenderOutputs(metrics, result);
        return rc;
    };
    auto* generated = TryGetGeneratedGlyph(glyph);
    if (!generated) return fail(SCE_FONT_ERROR_INVALID_GLYPH);
    if (!renderer || static_cast<const RendererNative*>(renderer)->magic != RENDERER_MAGIC) return fail(SCE_FONT_ERROR_INVALID_RENDERER);
    if (!surface || !metrics || !result) return fail(SCE_FONT_ERROR_INVALID_PARAMETER);
    if (direction == 2) NotImplemented_nid_no_patch("sceFontGlyphRenderImageVertical");
    const FontHandle owner = generated->owner;
    auto* font = TryGetGlyphOwner(*generated) ? GetNativeFont(owner) : nullptr;
    std::uint32_t fontLock = 0;
    if (!font || font->magic != HANDLE_MAGIC || !AcquireFontLock(font, fontLock)) return fail(SCE_FONT_ERROR_INVALID_FONT_HANDLE);
    const HeldFontLock heldFontLock{font, fontLock};
    if (!TryGetGlyphOwner(*generated)) {
        return fail(SCE_FONT_ERROR_INVALID_FONT_HANDLE);
    }
    FontRenderSurface localSurface{};
    if (!Font::CopyInGuest(localSurface, surface)) {
        return fail(SCE_FONT_ERROR_INVALID_PARAMETER);
    }
    StyleStateBlock glyphStyle{};
    glyphStyle.scale_w = generated->glyph.scale_x;
    glyphStyle.scale_h = generated->glyph.base_scale;
    const StyleStateBlock* style = &glyphStyle;
    StyleStateBlock framed{};
    FontStyleFrame localFrame{};
    bool hasFrame = false;
    if ((localSurface.styleFlag & 0x1) != 0) {
        const auto* systemUse = reinterpret_cast<const RenderSurfaceSystemUse*>(localSurface.reserved_q);
        if (systemUse->styleframe != nullptr) {
            if (!ReadStyleFramePrefix(systemUse->styleframe, localFrame)) {
                return fail(SCE_FONT_ERROR_INVALID_PARAMETER);
            }
            hasFrame = localFrame.magic == STYLE_FRAME_MAGIC;
        }
    }
    if (!hasFrame && styleFrame != nullptr) {
        if (!ReadStyleFramePrefix(styleFrame, localFrame)) {
            return fail(SCE_FONT_ERROR_INVALID_PARAMETER);
        }
        hasFrame = true;
    }
    if (hasFrame) {
        ApplyStyleFrameCopy(&glyphStyle, localFrame, framed);
        style = &framed;
    }
    float yUsed = y;
    int rc = SCE_FONT_OK;
    if (direction == 0) {
        if (static_cast<std::int16_t>(font->flags) < 0) {
            NotImplemented_nid_no_patch("sceFontGlyphRenderImage: a vertical font");
        }
        std::uint8_t layout[HORIZONTAL_LAYOUT_SIZE] = {};
        rc = ComputeHorizontalLayout(owner, style, layout);
        yUsed = y + LoadFloat(layout, HORIZONTAL_BASELINE);
        direction = 1;
    }
    CachedStyleSetDirectionWord(font->cached_style, direction);
    if (rc == SCE_FONT_OK) rc = RenderCodeWithStyle(owner, generated->codepoint, style, localSurface, x, yUsed, metrics, result);
    if (rc != SCE_FONT_OK) ClearRenderOutputs(metrics, result);
    return rc;
}

}

#pragma GCC visibility push(default)

extern "C" {

int APS5_VABI sceFontGetCharGlyphMetrics(FontHandle fontHandle, std::uint32_t code, FontGlyphMetrics* metrics) {
    return GetCharGlyphMetrics(fontHandle, code, metrics, false);
}

int APS5_VABI sceFontGetRenderCharGlyphMetrics(FontHandle fontHandle, std::uint32_t code, FontGlyphMetrics* metrics) {
    return GetCharGlyphMetrics(fontHandle, code, metrics, true);
}

int APS5_VABI sceFontGetHorizontalLayout(FontHandle fontHandle, FontHorizontalLayout* layout) {
    auto* font = GetNativeFont(fontHandle);
    std::uint32_t fontLock = 0;
    if (!font || font->magic != HANDLE_MAGIC || !AcquireFontLock(font, fontLock)) {
        if (layout) Font::CopyOutGuest(layout, FontHorizontalLayout{});
        return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    }
    if (!layout || !Font::CopyOutGuest(layout, FontHorizontalLayout{})) {
        ReleaseFontLock(font, fontLock);
        return SCE_FONT_ERROR_INVALID_PARAMETER;
    }
    std::uint8_t blocks[HORIZONTAL_LAYOUT_SIZE] = {};
    const int rc = ComputeHorizontalLayout(fontHandle, &font->style, blocks);
    ReleaseFontLock(font, fontLock);
    if (rc != SCE_FONT_OK) {
        Font::CopyOutGuest(layout, FontHorizontalLayout{});
        return rc;
    }
    FontHorizontalLayout localLayout{};
    localLayout.baselineOffset = LoadFloat(blocks, HORIZONTAL_BASELINE);
    localLayout.lineAdvance = LoadFloat(blocks, HORIZONTAL_LINE_ADVANCE);
    localLayout.decorationExtent = LoadFloat(blocks, HORIZONTAL_EFFECT_HEIGHT);
    if (!Font::CopyOutGuest(layout, localLayout)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontGetFontMetrics(FontHandle fontHandle, std::uint32_t form, FontMetrics* metrics) {
    auto* font = GetNativeFont(fontHandle);
    std::uint32_t fontLock = 0;
    if (font && font->magic == HANDLE_MAGIC && AcquireFontLock(font, fontLock)) {
        if (!metrics) {
            ReleaseFontLock(font, fontLock);
            return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
        }
        FontMetrics local;
        if (!Font::CopyInGuest(local, metrics)) {
            ReleaseFontLock(font, fontLock);
            return SCE_FONT_ERROR_INVALID_PARAMETER;
        }
        const int rc = ComputeFontMetrics(fontHandle, form, &local);
        ReleaseFontLock(font, fontLock);
        if (rc == SCE_FONT_OK) return Font::CopyOutGuest(metrics, local) ? rc : SCE_FONT_ERROR_INVALID_PARAMETER;
    }
    if (metrics) {
        FontMetrics cleared{};
        cleared.effectWeightX = 1.0f;
        cleared.effectWeightY = 1.0f;
        Font::CopyOutGuest(metrics, cleared);
    }
    return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
}

int APS5_VABI sceFontGetFontStyleInformation(FontHandle fontHandle, FontStyleInformation* information) {
    auto* font = GetNativeFont(fontHandle);
    std::uint32_t fontLock = 0;
    int rc = SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    if (font && font->magic == HANDLE_MAGIC && AcquireFontLock(font, fontLock)) {
        FontStyleInformation local;
        if (information && !Font::CopyInGuest(local, information)) {
            ReleaseFontLock(font, fontLock);
            return SCE_FONT_ERROR_INVALID_PARAMETER;
        }
        rc = ComputeFontStyleInformation(fontHandle, information ? &local : nullptr);
        ReleaseFontLock(font, fontLock);
        if (rc == SCE_FONT_OK) return Font::CopyOutGuest(information, local) ? rc : SCE_FONT_ERROR_INVALID_PARAMETER;
    }
    if (information) {
        FontStyleInformation cleared{};
        cleared.familyName = "";
        cleared.styleName = "";
        Font::CopyOutGuest(information, cleared);
    }
    return rc;
}

int APS5_VABI sceFontGetFontGlyphsOutlineProfile(FontHandle fontHandle, FontOutlineProfile* profile) {
    auto* font = GetNativeFont(fontHandle);
    std::uint32_t fontLock = 0;
    int rc = SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    if (font && font->magic == HANDLE_MAGIC) {
        if (!profile || !Font::CopyOutGuest(profile, FontOutlineProfile{})) return SCE_FONT_ERROR_INVALID_PARAMETER;
        if (font->open_info.fontset_record) NotImplemented_nid_no_patch(__func__);
        if (AcquireFontLock(font, fontLock)) {
            FontOutlineProfile localProfile{};
            rc = ComputeFontGlyphsOutlineProfile(fontHandle, &localProfile);
            ReleaseFontLock(font, fontLock);
            if (rc == SCE_FONT_OK) {
                if (!Font::CopyOutGuest(profile, localProfile)) return SCE_FONT_ERROR_INVALID_PARAMETER;
                return rc;
            }
        }
    }
    if (profile) Font::CopyOutGuest(profile, FontOutlineProfile{});
    return rc;
}

int APS5_VABI sceFontGetVerticalLayout(FontHandle fontHandle, FontVerticalLayout* layout) {
    int rc = SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    auto* font = GetNativeFont(fontHandle);
    std::uint32_t fontLock = 0;
    if (font && font->magic == HANDLE_MAGIC && AcquireFontLock(font, fontLock)) {
        if (!layout || !Font::CopyOutGuest(layout, FontVerticalLayout{})) {
            rc = SCE_FONT_ERROR_INVALID_PARAMETER;
        } else {
            std::uint8_t blocks[VERTICAL_LAYOUT_SIZE] = {};
            rc = ComputeVerticalLayout(fontHandle, &font->style, blocks);
            if (rc == SCE_FONT_OK) {
                FontVerticalLayout localLayout{};
                localLayout.baselineOffsetX = LoadFloat(blocks, VERTICAL_BASELINE_OFFSET_X);
                localLayout.columnAdvance = LoadFloat(blocks, VERTICAL_COLUMN_ADVANCE);
                localLayout.decorationSpan = LoadFloat(blocks, VERTICAL_DECORATION_SPAN);
                if (!Font::CopyOutGuest(layout, localLayout)) {
                    rc = SCE_FONT_ERROR_INVALID_PARAMETER;
                }
            }
        }
        ReleaseFontLock(font, fontLock);
        if (rc == SCE_FONT_OK) return rc;
    }
    if (layout) Font::CopyOutGuest(layout, FontVerticalLayout{});
    return rc;
}

int APS5_VABI sceFontGetKerning(FontHandle fontHandle, std::uint32_t preCode, std::uint32_t code, FontKerning* kerning) {
    if (!kerning) return SCE_FONT_ERROR_INVALID_PARAMETER;
    auto* font = GetNativeFont(fontHandle);
    std::uint32_t fontLock = 0;
    if (!font || font->magic != HANDLE_MAGIC || !AcquireFontLock(font, fontLock)) return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    FontKerning localKerning{};
    FontState* state = TryGetState(fontHandle);
    if (state) {
        float scaleW = 0.0f;
        float scaleH = 0.0f;
        StyleStateGetScalePixel(&font->style, &scaleW, &scaleH);
        LoadKerning(*state, scaleW, scaleH, preCode, code, &localKerning);
    }
    ReleaseFontLock(font, fontLock);
    if (!CopyOutGuest(kerning, localKerning)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontGetRenderScaledKerning(FontHandle fontHandle, std::uint32_t preCode, std::uint32_t code, FontKerning* kerning) {
    if (!kerning) return SCE_FONT_ERROR_INVALID_PARAMETER;
    FontKerning localKerning{};
    if (!CopyOutGuest(kerning, localKerning)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    auto* font = GetNativeFont(fontHandle);
    std::uint32_t fontLock = 0;
    if (!font || font->magic != HANDLE_MAGIC || !AcquireFontLock(font, fontLock)) return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    std::uint32_t cachedLock = 0;
    if (!AcquireCachedStyleLock(font, cachedLock)) {
        ReleaseFontLock(font, fontLock);
        return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    }
    int rc = SCE_FONT_ERROR_NOT_BOUND_RENDERER;
    if (font->renderer) {
        float scaleW = 0.0f;
        float scaleH = 0.0f;
        rc = StyleStateGetScalePixel(&font->cached_style.state, &scaleW, &scaleH);
        FontState* state = TryGetState(fontHandle);
        if (rc == SCE_FONT_OK && state) {
            LoadKerning(*state, scaleW, scaleH, preCode, code, &localKerning);
            if (!CopyOutGuest(kerning, localKerning)) rc = SCE_FONT_ERROR_INVALID_PARAMETER;
        }
    }
    ReleaseCachedStyleLock(font, cachedLock);
    ReleaseFontLock(font, fontLock);
    return rc;
}

int APS5_VABI sceFontRenderCharGlyphImage(FontHandle fontHandle, std::uint32_t code, FontRenderSurface* surface, float x, float y, FontGlyphMetrics* metrics, FontRenderOutput* result) {
    auto* font = GetNativeFont(fontHandle);
    std::uint32_t fontLock = 0;
    if (!font || font->magic != HANDLE_MAGIC || !AcquireFontLock(font, fontLock)) {
        ClearRenderOutputs(metrics, result);
        return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    }
    const HeldFontLock heldFontLock{font, fontLock};
    const HeldRenderExportName heldExportName(__func__);
    int preRc = SCE_FONT_OK;
    FontRenderSurface localSurface{};
    FontStyleFrame localFrame{};
    bool hasFrame = false;
    bool inputValid = !surface || Font::CopyInGuest(localSurface, surface);
    if (inputValid && (localSurface.styleFlag & 0x1) != 0) {
        const auto* systemUse = reinterpret_cast<const RenderSurfaceSystemUse*>(localSurface.reserved_q);
        if (systemUse->styleframe != nullptr) {
            if (!ReadStyleFramePrefix(systemUse->styleframe, localFrame)) {
                inputValid = false;
            } else {
                hasFrame = true;
            }
        }
    }
    const FontStyleFrame* copiedFrame = hasFrame ? &localFrame : nullptr;
    StyleStateBlock frameState{};
    const bool horizontal = static_cast<std::int16_t>(font->flags) >= 0;
    float xUsed = x;
    float yUsed = y;
    if (inputValid) {
        auto* cachedScalePtr = reinterpret_cast<std::uint8_t*>(surface) + offsetof(FontRenderSurface, reserved_q) + offsetof(RenderSurfaceSystemUse, catchedScale);
        if (horizontal) {
            float baseline = 0.0f;
            if (!SurfaceScaleFrame(copiedFrame, font->cached_style.state, frameState, preRc)) {
                preRc = CachedBaseline(fontHandle, font, baseline);
            } else {
                std::uint8_t layout[HORIZONTAL_LAYOUT_SIZE] = {};
                if (preRc == SCE_FONT_OK) preRc = ComputeHorizontalLayout(fontHandle, &frameState, layout);
                if (preRc == SCE_FONT_OK) {
                    baseline = LoadFloat(layout, HORIZONTAL_BASELINE);
                    if (!GuestCopyOut_nid_no_patch(cachedScalePtr, &baseline, sizeof(baseline))) preRc = SCE_FONT_ERROR_INVALID_PARAMETER;
                }
            }
            yUsed = y + baseline;
            CachedStyleSetDirectionWord(font->cached_style, 1);
        } else {
            float offset = 0.0f;
            if (!SurfaceScaleFrame(copiedFrame, font->cached_style.state, frameState, preRc)) {
                preRc = CachedColumnOffset(fontHandle, font, offset);
            } else {
                std::uint8_t layout[VERTICAL_LAYOUT_SIZE] = {};
                if (preRc == SCE_FONT_OK) preRc = ComputeVerticalLayout(fontHandle, &frameState, layout);
                if (preRc == SCE_FONT_OK) {
                    offset = LoadFloat(layout, VERTICAL_BASELINE_OFFSET_X);
                    if (!GuestCopyOut_nid_no_patch(cachedScalePtr, &offset, sizeof(offset))) preRc = SCE_FONT_ERROR_INVALID_PARAMETER;
                } else {
                    preRc = CachedColumnOffset(fontHandle, font, offset);
                }
            }
            xUsed = x + offset;
            CachedStyleSetDirectionWord(font->cached_style, 2);
        }
    }
    int rc;
    if (code == 0) {
        rc = SCE_FONT_ERROR_NO_SUPPORT_CODE;
    } else if (!inputValid || !surface || !metrics || !result) {
        rc = SCE_FONT_ERROR_INVALID_PARAMETER;
    } else if (preRc != SCE_FONT_OK) {
        rc = preRc;
    } else if (!font->renderer) {
        rc = SCE_FONT_ERROR_NOT_BOUND_RENDERER;
    } else {
        const StyleStateBlock* style = &font->cached_style.state;
        StyleStateBlock surfaceStyle{};
        if (hasFrame && localFrame.magic == STYLE_FRAME_MAGIC) {
            ApplyStyleFrameCopy(&font->cached_style.state, localFrame, surfaceStyle);
            style = &surfaceStyle;
        }
        rc = RenderCodeWithStyle(fontHandle, code, style, localSurface, xUsed, yUsed, metrics, result);
    }
    if (rc != SCE_FONT_OK) ClearRenderOutputs(metrics, result);
    return rc;
}

int APS5_VABI sceFontRenderCharGlyphImageHorizontal(FontHandle fontHandle, std::uint32_t code, FontRenderSurface* surface, float x, float y, FontGlyphMetrics* metrics, FontRenderOutput* result) {
    const HeldRenderExportName heldExportName(__func__);
    return RenderDirectional(fontHandle, code, surface, x, y, metrics, result, 1);
}

int APS5_VABI sceFontRenderCharGlyphImageVertical(FontHandle fontHandle, std::uint32_t code, FontRenderSurface* surface, float x, float y, FontGlyphMetrics* metrics, FontRenderOutput* result) {
    const HeldRenderExportName heldExportName(__func__);
    return RenderDirectional(fontHandle, code, surface, x, y, metrics, result, 2);
}

void APS5_VABI sceFontRenderSurfaceInit(FontRenderSurface* renderSurface, void* buffer, int bufWidthByte, int pixelSizeByte, int widthPixel, int heightPixel) {
    if (!renderSurface) return;
    const auto width = static_cast<std::uint32_t>(std::max(widthPixel, 0));
    const auto height = static_cast<std::uint32_t>(std::max(heightPixel, 0));
    FontRenderSurface surface{};
    surface.buffer = buffer;
    surface.widthByte = bufWidthByte;
    surface.pixelSizeByte = static_cast<std::int8_t>(pixelSizeByte);
    surface.width = static_cast<std::int32_t>(width);
    surface.height = static_cast<std::int32_t>(height);
    surface.sc_x1 = width;
    surface.sc_y1 = height;
    const int savedErrno = errno;
    GuestCopyOut_nid_no_patch(renderSurface, &surface, offsetof(FontRenderSurface, reserved_q));
    errno = savedErrno;
}

void APS5_VABI sceFontRenderSurfaceSetScissor(FontRenderSurface* renderSurface, int x0, int y0, int w, int h) {
    if (!renderSurface) return;
    std::int32_t extent[2] = {};
    static_assert(offsetof(FontRenderSurface, height) == offsetof(FontRenderSurface, width) + sizeof(std::int32_t));
    static_assert(offsetof(FontRenderSurface, sc_y0) == offsetof(FontRenderSurface, sc_x0) + sizeof(std::uint32_t));
    static_assert(offsetof(FontRenderSurface, sc_x1) == offsetof(FontRenderSurface, sc_y0) + sizeof(std::uint32_t));
    static_assert(offsetof(FontRenderSurface, sc_y1) == offsetof(FontRenderSurface, sc_x1) + sizeof(std::uint32_t));
    if (!ReadFieldBytes(extent, renderSurface, offsetof(FontRenderSurface, width), sizeof(extent))) return;
    const auto surfaceW = static_cast<std::uint32_t>(extent[0]);
    const auto surfaceH = static_cast<std::uint32_t>(extent[1]);
    std::uint32_t left = 0;
    std::uint32_t x1 = 0;
    if (surfaceW != 0) {
        auto width = static_cast<std::uint32_t>(w);
        if (x0 < 0) {
            x1 = width + static_cast<std::uint32_t>(x0);
            if (surfaceW < x1) x1 = surfaceW;
            if (width <= static_cast<std::uint32_t>(-x0)) x1 = 0;
            left = 0;
        } else {
            x1 = surfaceW;
            left = surfaceW;
            if (static_cast<std::uint32_t>(x0) <= surfaceW) {
                if (surfaceW < width) width = surfaceW;
                x1 = width + static_cast<std::uint32_t>(x0);
                left = static_cast<std::uint32_t>(x0);
                if (surfaceW < x1) x1 = surfaceW;
            }
        }
    }
    std::uint32_t top = 0;
    std::uint32_t y1 = surfaceH;
    if (surfaceH != 0) {
        auto height = static_cast<std::uint32_t>(h);
        if (y0 < 0) {
            top = 0;
            if (height <= static_cast<std::uint32_t>(-y0)) {
                y1 = 0;
            } else {
                const std::uint32_t candidate = height + static_cast<std::uint32_t>(y0);
                if (candidate <= surfaceH) y1 = candidate;
            }
        } else if (surfaceH < static_cast<std::uint32_t>(y0)) {
            top = surfaceH;
        } else {
            top = static_cast<std::uint32_t>(y0);
            if (surfaceH < height) height = surfaceH;
            const std::uint32_t candidate = height + static_cast<std::uint32_t>(y0);
            if (candidate <= surfaceH) y1 = candidate;
        }
    }
    if (surfaceW != 0 && surfaceH != 0) {
        const std::uint32_t scissor[4] = {left, top, x1, y1};
        CheckedField scissorField;
        if (!scissorField.Open(renderSurface, offsetof(FontRenderSurface, sc_x0), sizeof(scissor))) return;
        scissorField.Write(scissor);
        return;
    }
    if (surfaceW != 0) {
        CheckedField x0Field;
        CheckedField x1Field;
        if (!x0Field.Open(renderSurface, offsetof(FontRenderSurface, sc_x0), sizeof(left)) ||
            !x1Field.Open(renderSurface, offsetof(FontRenderSurface, sc_x1), sizeof(x1))) return;
        x0Field.Write(&left);
        x1Field.Write(&x1);
        return;
    }
    if (surfaceH != 0) {
        CheckedField y0Field;
        CheckedField y1Field;
        if (!y0Field.Open(renderSurface, offsetof(FontRenderSurface, sc_y0), sizeof(top)) ||
            !y1Field.Open(renderSurface, offsetof(FontRenderSurface, sc_y1), sizeof(y1))) return;
        y0Field.Write(&top);
        y1Field.Write(&y1);
    }
}

int APS5_VABI sceFontRenderSurfaceSetStyleFrame(FontRenderSurface* renderSurface, FontStyleFrame* styleFrame) {
    if (!renderSurface) return SCE_FONT_ERROR_INVALID_PARAMETER;
    std::uint8_t styleFlag = 0;
    if (!ReadFieldBytes(&styleFlag, renderSurface, offsetof(FontRenderSurface, styleFlag), sizeof(styleFlag))) {
        return SCE_FONT_ERROR_INVALID_PARAMETER;
    }
    std::uint16_t magic = STYLE_FRAME_MAGIC;
    if (styleFrame && (!ReadFieldBytes(&magic, styleFrame, offsetof(FontStyleFrame, magic), sizeof(magic)) || magic != STYLE_FRAME_MAGIC)) {
        return SCE_FONT_ERROR_INVALID_PARAMETER;
    }
    styleFlag = styleFrame ? static_cast<std::uint8_t>(styleFlag | 0x1) : static_cast<std::uint8_t>(styleFlag & ~0x1u);
    const std::uint64_t frameSlot[2] = {reinterpret_cast<std::uint64_t>(styleFrame), 0};
    CheckedField styleField;
    CheckedField frameField;
    if (!styleField.Open(renderSurface, offsetof(FontRenderSurface, styleFlag), sizeof(styleFlag)) ||
        !frameField.Open(renderSurface, offsetof(FontRenderSurface, reserved_q), sizeof(frameSlot))) {
        return SCE_FONT_ERROR_INVALID_PARAMETER;
    }
    if (!frameField.Write(frameSlot) || !styleField.Write(&styleFlag)) {
        return SCE_FONT_ERROR_INVALID_PARAMETER;
    }
    return SCE_FONT_OK;
}

int APS5_VABI sceFontGenerateCharGlyph(FontHandle fontHandle, std::uint32_t code, const FontGenerateGlyphDetail* detail, FontGlyph* pGlyph) {
    if (!pGlyph || !Font::CopyOutGuest(pGlyph, FontGlyph{})) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (!fontHandle) return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    if (code == 0) return SCE_FONT_ERROR_NO_SUPPORT_CODE;
    std::uint64_t ownerGeneration = 0;
    if (!TryGetState(fontHandle, &ownerGeneration)) return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    FontGenerateGlyphDetail request{};
    if (detail && !Font::CopyInGuest(request, detail)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    const std::uint8_t glyphForm = request.glyph_form;
    const std::uint8_t metricsForm = request.metrics_form;
    const std::uint16_t formOptions = request.form_options;
    const FontMemory* glyphMemory = request.mem;
    if (detail && request.id != GENERATE_GLYPH_DETAIL_ID) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if ((formOptions & static_cast<std::uint16_t>(~0x11u)) != 0) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (glyphForm == 0 && metricsForm != 0) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if ((glyphForm != 0 && metricsForm == 0) || glyphForm > 1 || metricsForm > 4) return SCE_FONT_ERROR_INVALID_PARAMETER;
    std::uint16_t memoryKind = MEMORY_MAGIC;
    if (glyphMemory && (!Font::CopyInGuest(memoryKind, &glyphMemory->mem_kind) || memoryKind != MEMORY_MAGIC)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    FontGlyphMetrics metrics{};
    float scaleW = 0.0f;
    float scaleH = 0.0f;
    const int rc = GetCharGlyphMetrics(fontHandle, code, &metrics, false, &scaleW, &scaleH);
    if (rc != SCE_FONT_OK) return rc;
    std::uint64_t metricsGeneration = 0;
    if (!TryGetState(fontHandle, &metricsGeneration) || metricsGeneration != ownerGeneration) return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    auto* generated = new (std::nothrow) GeneratedGlyph();
    if (!generated) return SCE_FONT_ERROR_ALLOCATION_FAILED;
    generated->codepoint = code;
    generated->metrics = metrics;
    generated->glyph.magic = GLYPH_MAGIC;
    generated->glyph.flags = formOptions;
    generated->glyph.glyph_form = glyphForm;
    generated->glyph.metrics_form = metricsForm;
    generated->glyph.em_size = ClampToU16(scaleH);
    generated->glyph.baseline = ClampToU16(metrics.Horizontal.bearingY);
    generated->glyph.height_px = ClampToU16(metrics.height);
    generated->glyph.origin_x = 0;
    generated->glyph.origin_y = generated->glyph.baseline;
    generated->glyph.scale_x = scaleW;
    generated->glyph.base_scale = scaleH;
    generated->glyph.memory = glyphMemory;
    generated->owner = fontHandle;
    generated->ownerGeneration = ownerGeneration;
    generated->outline.outline_flags = generated->glyph.flags;
    TrackGeneratedGlyph(&generated->glyph);
    if (!Font::CopyOutGuest(pGlyph, static_cast<FontGlyph>(&generated->glyph))) {
        ForgetGeneratedGlyph(&generated->glyph);
        delete generated;
        return SCE_FONT_ERROR_INVALID_PARAMETER;
    }
    return SCE_FONT_OK;
}

int APS5_VABI sceFontDeleteGlyph(const FontMemory* memory, FontGlyph* pGlyph) {
    (void)memory;
    if (!pGlyph) return SCE_FONT_ERROR_INVALID_PARAMETER;
    FontGlyph glyph = nullptr;
    if (!Font::CopyInGuest(glyph, pGlyph) || !Font::OutputWritable(pGlyph)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (!glyph || glyph->magic != GLYPH_MAGIC || !ForgetGeneratedGlyph(glyph)) return SCE_FONT_ERROR_INVALID_GLYPH;
    delete reinterpret_cast<GeneratedGlyph*>(glyph);
    Font::CopyOutGuest(pGlyph, FontGlyph{});
    return SCE_FONT_OK;
}

int APS5_VABI sceFontGlyphDefineAttribute(FontGlyph glyph, std::int32_t attribute, std::int32_t* previousAttribute) {
    if (!glyph || glyph->magic != GLYPH_MAGIC) {
        if (previousAttribute) Font::CopyOutGuest(previousAttribute, 0);
        return SCE_FONT_ERROR_INVALID_GLYPH;
    }
    if (attribute != 0x10 && attribute != 0x11) {
        if (previousAttribute) Font::CopyOutGuest(previousAttribute, 0);
        return SCE_FONT_ERROR_INVALID_PARAMETER;
    }
    const std::int32_t previous = (glyph->flags & 2) ? 0x11 : 0x10;
    if (previousAttribute != nullptr && !Font::CopyOutGuest(previousAttribute, previous)) {
        return SCE_FONT_ERROR_INVALID_PARAMETER;
    }
    glyph->flags = static_cast<std::uint16_t>((glyph->flags & ~2u) | ((attribute - 0x10) << 1));
    return SCE_FONT_OK;
}

int APS5_VABI sceFontGlyphGetAttribute(FontGlyph glyph, int attribute, int* nowAttribute) {
    (void)attribute;
    if (!nowAttribute) return SCE_FONT_ERROR_INVALID_PARAMETER;
    auto* generated = TryGetGeneratedGlyph(glyph);
    if (!generated) return SCE_FONT_ERROR_INVALID_GLYPH;
    const int attr = (glyph->flags & 2) ? 0x11 : 0x10;
    if (!CopyOutGuest(nowAttribute, attr)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontGlyphGetGlyphForm(FontGlyph glyph) {
    if (!glyph || glyph->magic != GLYPH_MAGIC) return SCE_FONT_ERROR_INVALID_GLYPH;
    return glyph->glyph_form;
}

int APS5_VABI sceFontGlyphGetMetricsForm(FontGlyph glyph) {
    if (!glyph || glyph->magic != GLYPH_MAGIC) return SCE_FONT_ERROR_INVALID_GLYPH;
    return glyph->metrics_form;
}

int APS5_VABI sceFontGlyphGetScalePixel(FontGlyph glyph, float* w, float* h) {
    if (!glyph || glyph->magic != GLYPH_MAGIC || (!w && !h)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (w && !CopyOutGuest(w, glyph->scale_x)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (h && !CopyOutGuest(h, glyph->base_scale)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

const FontGlyphMetrics* APS5_VABI sceFontGlyphRefersMetrics(FontGlyph glyph) {
    auto* generated = TryGetGeneratedGlyph(glyph);
    return generated ? &generated->metrics : nullptr;
}

const FontGlyphMetricsHorizontal* APS5_VABI sceFontGlyphRefersMetricsHorizontal(FontGlyph glyph) {
    auto* generated = TryGetGeneratedGlyph(glyph);
    if (!generated) return nullptr;
    PopulateGlyphMetricVariants(*generated);
    return &generated->metricsHorizontal;
}

const FontGlyphMetricsHorizontalAdvance* APS5_VABI sceFontGlyphRefersMetricsHorizontalAdvance(FontGlyph glyph) {
    auto* generated = TryGetGeneratedGlyph(glyph);
    if (!generated) return nullptr;
    PopulateGlyphMetricVariants(*generated);
    return &generated->metricsHorizontalAdvance;
}

const FontGlyphMetricsHorizontalX* APS5_VABI sceFontGlyphRefersMetricsHorizontalX(FontGlyph glyph) {
    auto* generated = TryGetGeneratedGlyph(glyph);
    if (!generated) return nullptr;
    PopulateGlyphMetricVariants(*generated);
    return &generated->metricsHorizontalX;
}

FontGlyphOutline* APS5_VABI sceFontGlyphRefersOutline(FontGlyph glyph) {
    if (!glyph || glyph->magic != GLYPH_MAGIC || glyph->glyph_form != 1) return nullptr;
    auto* generated = TryGetGeneratedGlyph(glyph);
    if (!generated) return nullptr;
    if (!generated->outlineInitialized && !BuildTrueOutline(*generated)) BuildBoundingOutline(*generated);
    return &generated->outline;
}

int APS5_VABI sceFontGlyphRenderImage(FontGlyph glyph, const FontStyleFrame* styleFrame, FontRenderer renderer, FontRenderSurface* surface, float x, float y, FontGlyphMetrics* metrics, FontRenderOutput* output) {
    const HeldRenderExportName heldExportName(__func__);
    return RenderGlyph(glyph, styleFrame, renderer, surface, x, y, metrics, output, 0);
}

int APS5_VABI sceFontGlyphRenderImageHorizontal(FontGlyph glyph, const FontStyleFrame* styleFrame, FontRenderer renderer, FontRenderSurface* surface, float x, float y, FontGlyphMetrics* metrics, FontRenderOutput* output) {
    const HeldRenderExportName heldExportName(__func__);
    return RenderGlyph(glyph, styleFrame, renderer, surface, x, y, metrics, output, 1);
}

int APS5_VABI sceFontGlyphRenderImageVertical(FontGlyph glyph, const FontStyleFrame* styleFrame, FontRenderer renderer, FontRenderSurface* surface, float x, float y, FontGlyphMetrics* metrics, FontRenderOutput* output) {
    const HeldRenderExportName heldExportName(__func__);
    return RenderGlyph(glyph, styleFrame, renderer, surface, x, y, metrics, output, 2);
}

}

#pragma GCC visibility pop
