/*
 * Copyright (C) 2017-2021 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 * ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */
/* Adapted from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/graphics/ColorConversion.cpp */
/* Adapted from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/ColorConversion.cpp */
/* Adapted from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/ColorConversion.h */

#include "prx/libSceNKWebKit/src/WebCoreColorConversion.hpp"

#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace WebCore {

namespace {

enum Space : std::uint8_t {
    A98RGB, DisplayP3, ExtendedA98RGB, ExtendedDisplayP3, ExtendedLinearSRGB, ExtendedProPhotoRGB, ExtendedRec2020,
    ExtendedSRGB, HSL, HWB, LCH, Lab, LinearSRGB, OKLCH, OKLab, ProPhotoRGB, Rec2020, SRGB, XYZ_D50, XYZ_D65,
};

using C4 = ColorComponentArray;
using Matrix = std::array<float, 9>;

constexpr Matrix XyzToLinearSrgb{3.2409699419045226f, -1.537383177570094f, -0.4986107602930034f, -0.9692436362808796f, 1.8759675015077202f, 0.04155505740717559f, 0.05563007969699366f, -0.20397695888897652f, 1.0569715142428786f};
constexpr Matrix LinearSrgbToXyz{0.41239079926595934f, 0.357584339383878f, 0.1804807884018343f, 0.21263900587151027f, 0.715168678767756f, 0.07219231536073371f, 0.01933081871559182f, 0.11919477979462598f, 0.9505321522496607f};
constexpr Matrix A98ToXyz{0.5766690429101305f, 0.1855582379065463f, 0.1882286462349947f, 0.29734497525053605f, 0.6273635662554661f, 0.07529145849399788f, 0.02703136138641234f, 0.07068885253582723f, 0.9913375368376388f};
constexpr Matrix DisplayP3ToXyz{0.4865709486482162f, 0.2656676931690931f, 0.198217285234363f, 0.2289745640697488f, 0.6917385218365064f, 0.079286914093745f, 0.0f, 0.0451133818589026f, 1.043944368900976f};
constexpr Matrix ProPhotoToXyz{0.7977604896723027f, 0.13518583717574031f, 0.0313493495815248f, 0.2880711282292934f, 0.7118432178101014f, 0.00008565396060525902f, 0.0f, 0.0f, 0.8251046025104601f};
constexpr Matrix Rec2020ToXyz{0.6369580483012914f, 0.14461690358620832f, 0.1688809751641721f, 0.2627002120112671f, 0.6779980715188708f, 0.05930171646986196f, 0.000000000000000f, 0.028072693049087428f, 1.060985057710791f};
constexpr Matrix D50ToD65{0.9555766f, -0.0230393f, 0.0631636f, -0.0282895f, 1.0099416f, 0.0210077f, 0.0122982f, -0.0204830f, 1.3299098f};
constexpr Matrix XyzToLms{0.8190224432164319f, 0.3619062562801221f, -0.12887378261216414f, 0.0329836671980271f, 0.9292868468965546f, 0.03614466816999844f, 0.048177199566046255f, 0.26423952494422764f, 0.6335478258136937f};
constexpr Matrix LmsToOkLab{0.2104542553f, 0.7936177850f, -0.0040720468f, 1.9779984951f, -2.4285922050f, 0.4505937099f, 0.0259040371f, 0.7827717662f, -0.8086757660f};
constexpr Matrix OkLabToLms{0.99999999845051981432f, 0.39633779217376785678f, 0.21580375806075880339f, 1.0000000088817607767f, -0.1055613423236563494f, -0.063854174771705903402f, 1.0000000546724109177f, -0.089484182094965759684f, -1.2914855378640917399f};
constexpr Matrix LmsToXyz{1.2268798733741557f, -0.5578149965554813f, 0.28139105017721583f, -0.04057576262431372f, 1.1122868293970594f, -0.07171106666151701f, -0.07637294974672142f, -0.4214933239627914f, 1.5869240244272418f};

C4 Multiply(const Matrix& matrix, const C4& input) {
    C4 result{0.0f, 0.0f, 0.0f, input[3]};
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) result[row] += matrix[row * 3 + column] * input[column];
    }
    return result;
}

template<typename Function> C4 MapRGB(const C4& c, Function function) {
    return {function(c[0]), function(c[1]), function(c[2]), c[3]};
}

float ClampUnit(double value) {
    if (value >= 1.0) return 1.0f;
    if (value <= 0.0) return 0.0f;
    return static_cast<float>(value);
}

float SignOf(float c) {
    return std::signbit(c) ? -1.0f : 1.0f;
}

