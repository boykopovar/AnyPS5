#include "prx/libSceFont/include/Api.hpp"
// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstring>
#include <limits>
#include <optional>
#include <stdexcept>

#include "prx/libSceFont/include/FontInternal.hpp"
#include "prx/libc/include/GuestArena.hpp"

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

    template<typename TValue>
    bool Write(const TValue& value) const {
        if (address == 0 || bytes != sizeof(TValue) || !writeGuard || !writeGuard->Open()) return false;
        const ErrnoGuard savedErrno;
        return GuestCopyOut_nid_no_patch(reinterpret_cast<void*>(address), &value, sizeof(TValue));
    }
};

template<typename Setter>
int UpdateFontStyle(FontHandle fontHandle, Setter&& setter) {
    auto* font = GetNativeFont(fontHandle);
    std::uint32_t fontLock = 0;
    if (!font || font->magic != HANDLE_MAGIC || !AcquireFontLock(font, fontLock)) return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    if (setter(font) != 0) font->cached_style.layout_cache_state = 0;
    ReleaseFontLock(font, fontLock);
    return SCE_FONT_OK;
}

template<typename Setter>
int UpdateRenderStyle(FontHandle fontHandle, Setter&& setter) {
    auto* font = GetNativeFont(fontHandle);
    std::uint32_t cachedLock = 0;
    if (!font || font->magic != HANDLE_MAGIC || !AcquireCachedStyleLock(font, cachedLock)) return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    int rc = SCE_FONT_ERROR_NOT_BOUND_RENDERER;
    if (font->renderer) rc = setter(font);
    ReleaseCachedStyleLock(font, cachedLock);
    return rc;
}

template<typename Getter>
int ReadRenderStyle(FontHandle fontHandle, bool checkMagic, Getter&& getter) {
    auto* font = GetNativeFont(fontHandle);
    std::uint32_t cachedLock = 0;
    if (!font || (checkMagic && font->magic != HANDLE_MAGIC) || !AcquireCachedStyleLock(font, cachedLock)) return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    const int rc = font->renderer ? getter(font) : SCE_FONT_ERROR_NOT_BOUND_RENDERER;
    ReleaseCachedStyleLock(font, cachedLock);
    return rc;
}

template<typename Getter>
int ReadFontStyle(FontHandle fontHandle, bool checkMagic, Getter&& getter) {
    auto* font = GetNativeFont(fontHandle);
    std::uint32_t fontLock = 0;
    if (!font || (checkMagic && font->magic != HANDLE_MAGIC) || !AcquireFontLock(font, fontLock)) return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    const int rc = getter(font);
    ReleaseFontLock(font, fontLock);
    return rc;
}

template<typename Access>
int AccessFontSettings(FontHandle fontHandle, Access&& access) {
    return ReadFontStyle(fontHandle, true, [&](FontHandleNative*) {
        FontState* state = TryGetState(fontHandle);
        return state ? access(*state) : SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    });
}

bool HasTypographyRecordFeature(const void* record, int typographic) {
    constexpr std::uint32_t MaxEntries = 16;
    const ErrnoGuard errnoGuard;
    const auto countAddress = FieldAddress(record, 32, sizeof(std::uint32_t));
    std::uint32_t count = 0;
    if (countAddress == 0 || !GuestCopyIn_nid_no_patch(&count, reinterpret_cast<const void*>(countAddress), sizeof(count))) return false;
    if (count == 0 || count > MaxEntries) return false;
    for (std::uint32_t index = 0; index < count; ++index) {
        const auto fontIdAddress = FieldAddress(record, 36 + sizeof(std::int32_t) * index, sizeof(std::int32_t));
        std::int32_t fontId = 0;
        if (fontIdAddress == 0 || !GuestCopyIn_nid_no_patch(&fontId, reinterpret_cast<const void*>(fontIdAddress), sizeof(fontId))) return false;
        if (count == 1) {
            if (typographic == 65538) return fontId == 43 || fontId == 12;
            return static_cast<std::uint32_t>(fontId) <= 29 && (0x30000c00u & (1u << fontId)) != 0;
        }
        const auto flagAddress = FieldAddress(record, 100 + index, sizeof(std::uint8_t));
        std::uint8_t flag = 0;
        if (flagAddress == 0 || !GuestCopyIn_nid_no_patch(&flag, reinterpret_cast<const void*>(flagAddress), sizeof(flag))) return false;
        if ((flag & 0x80u) != 0 && fontId >= 0) return index == (typographic == 65538 ? 2u : 1u);
    }
    return false;
}

