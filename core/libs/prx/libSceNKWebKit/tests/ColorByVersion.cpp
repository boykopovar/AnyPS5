#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/include/ColorSpaceExports.hpp"
#include "prx/libSceNKWebKit/include/ColorTextStreamExports.hpp"
#include "prx/libSceNKWebKit/include/WebCoreDumpExports.hpp"
#include "prx/libSceNKWebKit/src/WtfTextAbi.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace {

using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringBuilder;
using NKWebKit::WtfAbi::TextStream;
using WebCore::Color;

struct Program {
    std::uint32_t sdkVersion;
    bool hasOldColor;
    bool isMissingEqual;
};

Program program;

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "Color check of a program for SDK %08x failed at line %d\n", static_cast<unsigned>(program.sdkVersion), line);
    std::abort();
}
#define Require(value) Check((value), __LINE__)

enum class Space { SRGB, LinearSRGB, DisplayP3 };

struct StoredColor {
    std::uint32_t refCount;
    float components[4];
    std::uint8_t colorSpace;
};

constexpr float someComponents[] = {0.2f, 0.6f, 0.9f, 0.5f};
constexpr float otherComponents[] = {0.2f, 0.6f, 0.9f, 0.75f};
constexpr float missingComponents[] = {std::numeric_limits<float>::quiet_NaN(), 0.6f, 0.9f, 0.5f};

std::uint8_t SpaceNumber(Space space) {
    constexpr std::uint8_t oldNumbers[] = {0, 1, 2};
    constexpr std::uint8_t numbers[] = {17, 12, 1};
    return (program.hasOldColor ? oldNumbers : numbers)[static_cast<int>(space)];
}

Color InlineColor(std::uint32_t rgba, bool isSemantic = false) {
    if (program.hasOldColor) return Color{static_cast<std::uint64_t>(rgba) << 32 | (isSemantic ? 7 : 3)};
    return Color{rgba | (isSemantic ? 0x1105000000000000ULL : 0x1104000000000000ULL)};
}

Color InvalidColor() {
    return Color{program.hasOldColor ? 1ULL : 0ULL};
}

std::size_t StoredSize() {
    return program.hasOldColor ? 24 : 20;
}

Color ColorIn(void* memory, Space space, const float (&components)[4], std::uint32_t refCount) {
    auto* const stored = static_cast<StoredColor*>(memory);
    stored->refCount = refCount;
    std::copy(std::begin(components), std::end(components), stored->components);
    const auto address = reinterpret_cast<std::uintptr_t>(stored);
    if (!program.hasOldColor) return Color{address | 0x000C000000000000ULL | static_cast<std::uint64_t>(SpaceNumber(space)) << 56};
    stored->colorSpace = SpaceNumber(space);
    return Color{address};
}

Color NewColor(Space space, const float (&components)[4], std::uint32_t refCount = 1) {
    return ColorIn(_ZN3WTF10fastMallocEm(StoredSize()), space, components, refCount);
}

StoredColor* Stored(const Color& color) {
    const std::uint64_t bits = color.m_colorAndFlags;
    if (program.hasOldColor) return bits & 1 ? nullptr : reinterpret_cast<StoredColor*>(bits);
    return bits >> 51 & 1 ? reinterpret_cast<StoredColor*>(bits & 0xFFFFFFFFFFFFULL) : nullptr;
}

void Destroy(const Color& color) {
    Require(!program.hasOldColor || color.m_colorAndFlags);
    auto* const stored = Stored(color);
    if (stored && --stored->refCount == 0) _ZN3WTF8fastFreeEPv(stored);
}

bool IsSame(const Color& left, const Color& right) {
    return left.m_colorAndFlags == right.m_colorAndFlags;
}

bool IsNear(double left, double right) {
    return std::abs(left - right) <= 1e-6;
}

std::string Text(const String& value) {
    Require(value.impl && value.impl->hashAndFlags & 4);
    return std::string(static_cast<const char*>(value.impl->data), value.impl->length);
}

template<typename TFunction>
std::string Print(TFunction print) {
    StringBuilder builder{String()};
    builder.shouldCrashOnOverflow = true;
    TextStream stream{builder};
    stream.multiLineMode = false;
    Require(&print(stream) == &stream);
    const String text = _ZN3WTF10TextStream7releaseEv(&stream);
    if (!text.impl || !text.impl->length) return {};
    if (text.impl->hashAndFlags & 4) return Text(text);
    const auto* const characters = static_cast<const char16_t*>(text.impl->data);
    std::string result;
    for (unsigned index = 0; index < text.impl->length; ++index) {
        Require(characters[index] < 0x80);
        result.push_back(static_cast<char>(characters[index]));
    }
    return result;
}

