#pragma once

#include "prx/libSceNKWebKit/src/GuestValue.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/WebCoreTypes.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>
#include <utility>

namespace WebCore {

struct FloatSize613 {
    bool hasIntrinsicWidth{false};
    bool hasIntrinsicHeight{false};
    std::uint16_t padding{0};
    float m_width{0.0f};
    float m_height{0.0f};

    constexpr FloatSize613() = default;
    constexpr FloatSize613(float width, float height) : m_width(width), m_height(height) {}
    constexpr explicit operator FloatSize() const { return {m_width, m_height}; }

    float aspectRatio() const {
        return m_width / m_height;
    }
};

struct FloatRect613 {
    FloatPoint m_location;
    FloatSize613 m_size;

    constexpr explicit operator FloatRect() const { return {m_location, static_cast<FloatSize>(m_size)}; }

    float x() const { return m_location.m_x; }
    float y() const { return m_location.m_y; }
    float width() const { return m_size.m_width; }
    float height() const { return m_size.m_height; }
    FloatSize613 size() const { return m_size; }

    void inflateX(float dx) {
        m_location.m_x -= dx;
        m_size.m_width = m_size.m_width + dx + dx;
    }

    void inflateY(float dy) {
        m_location.m_y -= dy;
        m_size.m_height = m_size.m_height + dy + dy;
    }
};

struct FloatRoundedRect613 {
    struct Radii {
        FloatSize613 m_topLeft;
        FloatSize613 m_topRight;
        FloatSize613 m_bottomLeft;
        FloatSize613 m_bottomRight;

        constexpr explicit operator FloatRoundedRect::Radii() const {
            return {static_cast<FloatSize>(m_topLeft), static_cast<FloatSize>(m_topRight),
                    static_cast<FloatSize>(m_bottomLeft), static_cast<FloatSize>(m_bottomRight)};
        }
    };
    FloatRect613 m_rect;
    Radii m_radii;

    constexpr explicit operator FloatRoundedRect() const {
        return {static_cast<FloatRect>(m_rect), static_cast<FloatRoundedRect::Radii>(m_radii)};
    }
};

using ViewportAttributes610 = ViewportAttributesOf<FloatSize, ViewportFit613>;
using ViewportAttributes613 = ViewportAttributesOf<FloatSize613, ViewportFit613>;

static_assert(sizeof(FloatSize613) == 12);
static_assert(offsetof(FloatSize613, hasIntrinsicHeight) == 1);
static_assert(offsetof(FloatSize613, m_width) == 4);
static_assert(offsetof(FloatSize613, m_height) == 8);
static_assert(std::is_trivially_copyable_v<FloatSize613>);
static_assert(sizeof(FloatRect613) == 20);
static_assert(offsetof(FloatRect613, m_size) == 8);
static_assert(std::is_trivially_copyable_v<FloatRect613>);
static_assert(sizeof(FloatRoundedRect613) == 68);
static_assert(offsetof(FloatRoundedRect613, m_radii) == 20);
static_assert(std::is_trivially_copyable_v<FloatRoundedRect613>);
static_assert(sizeof(ViewportAttributes610) == 36);
static_assert(offsetof(ViewportAttributes610, viewportFit) == 32);
static_assert(sizeof(ViewportAttributes613) == 40);
static_assert(offsetof(ViewportAttributes613, initialScale) == 12);
static_assert(offsetof(ViewportAttributes613, viewportFit) == 36);

constexpr FloatSize613 ToFloats613(const FloatSize& size) {
    return {size.m_width, size.m_height};
}

constexpr FloatRect613 ToFloats613(const FloatRect& rect) {
    return {rect.m_location, ToFloats613(rect.m_size)};
}

constexpr FloatRoundedRect613::Radii ToFloats613(const FloatRoundedRect::Radii& radii) {
    return {ToFloats613(radii.m_topLeft), ToFloats613(radii.m_topRight), ToFloats613(radii.m_bottomLeft), ToFloats613(radii.m_bottomRight)};
}

constexpr FloatRoundedRect613 ToFloats613(const FloatRoundedRect& rect) {
    return {ToFloats613(rect.m_rect), ToFloats613(rect.m_radii)};
}

template<typename TFloats>
using Floats613 = decltype(ToFloats613(std::declval<const TFloats&>()));

inline bool ProgramUsesFloats613() {
    return NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V613;
}

template<typename TFloats>
Floats613<TFloats> ReadProgramFloats(const TFloats& source) {
    if (!ProgramUsesFloats613()) return ToFloats613(source);
    Floats613<TFloats> value;
    std::memcpy(static_cast<void*>(&value), static_cast<const void*>(&source), sizeof(value));
    return value;
}

template<typename TFloats>
Floats613<TFloats> LoadProgramFloats(const TFloats* source, const char* function) {
    if (!ProgramUsesFloats613()) return ToFloats613(NKWebKit::LoadGuest(source, function));
    return NKWebKit::LoadGuest(reinterpret_cast<const Floats613<TFloats>*>(source), function);
}

template<typename TFloats>
void StoreProgramFloats(TFloats* destination, const Floats613<TFloats>& value, const char* function) {
    if (ProgramUsesFloats613()) NKWebKit::StoreGuest(reinterpret_cast<Floats613<TFloats>*>(destination), value, function);
    else NKWebKit::StoreGuest(destination, static_cast<TFloats>(value), function);
}

}  // namespace WebCore