int CheckTypography(FontHandleNative* font, int typographic, bool setting) {
    const auto* record = font->open_info.fontset_record;
    switch (typographic) {
    case 1:
    case 17:
        return SCE_FONT_OK;
    case 65537:
        if (setting) return !record || HasTypographyRecordFeature(record, typographic) ? SCE_FONT_ERROR_INVALID_PARAMETER : SCE_FONT_ERROR_NO_SUPPORT_TYPOGRAPHY;
        return !record || HasTypographyRecordFeature(record, typographic) ? SCE_FONT_OK : SCE_FONT_ERROR_NO_SUPPORT_TYPOGRAPHY;
    case 65538:
        return !record || HasTypographyRecordFeature(record, typographic) ? SCE_FONT_OK : SCE_FONT_ERROR_NO_SUPPORT_TYPOGRAPHY;
    case 65539:
        return record ? SCE_FONT_ERROR_NO_SUPPORT_TYPOGRAPHY : SCE_FONT_OK;
    default:
        return SCE_FONT_ERROR_INVALID_PARAMETER;
    }
}

bool IsScriptLanguageValid(int script, int language) {
    if (script == 0x100) return language >= 0x100 && language <= 0x105;
    if (script == 0x600) return language >= 0x600 && language <= 0x602;
    if (script != 0x3000) return false;
    switch (language) {
    case 0x3000:
    case 0x3011:
    case 0x3012:
    case 0x3013:
    case 0x3014:
    case 0x3016:
    case 0x3017:
    case 0x3018:
    case 0x3021:
    case 0x3022:
    case 0x3023:
    case 0x3041:
        return true;
    default:
        return false;
    }
}

void ResetScaleOutputs(float* w, float* h) {
    if (w) CopyOutGuest(w, 0.0f);
    if (h) CopyOutGuest(h, 0.0f);
}

void ResetDpiOutputs(std::uint32_t* hDpi, std::uint32_t* vDpi) {
    if (hDpi) CopyOutGuest(hDpi, std::uint32_t{0});
    if (vDpi) CopyOutGuest(vDpi, std::uint32_t{0});
}

void ResetWeightOutputs(float* weightXScale, float* weightYScale, std::uint32_t* mode) {
    if (weightXScale) CopyOutGuest(weightXScale, 1.0f);
    if (weightYScale) CopyOutGuest(weightYScale, 1.0f);
    if (mode) CopyOutGuest(mode, std::uint32_t{0});
}

float ClampWeightDelta(float scale) {
    return std::clamp(scale - 1.0f, -0.04f, 0.04f);
}

bool LoadStyleFrame(const FontStyleFrame* styleFrame, FontStyleFrame& frame) {
    return styleFrame && CopyInGuest(frame, styleFrame) && frame.magic == STYLE_FRAME_MAGIC;
}

}

#pragma GCC visibility push(default)

