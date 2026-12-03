#include "prx/libSceNKWebKit/include/CSSNumericExports.hpp"
#include "prx/libSceNKWebKit/include/DOMExceptionExports.hpp"

#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <array>
#include <limits>
#include <string_view>

namespace {

std::uint8_t APS5_VABI Degrees(const void*) { return 11; }

double APS5_VABI CalculatedNumber(const void*, std::uint8_t unit) {
    return unit == 11 ? -25.0 : 99.0;
}

bool IsInvalidAccessError(std::int32_t code) {
    const auto& description = _ZN7WebCore12DOMException11descriptionENS_13ExceptionCodeE(code);
    return description.name && std::string_view(description.name) == "InvalidAccessError" &&
        description.legacyCode == 15;
}

}  // namespace

int main() {
    const std::array<std::uint8_t, 9> categories{1, 11, 2, 114, 115, 11, 11, 11, 0};
    struct {
        decltype(&Degrees) first[4]{};
        decltype(&CalculatedNumber) number{&CalculatedNumber};
        decltype(&Degrees) middle[3]{};
        decltype(&Degrees) unit{&Degrees};
    } vtable;
    struct { const void* vtable; unsigned refs; std::uint8_t category; } expression{&vtable, 1, 0};
    struct { unsigned refs, flags; const void* expression; bool clamp; } calc{2, 0, &expression, true};
    struct { unsigned refs, flags; const void* calc; } value{2, 0, &calc};
    for (unsigned unit = 0; unit < 128; ++unit) {
        value.flags = unit | 0x180;
        if (unit == 113) {
            for (std::uint8_t i = 0; i < categories.size(); ++i) {
                expression.category = i;
                if (_ZNK7WebCore17CSSPrimitiveValue13primitiveTypeEv(&value) != categories[i])
                    return 1;
            }
        } else {
            unsigned expected = unit;
            if (unit == 116) expected = 19;
            if (unit == 117 || unit == 118) expected = 21;
            if (_ZNK7WebCore17CSSPrimitiveValue13primitiveTypeEv(&value) != expected)
                return 2;
        }
    }
    struct { unsigned refs, flags; double number; } length{2, 8, 2.5};
    NKWebKit::CSSAbi::FloatResult result{};
    auto convert = [&](unsigned unit) {
        return _ZNK7WebCore17CSSPrimitiveValue13getFloatValueENS_11CSSUnitTypeE(&result, &length, unit) == &result && result.hasValue;
    };
    if (!convert(5) || result.value != 240 || !convert(18) || result.value != 2.5f)
        return 3;
    if (convert(14) || !IsInvalidAccessError(result.error.code) || result.error.message)
        return 4;
    length.flags = 2;
    if (convert(1) || !convert(2) || result.value != 2.5f)
        return 5;
    value.flags = 113;
    expression.category = 5;
    _ZNK7WebCore17CSSPrimitiveValue13getFloatValueENS_11CSSUnitTypeE(&result, &value, 11);
    if (!result.hasValue || result.value != 0)
        return 6;
    calc.clamp = false;
    _ZNK7WebCore17CSSPrimitiveValue13getFloatValueENS_11CSSUnitTypeE(&result, &value, 11);
    if (!result.hasValue || result.value != -25)
        return 7;
    length.number = std::numeric_limits<double>::infinity();
    if (!convert(2) || result.value != std::numeric_limits<float>::max())
        return 8;
    NKWebKit::WtfAbi::StringImpl text{};
    text.refCount = 2;
    struct { unsigned refs, flags; const void* field; } stringValue{2, 0, &text};
    NKWebKit::CSSAbi::StringResult stringResult{};
    NKWebKit::WtfAbi::String familyName;
    familyName.impl = &text;
    for (unsigned unit : {19u, 20u, 22u, 116u}) {
        stringValue.flags = unit;
        stringValue.field = unit == 116 ? static_cast<const void*>(&familyName) : &text;
        if (_ZNK7WebCore17CSSPrimitiveValue14getStringValueEv(&stringResult, &stringValue) != &stringResult
            || !stringResult.hasValue || stringResult.value != &text || text.refCount != 4)
            return 9;
        NKWebKit::WtfAbi::Release(stringResult.value);
    }
    familyName.impl = nullptr;
    stringValue.flags = 1;
    _ZNK7WebCore17CSSPrimitiveValue14getStringValueEv(&stringResult, &stringValue);
    if (stringResult.hasValue || !IsInvalidAccessError(stringResult.error.code) || stringResult.error.message || text.refCount != 2)
        return 10;
    stringValue.flags = 19;
    stringValue.field = nullptr;
    _ZNK7WebCore17CSSPrimitiveValue14getStringValueEv(&stringResult, &stringValue);
    if (!stringResult.hasValue || stringResult.value)
        return 11;
    struct { unsigned refs, flags; unsigned id; } named{2, 0, 0};
    auto matches = [&](unsigned unit, unsigned id, std::string_view expected) {
        named.flags = unit;
        named.id = id;
        _ZNK7WebCore17CSSPrimitiveValue14getStringValueEv(&stringResult, &named);
        auto* string = stringResult.value;
        const bool valid = stringResult.hasValue && (expected.empty() ? !string : string &&
            std::string_view(static_cast<const char*>(string->data), string->length) == expected);
        NKWebKit::WtfAbi::Release(string);
        return valid;
    };
    if (!matches(117, 1, "") || !matches(117, 2, "color") || !matches(117, 340, "width")
        || !matches(117, 437, "-webkit-user-select") || !matches(117, 438, ""))
        return 12;
    if (!matches(118, 1, "inherit") || !matches(118, 305, "text")
        || !matches(118, 929, "non-scaling-stroke") || !matches(118, 930, "") || !matches(118, ~0u, ""))
        return 13;
    named.id = 0;
    _ZNK7WebCore17CSSPrimitiveValue14getStringValueEv(&stringResult, &named);
    if (!stringResult.hasValue || stringResult.value != NKWebKit::WtfAbi::EmptyStringImpl())
        return 14;
    NKWebKit::WtfAbi::Release(stringResult.value);
}