std::string Dump(const Color& color) {
    return Print([&](TextStream& stream) -> TextStream& { return _ZN7WebCorelsERN3WTF10TextStreamERKNS_5ColorE(stream, color); });
}

std::string Dump(std::uint8_t space) {
    return Print([&](TextStream& stream) -> TextStream& { return _ZN7WebCorelsERN3WTF10TextStreamENS_10ColorSpaceE(stream, static_cast<WebCore::ColorSpace>(space)); });
}

template<typename TNumber>
double Result(double (APS5_VABI* function)(const Color*), const Color& color) {
    return reinterpret_cast<TNumber (APS5_VABI*)(const Color*)>(function)(&color);
}

double Number(double (APS5_VABI* function)(const Color*), const Color& color) {
    return program.hasOldColor ? Result<float>(function, color) : Result<double>(function, color);
}

template<typename TFunction>
bool Stops(TFunction function, const char* name) {
    try {
        function();
    } catch (const std::runtime_error& error) {
        return std::string(error.what()).starts_with(name);
    }
    return false;
}

using Copy = void (APS5_VABI*)(Color*, const Color&);
using Move = void (APS5_VABI*)(Color*, Color&&);
constexpr Copy copies[] = {_ZN7WebCore5ColorC1ERKS0_, _ZN7WebCore5ColorC2ERKS0_};
constexpr Move moves[] = {_ZN7WebCore5ColorC1EOS0_, _ZN7WebCore5ColorC2EOS0_};

void TestCopies() {
    for (const Copy copy : copies) {
        for (const Color& source : {InlineColor(0x0A141E80), InlineColor(0x010203FF, true), InvalidColor()}) {
            Color copied = InlineColor(0x11223344);
            copy(&copied, source);
            Require(IsSame(copied, source));
        }
        const Color source = NewColor(Space::DisplayP3, someComponents);
        Color copied = InlineColor(0x11223344);
        copy(&copied, source);
        Require(IsSame(copied, source) && Stored(source)->refCount == 2);
        Destroy(copied);
        Require(Stored(source)->refCount == 1);
        Destroy(source);
    }
}

void TestMoves() {
    for (const Move move : moves) {
        Color moved = InlineColor(0x11223344);
        Color source = InlineColor(0x0A141E80);
        move(&moved, std::move(source));
        Require(IsSame(moved, InlineColor(0x0A141E80)) && IsSame(source, InvalidColor()));
        Destroy(source);

        const Color extended = NewColor(Space::DisplayP3, someComponents);
        source = extended;
        move(&moved, std::move(source));
        Require(IsSame(moved, extended) && IsSame(source, InvalidColor()));
        Destroy(source);
        Require(Stored(extended)->refCount == 1);
        Destroy(moved);
    }
}

void Assign(Color& target, Color& source, bool isMove) {
    Require((isMove ? _ZN7WebCore5ColoraSEOS0_(&target, std::move(source)) : _ZN7WebCore5ColoraSERKS0_(&target, source)) == &target);
}

void TestAssignments(bool isMove) {
    const Color first = NewColor(Space::SRGB, otherComponents, 2);
    const Color second = NewColor(Space::DisplayP3, someComponents, 2);
    Color target = first;
    Color source = second;
    Assign(target, source, isMove);
    Require(IsSame(target, second) && IsSame(source, isMove ? InvalidColor() : second));
    Require(Stored(first)->refCount == 1 && Stored(second)->refCount == (isMove ? 2 : 3));
    Destroy(source);
    Require(Stored(second)->refCount == 2);

    const Color equal = NewColor(Space::DisplayP3, someComponents);
    source = equal;
    Assign(target, source, isMove);
    Require(IsSame(target, second) && IsSame(source, equal));
    Require(Stored(second)->refCount == 2 && Stored(equal)->refCount == 1);

    const Color otherSpace = NewColor(Space::LinearSRGB, someComponents, 2);
    source = otherSpace;
    Assign(target, source, isMove);
    Require(IsSame(target, otherSpace) && Stored(second)->refCount == 1);
    Destroy(source);

    source = InlineColor(0x0A141E80);
    Assign(target, source, isMove);
    Require(IsSame(target, InlineColor(0x0A141E80)) && IsSame(source, isMove ? InvalidColor() : target));
    Require(Stored(otherSpace)->refCount == 1);
    source = InlineColor(0x0A141E80, true);
    Assign(target, source, isMove);
    Require(IsSame(target, InlineColor(0x0A141E80, true)));
    for (const Color& color : {first, second, equal, otherSpace}) Destroy(color);
}

