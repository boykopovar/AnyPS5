#pragma once

#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"
#include "prx/libSceNKWebKit/src/HttpHeaderMapAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfVector.hpp"
#include "prx/libSceNKWebKit/src/ParsedContentRangeAbi.hpp"
#include "prx/libSceNKWebKit/src/CacheControlAbi.hpp"

#include <cstddef>
#include <limits>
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

struct ResourceResponseBase {
    WtfAbi::URL url;
    StringSlot mimeType;
    long long expectedContentLength;
    StringSlot textEncodingName;
    StringSlot httpStatusText;
    StringSlot httpVersion;
    ResponseHeaderStorage httpHeaderFields;
};

struct ResponseCertificateInfo {
    int verificationError{0};
    WtfAbi::Vector<WtfAbi::Vector<unsigned char>> certificateChain;
    WtfAbi::Vector<unsigned char> privateKey;
    WtfAbi::String privateKeyPassword;
};

struct ResponseOptionalCertificateInfo {
    ResponseCertificateInfo value;
    bool engaged{false};
};

struct ResourceResponse {
    ResourceResponseBase head{};
    void* networkLoadMetrics{nullptr};
    ResponseOptionalCertificateInfo certificateInfo{};
    short httpStatusCode{0};
    unsigned char stateBits{1};
    double age{std::numeric_limits<double>::quiet_NaN()};
    double date{std::numeric_limits<double>::quiet_NaN()};
    double expires{std::numeric_limits<double>::quiet_NaN()};
    double lastModified{std::numeric_limits<double>::quiet_NaN()};
    ParsedContentRange contentRange{0, 0, ParsedContentRange::invalidLength};
    HttpAbi::CacheControlDirectives cacheControlDirectives{};
    unsigned char parsedBits{0};
    unsigned char taintBits{0};
    unsigned char typeBits{2};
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
static_assert(sizeof(ResourceResponseBase) == 112);
static_assert(sizeof(ResponseCertificateInfo) == 48);
static_assert(alignof(ResponseCertificateInfo) == 8);
static_assert(offsetof(ResponseCertificateInfo, verificationError) == 0);
static_assert(offsetof(ResponseCertificateInfo, certificateChain) == 8);
static_assert(offsetof(ResponseCertificateInfo, privateKey) == 24);
static_assert(offsetof(ResponseCertificateInfo, privateKeyPassword) == 40);
static_assert(sizeof(ResponseOptionalCertificateInfo) == 56);
static_assert(offsetof(ResponseOptionalCertificateInfo, value) == 0);
static_assert(offsetof(ResponseOptionalCertificateInfo, engaged) == 48);
static_assert(offsetof(ResourceResponse, head) == 0);
static_assert(offsetof(ResourceResponse, networkLoadMetrics) == 112);
static_assert(offsetof(ResourceResponse, certificateInfo) == 120);
static_assert(offsetof(ResourceResponse, httpStatusCode) == 176);
static_assert(offsetof(ResourceResponse, stateBits) == 178);
static_assert(offsetof(ResourceResponse, age) == 184);
static_assert(offsetof(ResourceResponse, date) == 192);
static_assert(offsetof(ResourceResponse, expires) == 200);
static_assert(offsetof(ResourceResponse, lastModified) == 208);
static_assert(offsetof(ResourceResponse, contentRange) == 216);
static_assert(offsetof(ResourceResponse, cacheControlDirectives) == 240);
static_assert(offsetof(ResourceResponse, parsedBits) == 272);
static_assert(offsetof(ResourceResponse, taintBits) == 273);
static_assert(offsetof(ResourceResponse, typeBits) == 274);
static_assert(sizeof(ResourceResponse) == 280);
static_assert(alignof(ResourceResponse) == 8);
static_assert(std::is_standard_layout_v<ResourceResponse>);

}
