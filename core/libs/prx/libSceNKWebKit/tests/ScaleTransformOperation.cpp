#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

#include "../src/WtfTextAbi.hpp"

namespace {

using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringBuilder;
using NKWebKit::WtfAbi::TextStream;
using OpType = WebCore::LegacyTransformOperationType;
using Scale = WebCore::ScaleTransformOperation;
using Base = WebCore::LegacyTransformOperation;

constexpr std::uint32_t TypeValue(OpType type) {
    return static_cast<std::uint32_t>(type);
}

void Check(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "ScaleTransformOperation check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

template<typename Function> bool ThrowsInvalid(Function function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

template<typename Function>
void RequireNotImplemented(Function&& function) {
    const auto before = NotImplementedCalls_nid_no_patch();
    bool threw = false;
    try {
        function();
    } catch (const std::runtime_error&) {
        threw = true;
    }
    Require(threw);
    Require(NotImplementedCalls_nid_no_patch() == before + 1);
}

constexpr auto Create2 = _ZN7WebCore23ScaleTransformOperation6createEddNS_18TransformOperation13OperationTypeE;
constexpr auto Create3 = _ZN7WebCore23ScaleTransformOperation6createEdddNS_18TransformOperation13OperationTypeE;
constexpr auto C1 = _ZN7WebCore23ScaleTransformOperationC1EdddNS_18TransformOperation13OperationTypeE;
constexpr auto C2 = _ZN7WebCore23ScaleTransformOperationC2EdddNS_18TransformOperation13OperationTypeE;
constexpr auto D0 = _ZN7WebCore23ScaleTransformOperationD0Ev;
constexpr auto D1 = _ZN7WebCore23ScaleTransformOperationD1Ev;
constexpr auto D2 = _ZN7WebCore23ScaleTransformOperationD2Ev;
constexpr auto CloneOp = _ZNK7WebCore23ScaleTransformOperation5cloneEv;
constexpr auto GetX = _ZNK7WebCore23ScaleTransformOperation1xEv;
constexpr auto GetY = _ZNK7WebCore23ScaleTransformOperation1yEv;
constexpr auto GetZ = _ZNK7WebCore23ScaleTransformOperation1zEv;
constexpr auto EqualOp = _ZNK7WebCore23ScaleTransformOperationeqERKNS_18TransformOperationE;
constexpr auto BlendOp = _ZN7WebCore23ScaleTransformOperation5blendEPKNS_18TransformOperationEdb;
constexpr auto IsIdentity = _ZNK7WebCore23ScaleTransformOperation10isIdentityEv;
constexpr auto IsRepresentableIn2D = _ZNK7WebCore23ScaleTransformOperation19isRepresentableIn2DEv;
constexpr auto IsAffectedByTransformOrigin = _ZNK7WebCore23ScaleTransformOperation27isAffectedByTransformOriginEv;
constexpr auto ApplyOp = _ZNK7WebCore23ScaleTransformOperation5applyERNS_20TransformationMatrixERKNS_9FloatSizeE;
constexpr auto DumpOp = _ZNK7WebCore23ScaleTransformOperation4dumpERN3WTF10TextStreamE;

Scale* NewScale(double x, double y, double z, OpType type) {
    Scale* result = reinterpret_cast<Scale*>(std::uintptr_t{0x1234});
    Require(Create3(&result, x, y, z, type) == &result);
    Require(result != nullptr);
    return result;
}

Base* AsBase(Scale* object) {
    return reinterpret_cast<Base*>(object);
}

Scale* Blended(Scale* self, const Base* from, double progress, bool blendToIdentity) {
    Base* result = nullptr;
    Require(BlendOp(&result, self, from, progress, blendToIdentity) == &result);
    Require(result != nullptr);
    return reinterpret_cast<Scale*>(result);
}

bool Fields(const Scale* object, double x, double y, double z, OpType type) {
    return object->m_x == x && object->m_y == y && object->m_z == z && object->m_base.m_type == TypeValue(type);
}

template<typename Function>
Function SlotAs(const void* object, int index) {
    return reinterpret_cast<Function>(static_cast<void* const*>(static_cast<const Base*>(object)->m_vptr)[index]);
}

void Deref(Base* object) {
    Require(object->m_refCount > 0);
    if (!--object->m_refCount) SlotAs<void (APS5_VABI*)(Base*)>(object, 1)(object);
}

TextStream NewStream() {
    StringBuilder builder{String()};
    builder.shouldCrashOnOverflow = true;
    builder.is8Bit = true;
    TextStream stream{builder};
    stream.formattingFlags = 0;
    stream.multiLineMode = false;
    stream.indent = 0;
    return stream;
}

std::string Release(TextStream& stream) {
    String released = _ZN3WTF10TextStream7releaseEv(&stream);
    std::string result;
    if (!released.impl) return result;
    for (unsigned i = 0; i < released.impl->length; ++i) {
        result.push_back(static_cast<char>(static_cast<const unsigned char*>(released.impl->data)[i]));
    }
    return result;
}

std::string DumpToString(const Scale* self) {
    TextStream stream = NewStream();
    DumpOp(self, stream);
    Require(stream.formattingFlags == 0);
    return Release(stream);
}

void TestConstructors() {
    Scale object{};
    object.m_base.m_refCount = 9;
    object.m_base.m_type = 0xdeadbeef;
    C1(&object, 2.0, 3.5, -4.0, OpType::Scale3D);
    Require(object.m_base.m_vptr != nullptr);
    Require(object.m_base.m_refCount == 1);
    Require(Fields(&object, 2.0, 3.5, -4.0, OpType::Scale3D));
    Require(object.m_base.m_type == 12);

    Scale second{};
    C2(&second, 0.5, 0.25, 1.0, OpType::ScaleY);
    Require(second.m_base.m_vptr == object.m_base.m_vptr && second.m_base.m_refCount == 1);
    Require(Fields(&second, 0.5, 0.25, 1.0, OpType::ScaleY));

    for (std::uint32_t type : {0u, 1u, 2u, 5u, 11u, 12u, 19u, 20u, 21u, 99u}) {
        Scale any{};
        C1(&any, 1.0, 2.0, 3.0, static_cast<OpType>(type));
        Require(any.m_base.m_type == type && any.m_base.m_refCount == 1);
        Scale* created = nullptr;
        Create2(&created, 4.0, 5.0, static_cast<OpType>(type));
        Require(created->m_base.m_type == type && created->m_z == 1.0);
        D0(created);
    }

    D2(&object);
    D1(&object);
    Require(Fields(&object, 2.0, 3.5, -4.0, OpType::Scale3D) && object.m_base.m_refCount == 1);
    D2(nullptr);
    D1(nullptr);
}

void TestCreateAndGetters() {
    Scale* two = nullptr;
    Require(Create2(&two, 2.0, 3.0, OpType::Scale) == &two);
    Require(Fields(two, 2.0, 3.0, 1.0, OpType::Scale) && two->m_base.m_refCount == 1);

    Scale* three = NewScale(-1.5, 0.0, 7.25, OpType::ScaleZ);
    Require(Fields(three, -1.5, 0.0, 7.25, OpType::ScaleZ));
    Require(three->m_base.m_type == 11);
    Require(GetX(three) == -1.5);
    Require(GetY(three) == 0.0);
    Require(GetZ(three) == 7.25);
    Require(three->m_base.m_vptr == two->m_base.m_vptr);

    Base* cloned = nullptr;
    Require(CloneOp(&cloned, three) == &cloned);
    auto* copy = reinterpret_cast<Scale*>(cloned);
    Require(copy != three && Fields(copy, -1.5, 0.0, 7.25, OpType::ScaleZ) && copy->m_base.m_refCount == 1);
    Require(three->m_base.m_refCount == 1);

    three->m_base.m_type = TypeValue(OpType::Perspective);
    Base* odd = nullptr;
    CloneOp(&odd, three);
    Require(Fields(reinterpret_cast<Scale*>(odd), -1.5, 0.0, 7.25, OpType::Perspective));
    D0(reinterpret_cast<Scale*>(odd));
    three->m_base.m_type = TypeValue(OpType::ScaleZ);

    D0(copy);
    D0(three);
    D0(two);
}

void TestQueries() {
    Scale* identity = NewScale(1.0, 1.0, 1.0, OpType::Scale3D);
    Require(IsIdentity(identity));
    Require(IsRepresentableIn2D(identity));
    Require(!IsAffectedByTransformOrigin(identity));

    Scale* flat = NewScale(2.0, 1.0, 1.0, OpType::ScaleX);
    Require(!IsIdentity(flat));
    Require(IsRepresentableIn2D(flat));
    Require(IsAffectedByTransformOrigin(flat));

    Scale* deep = NewScale(1.0, 1.0, 3.0, OpType::Scale);
    Require(!IsIdentity(deep));
    Require(!IsRepresentableIn2D(deep));
    Require(IsAffectedByTransformOrigin(deep));

    D0(deep);
    D0(flat);
    D0(identity);
}

void TestApply() {
    Scale* self = NewScale(2.0, 3.0, 4.0, OpType::Scale3D);
    WebCore::TransformationMatrix matrix;
    for (int row = 0; row < 4; ++row)
        for (int column = 0; column < 4; ++column) matrix.m_matrix[row][column] = row * 4 + column + 1;
    Require(!ApplyOp(self, matrix, WebCore::FloatSize{200.0f, 100.0f}));
    for (int column = 0; column < 4; ++column) {
        Require(matrix.m_matrix[0][column] == (column + 1) * 2.0);
        Require(matrix.m_matrix[1][column] == (column + 5) * 3.0);
        Require(matrix.m_matrix[2][column] == (column + 9) * 4.0);
        Require(matrix.m_matrix[3][column] == column + 13);
    }
    D0(self);
}

void TestEquality() {
    Scale* self = NewScale(2.0, 3.0, 4.0, OpType::Scale3D);
    Scale* same = NewScale(2.0, 3.0, 4.0, OpType::Scale3D);
    Scale* otherValue = NewScale(2.0, 3.0, 5.0, OpType::Scale3D);
    Scale* otherType = NewScale(2.0, 3.0, 4.0, OpType::Scale);
    Require(EqualOp(self, *AsBase(self)));
    Require(EqualOp(self, *AsBase(same)));
    Require(!EqualOp(self, *AsBase(otherValue)));
    Require(!EqualOp(self, *AsBase(otherType)));

    Base wide{};
    wide.m_type = TypeValue(OpType::Scale3D) | 0x100;
    Require(!EqualOp(self, wide));

    self->m_base.m_type = TypeValue(OpType::Perspective);
    Base perspective{};
    perspective.m_type = TypeValue(OpType::Perspective);
    RequireNotImplemented([&] { EqualOp(self, perspective); });
    self->m_base.m_type = TypeValue(OpType::Scale3D);

    D0(otherType);
    D0(otherValue);
    D0(same);
    D0(self);
}

void TestBlend() {
    Scale* self = NewScale(2.0, 4.0, 6.0, OpType::ScaleZ);
    Scale* quarter = Blended(self, nullptr, 0.25, true);
    Require(Fields(quarter, 1.75, 3.25, 4.75, OpType::ScaleZ) && quarter->m_base.m_refCount == 1);
    Scale* beyond = Blended(self, nullptr, 2.0, true);
    Require(Fields(beyond, 0.0, -2.0, -4.0, OpType::ScaleZ));

    Scale* sameTypeFrom = NewScale(10.0, 10.0, 10.0, OpType::ScaleZ);
    Scale* toIdentityIgnoresFrom = Blended(self, AsBase(sameTypeFrom), 0.5, true);
    Require(Fields(toIdentityIgnoresFrom, 1.5, 2.5, 3.5, OpType::ScaleZ));

    Scale* to = NewScale(3.0, 6.0, 9.0, OpType::Scale3D);
    Scale* from = NewScale(1.0, 2.0, 3.0, OpType::Scale3D);
    Scale* half = Blended(to, AsBase(from), 0.5, false);
    Require(Fields(half, 2.0, 4.0, 6.0, OpType::Scale3D) && half->m_base.m_refCount == 1);
    Scale* fromNull = Blended(to, nullptr, 0.5, false);
    Require(Fields(fromNull, 2.0, 3.5, 5.0, OpType::Scale3D));
    Require(to->m_base.m_refCount == 1 && from->m_base.m_refCount == 1);

    Scale* flat = NewScale(2.0, 2.0, 1.0, OpType::Scale);
    Require(Blended(to, AsBase(flat), 0.5, false) == to && to->m_base.m_refCount == 2);
    Require(Blended(to, AsBase(flat), 0.5, true) == to && to->m_base.m_refCount == 3);
    Scale* scaleX = NewScale(4.0, 1.0, 1.0, OpType::ScaleX);
    Scale* scaleY = NewScale(1.0, 5.0, 1.0, OpType::ScaleY);
    Require(Blended(scaleX, AsBase(scaleY), 0.5, false) == scaleX && scaleX->m_base.m_refCount == 2);
    Deref(AsBase(scaleX));
    Deref(AsBase(to));
    Deref(AsBase(to));

    D0(scaleY);
    D0(scaleX);
    D0(flat);
    D0(fromNull);
    D0(half);
    D0(from);
    D0(to);
    D0(toIdentityIgnoresFrom);
    D0(sameTypeFrom);
    D0(beyond);
    D0(quarter);
    D0(self);
}

void TestDump() {
    Scale* self = NewScale(2.0, 3.5, 1.0, OpType::Scale);
    Require(DumpToString(self) == "scale(2, 3.50, 1)");
    Scale* deep = NewScale(-0.5, 0.0, 10.0, OpType::Scale3D);
    Require(DumpToString(deep) == "scale3d(-0.50, 0, 10)");
    Scale* z = NewScale(1.0, 1.0, 2.0, OpType::ScaleZ);
    Require(DumpToString(z) == "scaleX(1, 1, 2)");
    Scale* x = NewScale(1.25, 1.0, 1.0, OpType::ScaleX);
    Require(DumpToString(x) == "scaleX(1.25, 1, 1)");
    Scale* y = NewScale(1.0, 4.0, 1.0, OpType::ScaleY);
    Require(DumpToString(y) == "scaleY(1, 4, 1)");

    TextStream stream = NewStream();
    stream.formattingFlags = 4;
    DumpOp(self, stream);
    Require(stream.formattingFlags == 4);
    Require(Release(stream) == "scale(2, 3.50, 1)");

    self->m_base.m_type = 0x40;
    Require(DumpToString(self) == "(2, 3.50, 1)");
    self->m_base.m_type = TypeValue(OpType::Matrix3D);
    Require(DumpToString(self) == "matrix3d(2, 3.50, 1)");
    self->m_base.m_type = TypeValue(OpType::Scale);

    D0(y);
    D0(x);
    D0(z);
    D0(deep);
    D0(self);
}

void TestVtableSlots() {
    Scale* self = NewScale(2.0, 3.0, 1.0, OpType::ScaleX);
    const WebCore::FloatSize box{200.0f, 100.0f};

    using DtorSlot = void (APS5_VABI*)(Scale*);
    using CloneSlot = Base** (APS5_VABI*)(Base**, const Scale*);
    using EqualSlot = bool (APS5_VABI*)(const Scale*, const Base&);
    using BoolSlot = bool (APS5_VABI*)(const Scale*);
    using ApplySlot = bool (APS5_VABI*)(const Scale*, WebCore::TransformationMatrix&, const WebCore::FloatSize&);
    using BlendSlot = Base** (APS5_VABI*)(Base**, Scale*, const Base*, double, bool);
    using DumpSlot = void (APS5_VABI*)(const Scale*, TextStream&);

    Base* cloned = nullptr;
    SlotAs<CloneSlot>(self, 2)(&cloned, self);
    auto* copy = reinterpret_cast<Scale*>(cloned);
    Require(copy != self && Fields(copy, 2.0, 3.0, 1.0, OpType::ScaleX));

    Require(SlotAs<EqualSlot>(self, 3)(self, *cloned));
    Require(!SlotAs<BoolSlot>(self, 4)(self));
    WebCore::TransformationMatrix matrix;
    Require(!SlotAs<ApplySlot>(self, 5)(self, matrix, box));
    Require(matrix.m_matrix[0][0] == 2.0 && matrix.m_matrix[1][1] == 3.0);

    Base* blended = nullptr;
    SlotAs<BlendSlot>(self, 6)(&blended, self, nullptr, 0.5, false);
    Require(Fields(reinterpret_cast<Scale*>(blended), 1.5, 2.0, 1.0, OpType::ScaleX));

    Require(SlotAs<BoolSlot>(self, 7)(self));
    Require(SlotAs<BoolSlot>(self, 8)(self));

    TextStream stream = NewStream();
    SlotAs<DumpSlot>(self, 9)(self, stream);
    Require(Release(stream) == "scaleX(2, 3, 1)");

    SlotAs<DtorSlot>(self, 1)(reinterpret_cast<Scale*>(blended));
    SlotAs<DtorSlot>(self, 1)(copy);
    SlotAs<DtorSlot>(self, 0)(self);
    _ZN3WTF8fastFreeEPv(self);
}

void TestInterop() {
    using WebCore::Length;
    using WebCore::LengthType;
    const auto translateCreate = _ZN7WebCore27TranslateTransformOperation6createERKNS_6LengthES3_S3_NS_18TransformOperation13OperationTypeE;
    const auto translateEqual = _ZNK7WebCore27TranslateTransformOperationeqERKNS_18TransformOperationE;
    const auto translateBlend = _ZN7WebCore27TranslateTransformOperation5blendEPKNS_18TransformOperationEdb;
    const auto translateD0 = _ZN7WebCore27TranslateTransformOperationD0Ev;
    const auto perspectiveEqual = _ZNK7WebCore29PerspectiveTransformOperationeqERKNS_18TransformOperationE;

    WebCore::IdentityTransformOperation* identity = nullptr;
    _ZN7WebCore26IdentityTransformOperation6createEv(&identity);
    WebCore::LegacyLength length{};
    length.m_intValue = 500;
    length.m_type = WebCore::LegacyLengthType::Fixed;
    WebCore::PerspectiveTransformOperation* perspective = nullptr;
    _ZN7WebCore29PerspectiveTransformOperation6createERKNS_6LengthE(&perspective, &length);
    Require(perspective->m_base.m_type == TypeValue(OpType::Perspective));

    const WebCore::TransformOperation::Type translateTypes[] = {
        WebCore::TransformOperation::Type::TranslateX, WebCore::TransformOperation::Type::TranslateY,
        WebCore::TransformOperation::Type::Translate, WebCore::TransformOperation::Type::TranslateZ,
        WebCore::TransformOperation::Type::Translate3D};
    const std::uint32_t storedTypes[] = {3, 4, 5, 15, 16};
    const OpType scaleTypes[] = {OpType::ScaleX, OpType::ScaleY, OpType::Scale, OpType::ScaleZ, OpType::Scale3D};

    for (int t = 0; t < 5; ++t) {
        auto translateRef = translateCreate(Length{1, LengthType::Fixed}, Length{2, LengthType::Fixed}, Length{3, LengthType::Fixed}, translateTypes[t]);
        auto* translate = static_cast<WebCore::TranslateTransformOperation*>(translateRef.m_ptr);
        const auto& translateAsLegacy = *reinterpret_cast<const Base*>(translate);
        Require(translateAsLegacy.m_type == storedTypes[t]);
        Require(!_ZNK7WebCore26IdentityTransformOperationeqERKNS_18TransformOperationE(identity, translateAsLegacy));

        for (OpType scaleType : scaleTypes) {
            Scale* scale = NewScale(2.0, 3.0, 4.0, scaleType);
            Require(!EqualOp(scale, translateAsLegacy));
            Require(Blended(scale, &translateAsLegacy, 0.5, false) == scale);
            Require(Blended(scale, &translateAsLegacy, 0.5, true) == scale);
            Require(scale->m_base.m_refCount == 3);

            const auto& scaleAsModern = *reinterpret_cast<const WebCore::TransformOperation*>(scale);
            Require(!translateEqual(translate, scaleAsModern));
            auto translateFromScale = translateBlend(translate, &scaleAsModern, 0.5, false);
            Require(translateFromScale.m_ptr == translate);
            translate->m_refCount = 1;
            scale->m_base.m_refCount = 1;
            D0(scale);
        }

        const auto& identityAsModern = *reinterpret_cast<const WebCore::TransformOperation*>(identity);
        Require(!translateEqual(translate, identityAsModern));
        Require(translateBlend(translate, &identityAsModern, 0.5, false).m_ptr == translate);
        translate->m_refCount = 1;

        Scale* malformed = NewScale(2.0, 3.0, 4.0, static_cast<OpType>(storedTypes[t]));
        RequireNotImplemented([&] { EqualOp(malformed, translateAsLegacy); });
        RequireNotImplemented([&] { Blended(malformed, &translateAsLegacy, 0.5, false); });
        Scale* toIdentity = Blended(malformed, &translateAsLegacy, 0.5, true);
        Require(Fields(toIdentity, 1.5, 2.0, 2.5, static_cast<OpType>(storedTypes[t])));
        D0(toIdentity);
        D0(malformed);
        translateD0(translate);
    }

    for (OpType scaleType : scaleTypes) {
        Scale* scale = NewScale(2.0, 3.0, 4.0, scaleType);
        Require(!EqualOp(scale, *identity));
        Require(!EqualOp(scale, perspective->m_base));
        Require(Blended(scale, identity, 0.5, false) == scale);
        Require(Blended(scale, &perspective->m_base, 0.5, false) == scale);
        Require(!_ZNK7WebCore26IdentityTransformOperationeqERKNS_18TransformOperationE(identity, *AsBase(scale)));
        Require(!perspectiveEqual(perspective, *AsBase(scale)));
        scale->m_base.m_refCount = 1;
        D0(scale);
    }
    Require(!_ZNK7WebCore26IdentityTransformOperationeqERKNS_18TransformOperationE(identity, perspective->m_base));
    Require(!perspectiveEqual(perspective, *identity));

    Scale* malformedIdentity = NewScale(2.0, 3.0, 4.0, OpType::Identity);
    RequireNotImplemented([&] { EqualOp(malformedIdentity, *identity); });
    RequireNotImplemented([&] { Blended(malformedIdentity, identity, 0.5, false); });
    D0(malformedIdentity);
    Scale* malformedPerspective = NewScale(2.0, 3.0, 4.0, OpType::Perspective);
    RequireNotImplemented([&] { EqualOp(malformedPerspective, perspective->m_base); });
    RequireNotImplemented([&] { Blended(malformedPerspective, &perspective->m_base, 0.5, false); });
    D0(malformedPerspective);

    _ZN7WebCore29PerspectiveTransformOperationD0Ev(perspective);
    _ZN7WebCore26IdentityTransformOperationD0Ev(identity);
}

void TestNullThis() {
    TextStream stream = NewStream();
    WebCore::TransformationMatrix matrix;
    Base other{};
    other.m_type = TypeValue(OpType::Scale);
    Base* result = nullptr;
    Require(ThrowsInvalid([&] { C1(nullptr, 1.0, 1.0, 1.0, OpType::Scale); }));
    Require(ThrowsInvalid([&] { C2(nullptr, 1.0, 1.0, 1.0, OpType::Scale); }));
    Require(ThrowsInvalid([&] { CloneOp(&result, nullptr); }));
    Require(ThrowsInvalid([&] { GetX(nullptr); }));
    Require(ThrowsInvalid([&] { GetY(nullptr); }));
    Require(ThrowsInvalid([&] { GetZ(nullptr); }));
    Require(ThrowsInvalid([&] { EqualOp(nullptr, other); }));
    Require(ThrowsInvalid([&] { BlendOp(&result, nullptr, nullptr, 0.5, false); }));
    Require(ThrowsInvalid([&] { IsIdentity(nullptr); }));
    Require(ThrowsInvalid([&] { IsRepresentableIn2D(nullptr); }));
    Require(ThrowsInvalid([&] { IsAffectedByTransformOrigin(nullptr); }));
    Require(ThrowsInvalid([&] { ApplyOp(nullptr, matrix, WebCore::FloatSize{1.0f, 1.0f}); }));
    Require(ThrowsInvalid([&] { DumpOp(nullptr, stream); }));
    Require(result == nullptr);
}

struct GuardedPages {
    unsigned char* base = nullptr;
    std::size_t pageSize = 0;

    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 3, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr);
        DWORD previous = 0;
        Require(VirtualProtect(base + pageSize, pageSize, PAGE_READONLY, &previous) != 0);
        Require(VirtualProtect(base + pageSize * 2, pageSize, PAGE_NOACCESS, &previous) != 0);
#else
        const long size = sysconf(_SC_PAGESIZE);
        Require(size > 0);
        pageSize = static_cast<std::size_t>(size);
        void* mapped = mmap(nullptr, pageSize * 3, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        base = static_cast<unsigned char*>(mapped);
        Require(mprotect(base + pageSize, pageSize, PROT_READ) == 0);
        Require(mprotect(base + pageSize * 2, pageSize, PROT_NONE) == 0);
#endif
    }

    GuardedPages(const GuardedPages&) = delete;
    GuardedPages& operator=(const GuardedPages&) = delete;

    ~GuardedPages() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 3);
#endif
    }