void TestMissingComponents(bool isMove) {
    const Color first = NewColor(Space::DisplayP3, missingComponents, 2);
    const Color second = NewColor(Space::DisplayP3, missingComponents, 2);
    Color target = first;
    Color source = second;
    Assign(target, source, isMove);
    Require(IsSame(target, program.isMissingEqual ? first : second));
    Require(Stored(first)->refCount == (program.isMissingEqual ? 2 : 1));
    Destroy(target);
    Destroy(source);
    Destroy(first);
    Destroy(second);
}

void TestSelfCopy() {
    const Color color = NewColor(Space::DisplayP3, missingComponents);
    Color target = color;
    Assign(target, target, false);
    Require(IsSame(target, color) && Stored(color)->refCount == 1);
    Require(std::isnan(Stored(color)->components[0]) && std::equal(someComponents + 1, std::end(someComponents), Stored(color)->components + 1));
    Destroy(target);
}

void* MapAt(std::uintptr_t address, std::size_t size) {
    auto* const requested = reinterpret_cast<void*>(address);
#ifdef _WIN32
    return VirtualAlloc(requested, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
    void* const mapped = mmap(requested, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mapped == requested) return mapped;
    if (mapped != MAP_FAILED) munmap(mapped, size);
    return nullptr;
#endif
}

void ReportSkipped(const char* test) {
    std::fprintf(stderr, "%s for SDK %08x skipped: the address of its memory is taken\n", test, static_cast<unsigned>(program.sdkVersion));
}

void Unmap(void* mapped, std::size_t size) {
#ifdef _WIN32
    static_cast<void>(size);
    Require(VirtualFree(mapped, 0, MEM_RELEASE));
#else
    Require(munmap(mapped, size) == 0);
#endif
}

void Close(void* memory, std::size_t size) {
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(memory, size, PAGE_NOACCESS, &previous));
#else
    Require(mprotect(memory, size, PROT_NONE) == 0);
#endif
}

void TestObjectAtPageEnd() {
    constexpr std::uintptr_t address = 0xFF00000000;
    constexpr std::size_t size = 0x10000;
    auto* const mapped = static_cast<std::byte*>(MapAt(address, 2 * size));
    if (!mapped) return ReportSkipped("TestObjectAtPageEnd");
    Close(mapped + size, size);

    const Color last = ColorIn(mapped + size - StoredSize(), Space::DisplayP3, someComponents, 1);
    const Color inside = NewColor(Space::DisplayP3, someComponents);
    for (const auto function : {_ZNK7WebCore5Color8darkenedEv, _ZNK7WebCore5Color9lightenedEv}) {
        Color result = InvalidColor();
        Color expected = InvalidColor();
        Require(IsSame(*function(&result, &last), *function(&expected, &inside)));
    }
    for (const auto function : {_ZNK7WebCore5Color9lightnessEv, _ZNK7WebCore5Color9luminanceEv}) {
        Require(Number(function, last) == Number(function, inside));
    }
    Color result = InvalidColor();
    _ZNK7WebCore5Color14colorWithAlphaEf(&result, &last, 0.75f);
    Require(std::equal(std::begin(otherComponents), std::end(otherComponents), Stored(result)->components));
    Destroy(result);

    result = inside;
    Color source = last;
    Assign(result, source, false);
    Require(IsSame(result, inside) && Stored(last)->refCount == 1 && Stored(inside)->refCount == 1);
    copies[0](&result, last);
    Require(IsSame(result, last) && Stored(last)->refCount == 2);
    Destroy(inside);
    Unmap(mapped, 2 * size);
}

void TestInlineColorIsNoAddress() {
    constexpr std::uintptr_t address = 0xFF00000000;
    constexpr std::size_t size = 0x10000;
    constexpr std::uint32_t number = 7;
    auto* const mapped = static_cast<std::byte*>(MapAt(address, size));
    if (mapped) std::memcpy(mapped + 3, &number, sizeof(number));
    else ReportSkipped("TestInlineColorIsNoAddress, memory check");
    const auto isUnchanged = [&] { return !mapped || std::memcmp(mapped + 3, &number, sizeof(number)) == 0; };

    const Color green = InlineColor(0x000800FF);
    for (const Copy copy : copies) {
        Color copied = InvalidColor();
        copy(&copied, green);
        Require(IsSame(copied, green) && isUnchanged());
    }
    for (const bool isMove : {false, true}) {
        Color target = InvalidColor();
        Color source = green;
        Assign(target, source, isMove);
        Require(IsSame(target, green) && isUnchanged());
        source = InlineColor(0x0A141E80);
        Assign(target, source, isMove);
        Require(IsSame(target, InlineColor(0x0A141E80)) && isUnchanged());
    }
    if (mapped) Unmap(mapped, size);
}

