#pragma once

#include "prx/libSceNKWebKit/src/LoadError.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace NKWebKit {

struct LocalFile {
    std::vector<std::uint8_t> bytes;
    std::optional<LoadError> error;
};

bool IsLocalFile(const WtfAbi::URL& url);
std::optional<std::string> PathOfLocalFile(const WtfAbi::URL& url);
std::string MimeTypeOfLocalFile(const WtfAbi::URL& url);
LocalFile ReadLocalFile(const WtfAbi::URL& url, const char* caller);

}  // namespace NKWebKit
