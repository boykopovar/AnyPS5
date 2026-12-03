#pragma once

#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"
#include "prx/libSceNKWebKit/src/HttpHeaderMapAbi.hpp"

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace NKWebKit::WebCoreAbi {

struct StringSlot {
    WtfAbi::StringImpl* impl;
};

using ResponseHeaderStorage = HttpAbi::HTTPHeaderMap;

struct ResponseOptionalTime {
    bool hasValue{};
    double seconds{};

    ResponseOptionalTime() = default;
    ResponseOptionalTime(bool engaged, double value) : hasValue(engaged), seconds(value) {}
    ResponseOptionalTime(const ResponseOptionalTime& other) : hasValue(other.hasValue), seconds(other.seconds) {}
    ResponseOptionalTime(ResponseOptionalTime&& other) noexcept : ResponseOptionalTime(other) {}
};

enum class ResponseType : std::uint8_t { Basic, Cors, Default, Error, Opaque, Opaqueredirect };
enum class ResponseTainting : std::uint8_t { Basic, Cors, Opaque, Opaqueredirect };
enum class ResponseSource : std::uint8_t {
    Unknown, Network, DiskCache, DiskCacheAfterValidation, MemoryCache,
    MemoryCacheAfterValidation, ServiceWorker, ApplicationCache, DOMCache, InspectorOverride
};
enum class ResponseSanitizationType { Redirection, RemoveCookies, CrossOriginSafe };
enum ResponseInitLevel { Uninitialized, CommonFieldsOnly, AllFields };

inline constexpr std::uint8_t responseNullMask = 0x01;
inline constexpr unsigned responseTaintingShift = 0;
inline constexpr std::uint8_t responseTaintingMask = 0x03;
inline constexpr unsigned responseSourceShift = 2;
inline constexpr std::uint8_t responseSourceMask = 0x0f;
inline constexpr unsigned responseTypeShift = 0;
inline constexpr std::uint8_t responseTypeMask = 0x07;

struct ResourceResponseBase {
    WtfAbi::URL url;
    StringSlot mimeType;
    long long expectedContentLength;
    StringSlot textEncodingName;
    StringSlot httpStatusText;
    StringSlot httpVersion;
    ResponseHeaderStorage httpHeaderFields;
};

static_assert(sizeof(StringSlot) == 8);
static_assert(sizeof(ResponseHeaderStorage) == 32);
static_assert(sizeof(ResponseOptionalTime) == 16);
static_assert(offsetof(ResponseOptionalTime, hasValue) == 0);
static_assert(offsetof(ResponseOptionalTime, seconds) == 8);
static_assert(!std::is_trivially_copy_constructible_v<ResponseOptionalTime>);
static_assert(!std::is_trivially_move_constructible_v<ResponseOptionalTime>);
static_assert(std::is_trivially_destructible_v<ResponseOptionalTime>);
static_assert(offsetof(ResourceResponseBase, url) == 0);
static_assert(offsetof(ResourceResponseBase, mimeType) == 40);
static_assert(offsetof(ResourceResponseBase, expectedContentLength) == 48);
static_assert(offsetof(ResourceResponseBase, textEncodingName) == 56);
static_assert(offsetof(ResourceResponseBase, httpStatusText) == 64);
static_assert(offsetof(ResourceResponseBase, httpVersion) == 72);
static_assert(offsetof(ResourceResponseBase, httpHeaderFields) == 80);

}