void TestAlpha() {
    Color result = InvalidColor();
    const Color plain = InlineColor(0x0A141EFF);
    Require(_ZNK7WebCore5Color14colorWithAlphaEf(&result, &plain, 0.5f) == &result && IsSame(result, InlineColor(0x0A141E80)));
    const Color semantic = InlineColor(0x010203FF, true);
    _ZNK7WebCore5Color14colorWithAlphaEf(&result, &semantic, 0.3f);
    Require(IsSame(result, InlineColor(0x0102034D, true)));
    for (const Space space : {Space::SRGB, Space::LinearSRGB, Space::DisplayP3}) {
        for (const auto& [alpha, expected] : {std::pair{0.25f, 0.25f}, std::pair{2.0f, 1.0f}, std::pair{-1.0f, 0.0f}}) {
            const Color source = NewColor(space, someComponents);
            _ZNK7WebCore5Color14colorWithAlphaEf(&result, &source, alpha);
            const auto* const stored = Stored(result);
            Require(stored && stored != Stored(source) && stored->refCount == 1 && Stored(source)->refCount == 1);
            Require(std::equal(stored->components, stored->components + 3, someComponents) && stored->components[3] == expected);
            if (program.hasOldColor) Require(stored->colorSpace == SpaceNumber(space));
            else Require(result.m_colorAndFlags >> 48 == (SpaceNumber(space) << 8 | 0x0C));
            Destroy(result);
            Destroy(source);
        }
    }
}

struct InlineCase {
    std::uint32_t color;
    std::uint32_t lightened;
    std::uint32_t darkened;
    double lightness;
    double luminance;
    double oldLuminance;
    const char* css;
    const char* html;
    const char* renderTree;
};

constexpr InlineCase inlineCases[] = {
    {0x0A141E80, 0x264C7280, 0x00000080, 0.078431375324726105, 0.0065855900757014751, 0.00658579078, "rgba(10, 20, 30, 0.5)", "rgba(10, 20, 30, 0.5)", "#0A141E80"},
    {0xFFFFFFFF, 0xFFFFFFFF, 0xABABABFF, 1.0, 1.0, 1.0, "rgb(255, 255, 255)", "#ffffff", "#FFFFFF"},
    {0x000000FF, 0x545454FF, 0x000000FF, 0.0, 0.0, 0.0, "rgb(0, 0, 0)", "#000000", "#000000"},
    {0xFF0000FF, 0xFF0000FF, 0xAB0000FF, 0.5, 0.21263900399208069, 0.212599993, "rgb(255, 0, 0)", "#ff0000", "#FF0000"},
    {0x000800FF, 0x005C00FF, 0x000000FF, 0.015686275437474251, 0.0017365838866680861, 0.00173666002, "rgb(0, 8, 0)", "#000800", "#000800"},
    {0x33669900, 0x4F9EED00, 0x172E4500, 0.40000000596046448, 0.12505926191806793, 0.125064582, "rgba(51, 102, 153, 0)", "rgba(51, 102, 153, 0)", "#33669900"},
};

void TestInlineResults() {
    Color result = InvalidColor();
    for (const auto& expected : inlineCases) {
        const Color color = InlineColor(expected.color);
        Require(IsSame(*_ZNK7WebCore5Color9lightenedEv(&result, &color), InlineColor(expected.lightened)));
        Require(IsSame(*_ZNK7WebCore5Color8darkenedEv(&result, &color), InlineColor(expected.darkened)));
        Require(IsNear(Number(_ZNK7WebCore5Color9lightnessEv, color), expected.lightness));
        Require(IsNear(Number(_ZNK7WebCore5Color9luminanceEv, color), program.hasOldColor ? expected.oldLuminance : expected.luminance));
        Require(Text(_ZN7WebCore19serializationForCSSERKNS_5ColorE(color)) == expected.css);
        Require(Text(_ZN7WebCore20serializationForHTMLERKNS_5ColorE(&color)) == expected.html);
        Require(Text(_ZN7WebCore32serializationForRenderTreeAsTextERKNS_5ColorE(color)) == expected.renderTree);
        Require(Dump(color) == expected.renderTree);
    }
    const Color invalid = InvalidColor();
    Require(IsSame(*_ZNK7WebCore5Color9lightenedEv(&result, &invalid), InlineColor(0x54545400)));
    Require(Text(_ZN7WebCore19serializationForCSSERKNS_5ColorE(invalid)) == "rgba(0, 0, 0, 0)");
    Require(Text(_ZN7WebCore20serializationForHTMLERKNS_5ColorE(&invalid)) == "rgba(0, 0, 0, 0)");
    Require(Dump(invalid) == "#00000000");
}

