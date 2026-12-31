#pragma once

#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace NKWebKit::WebCoreAbi {

enum class ContentSecurityPolicyHeaderType : bool {
    Report,
    Enforce,
};

struct ContentSecurityPolicyHeader {
    WtfAbi::String value;
    ContentSecurityPolicyHeaderType type;
};

struct ContentSecurityPolicyHeaderVector {
    ContentSecurityPolicyHeader* buffer;
    std::uint32_t capacity;
    std::uint32_t size;
};

struct ContentSecurityPolicyResponseHeaders {
    ContentSecurityPolicyHeaderVector headers;
    int httpStatusCode;
    bool emptyForMarkable;
};

static_assert(std::is_same_v<std::underlying_type_t<ContentSecurityPolicyHeaderType>, bool>);
static_assert(sizeof(ContentSecurityPolicyHeaderType) == 1);
static_assert(static_cast<unsigned>(ContentSecurityPolicyHeaderType::Report) == 0);
static_assert(static_cast<unsigned>(ContentSecurityPolicyHeaderType::Enforce) == 1);
static_assert(sizeof(ContentSecurityPolicyHeader) == 16);
static_assert(alignof(ContentSecurityPolicyHeader) == 8);
static_assert(offsetof(ContentSecurityPolicyHeader, value) == 0);
static_assert(offsetof(ContentSecurityPolicyHeader, type) == 8);
static_assert(sizeof(ContentSecurityPolicyHeaderVector) == 16);
static_assert(alignof(ContentSecurityPolicyHeaderVector) == 8);
static_assert(offsetof(ContentSecurityPolicyHeaderVector, buffer) == 0);
static_assert(offsetof(ContentSecurityPolicyHeaderVector, capacity) == 8);
static_assert(offsetof(ContentSecurityPolicyHeaderVector, size) == 12);
static_assert(sizeof(ContentSecurityPolicyResponseHeaders) == 24);
static_assert(alignof(ContentSecurityPolicyResponseHeaders) == 8);
static_assert(offsetof(ContentSecurityPolicyResponseHeaders, headers) == 0);
static_assert(offsetof(ContentSecurityPolicyResponseHeaders, httpStatusCode) == 16);
static_assert(offsetof(ContentSecurityPolicyResponseHeaders, emptyForMarkable) == 20);

}
