#pragma once

#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

namespace NKWebKit::WebCoreAbi {

struct RegistrableDomain {
    WtfAbi::String domain;
};

static_assert(sizeof(RegistrableDomain) == 8);

}  // namespace NKWebKit::WebCoreAbi