struct OldExtendedCase {
    Space space;
    float components[4];
    std::uint32_t lightened;
    std::uint32_t darkened;
    double lightness;
    double luminance;
    const char* text;
};

constexpr OldExtendedCase oldExtendedCases[] = {
    {Space::SRGB, {0.2f, 0.6f, 0.9f, 0.5f}, 0x39AAFF80, 0x20619180, 0.550000012, 0.291713953, "color(srgb 0.2 0.6 0.9 / 0.5)"},
    {Space::LinearSRGB, {0.2f, 0.6f, 0.9f, 0.5f}, 0x81D5FF80, 0x51859F80, 0.719608188, 0.53662008, "color(linear-srgb 0.2 0.6 0.9 / 0.5)"},
    {Space::DisplayP3, {0.2f, 0.6f, 0.9f, 0.5f}, 0x00A8FF80, 0x00649880, 0.261975229, 0.290401816, "color(display-p3 0.2 0.6 0.9 / 0.5)"},
    {Space::SRGB, {1.5f, -0.5f, 0.5f, 1.0f}, 0xFF0055FF, 0xFF0063FF, 0.5, 0.200375751, "color(srgb 1.5 -0.5 0.5)"},
    {Space::LinearSRGB, {1.0f, 0.0f, 0.0f, 1.0f}, 0xFF0000FF, 0xAB0000FF, 0.49999997, 0.212599993, "color(linear-srgb 1 0 0)"},
    {Space::DisplayP3, {1.0f, 0.0f, 0.0f, 1.0f}, 0xFF0000FF, 0xAB0000FF, 0.228305757, 0.181101993, "color(display-p3 1 0 0)"},
    {Space::SRGB, {0.0f, 0.0f, 0.0f, 0.5f}, 0x54545480, 0x00000080, 0.0, 0.0, "color(srgb 0 0 0 / 0.5)"},
    {Space::SRGB, {1.0f, 1.0f, 1.0f, 1.0f}, 0xFFFFFFFF, 0xABABABFF, 1.0, 1.0, "color(srgb 1 1 1)"},
};

void TestColorSpaceAndComponents() {
    constexpr auto name = "_ZNK7WebCore5Color23colorSpaceAndComponentsEv";
    const Color semantic = InlineColor(0x1380FF03, true);
    WebCore::ColorSpaceAndComponents result{0xff, {}, {1, 2, 3, 4}};
    const auto initial = result;
    if (program.sdkVersion < 0x03000000 || program.sdkVersion >= 0x06000000) {
        Require(Stops([&] { _ZNK7WebCore5Color23colorSpaceAndComponentsEv(&result, &semantic); }, name));
        Require(result.colorSpace == initial.colorSpace && result.components == initial.components);
        return;
    }

    const Color bad{0x10};
    Require(Stops([&] { _ZNK7WebCore5Color23colorSpaceAndComponentsEv(&result, nullptr); }, name));
    Require(Stops([&] { _ZNK7WebCore5Color23colorSpaceAndComponentsEv(&result, &bad); }, name));
    Require(Stops([&] { _ZNK7WebCore5Color23colorSpaceAndComponentsEv(nullptr, &semantic); }, name));
    Require(result.colorSpace == initial.colorSpace && result.components == initial.components);

    Require(_ZNK7WebCore5Color23colorSpaceAndComponentsEv(&result, &semantic) == &result);
    Require(result.colorSpace == SpaceNumber(Space::SRGB));
    Require((result.components == std::array{19 / 255.0f, 128 / 255.0f, 1.0f, 3 / 255.0f}));
    const Color invalid = InvalidColor();
    Require(_ZNK7WebCore5Color23colorSpaceAndComponentsEv(&result, &invalid) == &result);
    Require(result.colorSpace == SpaceNumber(Space::SRGB));
    Require((result.components == std::array<float, 4>{}));

    const auto checkExtended = [&](Space space, const float (&components)[4]) {
        const Color color = NewColor(space, components);
        Require(_ZNK7WebCore5Color23colorSpaceAndComponentsEv(&result, &color) == &result);
        Require(result.colorSpace == SpaceNumber(space));
        Require(std::memcmp(result.components.data(), components, sizeof(components)) == 0);
        Require(Stored(color)->refCount == 1);
        Destroy(color);
    };
    for (const auto& expected : oldExtendedCases) checkExtended(expected.space, expected.components);
    checkExtended(Space::DisplayP3, missingComponents);
}

