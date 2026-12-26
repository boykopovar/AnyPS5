#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceNKWebKit/include/WebCoreExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/WebCoreColorConversion.hpp"
#include "prx/libSceNKWebKit/src/WebCoreTypes.hpp"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstdint>

namespace WebCore {

namespace {

constexpr std::uint64_t kFlagsShift = 48;
constexpr std::uint64_t kColorSpaceShift = 56;
constexpr std::uint64_t kOutOfLineFlag = 1ULL << (kFlagsShift + 3);
constexpr std::uint64_t kValidFlag = 1ULL << (kFlagsShift + 2);
constexpr std::uint64_t kColorSpaceSRGB = 17ULL << kColorSpaceShift;

bool IsOutOfLine(const Color& c) {
    return (c.m_colorAndFlags & kOutOfLineFlag) != 0;
}

std::uint8_t Red(const Color& c) {
    return static_cast<std::uint8_t>((c.m_colorAndFlags >> 24) & 0xFF);
}

std::uint8_t Green(const Color& c) {
    return static_cast<std::uint8_t>((c.m_colorAndFlags >> 16) & 0xFF);
}

std::uint8_t Blue(const Color& c) {
    return static_cast<std::uint8_t>((c.m_colorAndFlags >> 8) & 0xFF);
}

std::uint8_t Alpha(const Color& c) {
    return static_cast<std::uint8_t>(c.m_colorAndFlags & 0xFF);
}

Color MakeSRGBA(std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a, std::uint64_t extraFlags = 0) {
    std::uint64_t packed = (static_cast<std::uint64_t>(r) << 24)
                         | (static_cast<std::uint64_t>(g) << 16)
                         | (static_cast<std::uint64_t>(b) << 8)
                         | static_cast<std::uint64_t>(a);
    return Color{packed | kColorSpaceSRGB | kValidFlag | extraFlags};
}

Color* StoreColor(Color* result, const Color& value, const char* function) {
    if (!GuestCopyOut_nid_no_patch(result, &value, sizeof(value))) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    return result;
}

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() { errno = saved; }
};

bool IsGuestWritable(void* address, std::size_t size) {
    const ErrnoGuard errnoGuard;
    const GuestArena::HostWrite guard(address, size);
    return guard.Open() && GuestWritable_nid_no_patch(address, size);
}

struct OutOfLineComponents {
    std::uint32_t refCount;
    float components[4];
};

static_assert(sizeof(OutOfLineComponents) == 20);

OutOfLineComponents* Components(const Color& c) {
    return reinterpret_cast<OutOfLineComponents*>(c.m_colorAndFlags & ((1ULL << kFlagsShift) - 1));
}

bool SameColor(const Color& a, const Color& b, const char* function) {
    if (!IsOutOfLine(a) && !IsOutOfLine(b)) return a.m_colorAndFlags == b.m_colorAndFlags;
    if (!IsOutOfLine(a) || !IsOutOfLine(b) || (a.m_colorAndFlags >> kFlagsShift) != (b.m_colorAndFlags >> kFlagsShift)) return false;
    OutOfLineComponents first{};
    OutOfLineComponents second{};
    if (!GuestCopyIn_nid_no_patch(&first, Components(a), sizeof(first))) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    if (!GuestCopyIn_nid_no_patch(&second, Components(b), sizeof(second))) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    const auto same = [](float x, float y) { return x == y || (std::isnan(x) && std::isnan(y)); };
    return std::equal(std::begin(first.components), std::end(first.components), std::begin(second.components), same);
}

void RequireWritableRefCount(const Color& c, const char* function) {
    if (IsOutOfLine(c) && !IsGuestWritable(&Components(c)->refCount, sizeof(std::uint32_t))) {
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    }
}

void Ref(const Color& c) {
    if (IsOutOfLine(c)) std::atomic_ref(Components(c)->refCount).fetch_add(1);
}

void Deref(const Color& c) {
    if (IsOutOfLine(c) && std::atomic_ref(Components(c)->refCount).fetch_sub(1) == 1) _ZN3WTF8fastFreeEPv(Components(c));
}

void CopyConstruct(Color* self, const Color& other, const char* function) {
    Color source{};
    if (!GuestCopyIn_nid_no_patch(&source, &other, sizeof(source))) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    RequireWritableRefCount(source, function);
    StoreColor(self, source, function);
    Ref(source);
}

void MoveConstruct(Color* self, Color& other, const char* function) {
    Color source{};
    if (!GuestCopyIn_nid_no_patch(&source, &other, sizeof(source))) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    if (!IsGuestWritable(&other, sizeof(other))) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    StoreColor(self, source, function);
    StoreColor(&other, Color{}, function);
}

struct UnderlyingColor {
    bool isInline;
    std::uint8_t colorSpace;
    ColorComponentArray components;
};

UnderlyingColor Underlying(const Color* self, const char* function) {
    Color color{};
    if (!GuestCopyIn_nid_no_patch(&color, self, sizeof(color))) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    if (!IsOutOfLine(color)) {
        return {true, static_cast<std::uint8_t>(kColorSpaceSRGB >> kColorSpaceShift), {Red(color) / 255.0f, Green(color) / 255.0f, Blue(color) / 255.0f, Alpha(color) / 255.0f}};
    }
    OutOfLineComponents stored{};
    if (!GuestCopyIn_nid_no_patch(&stored, Components(color), sizeof(stored))) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    return {false, static_cast<std::uint8_t>(color.m_colorAndFlags >> kColorSpaceShift), std::to_array(stored.components)};
}

ColorComponentArray SRGBComponents(const UnderlyingColor& color, const char* function) {
    const auto srgb = ResolvedSRGB(color.colorSpace, color.components);
    if (!srgb) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    return *srgb;
}

std::uint8_t ByteFromFloat(float value) {
    if (std::isnan(value)) return 0;
    return static_cast<std::uint8_t>(std::clamp(std::llround(value * 255.0f), 0ll, 255ll));
}

Color ScaledSRGBA(const ColorComponentArray& c, float multiplier) {
    return MakeSRGBA(ByteFromFloat(multiplier * c[0]), ByteFromFloat(multiplier * c[1]), ByteFromFloat(multiplier * c[2]), ByteFromFloat(c[3]));
}

Color OutOfLineWithAlpha(const Color& color, float alpha, const char* function) {
    const UnderlyingColor source = Underlying(&color, function);
    auto* components = static_cast<OutOfLineComponents*>(_ZN3WTF10fastMallocEm(sizeof(OutOfLineComponents)));
    *components = {1, {source.components[0], source.components[1], source.components[2], std::clamp(alpha, 0.0f, 1.0f)}};
    const std::uint64_t space = source.colorSpace < 20 ? static_cast<std::uint64_t>(source.colorSpace) << kColorSpaceShift : kColorSpaceSRGB;
    const std::uint64_t semanticFlag = color.m_colorAndFlags & (1ULL << kFlagsShift);
    return Color{reinterpret_cast<std::uintptr_t>(components) | space | kValidFlag | kOutOfLineFlag | semanticFlag};
}

}  // namespace
}  // namespace WebCore

