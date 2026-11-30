// https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WebCore/css/CSSPrimitiveValue.cpp
/*
 * (C) 1999-2003 Lars Knoll (knoll@kde.org)
 * Copyright (C) 2004, 2005, 2006, 2007, 2008, 2012, 2013 Apple Inc. All rights reserved.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 */

#include "prx/libSceNKWebKit/include/CSSNumericExports.hpp"

#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/CSSNameTables.hpp"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <numbers>
#include <map>
#include <mutex>
#include <stdexcept>

namespace {

constexpr std::uint32_t InvalidAccessError = 15;

enum Unit : std::uint8_t {
    Unknown = 0, Number = 1, Percentage = 2,
    Em = 3, Ex = 4, Px = 5, Cm = 6, Mm = 7, Inch = 8, Pt = 9, Pica = 10, Deg = 11, Rad = 12,
    Grad = 13, Ms = 14, Second = 15, Hz = 16, KHz = 17, GenericDimension = 18, Vw = 26, Dppx = 30,
    Dpi = 31, Dpcm = 32, QuarterMm = 34, RootLineHeight = 36, Turn = 107, Ch = 109, QuirkyEm = 120,
    String = 19, Uri = 20, Attribute = 22, Identifier = 21, Calc = 113,
    PercentNumber = 114, PercentLength = 115, FontFamily = 116, PropertyId = 117, ValueId = 118
};

enum class Category : std::uint8_t { Number, Length, Percent, PercentNumber, PercentLength, Angle, Time, Frequency, Other };

struct Expression;
struct ExpressionVtable {
    void (APS5_VABI* preceding[4])();
    double (APS5_VABI* doubleValue)(const Expression*, std::uint8_t);
    void (APS5_VABI* remaining[3])();
    std::uint8_t (APS5_VABI* primitiveType)(const Expression*);
};
struct Expression {
    const ExpressionVtable* vptr;
    unsigned references;
    Category category;
};
struct Calculation {
    unsigned references;
    unsigned flags;
    const Expression* expression;
    bool clampNegative;
};
struct Primitive {
    unsigned references;
    unsigned flags;
    union {
        const Calculation* calculation;
        double number;
        std::uint16_t propertyId;
        std::int32_t keywordId;
        NKWebKit::WtfAbi::StringImpl* text;
        const NKWebKit::WtfAbi::String* familyName;
    };
};

static_assert(offsetof(ExpressionVtable, primitiveType) == 64);
static_assert(offsetof(Expression, category) == 12);
static_assert(offsetof(Calculation, expression) == 8 && offsetof(Primitive, calculation) == 8);

enum class Dimension { Number, Percent, Length, Angle, Time, Frequency, Resolution, Other };

struct Conversion {
    Dimension dimension;
    double scale;
};

Conversion ConversionFor(std::uint8_t unit) {
    switch (unit) {
    case Number: return {Dimension::Number, 1};
    case Percentage: return {Dimension::Percent, 1};
    case Px: return {Dimension::Length, 1};
    case Cm: return {Dimension::Length, 96 / 2.54};
    case Mm: return {Dimension::Length, 96 / 25.4};
    case Inch: return {Dimension::Length, 96};
    case Pt: return {Dimension::Length, 96 / 72.0};
    case Pica: return {Dimension::Length, 16};
    case QuarterMm: return {Dimension::Length, 96 / 101.6};
    case Deg: return {Dimension::Angle, 1};
    case Rad: return {Dimension::Angle, 180 / std::numbers::pi};
    case Grad: return {Dimension::Angle, 0.9};
    case Turn: return {Dimension::Angle, 360};
    case Ms: return {Dimension::Time, 1};
    case Second: return {Dimension::Time, 1000};
    case Hz: return {Dimension::Frequency, 1};
    case KHz: return {Dimension::Frequency, 1000};
    case Dppx: return {Dimension::Resolution, 1};
    case Dpi: return {Dimension::Resolution, 1 / 96.0};
    case Dpcm: return {Dimension::Resolution, 2.54 / 96};
    default: return {Dimension::Other, 1};
    }
}

bool IsNumeric(std::uint8_t unit) {
    return (unit >= Number && unit <= GenericDimension) || (unit >= Vw && unit <= RootLineHeight)
        || (unit >= Turn && unit <= Ch) || (unit >= Calc && unit <= PercentLength) || unit == QuirkyEm;
}

bool HasCanonicalUnit(Dimension dimension) {
    return dimension == Dimension::Length || dimension == Dimension::Angle
        || dimension == Dimension::Time || dimension == Dimension::Frequency;
}

NKWebKit::WtfAbi::StringImpl* InternCSSName(std::string_view name) {
    using NKWebKit::WtfAbi::StringImpl;
    static std::map<std::string_view, StringImpl> strings;
    static std::mutex mutex;
    const std::lock_guard lock(mutex);
    auto [it, inserted] = strings.try_emplace(name, StringImpl{1, static_cast<unsigned>(name.size()), name.data(), 28});
    if (inserted)
        _ZNK3WTF10StringImpl12hashSlowCaseEv(&it->second);
    return &it->second;
}

template<std::size_t N>
NKWebKit::WtfAbi::StringImpl* NameForId(const std::string_view (&names)[N], int id, int first) {
    if (id < first || static_cast<std::size_t>(id - first) >= N)
        return nullptr;
    return InternCSSName(names[id - first]);
}

}  // namespace