void TestOldExtendedResults() {
    Color result = InvalidColor();
    for (const auto& expected : oldExtendedCases) {
        const Color color = NewColor(expected.space, expected.components);
        Require(IsSame(*_ZNK7WebCore5Color9lightenedEv(&result, &color), InlineColor(expected.lightened)));
        Require(IsSame(*_ZNK7WebCore5Color8darkenedEv(&result, &color), InlineColor(expected.darkened)));
        Require(IsNear(Number(_ZNK7WebCore5Color9lightnessEv, color), expected.lightness));
        Require(IsNear(Number(_ZNK7WebCore5Color9luminanceEv, color), expected.luminance));
        Require(Text(_ZN7WebCore19serializationForCSSERKNS_5ColorE(color)) == expected.text);
        Require(Text(_ZN7WebCore20serializationForHTMLERKNS_5ColorE(&color)) == expected.text);
        Require(Text(_ZN7WebCore32serializationForRenderTreeAsTextERKNS_5ColorE(color)) == expected.text);
        Require(Dump(color) == expected.text);
        Require(Stored(color)->refCount == 1);
        Destroy(color);
    }
}

void TestExtendedTextStops() {
    const Color color = NewColor(Space::DisplayP3, someComponents);
    Require(Stops([&] { _ZN7WebCore19serializationForCSSERKNS_5ColorE(color); }, "_ZN7WebCore19serializationForCSSERKNS_5ColorE"));
    Require(Stops([&] { _ZN7WebCore20serializationForHTMLERKNS_5ColorE(&color); }, "Color::serializationForHTML: out-of-line color"));
    Require(Stops([&] { _ZN7WebCore32serializationForRenderTreeAsTextERKNS_5ColorE(color); }, "_ZN7WebCore32serializationForRenderTreeAsTextERKNS_5ColorE"));
    Require(Stops([&] { Dump(color); }, "_ZN7WebCorelsERN3WTF10TextStreamERKNS_5ColorE"));
    Require(Stored(color)->refCount == 1);
    Destroy(color);
}

struct ExtendedCase {
    std::uint8_t space;
    float components[4];
    std::uint64_t lightened;
    std::uint64_t darkened;
    double lightness;
    double luminance;
};

constexpr float missing = std::numeric_limits<float>::quiet_NaN();