extern "C" {
void APS5_VABI _ZN7WebCore5ColorC1EOS0_(WebCore::Color* self, WebCore::Color&& other) {
    WebCore::MoveConstruct(self, other, __func__);
}

void APS5_VABI _ZN7WebCore5ColorC2EOS0_(WebCore::Color* self, WebCore::Color&& other) {
    WebCore::MoveConstruct(self, other, __func__);
}

void APS5_VABI _ZN7WebCore5ColorC1ERKS0_(WebCore::Color* self, const WebCore::Color& other) {
    WebCore::CopyConstruct(self, other, __func__);
}

void APS5_VABI _ZN7WebCore5ColorC2ERKS0_(WebCore::Color* self, const WebCore::Color& other) {
    WebCore::CopyConstruct(self, other, __func__);
}

WebCore::Color* APS5_VABI _ZN7WebCore5ColoraSEOS0_(WebCore::Color* self, WebCore::Color&& other) {
    WebCore::Color target{};
    if (!GuestCopyIn_nid_no_patch(&target, self, sizeof(target))) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    WebCore::Color source{};
    if (!GuestCopyIn_nid_no_patch(&source, &other, sizeof(source))) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    if (WebCore::SameColor(target, source, __func__)) {
        return self;
    }
    if (!WebCore::IsGuestWritable(&other, sizeof(other))) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    WebCore::RequireWritableRefCount(target, __func__);
    WebCore::StoreColor(self, source, __func__);
    WebCore::StoreColor(&other, WebCore::Color{}, __func__);
    WebCore::Deref(target);
    return self;
}

WebCore::Color* APS5_VABI _ZN7WebCore5ColoraSERKS0_(WebCore::Color* self, const WebCore::Color& other) {
    WebCore::Color target{};
    if (!GuestCopyIn_nid_no_patch(&target, self, sizeof(target))) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    WebCore::Color source{};
    if (!GuestCopyIn_nid_no_patch(&source, &other, sizeof(source))) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    if (WebCore::SameColor(target, source, __func__)) {
        return self;
    }
    WebCore::RequireWritableRefCount(target, __func__);
    WebCore::RequireWritableRefCount(source, __func__);
    WebCore::StoreColor(self, source, __func__);
    WebCore::Ref(source);
    WebCore::Deref(target);
    return self;
}

WebCore::Color* APS5_VABI _ZNK7WebCore5Color14colorWithAlphaEf(WebCore::Color* result, const WebCore::Color* self, float alpha) {
    WebCore::Color color{};
    if (!GuestCopyIn_nid_no_patch(&color, self, sizeof(color))) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    if (WebCore::IsOutOfLine(color)) {
        const WebCore::Color value = WebCore::OutOfLineWithAlpha(color, alpha, __func__);
        try {
            return WebCore::StoreColor(result, value, __func__);
        } catch (...) {
            WebCore::Deref(value);
            throw;
        }
    }
    std::uint8_t a = static_cast<std::uint8_t>(std::clamp(static_cast<long>(std::lround(alpha * 255.0f)), 0l, 255l));
    std::uint64_t semanticFlag = color.m_colorAndFlags & (1ULL << WebCore::kFlagsShift);
    return WebCore::StoreColor(result, WebCore::MakeSRGBA(WebCore::Red(color), WebCore::Green(color), WebCore::Blue(color), a, semanticFlag), __func__);
}

WebCore::Color* APS5_VABI _ZNK7WebCore5Color8darkenedEv(WebCore::Color* result, const WebCore::Color* self) {
    const auto color = WebCore::Underlying(self, __func__);
    if (color.isInline && color.components == WebCore::ColorComponentArray{1.0f, 1.0f, 1.0f, 1.0f}) {
        return WebCore::StoreColor(result, WebCore::MakeSRGBA(171, 171, 171, 255), __func__);
    }
    const auto srgb = WebCore::SRGBComponents(color, __func__);
    const float v = std::max({srgb[0], srgb[1], srgb[2]});
    const float multiplier = std::max(0.0f, (v - 0.33f) / v);
    return WebCore::StoreColor(result, WebCore::ScaledSRGBA(srgb, multiplier), __func__);
}

WebCore::Color* APS5_VABI _ZNK7WebCore5Color9lightenedEv(WebCore::Color* result, const WebCore::Color* self) {
    const auto color = WebCore::Underlying(self, __func__);
    if (color.isInline && color.components == WebCore::ColorComponentArray{0.0f, 0.0f, 0.0f, 1.0f}) {
        return WebCore::StoreColor(result, WebCore::MakeSRGBA(84, 84, 84, 255), __func__);
    }
    const auto srgb = WebCore::SRGBComponents(color, __func__);
    const float v = std::max({srgb[0], srgb[1], srgb[2]});
    if (v == 0.0f) {
        return WebCore::StoreColor(result, WebCore::MakeSRGBA(84, 84, 84, WebCore::ByteFromFloat(color.components[3])), __func__);
    }
    const float multiplier = std::min(1.0f, v + 0.33f) / v;
    return WebCore::StoreColor(result, WebCore::ScaledSRGBA(srgb, multiplier), __func__);
}

double APS5_VABI _ZNK7WebCore5Color9lightnessEv(const WebCore::Color* self) {
    const auto srgb = WebCore::SRGBComponents(WebCore::Underlying(self, __func__), __func__);
    const auto [minimum, maximum] = std::minmax({srgb[0], srgb[1], srgb[2]});
    return 0.5 * static_cast<double>(maximum + minimum);
}

double APS5_VABI _ZNK7WebCore5Color9luminanceEv(const WebCore::Color* self) {
    const auto color = WebCore::Underlying(self, __func__);
    return WebCore::RelativeLuminance(color.colorSpace, color.components);
}

}
