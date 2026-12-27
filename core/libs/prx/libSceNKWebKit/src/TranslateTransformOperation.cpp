// Derived from https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/graphics/transforms/TranslateTransformOperation.h
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/transforms/TranslateTransformOperation.h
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
// Derived from https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/graphics/transforms/TranslateTransformOperation.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/transforms/TranslateTransformOperation.cpp
/*
 * Copyright (C) 1999 Antti Koivisto (koivisto@kde.org)
 * Copyright (C) 2004, 2005, 2006, 2007, 2008 Apple Inc. All rights reserved.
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
#include "prx/libSceNKWebKit/include/WebCoreTransformExports.hpp"

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/LengthValue.hpp"
#include "prx/libSceNKWebKit/src/ProgramFloatTypes.hpp"
#include "prx/libSceNKWebKit/src/ProgramLength.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/RequiredWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/TransformOperationAbi.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace {

using NKWebKit::Lengths::BlendLength;
using NKWebKit::Lengths::Owned;
using NKWebKit::Transforms::BlendingContext;
using NKWebKit::Transforms::BlendingContext616;
using NKWebKit::Transforms::FirstSlot;
using NKWebKit::Transforms::MakeOperationTable;
using NKWebKit::Transforms::Operation;
using NKWebKit::Transforms::OperationRef;
using NKWebKit::Transforms::OperationType;
using NKWebKit::Transforms::ProgramOperationType;
using NKWebKit::Transforms::Return;
using NKWebKit::WtfAbi::TextStream;
using WebCore::Length;
using WebCore::TransformOperation;
using WebCore::TranslateTransformOperation;
using OwnedLength = NKWebKit::Lengths::Length;

static_assert(std::is_trivially_copyable_v<Length>);
static_assert(std::is_trivially_copyable_v<WebCore::FloatSize>);
static_assert(std::is_trivially_copyable_v<TransformOperation>);
static_assert(std::is_trivially_copyable_v<TranslateTransformOperation>);
static_assert(std::is_trivially_copyable_v<WebCore::TransformationMatrix>);

template<typename T>
T ReadGuestValue(const T* pointer, const char* function) {
    T value{};
    if (!GuestCopyIn_nid_no_patch(&value, pointer, sizeof(T)))
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    return value;
}

void RequireWritableGuestBytes(void* pointer, std::size_t size, const char* function) {
    if (!size) return;
    bool ok = false;
    {
        const GuestArena::HostWrite guard(pointer, size);
        ok = guard.Open() && GuestWritable_nid_no_patch(pointer, size);
    }
    if (!ok) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
}

template<typename T>
void RequireWritableGuestValue(T* pointer, const char* function) {
    RequireWritableGuestBytes(pointer, sizeof(T), function);
}

template<typename T>
void PublishGuestValue(T* pointer, const T& value, const char* function) {
    const T previous = ReadGuestValue(pointer, function);
    RequireWritableGuestValue(pointer, function);
    if (GuestCopyOut_nid_no_patch(pointer, &value, sizeof(T))) return;
    static_cast<void>(GuestCopyOut_nid_no_patch(pointer, &previous, sizeof(T)));
    NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
}

template<typename T>
void RequirePointer(const T* pointer, const char* operation, const char* name) {
    if (!pointer) throw std::invalid_argument(std::string("WebCore::TranslateTransformOperation::") + operation + ": null " + name);
}

ProgramOperationType ProgramType(const TransformOperation& operation) {
    return ProgramOperationType(static_cast<std::uint32_t>(operation.m_type));
}

Length ReadLength(const Length* length, const char* function) {
    return WebCore::FromProgramLength(ReadGuestValue(length, function));
}

TranslateTransformOperation ReadOperation(const TranslateTransformOperation* operation, const char* function) {
    auto local = ReadGuestValue(operation, function);
    for (Length* length : {&local.m_x, &local.m_y, &local.m_z}) *length = WebCore::FromProgramLength(*length);
    return local;
}

float LengthFor(const Length& length, float maximum) {
    return NKWebKit::Lengths::FloatValueForLength(Owned(length), maximum);
}

const void* ProgramSlots();

struct TranslateLengths {
    OwnedLength x;
    OwnedLength y;
    OwnedLength z;

    TranslateTransformOperation Borrow(ProgramOperationType type) const {
        return {{ProgramSlots(), 1, static_cast<TransformOperation::Type>(type.number)}, WebCore::ToProgramLength(x.Storage()), WebCore::ToProgramLength(y.Storage()), WebCore::ToProgramLength(z.Storage())};
    }
    void Release() {
        x.Release();
        y.Release();
        z.Release();
    }
};

bool IsTranslate(std::uint32_t type) {
    switch (NKWebKit::Transforms::TypeFromProgram(type)) {
    case OperationType::TranslateX:
    case OperationType::TranslateY:
    case OperationType::Translate:
    case OperationType::TranslateZ:
    case OperationType::Translate3D:
        return true;
    default:
        return false;
    }
}

void RequireTranslate(ProgramOperationType type, const char* function) {
    if (NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V616 && !IsTranslate(type.number))
        throw std::invalid_argument(std::string(function) + ": non-translate operation type");
}

void Construct(TranslateTransformOperation* self, TranslateLengths lengths, ProgramOperationType type, const char* function) {
    RequireTranslate(type, function);
    PublishGuestValue(self, lengths.Borrow(type), function);
    lengths.Release();
}

OperationRef Create(TranslateLengths lengths, ProgramOperationType type, const char* function) {
    RequireTranslate(type, function);
    auto* const operation = static_cast<TranslateTransformOperation*>(_ZN3WTF10fastMallocEm(sizeof(TranslateTransformOperation)));
    *operation = lengths.Borrow(type);
    lengths.Release();
    return OperationRef(reinterpret_cast<Operation*>(operation));
}

Length* ReturnLength(Length* result, const Length& length, const char* function) {
    OwnedLength copy(Owned(length));
    PublishGuestValue(result, WebCore::ToProgramLength(length), function);
    copy.Release();
    return result;
}

void Destroy(TranslateTransformOperation* self, const char* function) {
    RequirePointer(self, "~TranslateTransformOperation", "this");
    const auto local = ReadOperation(self, function);
    for (const Length& length : {local.m_z, local.m_y, local.m_x}) {
        if (length.isCalculated()) NKWebKit::Lengths::DerefCalculation(length.m_calculationValueHandle, function);
    }
}

const Length ZeroLength(0, WebCore::LengthType::Fixed);
const TranslateTransformOperation ZeroOperation{{}, ZeroLength, ZeroLength, ZeroLength};

OperationType PrimitiveType(const TranslateTransformOperation& operation) {
    return Owned(operation.m_z).IsZero() ? OperationType::Translate : OperationType::Translate3D;
}

OperationRef ReturnSelf(TranslateTransformOperation* self, const char* function) {
    PublishGuestValue(&self->m_refCount, ReadGuestValue(&self->m_refCount, function) + 1, function);
    return OperationRef(reinterpret_cast<Operation*>(self));
}

OperationRef Blend(const TranslateTransformOperation& start, const TranslateTransformOperation& end, const BlendingContext& context, ProgramOperationType type, const char* function) {
    const OwnedLength x = BlendLength(Owned(start.m_x), Owned(end.m_x), context);
    const OwnedLength y = BlendLength(Owned(start.m_y), Owned(end.m_y), context);
    const OwnedLength z = BlendLength(Owned(start.m_z), Owned(end.m_z), context);
    return Create({x, y, z}, type, function);
}

OperationRef BlendPrimitives(TranslateTransformOperation* self, const TransformOperation* from, const BlendingContext& context, bool blendToIdentity) {
    RequirePointer(self, "blend", "this");
    const auto local = ReadOperation(self, __func__);
    const ProgramOperationType type = ProgramType(local);
    if (blendToIdentity) return Blend(local, ZeroOperation, context, type, __func__);
    if (!from) return Blend(ZeroOperation, local, context, type, __func__);
    const auto fromType = ProgramType(ReadGuestValue(from, __func__)).number;
    if (!IsTranslate(fromType)) return ReturnSelf(self, __func__);
    const auto source = ReadOperation(static_cast<const TranslateTransformOperation*>(from), __func__);
    if (fromType == type.number) return Blend(source, local, context, type, __func__);
    const bool isFlat = PrimitiveType(source) == OperationType::Translate && PrimitiveType(local) == OperationType::Translate;
    return Blend(source, local, context, isFlat ? OperationType::Translate : OperationType::Translate3D, __func__);
}

OperationRef BlendSameType(TranslateTransformOperation* self, const TransformOperation* from, const BlendingContext& context, bool blendToIdentity) {
    RequirePointer(self, "blend", "this");
    const auto local = ReadOperation(self, __func__);
    const ProgramOperationType type = ProgramType(local);
    if (from && ProgramType(ReadGuestValue(from, __func__)).number != type.number) return ReturnSelf(self, __func__);
    if (blendToIdentity) return Blend(local, ZeroOperation, context, type, __func__);
    const auto source = from ? ReadOperation(static_cast<const TranslateTransformOperation*>(from), __func__) : ZeroOperation;
    return Blend(source, local, context, type, __func__);
}

TransformOperation** APS5_VABI Blend613(TransformOperation** result, TranslateTransformOperation* self, const TransformOperation* from, const BlendingContext& context, bool blendToIdentity) {
    return Return(result, BlendSameType(self, from, ReadGuestValue(&context, __func__), blendToIdentity), __func__);
}

TransformOperation** APS5_VABI Blend616(TransformOperation** result, TranslateTransformOperation* self, const TransformOperation* from, const BlendingContext616& context, bool blendToIdentity) {
    const auto localContext = ReadGuestValue(&context, __func__).RequireReplace("WebCore::TranslateTransformOperation::blend with a composite operation");
    return Return(result, BlendPrimitives(self, from, localContext, blendToIdentity), __func__);
}

TransformOperation** APS5_VABI SelfOrCopyWithResolvedCalculatedValues(TransformOperation** result, TranslateTransformOperation* self, const WebCore::FloatSize& borderBoxSize) {
    RequirePointer(self, "selfOrCopyWithResolvedCalculatedValues", "this");
    const auto local = ReadOperation(self, __func__);
    if (!local.m_x.isCalculated() && !local.m_y.isCalculated() && !local.m_z.isCalculated()) return Return(result, ReturnSelf(self, __func__), __func__);
    const auto box = WebCore::LoadProgramFloats(&borderBoxSize, __func__);
    const OwnedLength x(LengthFor(local.m_x, box.m_width), WebCore::LengthType::Fixed);
    const OwnedLength y(LengthFor(local.m_y, box.m_height), WebCore::LengthType::Fixed);
    return Return(result, Create({x, y, Owned(local.m_z)}, ProgramType(local), __func__), __func__);
}

std::uint8_t APS5_VABI PrimitiveTypeForProgram(const TranslateTransformOperation* self) {
    RequirePointer(self, "primitiveType", "this");
    return static_cast<std::uint8_t>(ProgramOperationType(PrimitiveType(ReadOperation(self, __func__))).number);
}

bool APS5_VABI IsAffectedByTransformOrigin(const TranslateTransformOperation*) {
    return false;
}

const void* ProgramSlots() {
    constexpr auto* destroy = &_ZN7WebCore27TranslateTransformOperationD1Ev;
    constexpr auto* destroyAndFree = &_ZN7WebCore27TranslateTransformOperationD0Ev;
    constexpr auto* clone = &_ZNK7WebCore27TranslateTransformOperation5cloneEv;
    constexpr auto* isEqual = &_ZNK7WebCore27TranslateTransformOperationeqERKNS_18TransformOperationE;
    constexpr auto* isIdentity = &_ZNK7WebCore27TranslateTransformOperation10isIdentityEv;
    constexpr auto* apply = &_ZNK7WebCore27TranslateTransformOperation5applyERNS_20TransformationMatrixERKNS_9FloatSizeE;
    constexpr auto* blend610 = &_ZN7WebCore27TranslateTransformOperation5blendEPKNS_18TransformOperationEdb;
    constexpr auto* isRepresentableIn2D = &_ZNK7WebCore27TranslateTransformOperation19isRepresentableIn2DEv;
    constexpr auto* dump = &_ZNK7WebCore27TranslateTransformOperation4dumpERN3WTF10TextStreamE;
    static const auto table610 = MakeOperationTable(destroy, destroyAndFree, clone, isEqual, isIdentity, apply, blend610, &IsAffectedByTransformOrigin, isRepresentableIn2D, dump);
    static const auto table613 = MakeOperationTable(destroy, destroyAndFree, clone, isEqual, isIdentity, apply, &Blend613, &IsAffectedByTransformOrigin, isRepresentableIn2D, dump);
    static const auto table616 = MakeOperationTable(destroy, destroyAndFree, clone, &SelfOrCopyWithResolvedCalculatedValues, isEqual, isIdentity, apply, &Blend616,
        &PrimitiveTypeForProgram, &IsAffectedByTransformOrigin, isRepresentableIn2D, dump);
    switch (NKWebKit::ProgramWebKitVersion()) {
    case NKWebKit::WebKitVersion::V610:
        return FirstSlot(table610);
    case NKWebKit::WebKitVersion::V616:
        return FirstSlot(table616);
    default:
        return FirstSlot(table613);
    }
}

}  // namespace

void WebCore::TransformOperation::deref() const {
    using DeletingDestructor = void (APS5_VABI*)(const TransformOperation*);
    if (!--m_refCount) {
        const void* slot = static_cast<const void* const*>(m_vptr)[1];
        reinterpret_cast<DeletingDestructor>(const_cast<void*>(slot))(this);
    }
}

extern "C" {

WebCore::TransformOperation** APS5_VABI _ZN7WebCore27TranslateTransformOperation6createERKNS_6LengthES3_NS_18TransformOperation13OperationTypeE(WebCore::TransformOperation** result, const WebCore::Length& tx, const WebCore::Length& ty, WebCore::TransformOperation::Type type) {
    const auto localX = ReadLength(&tx, __func__);
    const auto localY = ReadLength(&ty, __func__);
    return Return(result, Create({Owned(localX), Owned(localY), Owned(ZeroLength)}, ProgramOperationType(static_cast<std::uint32_t>(type)), __func__), __func__);
}

WebCore::TransformOperation** APS5_VABI _ZN7WebCore27TranslateTransformOperation6createERKNS_6LengthES3_S3_NS_18TransformOperation13OperationTypeE(WebCore::TransformOperation** result, const WebCore::Length& tx, const WebCore::Length& ty, const WebCore::Length& tz, WebCore::TransformOperation::Type type) {
    const auto localX = ReadLength(&tx, __func__);
    const auto localY = ReadLength(&ty, __func__);
    const auto localZ = ReadLength(&tz, __func__);
    return Return(result, Create({Owned(localX), Owned(localY), Owned(localZ)}, ProgramOperationType(static_cast<std::uint32_t>(type)), __func__), __func__);
}

void APS5_VABI _ZN7WebCore27TranslateTransformOperationC1ERKNS_6LengthES3_S3_NS_18TransformOperation13OperationTypeE(WebCore::TranslateTransformOperation* self, const WebCore::Length& tx, const WebCore::Length& ty, const WebCore::Length& tz, WebCore::TransformOperation::Type type) {
    RequirePointer(self, "TranslateTransformOperation", "this");
    const auto localX = ReadLength(&tx, __func__);
    const auto localY = ReadLength(&ty, __func__);
    const auto localZ = ReadLength(&tz, __func__);
    Construct(self, {Owned(localX), Owned(localY), Owned(localZ)}, ProgramOperationType(static_cast<std::uint32_t>(type)), __func__);
}

void APS5_VABI _ZN7WebCore27TranslateTransformOperationC2ERKNS_6LengthES3_S3_NS_18TransformOperation13OperationTypeE(WebCore::TranslateTransformOperation* self, const WebCore::Length& tx, const WebCore::Length& ty, const WebCore::Length& tz, WebCore::TransformOperation::Type type) {
    _ZN7WebCore27TranslateTransformOperationC1ERKNS_6LengthES3_S3_NS_18TransformOperation13OperationTypeE(self, tx, ty, tz, type);
}

void APS5_VABI _ZN7WebCore27TranslateTransformOperationD0Ev(WebCore::TranslateTransformOperation* self) {
    Destroy(self, __func__);
    _ZN3WTF8fastFreeEPv(self);
}

void APS5_VABI _ZN7WebCore27TranslateTransformOperationD1Ev(WebCore::TranslateTransformOperation* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN7WebCore27TranslateTransformOperationD2Ev(WebCore::TranslateTransformOperation* self) {
    Destroy(self, __func__);
}

WebCore::TransformOperation** APS5_VABI _ZNK7WebCore27TranslateTransformOperation5cloneEv(WebCore::TransformOperation** result, const WebCore::TranslateTransformOperation* self) {
    RequirePointer(self, "clone", "this");
    const auto local = ReadOperation(self, __func__);
    return Return(result, Create({Owned(local.m_x), Owned(local.m_y), Owned(local.m_z)}, ProgramType(local), __func__), __func__);
}

bool APS5_VABI _ZNK7WebCore27TranslateTransformOperationeqERKNS_18TransformOperationE(const WebCore::TranslateTransformOperation* self, const WebCore::TransformOperation& other) {
    RequirePointer(self, "operator==", "this");
    const auto local = ReadOperation(self, __func__);
    if (!local.isSameType(ReadGuestValue(&other, __func__))) return false;
    const auto otherTranslate = ReadOperation(static_cast<const TranslateTransformOperation*>(&other), __func__);
    return Owned(local.m_x) == Owned(otherTranslate.m_x) && Owned(local.m_y) == Owned(otherTranslate.m_y) && Owned(local.m_z) == Owned(otherTranslate.m_z);
}

bool APS5_VABI _ZNK7WebCore27TranslateTransformOperation10isIdentityEv(const WebCore::TranslateTransformOperation* self) {
    RequirePointer(self, "isIdentity", "this");
    const auto local = ReadOperation(self, __func__);
    return !LengthFor(local.m_x, 1) && !LengthFor(local.m_y, 1) && !LengthFor(local.m_z, 1);
}

bool APS5_VABI _ZNK7WebCore27TranslateTransformOperation5applyERNS_20TransformationMatrixERKNS_9FloatSizeE(const WebCore::TranslateTransformOperation* self, WebCore::TransformationMatrix& transform, const WebCore::FloatSize& borderBoxSize) {
    RequirePointer(self, "apply", "this");
    const auto local = ReadOperation(self, __func__);
    const auto box = WebCore::LoadProgramFloats(&borderBoxSize, __func__);
    auto localTransform = ReadGuestValue(&transform, __func__);
    const double x = LengthFor(local.m_x, box.m_width);
    const double y = LengthFor(local.m_y, box.m_height);
    const double z = LengthFor(local.m_z, 1);
    NKWebKit::Transforms::Translate3d(localTransform, x, y, z);
    PublishGuestValue(&transform, localTransform, __func__);
    return Owned(local.m_x).IsPercent() || Owned(local.m_y).IsPercent();
}

WebCore::TransformOperation** APS5_VABI _ZN7WebCore27TranslateTransformOperation5blendEPKNS_18TransformOperationEdb(WebCore::TransformOperation** result, WebCore::TranslateTransformOperation* self, const WebCore::TransformOperation* from, double progress, bool blendToIdentity) {
    const bool isPromoted = NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V616;
    return Return(result, isPromoted ? BlendPrimitives(self, from, {progress}, blendToIdentity) : BlendSameType(self, from, {progress}, blendToIdentity), __func__);
}

bool APS5_VABI _ZNK7WebCore27TranslateTransformOperation19isRepresentableIn2DEv(const WebCore::TranslateTransformOperation* self) {
    RequirePointer(self, "isRepresentableIn2D", "this");
    const auto local = ReadOperation(self, __func__);
    return Owned(local.m_z).IsZero();
}

void APS5_VABI _ZNK7WebCore27TranslateTransformOperation4dumpERN3WTF10TextStreamE(const WebCore::TranslateTransformOperation* self, NKWebKit::WtfAbi::TextStream& stream) {
    RequirePointer(self, "dump", "this");
    const auto local = ReadOperation(self, __func__);
    if (local.m_x.isCalculated() || local.m_y.isCalculated() || local.m_z.isCalculated()) NKWebKit::RequireWebKit610(__func__);
    RequireWritableGuestBytes(&stream, sizeof(TextStream), __func__);
    NKWebKit::Lengths::Write(stream, NKWebKit::Transforms::TypeName(NKWebKit::Transforms::TypeFromProgram(ProgramType(local).number)));
    NKWebKit::Lengths::Write(stream, "(");
    NKWebKit::Lengths::DumpLength(stream, Owned(local.m_x));
    NKWebKit::Lengths::Write(stream, ", ");
    NKWebKit::Lengths::DumpLength(stream, Owned(local.m_y));
    NKWebKit::Lengths::Write(stream, ", ");
    NKWebKit::Lengths::DumpLength(stream, Owned(local.m_z));
    NKWebKit::Lengths::Write(stream, ")");
}

double APS5_VABI _ZNK7WebCore27TranslateTransformOperation1xERKNS_9FloatSizeE(const WebCore::TranslateTransformOperation* self, const WebCore::FloatSize& borderBoxSize) {
    RequirePointer(self, "x", "this");
    const auto local = ReadOperation(self, __func__);
    const auto box = WebCore::LoadProgramFloats(&borderBoxSize, __func__);
    return LengthFor(local.m_x, box.m_width);
}

double APS5_VABI _ZNK7WebCore27TranslateTransformOperation1yERKNS_9FloatSizeE(const WebCore::TranslateTransformOperation* self, const WebCore::FloatSize& borderBoxSize) {
    RequirePointer(self, "y", "this");
    const auto local = ReadOperation(self, __func__);
    const auto box = WebCore::LoadProgramFloats(&borderBoxSize, __func__);
    return LengthFor(local.m_y, box.m_height);
}

double APS5_VABI _ZNK7WebCore27TranslateTransformOperation1zERKNS_9FloatSizeE(const WebCore::TranslateTransformOperation* self, const WebCore::FloatSize&) {
    RequirePointer(self, "z", "this");
    const auto local = ReadOperation(self, __func__);
    return LengthFor(local.m_z, 1);
}

WebCore::Length* APS5_VABI _ZNK7WebCore27TranslateTransformOperation1xEv(WebCore::Length* result, const WebCore::TranslateTransformOperation* self) {
    RequirePointer(result, "x", "result");
    RequirePointer(self, "x", "this");
    return ReturnLength(result, ReadOperation(self, __func__).m_x, __func__);
}

WebCore::Length* APS5_VABI _ZNK7WebCore27TranslateTransformOperation1yEv(WebCore::Length* result, const WebCore::TranslateTransformOperation* self) {
    RequirePointer(result, "y", "result");
    RequirePointer(self, "y", "this");
    return ReturnLength(result, ReadOperation(self, __func__).m_y, __func__);
}

WebCore::Length* APS5_VABI _ZNK7WebCore27TranslateTransformOperation1zEv(WebCore::Length* result, const WebCore::TranslateTransformOperation* self) {
    RequirePointer(result, "z", "result");
    RequirePointer(self, "z", "this");
    return ReturnLength(result, ReadOperation(self, __func__).m_z, __func__);
}

}
