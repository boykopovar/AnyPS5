#pragma once

#include <string>

namespace NKWebKit {

bool IsGuestDevice(const std::string& path);
bool StaysInGuestFolder(const std::string& path);

}  // namespace NKWebKit
