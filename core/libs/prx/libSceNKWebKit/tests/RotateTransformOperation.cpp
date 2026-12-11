#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"

#include <cmath>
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
using Rotate = WebCore::RotateTransformOperation;

void Check(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "RotateTransformOperation check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

bool Near(double a, double b) {
    return std::fabs(a - b) < 1e-12;
}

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

using Clone = WebCore::TransformOperationRef* (APS5_VABI*)(WebCore::TransformOperationRef*, const Rotate*);
using SelfOrCopy = WebCore::TransformOperationRef* (APS5_VABI*)(WebCore::TransformOperationRef*, Rotate*, const WebCore::FloatSize&);
using Equal = bool (APS5_VABI*)(const Rotate*, const WebCore::TransformOperation&);
using Blend = WebCore::TransformOperationRef* (APS5_VABI*)(WebCore::TransformOperationRef*, Rotate*, const WebCore::TransformOperation*, double, bool);
using Primitive = OpType (APS5_VABI*)(const Rotate*);
using Predicate = bool (APS5_VABI*)(const Rotate*);
using Destructor = void (APS5_VABI*)(Rotate*);

constexpr Blend BlendOp = _ZN7WebCore24RotateTransformOperation5blendEPKNS_18TransformOperationEdb;
constexpr auto Rotate3d = _ZN7WebCore20TransformationMatrix8rotate3dEdddd;

void* Slot(const Rotate* object, int index) {
    return const_cast<void*>(static_cast<const void* const*>(object->m_vptr)[index]);
}

Rotate* Made(double x, double y, double z, double angle, OpType type) {
    WebCore::TransformOperationRef result{};
    Require(_ZN7WebCore24RotateTransformOperation6createEddddNS_18TransformOperation13OperationTypeE(&result, x, y, z, angle, type) == &result);
    Require(result.m_ptr != nullptr);
    return static_cast<Rotate*>(result.m_ptr);
}

bool Same(const Rotate* object, double x, double y, double z, double angle, OpType type, std::uint32_t refCount = 1) {
    return object->m_x == x && object->m_y == y && object->m_z == z && object->m_angle == angle && object->m_type == type && object->m_refCount == refCount;
}

Rotate* Blended(Rotate* self, const WebCore::TransformOperation* from, double progress, bool toIdentity) {
    WebCore::TransformOperationRef result{};
    Require(BlendOp(&result, self, from, progress, toIdentity) == &result);
    return static_cast<Rotate*>(result.m_ptr);
}

std::string Dump(const Rotate* object) {
    StringBuilder builder{String()};
    builder.shouldCrashOnOverflow = true;
    builder.is8Bit = true;
    TextStream stream{builder};
    stream.formattingFlags = 0;
    stream.multiLineMode = false;
    stream.indent = 0;
    _ZNK7WebCore24RotateTransformOperation4dumpERN3WTF10TextStreamE(object, stream);
    String released = _ZN3WTF10TextStream7releaseEv(&stream);
    std::string result;
    if (!released.impl) return result;
    for (unsigned i = 0; i < released.impl->length; ++i)
        result.push_back(static_cast<char>(static_cast<const unsigned char*>(released.impl->data)[i]));
    return result;
}

void TestRotate3d() {
    WebCore::TransformationMatrix xAxis;
    Require(&Rotate3d(&xAxis, 2, 0, 0, 90) == &xAxis);
    Require(Near(xAxis.m_matrix[1][1], 0) && Near(xAxis.m_matrix[1][2], 1) && Near(xAxis.m_matrix[2][1], -1) && xAxis.m_matrix[0][0] == 1 && xAxis.m_matrix[3][3] == 1);
    WebCore::TransformationMatrix yAxis;
    Rotate3d(&yAxis, 0, 1, 0, 30);
    Require(Near(yAxis.m_matrix[0][2], -0.5) && Near(yAxis.m_matrix[2][0], 0.5) && yAxis.m_matrix[1][1] == 1);
    WebCore::TransformationMatrix zAxis;
    Rotate3d(&zAxis, 0, 0, 1, 90);
    WebCore::TransformationMatrix rotated;
    _ZN7WebCore20TransformationMatrix6rotateEd(&rotated, 90);
    for (int row = 0; row < 4; ++row)
        for (int column = 0; column < 4; ++column) Require(Near(zAxis.m_matrix[row][column], rotated.m_matrix[row][column]));
    WebCore::TransformationMatrix diagonal;
    Rotate3d(&diagonal, 1, 1, 1, 120);
    Require(Near(diagonal.m_matrix[0][1], 1) && Near(diagonal.m_matrix[1][2], 1) && Near(diagonal.m_matrix[2][0], 1));
    Require(Near(diagonal.m_matrix[0][0], 0) && Near(diagonal.m_matrix[1][1], 0) && Near(diagonal.m_matrix[0][2], 0));
    WebCore::TransformationMatrix untouched;
    untouched.m_matrix[3][0] = 7;
    Rotate3d(&untouched, 0, 0, 0, 45);
    Require(untouched.m_matrix[3][0] == 7 && untouched.m_matrix[0][0] == 1 && untouched.m_matrix[0][1] == 0);
    WebCore::TransformationMatrix translated;
    translated.m_matrix[3][0] = 5;
    Rotate3d(&translated, 0, 0, 1, 90);
    Require(Near(translated.m_matrix[3][0], 5) && Near(translated.m_matrix[0][1], 1));
}

void TestConstruction() {
    Rotate constructed{};
    _ZN7WebCore24RotateTransformOperationC1EddddNS_18TransformOperation13OperationTypeE(&constructed, 1, 2, 3, 45, OpType::Rotate3D);
    Require(Same(&constructed, 1, 2, 3, 45, OpType::Rotate3D) && constructed.m_vptr != nullptr);
    Rotate base{};
    _ZN7WebCore24RotateTransformOperationC2EddddNS_18TransformOperation13OperationTypeE(&base, 1, 0, 0, 10, OpType::RotateX);
    Require(Same(&base, 1, 0, 0, 10, OpType::RotateX) && base.m_vptr == constructed.m_vptr);
    _ZN7WebCore24RotateTransformOperationD2Ev(&base);
    _ZN7WebCore24RotateTransformOperationD1Ev(&constructed);
    Require(Same(&constructed, 1, 2, 3, 45, OpType::Rotate3D));

    WebCore::TransformOperationRef flat{};
    Require(_ZN7WebCore24RotateTransformOperation6createEdNS_18TransformOperation13OperationTypeE(&flat, 30, OpType::Rotate) == &flat);
    Rotate* made = static_cast<Rotate*>(flat.m_ptr);
    Require(Same(made, 0, 0, 1, 30, OpType::Rotate));
    Require(_ZNK7WebCore24RotateTransformOperation1xEv(made) == 0);
    Require(_ZNK7WebCore24RotateTransformOperation1yEv(made) == 0);
    Require(_ZNK7WebCore24RotateTransformOperation1zEv(made) == 1);
    Require(_ZNK7WebCore24RotateTransformOperation5angleEv(made) == 30);
    reinterpret_cast<Destructor>(Slot(made, 1))(made);

    WebCore::TransformOperationRef unused{};
    Require(ThrowsInvalid([&] { _ZN7WebCore24RotateTransformOperation6createEdNS_18TransformOperation13OperationTypeE(&unused, 1, OpType::Skew); }));
    Require(ThrowsInvalid([&] {
        Rotate bad{};
        _ZN7WebCore24RotateTransformOperationC1EddddNS_18TransformOperation13OperationTypeE(&bad, 0, 0, 1, 1, OpType::Scale3D);
    }));
    Require(unused.m_ptr == nullptr);
}

void TestQueries() {
    Rotate* identity = Made(1, 1, 0, 0, OpType::Rotate3D);
    Rotate* flat = Made(0, 0, 1, 20, OpType::Rotate);
    Rotate* tilted = Made(1, 0, 0, 20, OpType::RotateX);
    Require(_ZNK7WebCore24RotateTransformOperation10isIdentityEv(identity));
    Require(!_ZNK7WebCore24RotateTransformOperation10isIdentityEv(flat));
    Require(!_ZNK7WebCore24RotateTransformOperation27isAffectedByTransformOriginEv(identity));
    Require(_ZNK7WebCore24RotateTransformOperation27isAffectedByTransformOriginEv(tilted));
    Require(_ZNK7WebCore24RotateTransformOperation19isRepresentableIn2DEv(identity));
    Require(_ZNK7WebCore24RotateTransformOperation19isRepresentableIn2DEv(flat));
    Require(!_ZNK7WebCore24RotateTransformOperation19isRepresentableIn2DEv(tilted));
    Require(reinterpret_cast<Predicate>(Slot(flat, 5))(flat) == false);
    Require(reinterpret_cast<Predicate>(Slot(tilted, 10))(tilted) == false);
    Require(reinterpret_cast<Primitive>(Slot(flat, 8))(flat) == OpType::Rotate);
    Require(reinterpret_cast<Primitive>(Slot(tilted, 8))(tilted) == OpType::Rotate3D);

    WebCore::TransformOperationRef same{};
    WebCore::FloatSize box{};
    Require(reinterpret_cast<SelfOrCopy>(Slot(flat, 3))(&same, flat, box) == &same);
    Require(same.m_ptr == flat && flat->m_refCount == 2);
    flat->m_refCount = 1;

    WebCore::TransformationMatrix applied2d;
    Require(!_ZNK7WebCore24RotateTransformOperation5applyERNS_20TransformationMatrixERKNS_9FloatSizeE(flat, applied2d, box));
    WebCore::TransformationMatrix expected2d;
    _ZN7WebCore20TransformationMatrix6rotateEd(&expected2d, 20);
    WebCore::TransformationMatrix applied3d;
    _ZNK7WebCore24RotateTransformOperation5applyERNS_20TransformationMatrixERKNS_9FloatSizeE(tilted, applied3d, box);
    WebCore::TransformationMatrix expected3d;
    Rotate3d(&expected3d, 1, 0, 0, 20);
    for (int row = 0; row < 4; ++row)
        for (int column = 0; column < 4; ++column) {
            Require(applied2d.m_matrix[row][column] == expected2d.m_matrix[row][column]);
            Require(applied3d.m_matrix[row][column] == expected3d.m_matrix[row][column]);
        }

    for (Rotate* each : {identity, flat, tilted}) _ZN7WebCore24RotateTransformOperationD0Ev(each);
}

void TestCloneAndEquality() {
    Rotate* object = Made(1, 2, 3, 40, OpType::Rotate3D);
    WebCore::TransformOperationRef copy{};
    Require(_ZNK7WebCore24RotateTransformOperation5cloneEv(&copy, object) == &copy);
    Rotate* cloned = static_cast<Rotate*>(copy.m_ptr);
    Require(cloned != object && Same(cloned, 1, 2, 3, 40, OpType::Rotate3D) && cloned->m_vptr == object->m_vptr);
    WebCore::TransformOperationRef viaSlot{};
    reinterpret_cast<Clone>(Slot(object, 2))(&viaSlot, object);
    Require(Same(static_cast<Rotate*>(viaSlot.m_ptr), 1, 2, 3, 40, OpType::Rotate3D));

    const auto equal = _ZNK7WebCore24RotateTransformOperationeqERKNS_18TransformOperationE;
    Require(equal(object, *cloned));
    Require(reinterpret_cast<Equal>(Slot(object, 4))(object, *cloned));
    Rotate* otherAngle = Made(1, 2, 3, 41, OpType::Rotate3D);
    Rotate* otherAxis = Made(1, 2, 4, 40, OpType::Rotate3D);
    Rotate* otherType = Made(1, 2, 3, 40, OpType::RotateZ);
    Require(!equal(object, *otherAngle) && !equal(object, *otherAxis) && !equal(object, *otherType));

    for (Rotate* each : {object, cloned, static_cast<Rotate*>(viaSlot.m_ptr), otherAngle, otherAxis, otherType}) _ZN7WebCore24RotateTransformOperationD0Ev(each);
}

void TestBlend() {
    Rotate* self = Made(0, 0, 2, 80, OpType::Rotate);
    Rotate* toIdentity = Blended(self, nullptr, 0.25, true);
    Require(Same(toIdentity, 0, 0, 2, 60, OpType::Rotate));
    Rotate* fromNothing = Blended(self, nullptr, 0.5, false);
    Require(Same(fromNothing, 0, 0, 1, 40, OpType::Rotate));

    Rotate* sameAxis = Made(0, 0, 5, 20, OpType::Rotate);
    Rotate* blended = Blended(self, sameAxis, 0.5, false);
    Require(Same(blended, 0, 0, 1, 50, OpType::Rotate));

    Rotate* zero = Made(1, 0, 0, 0, OpType::RotateX);
    Rotate* fromZero = Blended(self, zero, 0.25, false);
    Require(Same(fromZero, 0, 0, 1, 20, OpType::Rotate3D));
    Rotate* tilted = Made(0, 3, 0, 40, OpType::RotateY);
    Rotate* toZero = Blended(zero, tilted, 0.5, false);
    Require(Same(toZero, 0, 1, 0, 20, OpType::Rotate3D));
    WebCore::TransformOperationRef viaSlot{};
    reinterpret_cast<Blend>(Slot(tilted, 7))(&viaSlot, tilted, nullptr, 1.0, false);
    Require(Same(static_cast<Rotate*>(viaSlot.m_ptr), 0, 1, 0, 40, OpType::RotateY));

    WebCore::TransformOperation skew{};
    skew.m_type = OpType::Skew;
    Rotate* unchanged = Blended(self, &skew, 0.5, false);
    Require(unchanged == self && self->m_refCount == 2);
    self->m_refCount = 1;

    const std::uint64_t before = NotImplementedCalls_nid_no_patch();
    bool matrixPath = false;
    try {
        Blended(self, tilted, 0.5, false);
    } catch (const std::runtime_error&) {
        matrixPath = true;
    }
    Require(matrixPath && NotImplementedCalls_nid_no_patch() == before + 1);

    for (Rotate* each : {self, toIdentity, fromNothing, sameAxis, blended, zero, fromZero, tilted, toZero, static_cast<Rotate*>(viaSlot.m_ptr)})
        _ZN7WebCore24RotateTransformOperationD0Ev(each);
}

void TestDump() {
    Rotate* flat = Made(0, 0, 1, 45, OpType::Rotate);
    Require(Dump(flat) == "rotate(0, 0, 1, 45deg)");
    Rotate* deep = Made(1, 0.5, -1, 12.25, OpType::Rotate3D);
    Require(Dump(deep) == "rotate3d(1, 0.50, -1, 12.25deg)");
    Rotate* x = Made(1, 0, 0, 10, OpType::RotateX);
    Require(Dump(x) == "rotateX(1, 0, 0, 10deg)");
    Rotate* y = Made(0, 1, 0, 10, OpType::RotateY);
    Require(Dump(y) == "rotateY(0, 1, 0, 10deg)");
    Rotate* z = Made(0, 0, 1, 10, OpType::RotateZ);
    Require(Dump(z) == "rotateZ(0, 0, 1, 10deg)");
    for (Rotate* each : {flat, deep, x, y, z}) _ZN7WebCore24RotateTransformOperationD0Ev(each);
}

void TestGuestFaults() {
    Rotate* object = Made(0, 0, 1, 2, OpType::Rotate);
    WebCore::TransformOperationRef result{};
    const auto* unreadable = reinterpret_cast<const WebCore::TransformOperation*>(std::uintptr_t{8});
    Require(Faults([] { _ZNK7WebCore24RotateTransformOperation5angleEv(nullptr); }));
    Require(Faults([] { _ZNK7WebCore24RotateTransformOperation10isIdentityEv(nullptr); }));
    Require(Faults([&] { _ZNK7WebCore24RotateTransformOperation5cloneEv(&result, nullptr); }));
    Require(Faults([&] { _ZNK7WebCore24RotateTransformOperation5cloneEv(nullptr, object); }));
    Require(Faults([] { _ZN7WebCore24RotateTransformOperationC1EddddNS_18TransformOperation13OperationTypeE(nullptr, 0, 0, 1, 1, OpType::Rotate); }));
    Require(Faults([&] { _ZNK7WebCore24RotateTransformOperationeqERKNS_18TransformOperationE(object, *unreadable); }));
    Require(Faults([&] { BlendOp(&result, object, unreadable, 0.5, false); }));
    Require(result.m_ptr == nullptr);
    _ZN7WebCore24RotateTransformOperationD0Ev(object);
}

}

int main() {
    TestRotate3d();
    TestConstruction();
    TestQueries();
    TestCloneAndEquality();
    TestBlend();
    TestDump();
    TestGuestFaults();
    std::puts("RotateTransformOperation tests passed");
    return 0;
}
