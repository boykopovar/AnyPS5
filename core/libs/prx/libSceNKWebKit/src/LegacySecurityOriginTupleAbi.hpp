#pragma once

#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace NKWebKit::WebCoreAbi {

struct LegacyOriginPort {
    bool engaged;
    std::uint16_t value;
};

struct LegacySecurityOriginTuple {
    WtfAbi::StringImpl* protocol;
    WtfAbi::StringImpl* host;
    LegacyOriginPort port;
};

struct LegacyOptionalSecurityOriginTuple {
    bool engaged;
    LegacySecurityOriginTuple value;
};

struct OriginPort613 {
    std::uint16_t value;
    bool engaged;
};

struct SecurityOriginTuple613 {
    WtfAbi::StringImpl* protocol;
    WtfAbi::StringImpl* host;
    OriginPort613 port;
};

struct OptionalSecurityOriginTuple613 {
    SecurityOriginTuple613 value;
    bool engaged;
};

static_assert(sizeof(LegacyOriginPort) == 4);
static_assert(offsetof(LegacyOriginPort, value) == 2);
static_assert(sizeof(LegacySecurityOriginTuple) == 24);
static_assert(offsetof(LegacySecurityOriginTuple, host) == 8);
static_assert(offsetof(LegacySecurityOriginTuple, port) == 16);
static_assert(sizeof(LegacyOptionalSecurityOriginTuple) == 32);
static_assert(offsetof(LegacyOptionalSecurityOriginTuple, value) == 8);
static_assert(std::is_trivially_copyable_v<LegacyOptionalSecurityOriginTuple>);
static_assert(sizeof(OriginPort613) == 4);
static_assert(offsetof(OriginPort613, engaged) == 2);
static_assert(sizeof(SecurityOriginTuple613) == 24);
static_assert(offsetof(SecurityOriginTuple613, host) == 8);
static_assert(offsetof(SecurityOriginTuple613, port) == 16);
static_assert(sizeof(OptionalSecurityOriginTuple613) == 32);
static_assert(offsetof(OptionalSecurityOriginTuple613, engaged) == 24);
static_assert(std::is_trivially_copyable_v<OptionalSecurityOriginTuple613>);

}  // namespace NKWebKit::WebCoreAbi
