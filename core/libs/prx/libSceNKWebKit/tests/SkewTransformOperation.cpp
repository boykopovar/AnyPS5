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
using Skew = WebCore::SkewTransformOperation;

void Check(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "SkewTransformOperation check failed at line %d\n", line);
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

using Clone = WebCore::TransformOperationRef* (APS5_VABI*)(WebCore::TransformOperationRef*, const Skew*);
using SelfOrCopy = WebCore::TransformOperationRef* (APS5_VABI*)(WebCore::TransformOperationRef*, Skew*, const WebCore::FloatSize&);
using Equal = bool (APS5_VABI*)(const Skew*, const WebCore::TransformOperation&);
using Blend = WebCore::TransformOperationRef* (APS5_VABI*)(WebCore::TransformOperationRef*, Skew*, const WebCore::TransformOperation*, double, bool);
using Primitive = OpType (APS5_VABI*)(const Skew*);
using Predicate = bool (APS5_VABI*)(const Skew*);
using Destructor = void (APS5_VABI*)(Skew*);

constexpr Blend BlendOp = _ZN7WebCore22SkewTransformOperation5blendEPKNS_18TransformOperationEdb;

void* Slot(const Skew* object, int index) {
    return const_cast<void*>(static_cast<const void* const*>(object->m_vptr)[index]);
}

Skew* Made(double x, double y, OpType type) {
    WebCore::TransformOperationRef result{};
    Require(_ZN7WebCore22SkewTransformOperation6createEddNS_18TransformOperation13OperationTypeE(&result, x, y, type) == &result);
    Require(result.m_ptr != nullptr);
    return static_cast<Skew*>(result.m_ptr);
}

bool Same(const Skew* object, double x, double y, OpType type, std::uint32_t refCount = 1) {
    return object->m_angleX == x && object->m_angleY == y && object->m_type == type && object->m_refCount == refCount;
}

Skew* Blended(Skew* self, const WebCore::TransformOperation* from, double progress, bool toIdentity) {
    WebCore::TransformOperationRef result{};
    Require(BlendOp(&result, self, from, progress, toIdentity) == &result);
    return static_cast<Skew*>(result.m_ptr);
}

std::string Dump(const Skew* object) {
    StringBuilder builder{String()};
    builder.shouldCrashOnOverflow = true;
    builder.is8Bit = true;
    TextStream stream{builder};
    stream.formattingFlags = 0;
    stream.multiLineMode = false;
    stream.indent = 0;
    _ZNK7WebCore22SkewTransformOperation4dumpERN3WTF10TextStreamE(object, stream);
    String released = _ZN3WTF10TextStream7releaseEv(&stream);
    std::string result;
    if (!released.impl) return result;
    for (unsigned i = 0; i < released.impl->length; ++i)
        result.push_back(static_cast<char>(static_cast<const unsigned char*>(released.impl->data)[i]));
    return result;
}

void TestConstruction() {
    Skew constructed{};
    _ZN7WebCore22SkewTransformOperationC1EddNS_18TransformOperation13OperationTypeE(&constructed, 10, 20, OpType::Skew);
    Require(Same(&constructed, 10, 20, OpType::Skew) && constructed.m_vptr != nullptr);
    Skew base{};
    _ZN7WebCore22SkewTransformOperationC2EddNS_18TransformOperation13OperationTypeE(&base, 5, 0, OpType::SkewX);
    Require(Same(&base, 5, 0, OpType::SkewX) && base.m_vptr == constructed.m_vptr);
    _ZN7WebCore22SkewTransformOperationD2Ev(&base);
    _ZN7WebCore22SkewTransformOperationD1Ev(&constructed);
    Require(Same(&constructed, 10, 20, OpType::Skew));

    Skew* made = Made(30, 45, OpType::SkewY);
    Require(Same(made, 30, 45, OpType::SkewY));
    Require(_ZNK7WebCore22SkewTransformOperation6angleXEv(made) == 30);
    Require(_ZNK7WebCore22SkewTransformOperation6angleYEv(made) == 45);
    reinterpret_cast<Destructor>(Slot(made, 1))(made);

    WebCore::TransformOperationRef unused{};
    Require(ThrowsInvalid([&] { _ZN7WebCore22SkewTransformOperation6createEddNS_18TransformOperation13OperationTypeE(&unused, 1, 1, OpType::Scale); }));
    Require(ThrowsInvalid([&] {
        Skew bad{};
        _ZN7WebCore22SkewTransformOperationC1EddNS_18TransformOperation13OperationTypeE(&bad, 1, 1, OpType::Matrix);
    }));
    Require(unused.m_ptr == nullptr);
}

void TestQueries() {
    Skew* identity = Made(0, 0, OpType::Skew);
    Skew* skewed = Made(0, 15, OpType::SkewY);
    Require(_ZNK7WebCore22SkewTransformOperation10isIdentityEv(identity));
    Require(!_ZNK7WebCore22SkewTransformOperation10isIdentityEv(skewed));
    Require(!_ZNK7WebCore22SkewTransformOperation27isAffectedByTransformOriginEv(identity));
    Require(_ZNK7WebCore22SkewTransformOperation27isAffectedByTransformOriginEv(skewed));
    Require(reinterpret_cast<Predicate>(Slot(identity, 5))(identity));
    Require(reinterpret_cast<Predicate>(Slot(skewed, 9))(skewed));
    Require(reinterpret_cast<Predicate>(Slot(skewed, 10))(skewed));
    Require(reinterpret_cast<Primitive>(Slot(skewed, 8))(skewed) == OpType::SkewY);

    WebCore::TransformOperationRef same{};
    WebCore::FloatSize box{};
    Require(reinterpret_cast<SelfOrCopy>(Slot(skewed, 3))(&same, skewed, box) == &same);
    Require(same.m_ptr == skewed && skewed->m_refCount == 2);
    skewed->m_refCount = 1;

    Skew* object = Made(45, 0, OpType::Skew);
    WebCore::TransformationMatrix applied;
    Require(!_ZNK7WebCore22SkewTransformOperation5applyERNS_20TransformationMatrixERKNS_9FloatSizeE(object, applied, box));
    Require(std::fabs(applied.m_matrix[1][0] - 1.0) < 1e-12 && applied.m_matrix[0][1] == 0 && applied.m_matrix[0][0] == 1);

    for (Skew* each : {identity, skewed, object}) _ZN7WebCore22SkewTransformOperationD0Ev(each);
}

