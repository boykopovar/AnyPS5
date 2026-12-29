#pragma once

#include <string_view>

namespace NKWebKit::HttpAbi {

bool IsCrossOriginSafeRange(std::u16string_view value);

}  // namespace NKWebKit::HttpAbi
