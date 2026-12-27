// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/transforms/TransformOperation.h
/*
 * Copyright (C) 2000 Lars Knoll (knoll@kde.org)
 *           (C) 2000 Antti Koivisto (koivisto@kde.org)
 *           (C) 2000 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2003, 2005-2008, 2017 Apple Inc. All rights reserved.
 * Copyright (C) 2006 Graham Dennis (graham.dennis@gmail.com)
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
#pragma once

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/RegionExports.hpp"
#include "prx/libSceNKWebKit/src/GuestValue.hpp"
#include "prx/libSceNKWebKit/src/LengthValue.hpp"
#include "prx/libSceNKWebKit/src/TransformationMatrixBlend.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace NKWebKit::Transforms {

using Lengths::FastAllocated;
using WtfAbi::TextStream;

enum class OperationType : std::uint32_t {
    ScaleX,
    ScaleY,
    Scale,
    TranslateX,
    TranslateY,
    Translate,
    Rotate,
    SkewX,
    SkewY,
    Skew,
    Matrix,
    ScaleZ,
    Scale3D,
    TranslateZ,
    Translate3D,
    RotateX,
    RotateY,
    Rotate3D,
    Matrix3D,
    Perspective,
    Identity,
    None
};

OperationType TypeFromProgram(std::uint32_t number);
std::uint32_t TypeForProgram(OperationType type);
const char* TypeName(OperationType type);

struct ProgramOperationType {
    std::uint32_t number;

    ProgramOperationType(OperationType type) : number(TypeForProgram(type)) {}
    explicit ProgramOperationType(std::uint32_t number) : number(number) {}
};

struct BlendingContext616 {
    double progress{0};
    bool isDiscrete{false};
    CompositeOperation compositeOperation{CompositeOperation::Replace};
    CompositeOperation iterationCompositeOperation{CompositeOperation::Replace};
    double currentIteration{0};

    BlendingContext RequireReplace(const char* function) const {
        const bool isReplace = compositeOperation == CompositeOperation::Replace && iterationCompositeOperation == CompositeOperation::Replace;
        if (!isReplace) NotImplemented_nid_no_patch(function);
        return {progress, isDiscrete};
    }
};

static_assert(sizeof(BlendingContext616) == 24);
static_assert(offsetof(BlendingContext616, iterationCompositeOperation) == 10);
static_assert(offsetof(BlendingContext616, currentIteration) == 16);

template<typename... TSlots>
std::array<const void*, 2 + sizeof...(TSlots)> MakeOperationTable(TSlots*... slots) {
    return {nullptr, nullptr, reinterpret_cast<const void*>(slots)...};
}

template<std::size_t Size>
const void* FirstSlot(const std::array<const void*, Size>& table) {
    return table.data() + 2;
}

class Operation;

class OperationRef {
public:
    explicit OperationRef(Operation* adopted) : m_operation(adopted) {}
    OperationRef(OperationRef&& other) : m_operation(std::exchange(other.m_operation, nullptr)) {}
    ~OperationRef() noexcept(false);

    Operation* Get() const { return m_operation; }
    Operation* Leak() { return std::exchange(m_operation, nullptr); }

private:
    Operation* m_operation;
};

class Operation : public FastAllocated {
public:
    Operation(const void* slots, ProgramOperationType type) : m_slots(slots), m_type(type.number) {}

    ProgramOperationType ProgramType() const { return ProgramOperationType(m_type); }
    OperationType Type() const { return TypeFromProgram(m_type); }
    bool IsSameType(const Operation& other) const { return static_cast<std::uint8_t>(m_type) == static_cast<std::uint8_t>(other.m_type); }

    OperationRef Self() {
        ++m_refCount;
        return OperationRef(this);
    }
    void Deref() {
        using DeletingDestructor = void APS5_VABI(Operation*);
        if (!--m_refCount) reinterpret_cast<DeletingDestructor*>(static_cast<void* const*>(m_slots)[1])(this);
    }

private:
    const void* m_slots;
    std::uint32_t m_refCount{1};
    std::uint32_t m_type;
};

static_assert(sizeof(Operation) == sizeof(WebCore::TransformOperation));

inline OperationRef::~OperationRef() noexcept(false) {
    if (m_operation) m_operation->Deref();
}

template<typename TObject>
TObject** Return(TObject** result, OperationRef operation, const char* function) {
    StoreGuest(result, reinterpret_cast<TObject*>(operation.Get()), function);
    operation.Leak();
    return result;
}

}  // namespace NKWebKit::Transforms
