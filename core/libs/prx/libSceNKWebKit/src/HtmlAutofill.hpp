#pragma once

#include "prx/libSceNKWebKit/src/HtmlElementAbi.hpp"

namespace NKWebKit::Dom {

WebCoreAbi::AutofillData AutofillDataFor(const WtfAbi::StringImpl* autocomplete, bool isHidden, bool isFormOff);

}
