#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>

#include "../src/WtfTextAbi.hpp"

namespace {

using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringBuilder;
using NKWebKit::WtfAbi::TextStream;
using OpType = WebCore::TransformOperation::Type;
using Scale = WebCore::ScaleTransformOperation;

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

template<typename Function> bool Faults(Function function) {
    const std::uint64_t before = NotImplementedCalls_nid_no_patch();
    bool thrown = false;
    try {
        function();
    } catch (const std::invalid_argument&) {
        return false;
    } catch (const std::runtime_error&) {
        thrown = true;
    }
    return thrown && NotImplementedCalls_nid_no_patch() == before;
}

using Create3 = WebCore::TransformOperationRef* (APS5_VABI*)(WebCore::TransformOperationRef*, double, double, double, OpType);
using Create2 = WebCore::TransformOperationRef* (APS5_VABI*)(WebCore::TransformOperationRef*, double, double, OpType);
using Clone = WebCore::TransformOperationRef* (APS5_VABI*)(WebCore::TransformOperationRef*, const Scale*);
using SelfOrCopy = WebCore::TransformOperationRef* (APS5_VABI*)(WebCore::TransformOperationRef*, Scale*, const WebCore::FloatSize&);
using Equal = bool (APS5_VABI*)(const Scale*, const WebCore::TransformOperation&);
using Blend = WebCore::TransformOperationRef* (APS5_VABI*)(WebCore::TransformOperationRef*, Scale*, const WebCore::TransformOperation*, double, bool);
using Primitive = OpType (APS5_VABI*)(const Scale*);
using Predicate = bool (APS5_VABI*)(const Scale*);
using Destructor = void (APS5_VABI*)(Scale*);

constexpr Create3 Create = _ZN7WebCore23ScaleTransformOperation6createEdddNS_18TransformOperation13OperationTypeE;
constexpr Create2 CreateXY = _ZN7WebCore23ScaleTransformOperation6createEddNS_18TransformOperation13OperationTypeE;
constexpr Blend BlendOp = _ZN7WebCore23ScaleTransformOperation5blendEPKNS_18TransformOperationEdb;

void* Slot(const Scale* object, int index) {
    return const_cast<void*>(static_cast<const void* const*>(object->m_vptr)[index]);
}

Scale* Made(double x, double y, double z, OpType type) {
    WebCore::TransformOperationRef result{};
    Require(Create(&result, x, y, z, type) == &result);
    Require(result.m_ptr != nullptr);
    return static_cast<Scale*>(result.m_ptr);
}

bool Same(const Scale* object, double x, double y, double z, OpType type, std::uint32_t refCount = 1) {
    return object->m_x == x && object->m_y == y && object->m_z == z && object->m_type == type && object->m_refCount == refCount;
}

Scale* Blended(Scale* self, const WebCore::TransformOperation* from, double progress, bool toIdentity) {
    WebCore::TransformOperationRef result{};
    Require(BlendOp(&result, self, from, progress, toIdentity) == &result);
    return static_cast<Scale*>(result.m_ptr);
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

std::string Dump(const Scale* object) {
    TextStream stream = NewStream();
    _ZNK7WebCore23ScaleTransformOperation4dumpERN3WTF10TextStreamE(object, stream);
    String released = _ZN3WTF10TextStream7releaseEv(&stream);
    std::string result;
    if (!released.impl) return result;
    for (unsigned i = 0; i < released.impl->length; ++i)
        result.push_back(static_cast<char>(static_cast<const unsigned char*>(released.impl->data)[i]));
    return result;
}

void TestConstruction() {
    Scale constructed{};
    _ZN7WebCore23ScaleTransformOperationC1EdddNS_18TransformOperation13OperationTypeE(&constructed, 2, 3, 4, OpType::Scale3D);
    Require(Same(&constructed, 2, 3, 4, OpType::Scale3D));
    Require(constructed.m_vptr != nullptr);
    Scale base{};
    _ZN7WebCore23ScaleTransformOperationC2EdddNS_18TransformOperation13OperationTypeE(&base, 5, 6, 1, OpType::ScaleX);
    Require(Same(&base, 5, 6, 1, OpType::ScaleX) && base.m_vptr == constructed.m_vptr);
    _ZN7WebCore23ScaleTransformOperationD2Ev(&base);
    _ZN7WebCore23ScaleTransformOperationD1Ev(&constructed);
    Require(Same(&constructed, 2, 3, 4, OpType::Scale3D));

    WebCore::TransformOperationRef twoD{};
    Require(CreateXY(&twoD, 7, 8, OpType::Scale) == &twoD);
    Scale* flat = static_cast<Scale*>(twoD.m_ptr);
    Require(Same(flat, 7, 8, 1, OpType::Scale));
    Require(_ZNK7WebCore23ScaleTransformOperation1xEv(flat) == 7);
    Require(_ZNK7WebCore23ScaleTransformOperation1yEv(flat) == 8);
    Require(_ZNK7WebCore23ScaleTransformOperation1zEv(flat) == 1);
    reinterpret_cast<Destructor>(Slot(flat, 1))(flat);

    WebCore::TransformOperationRef unused{};
    Require(ThrowsInvalid([&] { Create(&unused, 1, 1, 1, OpType::Translate); }));
    Require(ThrowsInvalid([&] { CreateXY(&unused, 1, 1, OpType::Rotate); }));
    Require(ThrowsInvalid([&] {
        Scale bad{};
        _ZN7WebCore23ScaleTransformOperationC1EdddNS_18TransformOperation13OperationTypeE(&bad, 1, 1, 1, OpType::Matrix);
    }));
    Require(unused.m_ptr == nullptr);
}

void TestQueries() {
    Scale* identity = Made(1, 1, 1, OpType::Scale);
    Scale* flat = Made(2, 1, 1, OpType::ScaleX);
    Scale* deep = Made(1, 1, 3, OpType::ScaleZ);
    Require(_ZNK7WebCore23ScaleTransformOperation10isIdentityEv(identity));
    Require(!_ZNK7WebCore23ScaleTransformOperation10isIdentityEv(flat));
    Require(!_ZNK7WebCore23ScaleTransformOperation27isAffectedByTransformOriginEv(identity));
    Require(_ZNK7WebCore23ScaleTransformOperation27isAffectedByTransformOriginEv(deep));
    Require(_ZNK7WebCore23ScaleTransformOperation19isRepresentableIn2DEv(flat));
    Require(!_ZNK7WebCore23ScaleTransformOperation19isRepresentableIn2DEv(deep));
    Require(reinterpret_cast<Predicate>(Slot(flat, 5))(flat) == false);
    Require(reinterpret_cast<Predicate>(Slot(deep, 9))(deep));
    Require(reinterpret_cast<Predicate>(Slot(deep, 10))(deep) == false);
    Require(reinterpret_cast<Primitive>(Slot(flat, 8))(flat) == OpType::Scale);
    Require(reinterpret_cast<Primitive>(Slot(deep, 8))(deep) == OpType::Scale3D);
    Scale* threeD = Made(2, 2, 1, OpType::Scale3D);
    Require(reinterpret_cast<Primitive>(Slot(threeD, 8))(threeD) == OpType::Scale3D);

    WebCore::TransformOperationRef same{};
    WebCore::FloatSize box{};
    Require(reinterpret_cast<SelfOrCopy>(Slot(flat, 3))(&same, flat, box) == &same);
    Require(same.m_ptr == flat && flat->m_refCount == 2);
    flat->m_refCount = 1;

    for (Scale* object : {identity, flat, deep, threeD}) _ZN7WebCore23ScaleTransformOperationD0Ev(object);
}

void TestApplyAndScale3d() {
    WebCore::TransformationMatrix matrix;
    for (int row = 0; row < 4; ++row)
        for (int column = 0; column < 4; ++column) matrix.m_matrix[row][column] = row * 4 + column + 1;
    Require(&_ZN7WebCore20TransformationMatrix7scale3dEddd(&matrix, 2, 3, 4) == &matrix);
    for (int column = 0; column < 4; ++column) {
        Require(matrix.m_matrix[0][column] == (column + 1) * 2);
        Require(matrix.m_matrix[1][column] == (column + 5) * 3);
        Require(matrix.m_matrix[2][column] == (column + 9) * 4);
        Require(matrix.m_matrix[3][column] == column + 13);
    }

    Scale* object = Made(2, -3, 0.5, OpType::Scale3D);
    WebCore::TransformationMatrix applied;
    WebCore::FloatSize box{10, 20};
    Require(!_ZNK7WebCore23ScaleTransformOperation5applyERNS_20TransformationMatrixERKNS_9FloatSizeE(object, applied, box));
    Require(applied.m_matrix[0][0] == 2 && applied.m_matrix[1][1] == -3 && applied.m_matrix[2][2] == 0.5 && applied.m_matrix[3][3] == 1);
    Require(applied.m_matrix[0][1] == 0 && applied.m_matrix[3][0] == 0);
    _ZN7WebCore23ScaleTransformOperationD0Ev(object);
}

void TestCloneAndEquality() {
    Scale* object = Made(2, 3, 4, OpType::Scale3D);
    WebCore::TransformOperationRef copy{};
    Require(_ZNK7WebCore23ScaleTransformOperation5cloneEv(&copy, object) == &copy);
    Scale* cloned = static_cast<Scale*>(copy.m_ptr);
    Require(cloned != object && Same(cloned, 2, 3, 4, OpType::Scale3D) && cloned->m_vptr == object->m_vptr);
    WebCore::TransformOperationRef viaSlot{};
    reinterpret_cast<Clone>(Slot(object, 2))(&viaSlot, object);
    Require(Same(static_cast<Scale*>(viaSlot.m_ptr), 2, 3, 4, OpType::Scale3D));

    const auto equal = _ZNK7WebCore23ScaleTransformOperationeqERKNS_18TransformOperationE;
    Require(equal(object, *cloned));
    Require(reinterpret_cast<Equal>(Slot(object, 4))(object, *cloned));
    Scale* otherValue = Made(2, 3, 5, OpType::Scale3D);
    Scale* otherType = Made(2, 3, 4, OpType::Scale);
    Require(!equal(object, *otherValue));
    Require(!equal(object, *otherType));
    WebCore::TransformOperation translate{};
    translate.m_type = OpType::Translate3D;
    Require(!equal(object, translate));

    for (Scale* each : {object, cloned, static_cast<Scale*>(viaSlot.m_ptr), otherValue, otherType}) _ZN7WebCore23ScaleTransformOperationD0Ev(each);
}

void TestBlend() {
    Scale* self = Made(3, 5, 1, OpType::ScaleX);
    Scale* toIdentity = Blended(self, nullptr, 0.5, true);
    Require(Same(toIdentity, 2, 3, 1, OpType::ScaleX));
    Scale* fromNothing = Blended(self, nullptr, 0.25, false);
    Require(Same(fromNothing, 1.5, 2, 1, OpType::ScaleX));

    Scale* sameType = Made(1, 1, 1, OpType::ScaleX);
    Scale* blended = Blended(self, sameType, 0.5, false);
    Require(Same(blended, 2, 3, 1, OpType::ScaleX));

    Scale* flat = Made(5, 5, 1, OpType::ScaleY);
    Scale* shared = Blended(self, flat, 0.5, false);
    Require(Same(shared, 4, 5, 1, OpType::Scale));

    Scale* deep = Made(1, 1, 3, OpType::ScaleZ);
    Scale* mixed = Blended(self, deep, 0.5, false);
    Require(Same(mixed, 2, 3, 2, OpType::Scale3D));
    WebCore::TransformOperationRef viaSlot{};
    reinterpret_cast<Blend>(Slot(self, 7))(&viaSlot, self, deep, 1.0, false);
    Require(Same(static_cast<Scale*>(viaSlot.m_ptr), 3, 5, 1, OpType::Scale3D));

    WebCore::TransformOperation rotate{};
    rotate.m_type = OpType::Rotate;
    Scale* unchanged = Blended(self, &rotate, 0.5, false);
    Require(unchanged == self && self->m_refCount == 2);
    self->m_refCount = 1;

    for (Scale* each : {toIdentity, fromNothing, sameType, blended, flat, shared, deep, mixed, static_cast<Scale*>(viaSlot.m_ptr), self})
        _ZN7WebCore23ScaleTransformOperationD0Ev(each);
}

void TestDump() {
    Scale* flat = Made(2, 4.5, 1, OpType::Scale);
    Require(Dump(flat) == "scale(2, 4.50, 1)");
    Scale* deep = Made(-1, 0.25, 3, OpType::Scale3D);
    Require(Dump(deep) == "scale3d(-1, 0.25, 3)");
    Scale* axis = Made(2, 1, 1, OpType::ScaleY);
    Require(Dump(axis) == "scaleY(2, 1, 1)");
    Scale* zAxis = Made(1, 1, 2, OpType::ScaleZ);
    Require(Dump(zAxis) == "scaleX(1, 1, 2)");
    for (Scale* each : {flat, deep, axis, zAxis}) _ZN7WebCore23ScaleTransformOperationD0Ev(each);
}

void TestGuestFaults() {
    Scale* object = Made(2, 2, 2, OpType::Scale3D);
    WebCore::TransformOperationRef result{};
    Require(Faults([] { _ZNK7WebCore23ScaleTransformOperation1xEv(nullptr); }));
    Require(Faults([] { _ZNK7WebCore23ScaleTransformOperation10isIdentityEv(nullptr); }));
    Require(Faults([&] { _ZNK7WebCore23ScaleTransformOperation5cloneEv(&result, nullptr); }));
    Require(Faults([&] { _ZNK7WebCore23ScaleTransformOperation5cloneEv(nullptr, object); }));
    Require(Faults([] {
        _ZN7WebCore23ScaleTransformOperationC1EdddNS_18TransformOperation13OperationTypeE(nullptr, 1, 1, 1, OpType::Scale);
    }));
    Require(Faults([&] {
        _ZNK7WebCore23ScaleTransformOperationeqERKNS_18TransformOperationE(object, *reinterpret_cast<const WebCore::TransformOperation*>(std::uintptr_t{8}));
    }));
    Require(Faults([&] { BlendOp(&result, object, reinterpret_cast<const WebCore::TransformOperation*>(std::uintptr_t{8}), 0.5, false); }));
    Require(result.m_ptr == nullptr);
    _ZN7WebCore23ScaleTransformOperationD0Ev(object);
}

}

int main() {
    TestConstruction();
    TestQueries();
    TestApplyAndScale3d();
    TestCloneAndEquality();
    TestBlend();
    TestDump();
    TestGuestFaults();
    std::puts("ScaleTransformOperation tests passed");
    return 0;
}
