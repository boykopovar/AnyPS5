#pragma once

#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cstdint>
#include <optional>
#include <string_view>

namespace NKWebKit {

enum class RequestReferrerPolicy : std::uint8_t {
    NoReferrer,
    NoReferrerWhenDowngrade,
    SameOrigin,
    Origin,
    StrictOrigin,
    OriginWhenCrossOrigin,
    StrictOriginWhenCrossOrigin,
    UnsafeUrl,
};

std::optional<RequestReferrerPolicy> RequestReferrerPolicyOf(std::string_view header);
WtfAbi::String ReferrerOfRequest(RequestReferrerPolicy policy, const WtfAbi::URL& target, const WtfAbi::String& referrer);

}  // namespace NKWebKit
