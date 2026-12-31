#pragma once

#include "prx/libSceNKWebKit/src/FormDataAbi.hpp"

#include <cstdint>
#include <optional>

namespace NKWebKit {

void AppendFileRange(WebCoreAbi::FormData& formData, WtfAbi::StringImpl* filename, std::int64_t start, std::int64_t length, std::optional<double> expectedModificationTime);

}  // namespace NKWebKit
