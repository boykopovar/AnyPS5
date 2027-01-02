// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/Length.h
/*
    Copyright (C) 1999 Lars Knoll (knoll@kde.org)
    Copyright (C) 2006, 2008, 2014 Apple Inc. All rights reserved.
    Copyright (C) 2011 Rik Cabanier (cabanier@adobe.com)
    Copyright (C) 2011 Adobe Systems Incorporated. All rights reserved.

    This library is free software; you can redistribute it and/or
    modify it under the terms of the GNU Library General Public
    License as published by the Free Software Foundation; either
    version 2 of the License, or (at your option) any later version.

    This library is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
    Library General Public License for more details.

    You should have received a copy of the GNU Library General Public License
    along with this library; see the file COPYING.LIB.  If not, write to
    the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
    Boston, MA 02110-1301, USA.
*/
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/calc/CalculationValue.h
/*
 * Copyright (C) 2011 Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */
#pragma once

#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/RegionExports.hpp"
#include "prx/libSceNKWebKit/src/FastAllocated.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/TransformationMatrixBlend.hpp"
#include "prx/libSceNKWebKit/src/WtfTextAbi.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <utility>

namespace NKWebKit::Lengths {

using WtfAbi::FastAllocated;
using WtfAbi::TextStream;

inline int ToInt(double value) {
    return value > -2147483649.0 && value < 2147483648.0 ? static_cast<int>(value) : std::numeric_limits<int>::min();
}

enum class CalcExpressionNodeType : std::uint8_t { Undefined, Number, Length, Operation, Negation, Inversion, BlendLength };

class CalcExpressionNode : public FastAllocated {
public:
    explicit CalcExpressionNode(CalcExpressionNodeType type) : m_type(type) {}
    APS5_VABI virtual ~CalcExpressionNode() noexcept(false) {}

    CalcExpressionNodeType Type() const { return m_type; }

    virtual float APS5_VABI Evaluate(float maxValue) const = 0;
    virtual bool APS5_VABI IsEqual(const CalcExpressionNode& other) const = 0;
    virtual void APS5_VABI Dump(TextStream& stream) const = 0;

private:
    CalcExpressionNodeType m_type;
};

enum class ValueRange : std::uint8_t { All, NonNegative };

class CalculationValue : public FastAllocated {
public:
    CalculationValue(std::unique_ptr<CalcExpressionNode> expression, ValueRange range)
        : m_expression(std::move(expression)), m_shouldClampToNonNegative(range == ValueRange::NonNegative) {}

    float Evaluate(float maxValue) const;
    const CalcExpressionNode& Expression() const { return *m_expression; }

    void Deref() {
        if (!--m_refCount) delete this;
    }

private:
    std::uint32_t m_refCount{1};
    std::unique_ptr<CalcExpressionNode> m_expression;
    bool m_shouldClampToNonNegative;
};

static_assert(sizeof(CalcExpressionNode) == 16);
static_assert(sizeof(CalculationValue) == 24);

unsigned AddCalculation(CalculationValue& value);
void RefCalculation(unsigned handle, const char* caller);
void DerefCalculation(unsigned handle, const char* caller);
CalculationValue& GetCalculation(unsigned handle, const char* caller);
float NonNanCalculatedValue(unsigned handle, float maxValue, const char* caller);

class Length {
public:
    using Type = WebCore::LengthType;

    Length() = default;
    explicit Length(Type type) : m_storage(type) {}
    Length(int value, Type type) : m_storage(value, type) {}
    Length(float value, Type type) : m_storage(value, type) {}
    explicit Length(std::unique_ptr<CalculationValue> value) : m_storage(Type::Calculated) {
        m_storage.m_calculationValueHandle = AddCalculation(*value);
        static_cast<void>(value.release());
    }
    Length(const Length& other) : m_storage(other.Copied()) {
        if (IsCalculated()) RefCalculation(m_storage.m_calculationValueHandle, __func__);
    }
    Length(Length&& other) : m_storage(other.Copied()) { other.Release(); }
    ~Length() noexcept(false) {
        if (IsCalculated()) DerefCalculation(m_storage.m_calculationValueHandle, __func__);
    }
    Length& operator=(Length other) {
        std::swap(m_storage, other.m_storage);
        return *this;
    }

    const WebCore::Length& Storage() const { return m_storage; }
    void Release() { m_storage.m_type = Type::Auto; }
    WebCore::Length Take() {
        const WebCore::Length taken = Copied();
        Release();
        return taken;
    }

    Type LengthType() const { return m_storage.m_type; }
    bool HasQuirk() const { return m_storage.m_hasQuirk; }
    float Value() const { return m_storage.m_isFloat ? m_storage.m_floatValue : static_cast<float>(m_storage.m_intValue); }
    CalculationValue& Calculation() const { return GetCalculation(m_storage.m_calculationValueHandle, __func__); }

    bool IsAuto() const { return LengthType() == Type::Auto; }
    bool IsPercent() const { return LengthType() == Type::Percent; }
    bool IsCalculated() const { return LengthType() == Type::Calculated; }
    bool IsUndefined() const { return LengthType() == Type::Undefined; }
    bool IsRelative() const { return LengthType() == Type::Relative; }
    bool IsIntrinsicOrAuto() const {
        return IsAuto() || LengthType() == Type::Intrinsic || LengthType() == Type::MinIntrinsic || LengthType() == Type::MinContent
            || LengthType() == Type::MaxContent || LengthType() == Type::FillAvailable || LengthType() == Type::FitContent;
    }
    bool IsZero() const {
        if (IsCalculated() || (IsAuto() && ProgramWebKitVersion() != WebKitVersion::V610)) return false;
        return m_storage.m_isFloat ? !m_storage.m_floatValue : !m_storage.m_intValue;
    }
    bool IsNegative() const {
        if (IsUndefined() || IsCalculated()) return false;
        return m_storage.m_isFloat ? m_storage.m_floatValue < 0 : m_storage.m_intValue < 0;
    }

    bool operator==(const Length& other) const {
        if (LengthType() != other.LengthType() || HasQuirk() != other.HasQuirk()) return false;
        if (IsUndefined()) return true;
        if (IsCalculated()) return Calculation().Expression().IsEqual(other.Calculation().Expression());
        return Value() == other.Value();
    }

private:
    WebCore::Length Copied() const {
        if (ProgramWebKitVersion() == WebKitVersion::V610) return m_storage;
        if (IsAuto() || IsUndefined() || LengthType() == Type::Content) return WebCore::Length(0, LengthType(), HasQuirk());
        WebCore::Length copy(m_storage.m_intValue, LengthType(), HasQuirk());
        copy.m_isFloat = !IsCalculated() && m_storage.m_isFloat;
        return copy;
    }

    WebCore::Length m_storage;
};

static_assert(sizeof(Length) == 8);

inline const Length& Owned(const WebCore::Length& length) {
    return reinterpret_cast<const Length&>(length);
}

float FloatValueForLength(const Length& length, float maximumValue);
void DumpLength(TextStream& stream, const Length& length);
Length BlendLength(const Length& from, const Length& to, const Transforms::BlendingContext& context);
Length BlendNonNegativeLength(const Length& from, const Length& to, const Transforms::BlendingContext& context);

void Write(TextStream& stream, const char* text);
void WriteNumber(TextStream& stream, double value);

}  // namespace NKWebKit::Lengths
