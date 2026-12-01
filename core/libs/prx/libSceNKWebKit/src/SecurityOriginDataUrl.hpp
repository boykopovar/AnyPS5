#pragma once

#include "prx/libSceNKWebKit/src/SecurityOriginAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

namespace NKWebKit::WebCoreAbi {

WtfAbi::String SecurityOriginDataFileSystemPath(const SecurityOriginData& data);

}  // namespace NKWebKit::WebCoreAbi
