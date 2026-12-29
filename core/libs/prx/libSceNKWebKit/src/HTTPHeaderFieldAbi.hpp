#pragma once

#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cstddef>
#include <type_traits>

namespace NKWebKit::WebCoreAbi {

struct HTTPHeaderField {
    WtfAbi::String name;
    WtfAbi::String value;
};

static_assert(sizeof(HTTPHeaderField) == 16);
static_assert(offsetof(HTTPHeaderField, name) == 0);
static_assert(offsetof(HTTPHeaderField, value) == 8);
static_assert(!std::is_trivially_destructible_v<HTTPHeaderField>);

}
