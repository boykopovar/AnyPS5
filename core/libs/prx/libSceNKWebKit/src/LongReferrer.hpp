#pragma once

#include "prx/libSceNKWebKit/include/WtfExports.hpp"

#include <optional>

namespace NKWebKit {

inline constexpr unsigned kMaxReferrerLength = 4096;

std::optional<WtfAbi::String> OriginOfLongReferrer_nid_no_patch(const WtfAbi::String& referrer);

}  // namespace NKWebKit
