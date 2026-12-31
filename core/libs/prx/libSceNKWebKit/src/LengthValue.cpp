// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/Length.cpp
// Derived from https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/Length.cpp
/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller ( mueller@kde.org )
 * Copyright (C) 2003-2021 Apple Inc. All rights reserved.
 * Copyright (C) 2006 Andrew Wellington (proton@wiretapped.net)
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
 *
 */
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/calc/CalculationValue.cpp
/*
 * Copyright (C) 2011 Google Inc. All rights reserved.
 * Copyright (C) 2014 Apple Inc. All rights reserved.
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
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/calc/CalcExpressionBlendLength.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/calc/CalcExpressionLength.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/calc/CalcExpressionOperation.cpp
/*
 * Copyright (C) 2021 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/css/LengthFunctions.cpp
/*
    Copyright (C) 1999 Lars Knoll (knoll@kde.org)
    Copyright (C) 2006, 2008 Apple Inc. All rights reserved.
    Copyright (C) 2011 Rik Cabanier (cabanier@adobe.com)
    Copyright (C) 2011 Adobe Systems Incorporated. All rights reserved.
    Copyright (C) 2012 Motorola Mobility, Inc. All rights reserved.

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
#include "prx/libSceNKWebKit/include/LengthValueExports.hpp"

#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/GuestValue.hpp"
#include "prx/libSceNKWebKit/src/ProgramLength.hpp"
#include "prx/libSceNKWebKit/src/RequiredWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/WtfVector.hpp"

#include <cmath>
#include <iterator>
#include <type_traits>
#include <unordered_map>

namespace NKWebKit::Lengths {

namespace {

struct CalculationEntry {
    std::uint64_t referenceCountMinusOne{0};
    CalculationValue* value{nullptr};
};

struct CalculationMap {
    unsigned nextAvailableHandle{1};
    std::unordered_map<unsigned, CalculationEntry> entries;
};

CalculationMap& Calculations() {
    static CalculationMap* const map = new CalculationMap;
    return *map;
}

CalculationEntry& FindCalculation(unsigned handle, const char* caller) {
    auto& entries = Calculations().entries;
    const auto entry = entries.find(handle);
    if (entry == entries.end()) GuestFault_nid_no_patch(caller);
    return entry->second;
}

class CalcExpressionLength final : public CalcExpressionNode {
public:
    APS5_VABI ~CalcExpressionLength() override = default;
    explicit CalcExpressionLength(const Length& length) : CalcExpressionNode(CalcExpressionNodeType::Length), m_length(length) {}

    float APS5_VABI Evaluate(float maxValue) const override { return FloatValueForLength(m_length, maxValue); }
    bool APS5_VABI IsEqual(const CalcExpressionNode& other) const override {
        return other.Type() == CalcExpressionNodeType::Length && m_length == static_cast<const CalcExpressionLength&>(other).m_length;
    }
    void APS5_VABI Dump(TextStream& stream) const override {
        DumpLength(stream, m_length);
    }

private:
    Length m_length;
};

template<typename TProgress>
class CalcExpressionBlendLength final : public CalcExpressionNode {
public:
    APS5_VABI ~CalcExpressionBlendLength() override = default;
    CalcExpressionBlendLength(const Length& from, const Length& to, TProgress progress)
        : CalcExpressionNode(CalcExpressionNodeType::BlendLength), m_from(from), m_to(to), m_progress(progress) {
        if (const auto* nested = Nested(m_from)) m_from = Length(nested->m_from);
        if (const auto* nested = Nested(m_to)) m_to = Length(nested->m_to);
    }

    float APS5_VABI Evaluate(float maxValue) const override {
        return static_cast<float>((TProgress(1) - m_progress) * FloatValueForLength(m_from, maxValue) + m_progress * FloatValueForLength(m_to, maxValue));
    }
    bool APS5_VABI IsEqual(const CalcExpressionNode& other) const override {
        if (other.Type() != CalcExpressionNodeType::BlendLength) return false;
        const auto& blend = static_cast<const CalcExpressionBlendLength&>(other);
        return m_progress == blend.m_progress && m_from == blend.m_from && m_to == blend.m_to;
    }
    void APS5_VABI Dump(TextStream& stream) const override {
        Write(stream, "blend(");
        DumpLength(stream, m_from);
        Write(stream, ", ");
        DumpLength(stream, m_to);
        Write(stream, ", ");
        if constexpr (std::is_same_v<TProgress, double>) _ZN3WTF10TextStreamlsEd(&stream, m_progress);
        else _ZN3WTF10TextStreamlsEf(&stream, m_progress);
        Write(stream, ")");
    }

private:
    static const CalcExpressionBlendLength* Nested(const Length& length) {
        if (!length.IsCalculated()) return nullptr;
        const CalcExpressionNode& expression = length.Calculation().Expression();
        return expression.Type() == CalcExpressionNodeType::BlendLength ? static_cast<const CalcExpressionBlendLength*>(&expression) : nullptr;
    }

    Length m_from;
    Length m_to;
    TProgress m_progress;
};

static_assert(sizeof(CalcExpressionLength) == 24);
static_assert(sizeof(CalcExpressionBlendLength<float>) == 32);
static_assert(sizeof(CalcExpressionBlendLength<double>) == 40);

class CalcExpressionSum final : public CalcExpressionNode {
public:
    APS5_VABI ~CalcExpressionSum() override = default;
    CalcExpressionSum(const Length& first, const Length& second) : CalcExpressionNode(CalcExpressionNodeType::Operation), m_children(2) {
        for (const Length* const length : {&first, &second}) {
            new (&m_children.buffer[m_children.size]) Child(new CalcExpressionLength(*length));
            ++m_children.size;
        }
    }

    float APS5_VABI Evaluate(float maxValue) const override {
        float sum = 0;
        for (const auto& child : m_children) sum += child->Evaluate(maxValue);
        return sum;
    }
    bool APS5_VABI IsEqual(const CalcExpressionNode& other) const override {
        if (other.Type() != CalcExpressionNodeType::Operation) return false;
        const auto& operation = static_cast<const CalcExpressionSum&>(other);
        if (m_operator != operation.m_operator || m_destinationCategory != operation.m_destinationCategory) return false;
        if (m_children.size != operation.m_children.size) return false;
        for (unsigned i = 0; i < m_children.size; ++i) {
            if (!m_children[i]->IsEqual(*operation.m_children[i])) return false;
        }
        return true;
    }
    void APS5_VABI Dump(TextStream& stream) const override {
        _ZN3WTF10TextStreamlsEPKv(&stream, m_children[0].get());
        Write(stream, " + ");
        _ZN3WTF10TextStreamlsEPKv(&stream, m_children[1].get());
    }

private:
    using Child = std::unique_ptr<CalcExpressionNode>;

    static constexpr std::uint8_t Add = '+';
    static constexpr std::uint8_t OtherCategory = 8;

    WtfAbi::Vector<Child> m_children;
    std::uint8_t m_operator{Add};
    std::uint8_t m_destinationCategory{OtherCategory};
};

static_assert(sizeof(CalcExpressionSum) == 40);

Length BlendExpression(const Length& from, const Length& to, double progress) {
    std::unique_ptr<CalcExpressionNode> expression;
    if (ProgramWebKitVersion() == WebKitVersion::V616) expression = std::make_unique<CalcExpressionBlendLength<double>>(from, to, progress);
    else expression = std::make_unique<CalcExpressionBlendLength<float>>(from, to, static_cast<float>(progress));
    return Length(std::make_unique<CalculationValue>(std::move(expression), ValueRange::All));
}

Length BlendValues(const Length& from, const Length& to, const Transforms::BlendingContext& context) {
    const float fromValue = from.IsZero() ? 0 : from.Value();
    const float toValue = to.IsZero() ? 0 : to.Value();
    return Length(Transforms::Blend(fromValue, toValue, context), to.IsZero() ? from.LengthType() : to.LengthType());
}

Length BlendMixedTypes(const Length& from, const Length& to, const Transforms::BlendingContext& context) {
    if (context.compositeOperation != Transforms::CompositeOperation::Replace) {
        auto expression = std::make_unique<CalcExpressionSum>(from, to);
        return Length(std::make_unique<CalculationValue>(std::move(expression), ValueRange::All));
    }
    if (!to.IsCalculated() && !from.IsPercent() && (context.progress == 1 || from.IsZero())) return BlendLength(Length(0, to.LengthType()), to, context);
    if (!from.IsCalculated() && !to.IsPercent() && (!context.progress || to.IsZero())) return BlendLength(from, Length(0, from.LengthType()), context);
    if (from.IsIntrinsicOrAuto() || to.IsIntrinsicOrAuto() || from.IsRelative() || to.IsRelative()) return Length(0, WebCore::LengthType::Fixed);
    return BlendExpression(from, to, context.progress);
}

Length BlendLength610(const Length& from, const Length& to, double progress) {
    if (from.IsAuto() || to.IsAuto()) return progress < 0.5 ? from : to;
    if (from.IsUndefined() || to.IsUndefined()) return to;
    const bool hasTwoTypes = !from.IsZero() && !to.IsZero() && from.LengthType() != to.LengthType();
    if (!from.IsCalculated() && !to.IsCalculated() && !hasTwoTypes) return BlendValues(from, to, {progress});
    if (progress <= 0) return from;
    if (progress >= 1) return to;
    return BlendExpression(from, to, progress);
}

constexpr const char* TypeNames[] = {"auto", "relative", "percent", "fixed", "intrinsic", "min-intrinsic", "min-content", "max-content",
    "fill-available", "fit-content", "calc", "content", "undefined"};

static_assert(static_cast<std::size_t>(WebCore::LengthType::Undefined) + 1 == std::size(TypeNames));

}  // namespace

float CalculationValue::Evaluate(float maxValue) const {
    const float result = m_expression->Evaluate(maxValue);
    if (std::isnan(result)) return 0;
    return m_shouldClampToNonNegative && result < 0 ? 0 : result;
}

unsigned AddCalculation(CalculationValue& value) {
    auto& map = Calculations();
    const auto isValid = [](unsigned handle) { return handle != 0 && handle != ~0u; };
    while (!isValid(map.nextAvailableHandle) || !map.entries.try_emplace(map.nextAvailableHandle, CalculationEntry{0, &value}).second) ++map.nextAvailableHandle;
    return map.nextAvailableHandle++;
}

void RefCalculation(unsigned handle, const char* caller) {
    ++FindCalculation(handle, caller).referenceCountMinusOne;
}

void DerefCalculation(unsigned handle, const char* caller) {
    auto& entry = FindCalculation(handle, caller);
    if (entry.referenceCountMinusOne) {
        --entry.referenceCountMinusOne;
        return;
    }
    CalculationValue* const value = entry.value;
    Calculations().entries.erase(handle);
    value->Deref();
}

CalculationValue& GetCalculation(unsigned handle, const char* caller) {
    return *FindCalculation(handle, caller).value;
}

float NonNanCalculatedValue(unsigned handle, float maxValue, const char* caller) {
    const float maximum = ProgramWebKitVersion() == WebKitVersion::V610 ? static_cast<float>(ToInt(maxValue)) : maxValue;
    const float result = GetCalculation(handle, caller).Evaluate(maximum);
    return std::isnan(result) ? 0 : result;
}

float FloatValueForLength(const Length& length, float maximumValue) {
    using Type = WebCore::LengthType;
    switch (length.LengthType()) {
    case Type::Fixed:
        return length.Value();
    case Type::Percent:
        return static_cast<float>(maximumValue * length.Value() / 100.0f);
    case Type::FillAvailable:
    case Type::Auto:
        return maximumValue;
    case Type::Calculated:
        return NonNanCalculatedValue(length.Storage().m_calculationValueHandle, maximumValue, __func__);
    default:
        return 0;
    }
}

void DumpLength(TextStream& stream, const Length& length) {
    using Type = WebCore::LengthType;
    const auto index = static_cast<std::size_t>(length.LengthType());
    const char* const name = index < std::size(TypeNames) ? TypeNames[index] : "";
    switch (length.LengthType()) {
    case Type::Auto:
    case Type::Content:
    case Type::Undefined:
        Write(stream, name);
        break;
    case Type::Fixed:
        WriteNumber(stream, length.Value());
        Write(stream, "px");
        break;
    case Type::Percent:
        WriteNumber(stream, length.Value());
        Write(stream, "%");
        break;
    case Type::Calculated:
        Write(stream, "calc(");
        length.Calculation().Expression().Dump(stream);
        Write(stream, ")");
        break;
    default:
        Write(stream, name);
        Write(stream, " ");
        WriteNumber(stream, length.Value());
    }
    if (length.HasQuirk()) Write(stream, " has-quirk");
}

Length BlendLength(const Length& from, const Length& to, const Transforms::BlendingContext& context) {
    if (ProgramWebKitVersion() == WebKitVersion::V610) return BlendLength610(from, to, context.progress);
    if (from.IsAuto() || to.IsAuto() || from.IsUndefined() || to.IsUndefined()) return context.progress < 0.5 ? from : to;
    if (from.IsCalculated() || to.IsCalculated() || from.LengthType() != to.LengthType()) return BlendMixedTypes(from, to, context);
    if (context.compositeOperation == Transforms::CompositeOperation::Replace) {
        if (!context.progress) return from;
        if (context.progress == 1) return to;
    }
    return BlendValues(from, to, context);
}

Length BlendNonNegativeLength(const Length& from, const Length& to, const Transforms::BlendingContext& context) {
    Length blended = BlendLength(from, to, context);
    if (!blended.IsNegative()) return blended;
    const auto type = from.IsZero() ? to.LengthType() : from.LengthType();
    return Length(0, type == WebCore::LengthType::Calculated ? WebCore::LengthType::Fixed : type);
}

void Write(TextStream& stream, const char* text) {
    _ZN3WTF10TextStreamlsEPKc(&stream, text);
}

void WriteNumber(TextStream& stream, double value) {
    WtfAbi::AppendRespectingIntegers(stream, value);
}

}  // namespace NKWebKit::Lengths

using NKWebKit::Lengths::CalculationValue;

namespace {

void ConstructCalculatedLength(WebCore::Length* self, CalculationValue** value, const char* caller) {
    CalculationValue* const raw = NKWebKit::LoadGuest(value, caller);
    if (!raw) GuestFault_nid_no_patch(caller);
    NKWebKit::RequireWritableGuest(value, sizeof(*value), caller);
    NKWebKit::RequireWritableGuest(self, sizeof(*self), caller);
    WebCore::Length length{};
    length.m_type = WebCore::LengthType::Calculated;
    length.m_calculationValueHandle = NKWebKit::Lengths::AddCalculation(*raw);
    NKWebKit::StoreGuest(value, static_cast<CalculationValue*>(nullptr), caller);
    NKWebKit::StoreGuest(self, WebCore::ToProgramLength(length), caller);
}

}  // namespace

extern "C" {

CalculationValue** APS5_VABI _ZN7WebCore16CalculationValue6createESt10unique_ptrINS_18CalcExpressionNodeESt14default_deleteIS2_EENS_10ValueRangeE(CalculationValue** result, std::unique_ptr<NKWebKit::Lengths::CalcExpressionNode>& expression, NKWebKit::Lengths::ValueRange range) {
    auto** const argument = reinterpret_cast<NKWebKit::Lengths::CalcExpressionNode**>(&expression);
    auto* const node = NKWebKit::LoadGuest(argument, __func__);
    NKWebKit::StoreGuest(argument, static_cast<NKWebKit::Lengths::CalcExpressionNode*>(nullptr), __func__);
    auto value = std::make_unique<CalculationValue>(std::unique_ptr<NKWebKit::Lengths::CalcExpressionNode>(node), range);
    NKWebKit::StoreGuest(result, value.get(), __func__);
    value.release();
    return result;
}

void APS5_VABI _ZN7WebCore6LengthC1EON3WTF3RefINS_16CalculationValueENS1_13DumbPtrTraitsIS3_EEEE(WebCore::Length* self, CalculationValue** value) {
    ConstructCalculatedLength(self, value, __func__);
}

void APS5_VABI _ZN7WebCore6LengthC2EON3WTF3RefINS_16CalculationValueENS1_13DumbPtrTraitsIS3_EEEE(WebCore::Length* self, CalculationValue** value) {
    ConstructCalculatedLength(self, value, __func__);
}

void APS5_VABI _ZNK7WebCore6Length3refEv(const unsigned* self) {
    NKWebKit::Lengths::RefCalculation(NKWebKit::LoadGuest(self, __func__), __func__);
}

void APS5_VABI _ZNK7WebCore6Length5derefEv(const unsigned* self) {
    NKWebKit::Lengths::DerefCalculation(NKWebKit::LoadGuest(self, __func__), __func__);
}

float APS5_VABI _ZNK7WebCore6Length21nonNanCalculatedValueEi(const WebCore::Length* self, int maxValue) {
    const WebCore::Length length = WebCore::FromProgramLength(NKWebKit::LoadGuest(self, __func__));
    if (length.m_type != WebCore::LengthType::Calculated) GuestFault_nid_no_patch(__func__);
    const float result = NKWebKit::Lengths::GetCalculation(length.m_calculationValueHandle, __func__).Evaluate(static_cast<float>(maxValue));
    return std::isnan(result) ? 0.0f : result;
}

}