float SrgbToLinearClamped(float c) {
    if (c <= 0.04045f) return std::max<float>(c / 12.92f, 0);
    return ClampUnit(std::pow((c + 0.055f) / 1.055f, 2.4f));
}

float SrgbToLinear(float c) {
    const float sign = SignOf(c);
    c = std::abs(c);
    if (c <= 0.04045f) return c / 12.92f * sign;
    return std::pow((c + 0.055f) / 1.055f, 2.4f) * sign;
}

float LinearToSrgbClamped(float c) {
    if (c < 0.0031308f) return std::max<float>(12.92f * c, 0);
    return ClampUnit(1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f);
}

float LinearToSrgb(float c) {
    const float sign = SignOf(c);
    c = std::abs(c);
    if (c < 0.0031308f) return 12.92f * c * sign;
    return (1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f) * sign;
}

float A98ToLinear(float c) {
    return std::pow(std::abs(c), 563.0f / 256.0f) * SignOf(c);
}

float A98ToLinearClamped(float c) {
    return ClampUnit(A98ToLinear(c));
}

float ProPhotoToLinearClamped(float c) {
    if (c <= 16.0 / 512.0) return static_cast<float>(c / 16.0);
    return ClampUnit(std::pow(c, 1.8f));
}

float ProPhotoToLinear(float c) {
    if (std::abs(c) <= 16.0 / 512.0) return static_cast<float>(c / 16.0);
    return std::pow(c, 1.8f) * SignOf(c);
}

constexpr float Rec2020Alpha = 1.09929682680944;
constexpr float Rec2020Beta = 0.018053968510807;
constexpr float Rec2020Gamma = 0.45;

float Rec2020ToLinearClamped(float c) {
    if (c < Rec2020Beta * 4.5f) return c / 4.5f;
    return ClampUnit(std::pow((c + Rec2020Alpha - 1.0) / Rec2020Alpha, 1.0 / Rec2020Gamma));
}

float Rec2020ToLinear(float c) {
    if (std::abs(c) < Rec2020Beta * 4.5f) return c / 4.5f;
    return static_cast<float>(std::pow((c + Rec2020Alpha - 1.0) / Rec2020Alpha, 1.0 / Rec2020Gamma) * SignOf(c));
}

C4 Linearize(std::uint8_t space, const C4& c) {
    switch (space) {
    case A98RGB: return MapRGB(c, A98ToLinearClamped);
    case ExtendedA98RGB: return MapRGB(c, A98ToLinear);
    case DisplayP3: return MapRGB(c, SrgbToLinearClamped);
    case ExtendedDisplayP3: return MapRGB(c, SrgbToLinear);
    case ProPhotoRGB: return MapRGB(c, ProPhotoToLinearClamped);
    case ExtendedProPhotoRGB: return MapRGB(c, ProPhotoToLinear);
    case Rec2020: return MapRGB(c, Rec2020ToLinearClamped);
    case ExtendedRec2020: return MapRGB(c, Rec2020ToLinear);
    case ExtendedSRGB: return MapRGB(c, SrgbToLinear);
    case ExtendedLinearSRGB:
    case LinearSRGB: return c;
    default: return MapRGB(c, SrgbToLinearClamped);
    }
}

C4 RGBToXYZD65(std::uint8_t space, const C4& raw) {
    const C4 linear = ResolveColorComponents(Linearize(space, ResolveColorComponents(raw)));
    switch (space) {
    case A98RGB:
    case ExtendedA98RGB: return Multiply(A98ToXyz, linear);
    case DisplayP3:
    case ExtendedDisplayP3: return Multiply(DisplayP3ToXyz, linear);
    case ProPhotoRGB:
    case ExtendedProPhotoRGB: return Multiply(D50ToD65, Multiply(ProPhotoToXyz, linear));
    case Rec2020:
    case ExtendedRec2020: return Multiply(Rec2020ToXyz, linear);
    default: return Multiply(LinearSrgbToXyz, linear);
    }
}

float HueToRGB(float temp1, float temp2, float hue) {
    if (hue < 1.0f) return temp1 + (temp2 - temp1) * hue;
    if (hue < 3.0f) return temp2;
    if (hue < 4.0f) return temp1 + (temp2 - temp1) * (4.0f - hue);
    return temp1;
}

bool IsProgramOf613() {
    return NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V613;
}

