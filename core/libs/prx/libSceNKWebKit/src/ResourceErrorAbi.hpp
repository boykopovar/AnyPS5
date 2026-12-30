#pragma once

#include <cstdint>

namespace NKWebKit::WebCoreAbi {

enum class ResourceErrorType : std::uint8_t { Null, General, AccessControl, Cancellation, Timeout };

}
