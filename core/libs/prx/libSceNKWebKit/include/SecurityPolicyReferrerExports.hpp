#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cstdint>

namespace NKWebKit::WebCoreAbi {

enum class ReferrerPolicy : std::uint8_t {
    EmptyString = 0,
    NoReferrer = 1,
    NoReferrerWhenDowngrade = 2,
    SameOrigin = 3,
    Origin = 4,
    StrictOrigin = 5,
    OriginWhenCrossOrigin = 6,
    StrictOriginWhenCrossOrigin = 7,
    UnsafeUrl = 8,
};

static_assert(sizeof(ReferrerPolicy) == 1);

}  // namespace NKWebKit::WebCoreAbi

extern "C" {

NKWebKit::WtfAbi::String APS5_VABI _ZN7WebCore14SecurityPolicy22generateReferrerHeaderENS_14ReferrerPolicyERKN3WTF3URLERKNS2_6StringE(
    NKWebKit::WebCoreAbi::ReferrerPolicy referrerPolicy,
    const NKWebKit::WtfAbi::URL* url,
    const NKWebKit::WtfAbi::String* referrer);

}