std::array<float, 3> HueOffsets(float hue) {
    const float normalized = IsProgramOf613() ? hue : static_cast<float>(std::fmod(std::fmod(hue, 360.0) + 360.0, 360.0));
    const float scaled = (normalized / 360.0f) * 6.0f;
    float red = scaled + 2.0f;
    float blue = scaled - 2.0f;
    if (red > 6.0f) red -= 6.0f;
    else if (blue < 0.0f) blue += 6.0f;
    return {red, scaled, blue};
}

C4 HslToSrgb(const C4& c) {
    const auto [hue, saturation, lightness, alpha] = c;
    if (!saturation) return {lightness / 100.0f, lightness / 100.0f, lightness / 100.0f, alpha};
    const float l = lightness / 100.0f;
    const float s = saturation / 100.0f;
    const float temp2 = l <= 0.5f ? l * (1.0f + s) : l + s - l * s;
    const float temp1 = 2.0f * l - temp2;
    const auto [red, green, blue] = HueOffsets(hue);
    return {HueToRGB(temp1, temp2, red), HueToRGB(temp1, temp2, green), HueToRGB(temp1, temp2, blue), alpha};
}

C4 HwbToSrgb(const C4& c) {
    const auto [hue, whiteness, blackness, alpha] = c;
    if (whiteness + blackness == 100.0f) return {whiteness / 100.0f, whiteness / 100.0f, whiteness / 100.0f, alpha};
    const float w = whiteness / 100.0f;
    const float b = blackness / 100.0f;
    const auto apply = [w, b](float offset) { return HueToRGB(0.0f, 1.0f, offset) * (1.0f - w - b) + w; };
    const auto [red, green, blue] = HueOffsets(hue);
    return {apply(red), apply(green), apply(blue), alpha};
}

constexpr float LabE = 216.0f / 24389.0f;
constexpr float LabK = 24389.0f / 27.0f;

float LabToXorZ(float t) {
    const float cubed = t * t * t;
    if (cubed > LabE) return cubed;
    return (116.0f * t - 16.0f) / LabK;
}

float LabToY(float lightness) {
    if (lightness > (LabK * LabE)) {
        const float value = (lightness + 16.0) / 116.0;
        return value * value * value;
    }
    return lightness / LabK;
}

C4 LabToXyzD50(const C4& c) {
    const auto [lightness, a, b, alpha] = c;
    const float f1 = (lightness + 16.0f) / 116.0f;
    const float f0 = f1 + (a / 500.0f);
    const float f2 = f1 - (b / 200.0f);
    return {0.96422f * LabToXorZ(f0), 1.0f * LabToY(lightness), 0.82521f * LabToXorZ(f2), alpha};
}

C4 PolarToRectangular(const C4& c) {
    const float radians = c[2] * (3.14159265358979323846f / 180.0f);
    return {c[0], c[1] * std::cos(radians), c[1] * std::sin(radians), c[3]};
}

C4 OkLabToXyz(const C4& c) {
    const C4 lab{IsProgramOf613() ? c[0] / 100.0f : c[0], c[1], c[2], c[3]};
    const C4 lms = MapRGB(Multiply(OkLabToLms, lab), [](float v) { return v * v * v; });
    return Multiply(LmsToXyz, lms);
}

C4 XyzToOkLab(const C4& xyz) {
    const C4 lms = MapRGB(Multiply(XyzToLms, ResolveColorComponents(xyz)), [](float v) { return std::cbrt(v); });
    C4 lab = Multiply(LmsToOkLab, lms);
    lab[0] = std::max(lab[0], 0.0f);
    return lab;
}

C4 XYZD65(std::uint8_t space, const C4& raw) {
    const C4 c = ResolveColorComponents(raw);
    switch (space) {
    case HSL: return RGBToXYZD65(SRGB, HslToSrgb(c));
    case HWB: return RGBToXYZD65(SRGB, HwbToSrgb(c));
    case LCH: return Multiply(D50ToD65, ResolveColorComponents(LabToXyzD50(ResolveColorComponents(PolarToRectangular(c)))));
    case Lab: return Multiply(D50ToD65, ResolveColorComponents(LabToXyzD50(c)));
    case OKLCH: return ResolveColorComponents(OkLabToXyz(ResolveColorComponents(PolarToRectangular(c))));
    case OKLab: return ResolveColorComponents(OkLabToXyz(c));
    case XYZ_D50: return Multiply(D50ToD65, c);
    case XYZ_D65: return c;
    default: return RGBToXYZD65(space, c);
    }
}

bool InGamut(const C4& c) {
    return c[0] >= 0.0f && c[0] <= 1.0f && c[1] >= 0.0f && c[1] <= 1.0f && c[2] >= 0.0f && c[2] <= 1.0f;
}

