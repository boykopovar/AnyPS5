#include "prx/libSceNKWebKit/include/CSSPrimitiveValueExports.hpp"

#include <array>
#include <limits>

int main() {
    const std::array<unsigned char, 3> original{0x12, 0x34, 0x56};
    auto receiver = original;
    NKWebKit::WtfAbi::String text;
    for (unsigned unit = 0; unit <= 255; ++unit) {
        auto numberResult = _ZN7WebCore17CSSPrimitiveValue13setFloatValueENS_11CSSUnitTypeEd(receiver.data(), unit, std::numeric_limits<double>::quiet_NaN());
        auto textResult = _ZN7WebCore17CSSPrimitiveValue14setStringValueENS_11CSSUnitTypeERKN3WTF6StringE(receiver.data(), unit, text);
        for (auto result : {&numberResult, &textResult}) {
            if (result->hasValue || result->error.m_code != 4 || result->error.m_message.impl)
                return 1;
        }
    }
    return receiver == original && !text.impl ? 0 : 1;
}