extern "C" {

int APS5_VABI sceFontDefineAttribute(FontHandle fontHandle, int attribute, int* oldAttribute) {
    return AccessFontSettings(fontHandle, [&](FontState& state) {
        if (oldAttribute) {
            const int previous = state.attribute;
            const bool copied = GuestCopyOut_nid_no_patch(oldAttribute, &previous, sizeof(previous));
            if (!copied) return SCE_FONT_ERROR_INVALID_PARAMETER;
        }
        state.attribute = attribute;
        return SCE_FONT_OK;
    });
}

int APS5_VABI sceFontGetAttribute(FontHandle fontHandle, int attribute, int* nowAttribute) {
    (void)attribute;
    if (!nowAttribute) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return AccessFontSettings(fontHandle, [&](FontState& state) {
        const int localAttr = state.attribute;
        const bool copied = GuestCopyOut_nid_no_patch(nowAttribute, &localAttr, sizeof(localAttr));
        if (!copied) return SCE_FONT_ERROR_INVALID_PARAMETER;
        return SCE_FONT_OK;
    });
}

int APS5_VABI sceFontSetScriptLanguage(FontHandle fontHandle, int fontScript, int fontLanguage) {
    const int result = AccessFontSettings(fontHandle, [&](FontState&) {
        return IsScriptLanguageValid(fontScript, fontLanguage) ? SCE_FONT_OK : SCE_FONT_ERROR_INVALID_PARAMETER;
    });
    if (result != SCE_FONT_OK) return result;
    throw std::logic_error("sceFontSetScriptLanguage: driver language selection is not implemented");
}

int APS5_VABI sceFontGetScriptLanguage(FontHandle fontHandle, int fontScript, int* fontLanguage) {
    const bool cleared = fontLanguage && CopyOutGuest(fontLanguage, 0);
    const int result = AccessFontSettings(fontHandle, [&](FontState&) {
        if (!cleared) return SCE_FONT_ERROR_INVALID_PARAMETER;
        return fontScript == 0x100 || fontScript == 0x600 || fontScript == 0x3000 ? SCE_FONT_OK : SCE_FONT_ERROR_INVALID_PARAMETER;
    });
    if (result != SCE_FONT_OK) return result;
    throw std::logic_error("sceFontGetScriptLanguage: driver language query is not implemented");
}

int APS5_VABI sceFontSetTypographicDesign(FontHandle fontHandle, int typographic, int feature) {
    const int result = ReadFontStyle(fontHandle, true, [&](FontHandleNative* font) {
        const int validation = CheckTypography(font, typographic, true);
        if (validation != SCE_FONT_OK) return validation;
        return feature == 0 || feature == (typographic == 1 ? 1 : 32) ? SCE_FONT_OK : SCE_FONT_ERROR_INVALID_PARAMETER;
    });
    if (result != SCE_FONT_OK) return result;
    throw std::logic_error("sceFontSetTypographicDesign: driver typography selection is not implemented");
}

int APS5_VABI sceFontGetTypographicDesign(FontHandle fontHandle, int typographic, int* feature) {
    const int result = ReadFontStyle(fontHandle, true, [&](FontHandleNative* font) {
        const int validation = CheckTypography(font, typographic, false);
        return feature ? validation : SCE_FONT_ERROR_INVALID_PARAMETER;
    });
    if (feature && !CopyOutGuest(feature, 0) && result == SCE_FONT_OK) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (result != SCE_FONT_OK) return result;
    throw std::logic_error("sceFontGetTypographicDesign: driver typography query is not implemented");
}

int APS5_VABI sceFontSetScalePixel(FontHandle fontHandle, float w, float h) {
    return UpdateFontStyle(fontHandle, [&](FontHandleNative* font) { return StyleStateSetScalePixel(&font->style, w, h); });
}

int APS5_VABI sceFontSetScalePoint(FontHandle fontHandle, float w, float h) {
    return UpdateFontStyle(fontHandle, [&](FontHandleNative* font) { return StyleStateSetScalePoint(&font->style, w, h); });
}

int APS5_VABI sceFontSetResolutionDpi(FontHandle fontHandle, std::uint32_t hDpi, std::uint32_t vDpi) {
    auto* font = GetNativeFont(fontHandle);
    std::uint32_t fontLock = 0;
    if (!font || !AcquireFontLock(font, fontLock)) return SCE_FONT_ERROR_INVALID_FONT_HANDLE;
    if (StyleStateSetDpi(&font->style, hDpi, vDpi) != 0) font->cached_style.layout_cache_state = 0;
    ReleaseFontLock(font, fontLock);
    return SCE_FONT_OK;
}

int APS5_VABI sceFontSetEffectSlant(FontHandle fontHandle, float slantRatio) {
    return UpdateFontStyle(fontHandle, [&](FontHandleNative* font) { return StyleStateSetSlantRatio(&font->style, slantRatio); });
}

int APS5_VABI sceFontSetEffectWeight(FontHandle fontHandle, float weightXScale, float weightYScale, std::uint32_t mode) {
    if (mode != 0) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return UpdateFontStyle(fontHandle, [&](FontHandleNative* font) { return StyleStateSetWeightScale(&font->style, weightXScale, weightYScale); });
}

int APS5_VABI sceFontGetScalePixel(FontHandle fontHandle, float* w, float* h) {
    float localW = 0.0f;
    float localH = 0.0f;
    const int rc = ReadFontStyle(fontHandle, true, [&](FontHandleNative* font) {
        if (!w && !h) return SCE_FONT_ERROR_INVALID_PARAMETER;
        return StyleStateGetScalePixel(&font->style, w ? &localW : nullptr, h ? &localH : nullptr);
    });
    if (rc != SCE_FONT_OK) {
        ResetScaleOutputs(w, h);
        return rc;
    }
    if (w && !CopyOutGuest(w, localW)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (h && !CopyOutGuest(h, localH)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontGetScalePoint(FontHandle fontHandle, float* w, float* h) {
    float localW = 0.0f;
    float localH = 0.0f;
    const int rc = ReadFontStyle(fontHandle, false, [&](FontHandleNative* font) {
        if (!w && !h) return SCE_FONT_ERROR_INVALID_PARAMETER;
        return StyleStateGetScalePoint(&font->style, w ? &localW : nullptr, h ? &localH : nullptr);
    });
    if (rc != SCE_FONT_OK) {
        ResetScaleOutputs(w, h);
        return rc;
    }
    if (w && !CopyOutGuest(w, localW)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (h && !CopyOutGuest(h, localH)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontGetResolutionDpi(FontHandle fontHandle, std::uint32_t* hDpi, std::uint32_t* vDpi) {
    std::uint32_t localH = 0;
    std::uint32_t localV = 0;
    const int rc = ReadFontStyle(fontHandle, true, [&](FontHandleNative* font) {
        if (!hDpi && !vDpi) return SCE_FONT_ERROR_INVALID_PARAMETER;
        localH = font->style.dpi_x;
        localV = font->style.dpi_y;
        return SCE_FONT_OK;
    });
    if (rc != SCE_FONT_OK) {
        ResetDpiOutputs(hDpi, vDpi);
        return rc;
    }
    if (hDpi && !CopyOutGuest(hDpi, localH)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (vDpi && !CopyOutGuest(vDpi, localV)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontGetEffectSlant(FontHandle fontHandle, float* slantRatio) {
    float localSlant = 0.0f;
    const int rc = ReadFontStyle(fontHandle, true, [&](FontHandleNative* font) {
        if (!slantRatio) return SCE_FONT_ERROR_INVALID_PARAMETER;
        return StyleStateGetSlantRatio(&font->style, &localSlant);
    });
    if (rc != SCE_FONT_OK) {
        if (slantRatio) CopyOutGuest(slantRatio, 0.0f);
        return rc;
    }
    if (!CopyOutGuest(slantRatio, localSlant)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontGetEffectWeight(FontHandle fontHandle, float* weightXScale, float* weightYScale, std::uint32_t* mode) {
    float localX = 1.0f;
    float localY = 1.0f;
    std::uint32_t localMode = 0;
    const int rc = ReadFontStyle(fontHandle, true, [&](FontHandleNative* font) {
        if (!weightXScale && !weightYScale && !mode) return SCE_FONT_ERROR_INVALID_PARAMETER;
        return StyleStateGetWeightScale(&font->style, weightXScale ? &localX : nullptr, weightYScale ? &localY : nullptr, mode ? &localMode : nullptr);
    });
    if (rc != SCE_FONT_OK) {
        ResetWeightOutputs(weightXScale, weightYScale, mode);
        return rc;
    }
    if (weightXScale && !CopyOutGuest(weightXScale, localX)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (weightYScale && !CopyOutGuest(weightYScale, localY)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (mode && !CopyOutGuest(mode, localMode)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontSetupRenderScalePixel(FontHandle fontHandle, float w, float h) {
    return UpdateRenderStyle(fontHandle, [&](FontHandleNative* font) {
        if (StyleStateSetScalePixel(&font->cached_style.state, w, h) != 0) font->cached_style.cache_flags_and_direction &= 0xFFFF0000u;
        return SCE_FONT_OK;
    });
}

int APS5_VABI sceFontSetupRenderScalePoint(FontHandle fontHandle, float w, float h) {
    return UpdateRenderStyle(fontHandle, [&](FontHandleNative* font) {
        if (StyleStateSetScalePoint(&font->cached_style.state, w, h) != 0) font->cached_style.cache_flags_and_direction &= 0xFFFF0000u;
        return SCE_FONT_OK;
    });
}

int APS5_VABI sceFontSetupRenderEffectSlant(FontHandle fontHandle, float slantRatio) {
    return UpdateRenderStyle(fontHandle, [&](FontHandleNative* font) {
        if (StyleStateSetSlantRatio(&font->cached_style.state, slantRatio) != 0) font->cached_style.cache_flags_and_direction &= 0xFFFF0000u;
        return SCE_FONT_OK;
    });
}

int APS5_VABI sceFontSetupRenderEffectWeight(FontHandle fontHandle, float weightXScale, float weightYScale, std::uint32_t mode) {
    return UpdateRenderStyle(fontHandle, [&](FontHandleNative* font) {
        if (mode != 0) return SCE_FONT_ERROR_INVALID_PARAMETER;
        if (StyleStateSetWeightScale(&font->cached_style.state, weightXScale, weightYScale) != 0) font->cached_style.cache_flags_and_direction &= 0xFFFF0000u;
        return SCE_FONT_OK;
    });
}

int APS5_VABI sceFontGetRenderScalePixel(FontHandle fontHandle, float* w, float* h) {
    float localW = 0.0f;
    float localH = 0.0f;
    const int rc = ReadRenderStyle(fontHandle, false, [&](FontHandleNative* font) {
        if (!w && !h) return SCE_FONT_ERROR_INVALID_PARAMETER;
        return StyleStateGetScalePixel(&font->cached_style.state, w ? &localW : nullptr, h ? &localH : nullptr);
    });
    if (rc != SCE_FONT_OK) {
        ResetScaleOutputs(w, h);
        return rc;
    }
    if (w && !CopyOutGuest(w, localW)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (h && !CopyOutGuest(h, localH)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontGetRenderScalePoint(FontHandle fontHandle, float* w, float* h) {
    float localW = 0.0f;
    float localH = 0.0f;
    const int rc = ReadRenderStyle(fontHandle, false, [&](FontHandleNative* font) {
        if (!w && !h) return SCE_FONT_ERROR_INVALID_PARAMETER;
        return StyleStateGetScalePoint(&font->cached_style.state, w ? &localW : nullptr, h ? &localH : nullptr);
    });
    if (rc != SCE_FONT_OK) {
        ResetScaleOutputs(w, h);
        return rc;
    }
    if (w && !CopyOutGuest(w, localW)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (h && !CopyOutGuest(h, localH)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontGetRenderEffectSlant(FontHandle fontHandle, float* slantRatio) {
    float localSlant = 0.0f;
    const int rc = ReadRenderStyle(fontHandle, true, [&](FontHandleNative* font) {
        if (!slantRatio) return SCE_FONT_ERROR_INVALID_PARAMETER;
        return StyleStateGetSlantRatio(&font->cached_style.state, &localSlant);
    });
    if (rc != SCE_FONT_OK) {
        if (slantRatio) CopyOutGuest(slantRatio, 0.0f);
        return rc;
    }
    if (!CopyOutGuest(slantRatio, localSlant)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontGetRenderEffectWeight(FontHandle fontHandle, float* weightXScale, float* weightYScale, std::uint32_t* mode) {
    float localX = 1.0f;
    float localY = 1.0f;
    std::uint32_t localMode = 0;
    const int rc = ReadRenderStyle(fontHandle, true, [&](FontHandleNative* font) {
        if (!weightXScale && !weightYScale && !mode) return SCE_FONT_ERROR_INVALID_PARAMETER;
        return StyleStateGetWeightScale(&font->cached_style.state, weightXScale ? &localX : nullptr, weightYScale ? &localY : nullptr, mode ? &localMode : nullptr);
    });
    if (rc != SCE_FONT_OK) {
        ResetWeightOutputs(weightXScale, weightYScale, mode);
        return rc;
    }
    if (weightXScale && !CopyOutGuest(weightXScale, localX)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (weightYScale && !CopyOutGuest(weightYScale, localY)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (mode && !CopyOutGuest(mode, localMode)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontStyleFrameInit(FontStyleFrame* styleFrame) {
    if (!styleFrame) return SCE_FONT_ERROR_INVALID_PARAMETER;
    FontStyleFrame frame{};
    frame.magic = STYLE_FRAME_MAGIC;
    frame.hDpi = 0x48;
    frame.vDpi = 0x48;
    CheckedField frameField;
    if (!frameField.Open(styleFrame, 0, sizeof(frame)) || !frameField.Write(frame)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontStyleFrameSetScalePixel(FontStyleFrame* styleFrame, float w, float h) {
    FontStyleFrame frame;
    if (!LoadStyleFrame(styleFrame, frame)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    CheckedField unitField;
    CheckedField wField;
    CheckedField hField;
    CheckedField flagsField;
    if (!unitField.Open(styleFrame, offsetof(FontStyleFrame, scaleUnit), sizeof(frame.scaleUnit))
        || !wField.Open(styleFrame, offsetof(FontStyleFrame, scalePixelW), sizeof(frame.scalePixelW))
        || !hField.Open(styleFrame, offsetof(FontStyleFrame, scalePixelH), sizeof(frame.scalePixelH))
        || !flagsField.Open(styleFrame, offsetof(FontStyleFrame, flags1), sizeof(frame.flags1))) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (!unitField.Write(std::uint32_t{0}) || !wField.Write(w) || !hField.Write(h)
        || !flagsField.Write(static_cast<std::uint8_t>(frame.flags1 | STYLE_FRAME_FLAG_SCALE))) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontStyleFrameSetScalePoint(FontStyleFrame* styleFrame, float w, float h) {
    FontStyleFrame frame;
    if (!LoadStyleFrame(styleFrame, frame)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    CheckedField unitField;
    CheckedField wField;
    CheckedField hField;
    CheckedField flagsField;
    if (!unitField.Open(styleFrame, offsetof(FontStyleFrame, scaleUnit), sizeof(frame.scaleUnit))
        || !wField.Open(styleFrame, offsetof(FontStyleFrame, scalePixelW), sizeof(frame.scalePixelW))
        || !hField.Open(styleFrame, offsetof(FontStyleFrame, scalePixelH), sizeof(frame.scalePixelH))
        || !flagsField.Open(styleFrame, offsetof(FontStyleFrame, flags1), sizeof(frame.flags1))) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (!unitField.Write(std::uint32_t{1}) || !wField.Write(w) || !hField.Write(h)
        || !flagsField.Write(static_cast<std::uint8_t>(frame.flags1 | STYLE_FRAME_FLAG_SCALE))) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontStyleFrameSetResolutionDpi(FontStyleFrame* styleFrame, std::uint32_t hDpi, std::uint32_t vDpi) {
    FontStyleFrame frame;
    if (!LoadStyleFrame(styleFrame, frame)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    CheckedField hField;
    CheckedField vField;
    if (!hField.Open(styleFrame, offsetof(FontStyleFrame, hDpi), sizeof(frame.hDpi))
        || !vField.Open(styleFrame, offsetof(FontStyleFrame, vDpi), sizeof(frame.vDpi))) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (!hField.Write(hDpi == 0 ? 0x48u : hDpi) || !vField.Write(vDpi == 0 ? 0x48u : vDpi)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontStyleFrameSetEffectSlant(FontStyleFrame* styleFrame, float slantRatio) {
    FontStyleFrame frame;
    if (!LoadStyleFrame(styleFrame, frame)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    CheckedField slantField;
    CheckedField flagsField;
    if (!slantField.Open(styleFrame, offsetof(FontStyleFrame, slantRatio), sizeof(frame.slantRatio))
        || !flagsField.Open(styleFrame, offsetof(FontStyleFrame, flags1), sizeof(frame.flags1))) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (!slantField.Write(std::clamp(slantRatio, -1.0f, 1.0f))
        || !flagsField.Write(static_cast<std::uint8_t>(frame.flags1 | STYLE_FRAME_FLAG_SLANT))) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontStyleFrameSetEffectWeight(FontStyleFrame* styleFrame, float weightXScale, float weightYScale, std::uint32_t mode) {
    FontStyleFrame frame;
    if (!LoadStyleFrame(styleFrame, frame) || mode != 0) return SCE_FONT_ERROR_INVALID_PARAMETER;
    CheckedField xField;
    CheckedField yField;
    CheckedField flagsField;
    if (!xField.Open(styleFrame, offsetof(FontStyleFrame, effectWeightX), sizeof(frame.effectWeightX))
        || !yField.Open(styleFrame, offsetof(FontStyleFrame, effectWeightY), sizeof(frame.effectWeightY))
        || !flagsField.Open(styleFrame, offsetof(FontStyleFrame, flags1), sizeof(frame.flags1))) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (!xField.Write(ClampWeightDelta(weightXScale)) || !yField.Write(ClampWeightDelta(weightYScale))
        || !flagsField.Write(static_cast<std::uint8_t>(frame.flags1 | STYLE_FRAME_FLAG_WEIGHT))) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontStyleFrameUnsetScale(FontStyleFrame* styleFrame) {
    FontStyleFrame frame;
    if (!LoadStyleFrame(styleFrame, frame)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    CheckedField flagsField;
    if (!flagsField.Open(styleFrame, offsetof(FontStyleFrame, flags1), sizeof(frame.flags1))
        || !flagsField.Write(static_cast<std::uint8_t>(frame.flags1 & ~STYLE_FRAME_FLAG_SCALE))) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontStyleFrameUnsetEffectSlant(FontStyleFrame* styleFrame) {
    FontStyleFrame frame;
    if (!LoadStyleFrame(styleFrame, frame)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    CheckedField flagsField;
    if (!flagsField.Open(styleFrame, offsetof(FontStyleFrame, flags1), sizeof(frame.flags1))
        || !flagsField.Write(static_cast<std::uint8_t>(frame.flags1 & ~STYLE_FRAME_FLAG_SLANT))) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontStyleFrameUnsetEffectWeight(FontStyleFrame* styleFrame) {
    FontStyleFrame frame;
    if (!LoadStyleFrame(styleFrame, frame)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    CheckedField flagsField;
    if (!flagsField.Open(styleFrame, offsetof(FontStyleFrame, flags1), sizeof(frame.flags1))
        || !flagsField.Write(static_cast<std::uint8_t>(frame.flags1 & ~STYLE_FRAME_FLAG_WEIGHT))) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontStyleFrameGetScalePixel(const FontStyleFrame* styleFrame, float* w, float* h) {
    FontStyleFrame frame;
    if (!LoadStyleFrame(styleFrame, frame)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if ((frame.flags1 & STYLE_FRAME_FLAG_SCALE) == 0) return SCE_FONT_ERROR_UNSET_PARAMETER;
    if (!w && !h) return SCE_FONT_ERROR_INVALID_PARAMETER;
    CheckedField wField;
    CheckedField hField;
    if ((w && !wField.Open(w, 0, sizeof(*w))) || (h && !hField.Open(h, 0, sizeof(*h)))) return SCE_FONT_ERROR_INVALID_PARAMETER;
    const bool points = frame.scaleUnit != 0;
    const float outW = points && frame.hDpi != 0 ? frame.scalePixelW * (static_cast<float>(frame.hDpi) / POINTS_PER_INCH) : frame.scalePixelW;
    const float outH = points && frame.vDpi != 0 ? frame.scalePixelH * (static_cast<float>(frame.vDpi) / POINTS_PER_INCH) : frame.scalePixelH;
    if (w && !wField.Write(outW)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (h && !hField.Write(outH)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontStyleFrameGetScalePoint(const FontStyleFrame* styleFrame, float* w, float* h) {
    FontStyleFrame frame;
    if (!LoadStyleFrame(styleFrame, frame)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if ((frame.flags1 & STYLE_FRAME_FLAG_SCALE) == 0) return SCE_FONT_ERROR_UNSET_PARAMETER;
    if (!w && !h) return SCE_FONT_ERROR_INVALID_PARAMETER;
    CheckedField wField;
    CheckedField hField;
    if ((w && !wField.Open(w, 0, sizeof(*w))) || (h && !hField.Open(h, 0, sizeof(*h)))) return SCE_FONT_ERROR_INVALID_PARAMETER;
    const bool pixels = frame.scaleUnit == 0;
    const float outW = pixels && frame.hDpi != 0 ? frame.scalePixelW * (POINTS_PER_INCH / static_cast<float>(frame.hDpi)) : frame.scalePixelW;
    const float outH = pixels && frame.vDpi != 0 ? frame.scalePixelH * (POINTS_PER_INCH / static_cast<float>(frame.vDpi)) : frame.scalePixelH;
    if (w && !wField.Write(outW)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (h && !hField.Write(outH)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontStyleFrameGetResolutionDpi(const FontStyleFrame* styleFrame, std::uint32_t* hDpi, std::uint32_t* vDpi) {
    FontStyleFrame frame;
    if (!LoadStyleFrame(styleFrame, frame) || (!hDpi && !vDpi)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    CheckedField hField;
    CheckedField vField;
    if ((hDpi && !hField.Open(hDpi, 0, sizeof(*hDpi))) || (vDpi && !vField.Open(vDpi, 0, sizeof(*vDpi)))) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (hDpi && !hField.Write(frame.hDpi)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (vDpi && !vField.Write(frame.vDpi)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontStyleFrameGetEffectSlant(const FontStyleFrame* styleFrame, float* slantRatio) {
    FontStyleFrame frame;
    if (!LoadStyleFrame(styleFrame, frame)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if ((frame.flags1 & STYLE_FRAME_FLAG_SLANT) == 0) return SCE_FONT_ERROR_UNSET_PARAMETER;
    CheckedField slantField;
    if (!slantRatio || !slantField.Open(slantRatio, 0, sizeof(*slantRatio)) || !slantField.Write(frame.slantRatio)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

int APS5_VABI sceFontStyleFrameGetEffectWeight(const FontStyleFrame* styleFrame, float* weightXScale, float* weightYScale, std::uint32_t* mode) {
    FontStyleFrame frame;
    if (!LoadStyleFrame(styleFrame, frame)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if ((frame.flags1 & STYLE_FRAME_FLAG_WEIGHT) == 0) return SCE_FONT_ERROR_UNSET_PARAMETER;
    if (!weightXScale && !weightYScale && !mode) return SCE_FONT_ERROR_INVALID_PARAMETER;
    CheckedField xField;
    CheckedField yField;
    CheckedField modeField;
    if ((weightXScale && !xField.Open(weightXScale, 0, sizeof(*weightXScale)))
        || (weightYScale && !yField.Open(weightYScale, 0, sizeof(*weightYScale)))
        || (mode && !modeField.Open(mode, 0, sizeof(*mode)))) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (weightXScale && !xField.Write(frame.effectWeightX + 1.0f)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (weightYScale && !yField.Write(frame.effectWeightY + 1.0f)) return SCE_FONT_ERROR_INVALID_PARAMETER;
    if (mode && !modeField.Write(std::uint32_t{0})) return SCE_FONT_ERROR_INVALID_PARAMETER;
    return SCE_FONT_OK;
}

}

#pragma GCC visibility pop
