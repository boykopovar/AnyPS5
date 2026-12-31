#pragma once

#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

namespace NKWebKit::Dom {

WtfAbi::String AutofillValue(const WtfAbi::StringImpl* autocomplete, bool isHidden);

}
