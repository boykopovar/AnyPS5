#pragma once

#include "prx/libSceNKWebKit/src/CacheControlAbi.hpp"
#include "prx/libSceNKWebKit/src/ParsedContentRangeAbi.hpp"
#include "prx/libSceNKWebKit/src/ResourceResponseAbi.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <type_traits>

namespace NKWebKit::WebCoreAbi {

struct ResourceResponseStatusLayout {
    static constexpr double emptyTime = std::numeric_limits<double>::quiet_NaN();

    struct Vector {
        void* buffer;
        std::uint32_t capacity;
        std::uint32_t size;
    };

    struct CertificateInfo {
        int verificationError;
        Vector certificateChain;
        Vector privateKey;
        WtfAbi::StringImpl* privateKeyPassword;
    };

    struct OptionalCertificateInfo {
        CertificateInfo value;
        bool hasValue;
    };

    ResourceResponseBase head;
    void* networkLoadMetrics;
    OptionalCertificateInfo certificateInfo;
    short httpStatusCode;
    std::uint8_t stateBits{responseNullMask};
    double age = emptyTime;
    double date = emptyTime;
    double expires = emptyTime;
    double lastModified = emptyTime;
    ParsedContentRange contentRange{0, 0, ParsedContentRange::invalidLength};
    HttpAbi::CacheControlDirectives cacheControlDirectives{};
    std::uint8_t parseBits{};
    std::uint8_t taintingSourceBits{};
    std::uint8_t typeBits{static_cast<std::uint8_t>(ResponseType::Default)};
};

static_assert(sizeof(ResourceResponseBase) == 112);
static_assert(sizeof(ResourceResponseStatusLayout::Vector) == 16);
static_assert(sizeof(ResourceResponseStatusLayout::CertificateInfo) == 48);
static_assert(offsetof(ResourceResponseStatusLayout::CertificateInfo, verificationError) == 0);
static_assert(offsetof(ResourceResponseStatusLayout::CertificateInfo, certificateChain) == 8);
static_assert(offsetof(ResourceResponseStatusLayout::CertificateInfo, privateKey) == 24);
static_assert(offsetof(ResourceResponseStatusLayout::CertificateInfo, privateKeyPassword) == 40);
static_assert(sizeof(ResourceResponseStatusLayout::OptionalCertificateInfo) == 56);
static_assert(offsetof(ResourceResponseStatusLayout::OptionalCertificateInfo, hasValue) == 48);
static_assert(offsetof(ResourceResponseStatusLayout, head) == 0);
static_assert(offsetof(ResourceResponseStatusLayout, networkLoadMetrics) == 112);
static_assert(offsetof(ResourceResponseStatusLayout, certificateInfo) == 120);
static_assert(offsetof(ResourceResponseStatusLayout, httpStatusCode) == 176);
static_assert(offsetof(ResourceResponseStatusLayout, stateBits) == 178);
static_assert(offsetof(ResourceResponseStatusLayout, age) == 184);
static_assert(offsetof(ResourceResponseStatusLayout, date) == 192);
static_assert(offsetof(ResourceResponseStatusLayout, expires) == 200);
static_assert(offsetof(ResourceResponseStatusLayout, lastModified) == 208);
static_assert(offsetof(ResourceResponseStatusLayout, contentRange) == 216);
static_assert(offsetof(ResourceResponseStatusLayout, cacheControlDirectives) == 240);
static_assert(offsetof(ResourceResponseStatusLayout, parseBits) == 272);
static_assert(offsetof(ResourceResponseStatusLayout, taintingSourceBits) == 273);
static_assert(offsetof(ResourceResponseStatusLayout, typeBits) == 274);
static_assert(std::is_standard_layout_v<ResourceResponseStatusLayout>);
static_assert(sizeof(ResourceResponseStatusLayout) == 280);
static_assert(alignof(ResourceResponseStatusLayout) == 8);

}  // namespace NKWebKit::WebCoreAbi