    unsigned char* ReadOnly() const { return base + pageSize; }
    unsigned char* Guard() const { return base + pageSize * 2; }
};

void TestGuestPointers() {
    GuardedPages pages;
    auto* guardOp = reinterpret_cast<Scale*>(pages.Guard());
    auto* roOp = reinterpret_cast<Scale*>(pages.ReadOnly());
    auto* guardBase = reinterpret_cast<const Base*>(pages.Guard());
    auto* guardResult = reinterpret_cast<Scale**>(pages.Guard());
    auto* roResult = reinterpret_cast<Scale**>(pages.ReadOnly());
    auto* roBaseResult = reinterpret_cast<Base**>(pages.ReadOnly());
    auto* guardMatrix = reinterpret_cast<WebCore::TransformationMatrix*>(pages.Guard());
    auto* roMatrix = reinterpret_cast<WebCore::TransformationMatrix*>(pages.ReadOnly());
    auto* guardBox = reinterpret_cast<const WebCore::FloatSize*>(pages.Guard());
    auto* guardStream = reinterpret_cast<TextStream*>(pages.Guard());
    auto* roStream = reinterpret_cast<TextStream*>(pages.ReadOnly());

    Scale* valid = NewScale(2.0, 3.0, 4.0, OpType::Scale3D);
    TextStream stream = NewStream();
    WebCore::TransformationMatrix matrix;
    Base* result = nullptr;
    Base foreign{};
    foreign.m_type = TypeValue(OpType::Rotate);

    RequireNotImplemented([&] { C1(guardOp, 1.0, 1.0, 1.0, OpType::Scale); });
    RequireNotImplemented([&] { C1(roOp, 1.0, 1.0, 1.0, OpType::Scale); });
    RequireNotImplemented([&] { Create3(guardResult, 1.0, 1.0, 1.0, OpType::Scale); });
    RequireNotImplemented([&] { Create2(roResult, 1.0, 1.0, OpType::Scale); });
    RequireNotImplemented([&] { CloneOp(roBaseResult, valid); });
    RequireNotImplemented([&] { CloneOp(&result, guardOp); });
    RequireNotImplemented([&] { GetX(guardOp); });
    RequireNotImplemented([&] { GetY(guardOp); });
    RequireNotImplemented([&] { GetZ(guardOp); });
    RequireNotImplemented([&] { EqualOp(guardOp, *AsBase(valid)); });
    RequireNotImplemented([&] { EqualOp(valid, *guardBase); });
    RequireNotImplemented([&] { IsIdentity(guardOp); });
    RequireNotImplemented([&] { IsRepresentableIn2D(guardOp); });
    RequireNotImplemented([&] { IsAffectedByTransformOrigin(guardOp); });
    RequireNotImplemented([&] { ApplyOp(guardOp, matrix, WebCore::FloatSize{1.0f, 1.0f}); });
    RequireNotImplemented([&] { ApplyOp(valid, *guardMatrix, WebCore::FloatSize{1.0f, 1.0f}); });
    RequireNotImplemented([&] { ApplyOp(valid, *roMatrix, WebCore::FloatSize{1.0f, 1.0f}); });
    RequireNotImplemented([&] { DumpOp(guardOp, stream); });
    RequireNotImplemented([&] { DumpOp(valid, *guardStream); });
    RequireNotImplemented([&] { DumpOp(valid, *roStream); });
    RequireNotImplemented([&] { BlendOp(&result, guardOp, nullptr, 0.5, false); });
    RequireNotImplemented([&] { BlendOp(&result, valid, guardBase, 0.5, false); });
    RequireNotImplemented([&] { BlendOp(roBaseResult, valid, nullptr, 0.5, false); });
    RequireNotImplemented([&] { BlendOp(roBaseResult, valid, nullptr, 0.5, true); });
    RequireNotImplemented([&] { BlendOp(roBaseResult, valid, &foreign, 0.5, false); });
    RequireNotImplemented([&] { BlendOp(&result, roOp, &foreign, 0.5, false); });
    Require(result == nullptr);
    Require(valid->m_base.m_refCount == 1);

    Require(!ApplyOp(valid, matrix, *guardBox));
    Require(matrix.m_matrix[2][2] == 4.0);
    D2(guardOp);
    D1(guardOp);

    D0(valid);
}

}  // namespace

int main() {
    TestConstructors();
    TestCreateAndGetters();
    TestQueries();
    TestApply();
    TestEquality();
    TestBlend();
    TestDump();
    TestVtableSlots();
    TestInterop();
    TestNullThis();
    TestGuestPointers();
    return 0;
}
