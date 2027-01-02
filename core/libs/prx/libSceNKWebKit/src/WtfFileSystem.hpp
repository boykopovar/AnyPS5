#pragma once

#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"
#include "prx/libkernel/include/Api.hpp"

namespace NKWebKit::WtfAbi {

bool Status(const String& path, FileStat& status, bool followLinks);

}  // namespace NKWebKit::WtfAbi
