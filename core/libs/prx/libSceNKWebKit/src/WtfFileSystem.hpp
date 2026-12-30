#pragma once

#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"
#include "prx/libkernel/include/Api.hpp"

namespace NKWebKit::WtfAbi {

bool Status(const String& path, FileStat& status, bool followLinks);
int WriteOnce(int handle, const char* data, int length);

}  // namespace NKWebKit::WtfAbi