extern "C" std::uint8_t APS5_VABI _ZNK7WebCore17CSSPrimitiveValue13primitiveTypeEv(const void* self) {
    if (!self)
        throw std::invalid_argument("CSSPrimitiveValue requires a receiver");
    const auto& value = *static_cast<const Primitive*>(self);
    const auto unit = static_cast<std::uint8_t>(value.flags & 127);
    switch (unit) {
    case FontFamily: return String;
    case PropertyId:
    case ValueId: return Identifier;
    case Calc: break;
    default: return unit;
    }
    if (!value.calculation || !value.calculation->expression)
        throw std::invalid_argument("CSS calc requires an expression");
    const auto& expression = *value.calculation->expression;
    switch (expression.category) {
    case Category::Number: return Number;
    case Category::Percent: return Percentage;
    case Category::PercentNumber: return PercentNumber;
    case Category::PercentLength: return PercentLength;
    case Category::Length:
    case Category::Angle:
    case Category::Time:
    case Category::Frequency:
        return expression.vptr->primitiveType(&expression);
    default: return Unknown;
    }
}

extern "C" NKWebKit::CSSAbi::FloatResult* APS5_VABI _ZNK7WebCore17CSSPrimitiveValue13getFloatValueENS_11CSSUnitTypeE(NKWebKit::CSSAbi::FloatResult* result, const void* self, std::uint8_t requested) {
    if (!self || !result)
        throw std::invalid_argument("CSSPrimitiveValue::getFloatValue requires a receiver and result");
    const auto& value = *static_cast<const Primitive*>(self);
    const auto unit = static_cast<std::uint8_t>(value.flags & 127);
    result->error = {InvalidAccessError, nullptr};
    result->hasValue = false;
    if (!IsNumeric(unit) || !IsNumeric(requested))
        return result;
    const auto type = _ZNK7WebCore17CSSPrimitiveValue13primitiveTypeEv(self);
    const auto source = ConversionFor(type);
    const auto target = ConversionFor(requested);
    const bool convert = requested != type && requested != GenericDimension;
    if (convert && source.dimension != target.dimension) {
        if (!(source.dimension == Dimension::Number && HasCanonicalUnit(target.dimension))
            && !(target.dimension == Dimension::Number && HasCanonicalUnit(source.dimension)))
            return result;
    }
    double number;
    if (unit == Calc) {
        const auto& expression = *value.calculation->expression;
        number = expression.vptr->doubleValue(&expression, expression.vptr->primitiveType(&expression));
        if (value.calculation->clampNegative && number < 0)
            number = 0;
    } else {
        number = value.number;
    }
    if (convert)
        number = number * source.scale / target.scale;
    constexpr double limit = std::numeric_limits<float>::max();
    result->value = static_cast<float>(std::clamp(number, -limit, limit));
    result->hasValue = true;
    return result;
}

extern "C" NKWebKit::CSSAbi::StringResult* APS5_VABI _ZNK7WebCore17CSSPrimitiveValue14getStringValueEv(NKWebKit::CSSAbi::StringResult* result, const void* self) {
    if (!self || !result)
        throw std::invalid_argument("CSSPrimitiveValue::getStringValue requires a receiver and result");
    const auto& primitive = *static_cast<const Primitive*>(self);
    switch (primitive.flags & 127) {
    case String:
    case Uri:
    case Attribute:
        result->value = primitive.text;
        break;
    case FontFamily:
        if (!primitive.familyName)
            throw std::invalid_argument("CSS font family requires a name");
        result->value = primitive.familyName->impl;
        break;
    case PropertyId:
        result->value = NameForId(NKWebKit::CSSAbi::PropertyNames, primitive.propertyId, 2);
        break;
    case ValueId:
        result->value = primitive.keywordId == 0 ? NKWebKit::WtfAbi::EmptyStringImpl()
            : NameForId(NKWebKit::CSSAbi::KeywordNames, primitive.keywordId, 1);
        break;
    default:
        result->error = {InvalidAccessError, nullptr};
        result->hasValue = false;
        return result;
    }
    if (result->value)
        result->value->refCount += 2;
    result->hasValue = true;
    return result;
}