constexpr ExtendedCase extendedCasesOf613[] = {
    {0, {0.2f, 0.6f, 0.9f, 0.5f}, 0x1104000000A9FF80ULL, 0x1104000000639580ULL, 0.45647117495536804, 0.2723483145236969},
    {1, {0.9f, 0.1f, 0.3f, 1.0f}, 0x11040000FF0049FFULL, 0x11040000A70030FFULL, 0.49161598086357117, 0.19303746521472931},
    {2, {1.2f, -0.2f, 0.4f, 1.0f}, 0x11040000FF0069FFULL, 0x11040000AB0046FFULL, 0.49999997019767761, 0.4358406662940979},
    {3, {0.1f, 0.8f, 0.2f, 0.25f}, 0x1104000000FF0040ULL, 0x11040000007C0040ULL, 0.4072800874710083, 0.42261043190956116},
    {4, {0.5f, 0.05f, 1.4f, 1.0f}, 0x11040000BC3FFFFFULL, 0x110400007E2AABFFULL, 0.62390023469924927, 0.24314717948436737},
    {5, {0.7f, -0.1f, 0.2f, 1.0f}, 0x11040000FF0045FFULL, 0x11040000AB002EFFULL, 0.49999997019767761, 0.1421353667974472},
    {6, {-0.3f, 0.5f, 0.8f, 1.0f}, 0x1104000000ACFFFFULL, 0x11040000005984FFULL, 0.42440542578697205, 0.21404373645782471},
    {7, {1.3f, 0.5f, -0.2f, 0.75f}, 0x11040000FF8000BFULL, 0x11040000AB5500BFULL, 0.5, 0.53838157653808594},
    {8, {210.0f, 50.0f, 40.0f, 1.0f}, 0x110400004F9EEDFFULL, 0x11040000172E45FFULL, 0.40000000596046448, 0.12505926191806793},
    {11, {50.0f, 60.0f, -40.0f, 1.0f}, 0x11040000FF5BFFFFULL, 0x11040000692569FFULL, 0.50240057706832886, 0.18497949838638306},
    {13, {0.7f, 0.3f, 150.0f, 1.0f}, 0x11040000005A00FFULL, 0x11040000000000FFULL, 0.011999288573861122, 0.00034078315366059542},
    {14, {0.6f, 0.1f, -0.1f, 1.0f}, 0x110400000F005FFFULL, 0x11040000000000FFULL, 0.022087596356868744, -0.00014469159941654652},
    {15, {0.3f, 0.6f, 0.1f, 1.0f}, 0x1104000000FF00FFULL, 0x11040000006100FFULL, 0.35585278272628784, 0.31611672043800354},
    {16, {0.9f, 0.8f, 0.05f, 1.0f}, 0x11040000FFD200FFULL, 0x11040000A78A00FFULL, 0.49255076050758362, 0.64712077379226685},
    {17, {missing, 0.5f, 0.75f, missing}, 0x1104000000AAFF00ULL, 0x1104000000476B00ULL, 0.375, 0.19079756736755371},
    {17, {1.5f, -0.5f, 0.5f, 1.0f}, 0x11040000FF0055FFULL, 0x11040000FF0063FFULL, 0.5, 0.22809113562107086},
    {11, {missing, 20.0f, missing, missing}, 0x1104000076000400ULL, 0x1104000000000000ULL, 0.065498843789100647, -0.00014011649182066321},
    {8, {420.0f, 50.0f, 40.0f, 1.0f}, 0x11040000ED4F4FFFULL, 0x11040000451717FFULL, 0.40000000596046448, 0.093800872564315796},
    {9, {-60.0f, 50.0f, 40.0f, 1.0f}, 0x11040000ED9EEDFFULL, 0x11040000452E45FFULL, 0.5, 0.18575537204742432},
};

constexpr ExtendedCase extendedCasesOf616[] = {
    {8, {420.0f, 50.0f, 40.0f, 1.0f}, 0x11040000EDED4FFFULL, 0x11040000454517FFULL, 0.40000000596046448, 0.29794007539749146},
    {9, {-60.0f, 50.0f, 40.0f, 1.0f}, 0x11040000EDC6EDFFULL, 0x11040000453945FFULL, 0.55000001192092896, 0.24380762875080109},
};

template<std::size_t size>
void TestExtendedResults(const ExtendedCase (&cases)[size]) {
    Color result = InvalidColor();
    for (const auto& expected : cases) {
        Color color = NewColor(Space::SRGB, expected.components);
        color.m_colorAndFlags = (color.m_colorAndFlags & 0xFFFFFFFFFFFFFFULL) | static_cast<std::uint64_t>(expected.space) << 56;
        Require(_ZNK7WebCore5Color9lightenedEv(&result, &color)->m_colorAndFlags == expected.lightened);
        Require(_ZNK7WebCore5Color8darkenedEv(&result, &color)->m_colorAndFlags == expected.darkened);
        Require(IsNear(Number(_ZNK7WebCore5Color9lightnessEv, color), expected.lightness));
        Require(IsNear(Number(_ZNK7WebCore5Color9luminanceEv, color), expected.luminance));
        Require(Stored(color)->refCount == 1);
        Destroy(color);
    }
}

void TestSpaceNames() {
    if (program.hasOldColor) {
        Require(Dump(std::uint8_t{0}) == "sRGB" && Dump(std::uint8_t{1}) == "LinearRGB" && Dump(std::uint8_t{2}) == "DisplayP3" && Dump(std::uint8_t{3}).empty());
        return;
    }
    Require(Dump(std::uint8_t{0}) == "A98-RGB" && Dump(std::uint8_t{1}) == "DisplayP3" && Dump(std::uint8_t{2}) == "Extended A98-RGB" && Dump(std::uint8_t{17}) == "sRGB");
}

