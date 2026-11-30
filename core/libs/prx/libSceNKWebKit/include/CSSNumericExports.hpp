#pragma once

#include "prx/libc/include/general/VabiMacros.hpp"

#include <cstddef>
#include <cstdint>

namespace NKWebKit::WtfAbi { struct StringImpl; }

namespace NKWebKit::CSSAbi {

template<typename T>
struct ValueResult {
    union {
        T value;
        struct {
            std::int32_t code;
            void* message;
        } error;
    };
    bool hasValue;
};

using FloatResult = ValueResult<float>;
using StringResult = ValueResult<WtfAbi::StringImpl*>;

static_assert(sizeof(StringResult) == 24 && offsetof(StringResult, hasValue) == 16);
static_assert(sizeof(FloatResult) == 24 && offsetof(FloatResult, hasValue) == 16);

}  // namespace NKWebKit::CSSAbi

extern "C" {

std::uint8_t APS5_VABI _ZNK7WebCore17CSSPrimitiveValue13primitiveTypeEv(const void* self);
NKWebKit::CSSAbi::FloatResult* APS5_VABI _ZNK7WebCore17CSSPrimitiveValue13getFloatValueENS_11CSSUnitTypeE(NKWebKit::CSSAbi::FloatResult* result, const void* self, std::uint8_t unit);

NKWebKit::CSSAbi::StringResult* APS5_VABI _ZNK7WebCore17CSSPrimitiveValue14getStringValueEv(NKWebKit::CSSAbi::StringResult* result, const void* self);

}