void TestCloneAndEquality() {
    Skew* object = Made(10, 20, OpType::Skew);
    WebCore::TransformOperationRef copy{};
    Require(_ZNK7WebCore22SkewTransformOperation5cloneEv(&copy, object) == &copy);
    Skew* cloned = static_cast<Skew*>(copy.m_ptr);
    Require(cloned != object && Same(cloned, 10, 20, OpType::Skew) && cloned->m_vptr == object->m_vptr);
    WebCore::TransformOperationRef viaSlot{};
    reinterpret_cast<Clone>(Slot(object, 2))(&viaSlot, object);
    Require(Same(static_cast<Skew*>(viaSlot.m_ptr), 10, 20, OpType::Skew));

    const auto equal = _ZNK7WebCore22SkewTransformOperationeqERKNS_18TransformOperationE;
    Require(equal(object, *cloned));
    Require(reinterpret_cast<Equal>(Slot(object, 4))(object, *cloned));
    Skew* otherValue = Made(10, 21, OpType::Skew);
    Skew* otherType = Made(10, 20, OpType::SkewX);
    Require(!equal(object, *otherValue));
    Require(!equal(object, *otherType));

    for (Skew* each : {object, cloned, static_cast<Skew*>(viaSlot.m_ptr), otherValue, otherType}) _ZN7WebCore22SkewTransformOperationD0Ev(each);
}

void TestBlend() {
    Skew* self = Made(20, 40, OpType::Skew);
    Skew* toIdentity = Blended(self, nullptr, 0.25, true);
    Require(Same(toIdentity, 15, 30, OpType::Skew));
    Skew* fromNothing = Blended(self, nullptr, 0.5, false);
    Require(Same(fromNothing, 10, 20, OpType::Skew));
    Skew* sameType = Made(10, 0, OpType::Skew);
    Skew* blended = Blended(self, sameType, 0.5, false);
    Require(Same(blended, 15, 20, OpType::Skew));
    WebCore::TransformOperationRef viaSlot{};
    reinterpret_cast<Blend>(Slot(self, 7))(&viaSlot, self, sameType, 1.0, false);
    Require(Same(static_cast<Skew*>(viaSlot.m_ptr), 20, 40, OpType::Skew));

    Skew* otherSkew = Made(1, 1, OpType::SkewX);
    Skew* unchanged = Blended(self, otherSkew, 0.5, false);
    Require(unchanged == self && self->m_refCount == 2);
    WebCore::TransformOperation scale{};
    scale.m_type = OpType::Scale;
    Require(Blended(self, &scale, 0.5, false) == self && self->m_refCount == 3);
    self->m_refCount = 1;

    for (Skew* each : {toIdentity, fromNothing, sameType, blended, static_cast<Skew*>(viaSlot.m_ptr), otherSkew, self})
        _ZN7WebCore22SkewTransformOperationD0Ev(each);
}

void TestDump() {
    Skew* both = Made(10, 2.5, OpType::Skew);
    Require(Dump(both) == "skew(10deg, 2.50deg)");
    Skew* x = Made(-30, 0, OpType::SkewX);
    Require(Dump(x) == "skewX(-30deg, 0deg)");
    Skew* y = Made(0, 0.75, OpType::SkewY);
    Require(Dump(y) == "skewY(0deg, 0.75deg)");
    for (Skew* each : {both, x, y}) _ZN7WebCore22SkewTransformOperationD0Ev(each);
}

void TestGuestFaults() {
    Skew* object = Made(1, 2, OpType::Skew);
    WebCore::TransformOperationRef result{};
    const auto* unreadable = reinterpret_cast<const WebCore::TransformOperation*>(std::uintptr_t{8});
    Require(Faults([] { _ZNK7WebCore22SkewTransformOperation6angleXEv(nullptr); }));
    Require(Faults([] { _ZNK7WebCore22SkewTransformOperation10isIdentityEv(nullptr); }));
    Require(Faults([&] { _ZNK7WebCore22SkewTransformOperation5cloneEv(&result, nullptr); }));
    Require(Faults([&] { _ZNK7WebCore22SkewTransformOperation5cloneEv(nullptr, object); }));
    Require(Faults([] { _ZN7WebCore22SkewTransformOperationC1EddNS_18TransformOperation13OperationTypeE(nullptr, 1, 1, OpType::Skew); }));
    Require(Faults([&] { _ZNK7WebCore22SkewTransformOperationeqERKNS_18TransformOperationE(object, *unreadable); }));
    Require(Faults([&] { BlendOp(&result, object, unreadable, 0.5, false); }));
    Require(result.m_ptr == nullptr);
    _ZN7WebCore22SkewTransformOperationD0Ev(object);
}

}

int main() {
    TestConstruction();
    TestQueries();
    TestCloneAndEquality();
    TestBlend();
    TestDump();
    TestGuestFaults();
    std::puts("SkewTransformOperation tests passed");
    return 0;
}