void TestUnreadableColor() {
    const Color bad{program.hasOldColor ? 0x10ULL : 0x110C000000000010ULL};
    Color result = InlineColor(0x11223344);
    Require(Stops([&] { _ZN7WebCore5ColorC1ERKS0_(&result, bad); }, "_ZN7WebCore5ColorC1ERKS0_"));
    Require(Stops([&] { _ZN7WebCore5ColorC2ERKS0_(&result, bad); }, "_ZN7WebCore5ColorC2ERKS0_"));
    Require(Stops([&] { _ZN7WebCore5ColoraSERKS0_(&result, bad); }, "_ZN7WebCore5ColoraSERKS0_"));
    Require(Stops([&] { _ZNK7WebCore5Color14colorWithAlphaEf(&result, &bad, 0.5f); }, "_ZNK7WebCore5Color14colorWithAlphaEf"));
    Require(Stops([&] { _ZNK7WebCore5Color8darkenedEv(&result, &bad); }, "_ZNK7WebCore5Color8darkenedEv"));
    Require(Stops([&] { _ZNK7WebCore5Color9lightenedEv(&result, &bad); }, "_ZNK7WebCore5Color9lightenedEv"));
    Require(Stops([&] { _ZNK7WebCore5Color9lightnessEv(&bad); }, "_ZNK7WebCore5Color9lightnessEv"));
    Require(Stops([&] { _ZNK7WebCore5Color9luminanceEv(&bad); }, "_ZNK7WebCore5Color9luminanceEv"));
    Require(Stops([&] { _ZN7WebCore19serializationForCSSERKNS_5ColorE(bad); }, "_ZN7WebCore19serializationForCSSERKNS_5ColorE"));
    Require(Stops([&] { _ZN7WebCore32serializationForRenderTreeAsTextERKNS_5ColorE(bad); }, "_ZN7WebCore32serializationForRenderTreeAsTextERKNS_5ColorE"));
    Require(IsSame(result, InlineColor(0x11223344)));
}

void TestMisalignedComponents() {
    alignas(8) std::byte memory[32]{};
    const Color aligned = ColorIn(memory, Space::DisplayP3, someComponents, 1);
    std::byte before[sizeof(memory)];
    std::memcpy(before, memory, sizeof(memory));
    for (const unsigned offset : {1u, 2u, 3u}) {
        if (program.hasOldColor && offset % 2) continue;
        const Color misaligned{aligned.m_colorAndFlags + offset};
        const Color inlined = InlineColor(0x11223344);
        Color result = inlined;
        Require(Stops([&] { _ZN7WebCore5ColorC1ERKS0_(&result, misaligned); }, "_ZN7WebCore5ColorC1ERKS0_"));
        Require(Stops([&] { _ZN7WebCore5ColorC2ERKS0_(&result, misaligned); }, "_ZN7WebCore5ColorC2ERKS0_"));
        Require(Stops([&] { _ZN7WebCore5ColoraSERKS0_(&result, misaligned); }, "_ZN7WebCore5ColoraSERKS0_"));
        Color source = inlined;
        Color target = misaligned;
        Require(Stops([&] { _ZN7WebCore5ColoraSERKS0_(&target, source); }, "_ZN7WebCore5ColoraSERKS0_"));
        Require(Stops([&] { _ZN7WebCore5ColoraSEOS0_(&target, std::move(source)); }, "_ZN7WebCore5ColoraSEOS0_"));
        Require(IsSame(result, inlined) && IsSame(source, inlined) && IsSame(target, misaligned) && std::memcmp(memory, before, sizeof(memory)) == 0);
    }
}

void TestProgram() {
    TestCopies();
    TestMoves();
    for (const bool isMove : {false, true}) {
        TestAssignments(isMove);
        TestMissingComponents(isMove);
    }
    TestSelfCopy();
    TestInlineColorIsNoAddress();
    TestObjectAtPageEnd();
    TestAlpha();
    TestInlineResults();
    TestSpaceNames();
    TestUnreadableColor();
    TestMisalignedComponents();
    if (program.hasOldColor) TestOldExtendedResults();
    else TestExtendedTextStops();
    if (program.sdkVersion == 0x08000000) TestExtendedResults(extendedCasesOf613);
    if (program.sdkVersion == 0x09000000) TestExtendedResults(extendedCasesOf616);
}

}  // namespace

int main() {
    for (const Program& tested : {Program{0x05000000, true, false}, Program{0x08000000, false, false}, Program{0x09000000, false, true}}) {
        program = tested;
        ProgramSdkVersion::Set(program.sdkVersion);
        try {
            TestColorSpaceAndComponents();
            TestProgram();
        } catch (const std::exception& error) {
            std::fprintf(stderr, "Color check of a program for SDK %08x stopped: %s\n", static_cast<unsigned>(program.sdkVersion), error.what());
            return 1;
        }
    }
    for (auto sdk : {0u, 0x02ffffffu, 0x03000000u, 0x05ffffffu, 0x06000000u}) {
        program = {sdk, sdk != 0 && sdk < 0x06000000, false};
        ProgramSdkVersion::Set(sdk);
        TestColorSpaceAndComponents();
    }
    return 0;
}
