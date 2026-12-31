#pragma once

#include "prx/libSceNKWebKit/src/HttpResponse.hpp"

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace NKWebKit {

struct DataFile {
    HttpResponse response;
    std::vector<std::uint8_t> bytes;
};

std::optional<DataFile> ReadDataAddress(std::string_view address);

}  // namespace NKWebKit
