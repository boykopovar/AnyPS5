#pragma once

#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

namespace NKWebKit::WtfAbi {

struct CaseInsensitiveStringSet {
    StringImpl** table;
};

static_assert(sizeof(CaseInsensitiveStringSet) == 8);
static_assert(alignof(CaseInsensitiveStringSet) == 8);

}  // namespace NKWebKit::WtfAbi

namespace NKWebKit::WebCoreAbi {

const WtfAbi::CaseInsensitiveStringSet& PdfMimeTypeSet();
const WtfAbi::CaseInsensitiveStringSet& SupportedImageMimeTypeSet();
const WtfAbi::CaseInsensitiveStringSet& UnsupportedTextMimeTypeSet();

}  // namespace NKWebKit::WebCoreAbi
