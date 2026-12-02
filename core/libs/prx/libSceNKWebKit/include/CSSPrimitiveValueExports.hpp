#pragma once

#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/src/MediaTypes.hpp"

namespace WebCore {

struct CSSMutationError {
    Exception error;
    bool hasValue;
};

static_assert(sizeof(CSSMutationError) == 24 && offsetof(CSSMutationError, hasValue) == 16);
static_assert(!std::is_trivially_destructible_v<CSSMutationError>);

}  // namespace WebCore

extern "C" {

WebCore::CSSMutationError APS5_VABI _ZN7WebCore17CSSPrimitiveValue13setFloatValueENS_11CSSUnitTypeEd(const void*, std::uint8_t, double);
WebCore::CSSMutationError APS5_VABI _ZN7WebCore17CSSPrimitiveValue14setStringValueENS_11CSSUnitTypeERKN3WTF6StringE(const void*, std::uint8_t, const NKWebKit::WtfAbi::String&);

}