bool IsEssentiallyHundred(float u) {
    if (u == 100.0f) return true;
    const float delta = std::abs(u - 100.0f);
    constexpr float epsilon = std::numeric_limits<float>::epsilon();
    return delta / std::abs(u) <= epsilon && delta / 100.0f <= epsilon;
}

C4 ToOKLCH(const C4& encoded, bool linear) {
    const C4 lab = ResolveColorComponents(XyzToOkLab(RGBToXYZD65(linear ? ExtendedLinearSRGB : ExtendedSRGB, encoded)));
    const float hue = std::atan2(lab[2], lab[1]) * (180.0f / 3.14159265358979323846f);
    return ResolveColorComponents({lab[0], std::hypot(lab[1], lab[2]), hue >= 0.0f ? hue : hue + 360.0f, lab[3]});
}

float DeltaEOK(const C4& clippedLinear, const C4& oklch) {
    const C4 first = ResolveColorComponents(XyzToOkLab(RGBToXYZD65(LinearSRGB, clippedLinear)));
    const C4 second = ResolveColorComponents(PolarToRectangular(oklch));
    return std::hypot((first[0] / 100.0f) - (second[0] / 100.0f), first[1] - second[1], first[2] - second[2]);
}

std::optional<C4> BisectChroma(C4 oklch, bool linear) {
    float min = 0.0f;
    float max = oklch[1];
    for (int step = 0; step < 1000; ++step) {
        oklch[1] = (min + max) / 2.0f;
        const C4 current = ResolveColorComponents(Multiply(XyzToLinearSrgb, ResolveColorComponents(OkLabToXyz(ResolveColorComponents(PolarToRectangular(oklch))))));
        if (InGamut(current)) {
            min = oklch[1];
            continue;
        }
        const C4 clipped = MapRGB(current, [](float v) { return std::clamp(v, 0.0f, 1.0f); });
        if (DeltaEOK(clipped, oklch) < 0.02f) return linear ? clipped : MapRGB(clipped, LinearToSrgbClamped);
        max = oklch[1];
    }
    return std::nullopt;
}

std::optional<C4> MapToGamut(const C4& color, bool linear) {
    const C4 resolved = ResolveColorComponents(color);
    if (InGamut(resolved)) return resolved;
    if (IsProgramOf613()) return MapRGB(resolved, [](float v) { return std::clamp(v, 0.0f, 1.0f); });
    const C4 oklch = ToOKLCH(resolved, linear);
    if (IsEssentiallyHundred(oklch[0]) || oklch[0] > 100.0f) return C4{1.0f, 1.0f, 1.0f, resolved[3]};
    if (oklch[0] == 0.0f) return C4{0.0f, 0.0f, 0.0f, resolved[3]};
    return BisectChroma(oklch, linear);
}

std::optional<C4> UnresolvedSRGB(std::uint8_t space, const C4& c) {
    switch (space) {
    case HSL: return HslToSrgb(ResolveColorComponents(c));
    case HWB: return HwbToSrgb(ResolveColorComponents(c));
    case LinearSRGB: return MapRGB(ResolveColorComponents(c), LinearToSrgbClamped);
    case ExtendedSRGB: return MapToGamut(c, false);
    case ExtendedLinearSRGB: return MapToGamut(MapRGB(ResolveColorComponents(c), LinearToSrgb), false);
    case A98RGB: case DisplayP3: case ExtendedA98RGB: case ExtendedDisplayP3: case ExtendedProPhotoRGB:
    case ExtendedRec2020: case LCH: case Lab: case OKLCH: case OKLab: case ProPhotoRGB: case Rec2020:
    case XYZ_D50: case XYZ_D65: {
        const auto linear = MapToGamut(Multiply(XyzToLinearSrgb, XYZD65(space, c)), true);
        if (!linear) return std::nullopt;
        return MapRGB(ResolveColorComponents(*linear), LinearToSrgbClamped);
    }
    default: return c;
    }
}

}

ColorComponentArray ResolveColorComponents(const ColorComponentArray& components) {
    ColorComponentArray result = components;
    for (float& component : result) {
        if (std::isnan(component)) component = 0.0f;
    }
    return result;
}

std::optional<ColorComponentArray> ResolvedSRGB(std::uint8_t colorSpace, const ColorComponentArray& components) {
    const auto srgb = UnresolvedSRGB(colorSpace, components);
    if (!srgb) return std::nullopt;
    return ResolveColorComponents(*srgb);
}

float RelativeLuminance(std::uint8_t colorSpace, const ColorComponentArray& components) {
    return ResolveColorComponents(XYZD65(colorSpace, components))[1];
}

}
