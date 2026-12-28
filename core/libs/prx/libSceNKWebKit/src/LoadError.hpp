#pragma once

#include <cstdint>
#include <string>

namespace NKWebKit {

struct LoadError {
    std::u16string domain;
    std::int32_t code;
    std::u16string description;
    bool isCancellation = false;
};

}  // namespace NKWebKit
