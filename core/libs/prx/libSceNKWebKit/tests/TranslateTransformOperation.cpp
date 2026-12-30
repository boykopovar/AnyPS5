#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/LengthValue.hpp"
#include "prx/libSceNKWebKit/src/ProgramLength.hpp"
#include "prx/libSceNKWebKit/tests/DumpedText.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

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

namespace {

using NKWebKit::Transforms::BlendingContext616;
using NKWebKit::Transforms::CompositeOperation;
using NKWebKit::WtfAbi::LegacyTextStream;
using NKWebKit::WtfAbi::TextStream;
using WebCore::Length;
using WebCore::LengthType;
using OpType = WebCore::TransformOperation::Type;

void Check(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "TranslateTransformOperation check failed at line %d\n", line);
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

template<typename Function> bool ThrowsNotImplemented(Function function) {
    try {
        function();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

template<typename... TArguments>
struct Returning {
    using Function = WebCore::TransformOperation** APS5_VABI(WebCore::TransformOperation**, TArguments...);

    Function* function;

    WebCore::TransformOperationRef operator()(TArguments... arguments) const {
        WebCore::TransformOperationRef result;
        Require(function(&result.m_ptr, arguments...) == &result.m_ptr);
        return result;
    }
};

template<typename TFunction>
TFunction* Slot(const WebCore::TransformOperation* operation, std::size_t index) {
    return reinterpret_cast<TFunction*>(static_cast<void* const*>(operation->m_vptr)[index]);
}

template<typename TReturning>
TReturning ReturningSlot(const WebCore::TransformOperation* operation, std::size_t index) {
    return {Slot<typename TReturning::Function>(operation, index)};
}

using Create3 = Returning<const Length&, const Length&, const Length&, OpType>;
using Create2 = Returning<const Length&, const Length&, OpType>;
using Ctor3 = void (APS5_VABI*)(WebCore::TranslateTransformOperation*, const Length&, const Length&, const Length&, OpType);

constexpr Create3 CreateFixed{_ZN7WebCore27TranslateTransformOperation6createERKNS_6LengthES3_S3_NS_18TransformOperation13OperationTypeE};
constexpr Create2 CreateXY{_ZN7WebCore27TranslateTransformOperation6createERKNS_6LengthES3_NS_18TransformOperation13OperationTypeE};
constexpr Ctor3 Construct = _ZN7WebCore27TranslateTransformOperationC1ERKNS_6LengthES3_S3_NS_18TransformOperation13OperationTypeE;

using Dtor = void (APS5_VABI*)(WebCore::TranslateTransformOperation*);
using GetFloat = double (APS5_VABI*)(const WebCore::TranslateTransformOperation*, const WebCore::FloatSize&);
using IsBool = bool (APS5_VABI*)(const WebCore::TranslateTransformOperation*);
using Apply = bool (APS5_VABI*)(const WebCore::TranslateTransformOperation*, WebCore::TransformationMatrix&, const WebCore::FloatSize&);
using Dump = void (APS5_VABI*)(const WebCore::TranslateTransformOperation*, TextStream&);
using Equal = bool (APS5_VABI*)(const WebCore::TranslateTransformOperation*, const WebCore::TransformOperation&);
using EqualPointer = bool (APS5_VABI*)(const WebCore::TranslateTransformOperation*, const WebCore::TransformOperation*);
using Blend = Returning<WebCore::TranslateTransformOperation*, const WebCore::TransformOperation*, double, bool>;
using Clone = Returning<const WebCore::TranslateTransformOperation*>;

constexpr Dtor D0 = _ZN7WebCore27TranslateTransformOperationD0Ev;
constexpr Dtor D1 = _ZN7WebCore27TranslateTransformOperationD1Ev;
constexpr Dtor D2 = _ZN7WebCore27TranslateTransformOperationD2Ev;
constexpr GetFloat GetXSize = _ZNK7WebCore27TranslateTransformOperation1xERKNS_9FloatSizeE;
constexpr GetFloat GetYSize = _ZNK7WebCore27TranslateTransformOperation1yERKNS_9FloatSizeE;
constexpr GetFloat GetZSize = _ZNK7WebCore27TranslateTransformOperation1zERKNS_9FloatSizeE;
constexpr IsBool IsIdentity = _ZNK7WebCore27TranslateTransformOperation10isIdentityEv;
constexpr IsBool IsRepresentableIn2D = _ZNK7WebCore27TranslateTransformOperation19isRepresentableIn2DEv;
constexpr Apply ApplyOp = _ZNK7WebCore27TranslateTransformOperation5applyERNS_20TransformationMatrixERKNS_9FloatSizeE;
constexpr Dump DumpOp = _ZNK7WebCore27TranslateTransformOperation4dumpERN3WTF10TextStreamE;
constexpr Equal EqualOp = _ZNK7WebCore27TranslateTransformOperationeqERKNS_18TransformOperationE;
constexpr Blend BlendOp{_ZN7WebCore27TranslateTransformOperation5blendEPKNS_18TransformOperationEdb};
constexpr Clone CloneOp{_ZNK7WebCore27TranslateTransformOperation5cloneEv};

template<auto Getter>
Length GetLength(const WebCore::TranslateTransformOperation* self) {
    Length result;
    Require(Getter(&result, self) == &result);
    return result;
}

constexpr auto* GetX = &GetLength<_ZNK7WebCore27TranslateTransformOperation1xEv>;
constexpr auto* GetY = &GetLength<_ZNK7WebCore27TranslateTransformOperation1yEv>;
constexpr auto* GetZ = &GetLength<_ZNK7WebCore27TranslateTransformOperation1zEv>;

bool SameLength(const Length& length, int value, LengthType type) {
    return !length.m_isFloat && length.m_intValue == value && length.type() == type && !length.m_hasQuirk;
}

bool SameFloatOf(const WebCore::TranslateTransformOperation* operation, float x, float y, float z) {
    const WebCore::FloatSize box[2];
    return GetXSize(operation, *box) == x && GetYSize(operation, *box) == y && GetZSize(operation, *box) == z;
}

bool SameFloatLength(const Length& length, float value, LengthType type) {
    return length.m_isFloat && length.m_floatValue == value && length.type() == type && !length.m_hasQuirk;
}

void TestConstructors() {
    WebCore::TranslateTransformOperation object;
    Construct(&object, Length{10, LengthType::Fixed}, Length{20, LengthType::Percent}, Length{30, LengthType::Fixed}, OpType::Translate3D);
    Require(object.m_refCount == 1);
    Require(object.m_type == OpType::Translate3D);
    Require(object.m_vptr != nullptr);
    Require(SameLength(object.m_x, 10, LengthType::Fixed));
    Require(SameLength(object.m_y, 20, LengthType::Percent));
    Require(SameLength(object.m_z, 30, LengthType::Fixed));

    WebCore::TranslateTransformOperation copyConstructed;
    _ZN7WebCore27TranslateTransformOperationC2ERKNS_6LengthES3_S3_NS_18TransformOperation13OperationTypeE(
        &copyConstructed, Length{1, LengthType::Fixed}, Length{2, LengthType::Fixed}, Length{3, LengthType::Fixed}, OpType::Translate);
    Require(copyConstructed.m_refCount == 1 && copyConstructed.m_type == OpType::Translate);
    Require(SameLength(copyConstructed.m_x, 1, LengthType::Fixed));

    Require(ThrowsInvalid([&] {
        WebCore::TranslateTransformOperation bad;
        Construct(&bad, Length{1, LengthType::Fixed}, Length{2, LengthType::Fixed}, Length{3, LengthType::Fixed}, OpType::Scale);
    }));
    Require(ThrowsInvalid([&] { CreateXY(Length{1, LengthType::Fixed}, Length{2, LengthType::Fixed}, OpType::RotateY); }));
    Require(ThrowsInvalid([&] { CreateFixed(Length{1, LengthType::Fixed}, Length{2, LengthType::Fixed}, Length{3, LengthType::Fixed}, OpType::Skew); }));

    Require(ThrowsInvalid([&] { D2(nullptr); }));
    Require(ThrowsInvalid([&] { D1(nullptr); }));

    Require(ThrowsNotImplemented([&] {
        WebCore::TranslateTransformOperation calculated;
        Construct(&calculated, Length{LengthType::Calculated}, Length{2, LengthType::Fixed}, Length{3, LengthType::Fixed}, OpType::Translate);
    }));
    Require(ThrowsNotImplemented([&] {
        WebCore::TranslateTransformOperation calculated;
        Construct(&calculated, Length{1, LengthType::Fixed}, Length{LengthType::Calculated}, Length{3, LengthType::Fixed}, OpType::Translate);
    }));
    Require(ThrowsNotImplemented([&] {
        WebCore::TranslateTransformOperation calculated;
        Construct(&calculated, Length{1, LengthType::Fixed}, Length{2, LengthType::Fixed}, Length{LengthType::Calculated}, OpType::Translate);
    }));
}

void TestCreate() {
    auto twoArg = CreateXY(Length{10, LengthType::Fixed}, Length{20, LengthType::Percent}, OpType::Translate);
    Require(twoArg.m_ptr != nullptr);
    Require(twoArg.m_ptr->m_refCount == 1);
    Require(twoArg.m_ptr->m_type == OpType::Translate);
    auto* operation = static_cast<WebCore::TranslateTransformOperation*>(twoArg.m_ptr);
    Require(SameLength(operation->m_x, 10, LengthType::Fixed));
    Require(SameLength(operation->m_y, 20, LengthType::Percent));
    Require(SameLength(operation->m_z, 0, LengthType::Fixed));

    auto threeArg = CreateFixed(Length{1, LengthType::Fixed}, Length{2, LengthType::Fixed}, Length{3, LengthType::Fixed}, OpType::TranslateZ);
    Require(threeArg.m_ptr != nullptr && threeArg.m_ptr->m_refCount == 1);
    Require(threeArg.m_ptr->m_type == OpType::TranslateZ);
    auto* zOperation = static_cast<WebCore::TranslateTransformOperation*>(threeArg.m_ptr);
    Require(SameLength(zOperation->m_x, 1, LengthType::Fixed));
    Require(SameLength(zOperation->m_y, 2, LengthType::Fixed));
    Require(SameLength(zOperation->m_z, 3, LengthType::Fixed));

    Require(SameLength(GetX(operation), 10, LengthType::Fixed));
    Require(SameLength(GetY(operation), 20, LengthType::Percent));
    Require(SameLength(GetZ(zOperation), 3, LengthType::Fixed));

    auto floatLengths = CreateFixed(Length{1.5f, LengthType::Fixed}, Length{2.25f, LengthType::Fixed}, Length{0.5f, LengthType::Fixed}, OpType::Translate);
    auto* floatLengthsSelf = static_cast<WebCore::TranslateTransformOperation*>(floatLengths.m_ptr);
    Require(SameFloatLength(GetX(floatLengthsSelf), 1.5f, LengthType::Fixed));
    Require(SameFloatLength(GetY(floatLengthsSelf), 2.25f, LengthType::Fixed));
    Require(SameFloatLength(GetZ(floatLengthsSelf), 0.5f, LengthType::Fixed));

    Require(ThrowsNotImplemented([&] { CreateXY(Length{LengthType::Calculated}, Length{2, LengthType::Fixed}, OpType::Translate); }));
    Require(ThrowsNotImplemented([&] { CreateFixed(Length{1, LengthType::Fixed}, Length{2, LengthType::Fixed}, Length{LengthType::Calculated}, OpType::TranslateZ); }));

    D0(floatLengthsSelf);
    D0(operation);
    D0(zOperation);
}

void TestFloatGetters() {
    auto operation = CreateFixed(Length{10, LengthType::Fixed}, Length{25, LengthType::Percent}, Length{12, LengthType::Percent}, OpType::Translate);
    auto* self = static_cast<WebCore::TranslateTransformOperation*>(operation.m_ptr);
    const WebCore::FloatSize borderBox{200.0f, 100.0f};
    Require(GetXSize(self, borderBox) == 10.0f);
    Require(GetYSize(self, borderBox) == 25.0f);
    Require(GetZSize(self, borderBox) == 0.12f);

    auto percent = CreateFixed(Length{50, LengthType::Percent}, Length{0, LengthType::Fixed}, Length{0, LengthType::Fixed}, OpType::Translate);
    auto* percentSelf = static_cast<WebCore::TranslateTransformOperation*>(percent.m_ptr);
    Require(GetXSize(percentSelf, borderBox) == 100.0f);
    Require(GetYSize(percentSelf, borderBox) == 0.0f);

    auto floatLength = CreateFixed(Length{1.5f, LengthType::Fixed}, Length{0, LengthType::Fixed}, Length{0, LengthType::Fixed}, OpType::Translate);
    auto* floatSelf = static_cast<WebCore::TranslateTransformOperation*>(floatLength.m_ptr);
    Require(GetXSize(floatSelf, borderBox) == 1.5f);

    auto fillLength = CreateFixed(Length{LengthType::FillAvailable}, Length{LengthType::Auto}, Length{0, LengthType::Fixed}, OpType::Translate);
    auto* fillSelf = static_cast<WebCore::TranslateTransformOperation*>(fillLength.m_ptr);
    Require(GetXSize(fillSelf, borderBox) == 200.0f);
    Require(GetYSize(fillSelf, borderBox) == 100.0f);

    Require(ThrowsNotImplemented([&] { CreateFixed(Length{LengthType::Calculated}, Length{LengthType::Calculated}, Length{LengthType::Calculated}, OpType::Translate); }));

    D0(floatSelf);
    D0(fillSelf);
    D0(percentSelf);
    D0(self);
}

void TestIdentityAnd2D() {
    auto identity = CreateFixed(Length{0, LengthType::Fixed}, Length{0, LengthType::Fixed}, Length{0, LengthType::Fixed}, OpType::Translate);
    auto* identitySelf = static_cast<WebCore::TranslateTransformOperation*>(identity.m_ptr);
    Require(IsIdentity(identitySelf));
    D0(identitySelf);

    auto floatZero = CreateFixed(Length{0.0f, LengthType::Fixed}, Length{0.0f, LengthType::Fixed}, Length{0, LengthType::Fixed}, OpType::Translate);
    auto* floatZeroSelf = static_cast<WebCore::TranslateTransformOperation*>(floatZero.m_ptr);
    Require(IsIdentity(floatZeroSelf));
    D0(floatZeroSelf);

    auto moved = CreateFixed(Length{1, LengthType::Fixed}, Length{0, LengthType::Fixed}, Length{0, LengthType::Fixed}, OpType::TranslateX);
    auto* movedSelf = static_cast<WebCore::TranslateTransformOperation*>(moved.m_ptr);
    Require(!IsIdentity(movedSelf));
    D0(movedSelf);

    auto percentZero = CreateFixed(Length{0, LengthType::Percent}, Length{0, LengthType::Fixed}, Length{0, LengthType::Fixed}, OpType::Translate);
    auto* percentZeroSelf = static_cast<WebCore::TranslateTransformOperation*>(percentZero.m_ptr);
    Require(IsIdentity(percentZeroSelf));
    D0(percentZeroSelf);

    auto percentMoved = CreateFixed(Length{50, LengthType::Percent}, Length{0, LengthType::Fixed}, Length{0, LengthType::Fixed}, OpType::Translate);
    auto* percentMovedSelf = static_cast<WebCore::TranslateTransformOperation*>(percentMoved.m_ptr);
    Require(!IsIdentity(percentMovedSelf));
    D0(percentMovedSelf);

    auto autoMember = CreateFixed(Length{LengthType::Auto}, Length{0, LengthType::Fixed}, Length{0, LengthType::Fixed}, OpType::Translate);
    auto* autoMemberSelf = static_cast<WebCore::TranslateTransformOperation*>(autoMember.m_ptr);
    Require(!IsIdentity(autoMemberSelf));
    D0(autoMemberSelf);

    auto fillMember = CreateFixed(Length{LengthType::FillAvailable}, Length{0, LengthType::Fixed}, Length{0, LengthType::Fixed}, OpType::Translate);
    auto* fillMemberSelf = static_cast<WebCore::TranslateTransformOperation*>(fillMember.m_ptr);
    Require(!IsIdentity(fillMemberSelf));
    D0(fillMemberSelf);

    Require(ThrowsNotImplemented([&] { CreateFixed(Length{0, LengthType::Fixed}, Length{LengthType::Calculated}, Length{0, LengthType::Fixed}, OpType::Translate); }));

    auto flat = CreateFixed(Length{10, LengthType::Fixed}, Length{20, LengthType::Fixed}, Length{0, LengthType::Fixed}, OpType::Translate);
    auto* flatSelf = static_cast<WebCore::TranslateTransformOperation*>(flat.m_ptr);
    Require(IsRepresentableIn2D(flatSelf));
    D0(flatSelf);

    auto deep = CreateFixed(Length{10, LengthType::Fixed}, Length{20, LengthType::Fixed}, Length{5, LengthType::Fixed}, OpType::TranslateZ);
    auto* deepSelf = static_cast<WebCore::TranslateTransformOperation*>(deep.m_ptr);
    Require(!IsRepresentableIn2D(deepSelf));
    D0(deepSelf);

    auto autoZ = CreateFixed(Length{10, LengthType::Fixed}, Length{20, LengthType::Fixed}, Length{LengthType::Auto}, OpType::Translate);
    auto* autoZSelf = static_cast<WebCore::TranslateTransformOperation*>(autoZ.m_ptr);
    Require(!IsRepresentableIn2D(autoZSelf));
    D0(autoZSelf);

    auto percentZ = CreateFixed(Length{10, LengthType::Fixed}, Length{20, LengthType::Fixed}, Length{12, LengthType::Percent}, OpType::TranslateZ);
    auto* percentZSelf = static_cast<WebCore::TranslateTransformOperation*>(percentZ.m_ptr);
    Require(!IsRepresentableIn2D(percentZSelf));
    D0(percentZSelf);
}

void TestApply() {
    auto operation = CreateFixed(Length{10, LengthType::Fixed}, Length{20, LengthType::Fixed}, Length{5, LengthType::Fixed}, OpType::Translate3D);
    auto* self = static_cast<WebCore::TranslateTransformOperation*>(operation.m_ptr);
    WebCore::TransformationMatrix matrix;
    Require(!ApplyOp(self, matrix, WebCore::FloatSize{200.0f, 100.0f}));
    Require(matrix.m_matrix[3][0] == 10.0);
    Require(matrix.m_matrix[3][1] == 20.0);
    Require(matrix.m_matrix[3][2] == 5.0);
    Require(matrix.m_matrix[0][0] == 1.0 && matrix.m_matrix[1][1] == 1.0 && matrix.m_matrix[2][2] == 1.0 && matrix.m_matrix[3][3] == 1.0);

    auto percent = CreateFixed(Length{50, LengthType::Percent}, Length{0, LengthType::Fixed}, Length{0, LengthType::Fixed}, OpType::Translate);
    auto* percentSelf = static_cast<WebCore::TranslateTransformOperation*>(percent.m_ptr);
    WebCore::TransformationMatrix percentMatrix;
    Require(ApplyOp(percentSelf, percentMatrix, WebCore::FloatSize{200.0f, 100.0f}));
    Require(percentMatrix.m_matrix[3][0] == 100.0);
    D0(percentSelf);

    auto percentZ = CreateFixed(Length{0, LengthType::Fixed}, Length{0, LengthType::Fixed}, Length{12, LengthType::Percent}, OpType::Translate);
    auto* percentZSelf = static_cast<WebCore::TranslateTransformOperation*>(percentZ.m_ptr);
    WebCore::TransformationMatrix percentZMatrix;
    Require(!ApplyOp(percentZSelf, percentZMatrix, WebCore::FloatSize{200.0f, 100.0f}));
    Require(percentZMatrix.m_matrix[3][2] == static_cast<double>(0.12f));
    D0(percentZSelf);

    auto percentY = CreateFixed(Length{0, LengthType::Fixed}, Length{50, LengthType::Percent}, Length{0, LengthType::Fixed}, OpType::Translate);
    auto* percentYSelf = static_cast<WebCore::TranslateTransformOperation*>(percentY.m_ptr);
    WebCore::TransformationMatrix percentYMatrix;
    Require(ApplyOp(percentYSelf, percentYMatrix, WebCore::FloatSize{200.0f, 100.0f}));
    Require(percentYMatrix.m_matrix[3][1] == 50.0);
    D0(percentYSelf);

    D0(self);
}

void TestCloneAndEquality() {
    auto operation = CreateFixed(Length{10, LengthType::Fixed}, Length{20, LengthType::Fixed}, Length{30, LengthType::Fixed}, OpType::Translate);
    auto* self = static_cast<WebCore::TranslateTransformOperation*>(operation.m_ptr);
    auto clone = CloneOp(self);
    Require(clone.m_ptr != nullptr && clone.m_ptr != self);
    Require(clone.m_ptr->m_refCount == 1);
    Require(self->m_refCount == 1);
    auto* cloneSelf = static_cast<WebCore::TranslateTransformOperation*>(clone.m_ptr);
    Require(EqualOp(self, *clone.m_ptr));
    Require(EqualOp(cloneSelf, *self));

    auto other = CreateFixed(Length{11, LengthType::Fixed}, Length{20, LengthType::Fixed}, Length{30, LengthType::Fixed}, OpType::Translate);
    Require(!EqualOp(self, *other.m_ptr));
    auto otherY = CreateFixed(Length{10, LengthType::Fixed}, Length{21, LengthType::Fixed}, Length{30, LengthType::Fixed}, OpType::Translate);
    Require(!EqualOp(self, *otherY.m_ptr));
    auto otherZ = CreateFixed(Length{10, LengthType::Fixed}, Length{20, LengthType::Fixed}, Length{31, LengthType::Fixed}, OpType::Translate);
    Require(!EqualOp(self, *otherZ.m_ptr));

    auto floatVariant = CreateFixed(Length{10.0f, LengthType::Fixed}, Length{20, LengthType::Fixed}, Length{30, LengthType::Fixed}, OpType::Translate);
    Require(EqualOp(self, *floatVariant.m_ptr));

    auto undefined = CreateFixed(Length{LengthType::Undefined}, Length{LengthType::Undefined}, Length{LengthType::Undefined}, OpType::Translate);
    auto undefinedClone = CloneOp(static_cast<WebCore::TranslateTransformOperation*>(undefined.m_ptr));
    Require(EqualOp(static_cast<WebCore::TranslateTransformOperation*>(undefined.m_ptr), *undefinedClone.m_ptr));

    auto quirk = CreateFixed(Length{10, LengthType::Fixed, true}, Length{20, LengthType::Fixed}, Length{30, LengthType::Fixed}, OpType::Translate);
    Require(!EqualOp(self, *quirk.m_ptr));

    auto translateX = CreateXY(Length{10, LengthType::Fixed}, Length{0, LengthType::Fixed}, OpType::TranslateX);
    Require(!EqualOp(self, *translateX.m_ptr));

    auto* otherSelf = static_cast<WebCore::TranslateTransformOperation*>(other.m_ptr);
    otherSelf->m_type = OpType::Scale;
    Require(!EqualOp(self, *other.m_ptr));
    otherSelf->m_type = OpType::Translate;

    Require(ThrowsNotImplemented([&] { CreateFixed(Length{LengthType::Calculated}, Length{20, LengthType::Fixed}, Length{30, LengthType::Fixed}, OpType::Translate); }));

    Require(ThrowsInvalid([&] {
        auto equalPointer = reinterpret_cast<EqualPointer>(EqualOp);
        equalPointer(nullptr, self);
    }));

    D0(cloneSelf);
    D0(static_cast<WebCore::TranslateTransformOperation*>(translateX.m_ptr));
    D0(static_cast<WebCore::TranslateTransformOperation*>(other.m_ptr));
    D0(static_cast<WebCore::TranslateTransformOperation*>(otherY.m_ptr));
    D0(static_cast<WebCore::TranslateTransformOperation*>(otherZ.m_ptr));
    D0(static_cast<WebCore::TranslateTransformOperation*>(floatVariant.m_ptr));
    D0(static_cast<WebCore::TranslateTransformOperation*>(undefined.m_ptr));
    D0(static_cast<WebCore::TranslateTransformOperation*>(undefinedClone.m_ptr));
    D0(static_cast<WebCore::TranslateTransformOperation*>(quirk.m_ptr));
    D0(self);
}

std::string DumpToString(const WebCore::TranslateTransformOperation* self) {
    const std::string text = DumpedText([&](TextStream& stream) {
        DumpOp(self, stream);
        Require(NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V610 || stream.formattingFlags == 0);
    });
    LegacyTextStream legacy{{NKWebKit::WtfAbi::String()}};
    legacy.text.shouldCrashOnOverflow = true;
    legacy.text.is8Bit = true;
    auto& legacyStream = reinterpret_cast<TextStream&>(legacy);
    DumpOp(self, legacyStream);
    Require((NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V610 || legacy.formattingFlags == 0) && legacy.indent == 0 && !legacy.multiLineMode);
    const NKWebKit::WtfAbi::String released = _ZN3WTF10TextStream7releaseEv(&legacyStream);
    Require(released.impl && std::string(static_cast<const char*>(released.impl->data), released.impl->length) == text);
    return text;
}

void TestDump() {
    auto operation = CreateFixed(Length{10, LengthType::Fixed}, Length{20, LengthType::Fixed}, Length{0, LengthType::Fixed}, OpType::Translate);
    auto* self = static_cast<WebCore::TranslateTransformOperation*>(operation.m_ptr);
    Require(DumpToString(self) == "translate(10px, 20px, 0px)");

    auto percent = CreateFixed(Length{50, LengthType::Percent}, Length{1.5f, LengthType::Fixed}, Length{0, LengthType::Fixed}, OpType::Translate3D);
    auto* percentSelf = static_cast<WebCore::TranslateTransformOperation*>(percent.m_ptr);
    Require(DumpToString(percentSelf) == "translate3d(50%, 1.50px, 0px)");

    auto quirk = CreateFixed(Length{10, LengthType::Fixed, true}, Length{20, LengthType::Fixed}, Length{0, LengthType::Fixed}, OpType::Translate);
    auto* quirkSelf = static_cast<WebCore::TranslateTransformOperation*>(quirk.m_ptr);
    Require(DumpToString(quirkSelf) == "translate(10px has-quirk, 20px, 0px)");

    auto intrinsic = CreateFixed(Length{7, LengthType::FillAvailable}, Length{7, LengthType::MinContent}, Length{0, LengthType::Fixed}, OpType::Translate);
    auto* intrinsicSelf = static_cast<WebCore::TranslateTransformOperation*>(intrinsic.m_ptr);
    Require(DumpToString(intrinsicSelf) == "translate(fill-available 7, min-content 7, 0px)");

    auto named = CreateFixed(Length{LengthType::Auto}, Length{LengthType::Undefined}, Length{LengthType::Content}, OpType::Translate);
    auto* namedSelf = static_cast<WebCore::TranslateTransformOperation*>(named.m_ptr);
    Require(DumpToString(namedSelf) == "translate(auto, undefined, content)");

    auto floatZ = CreateFixed(Length{10, LengthType::Fixed}, Length{20, LengthType::Fixed}, Length{2.25f, LengthType::Fixed}, OpType::Translate);
    auto* floatZSelf = static_cast<WebCore::TranslateTransformOperation*>(floatZ.m_ptr);
    Require(DumpToString(floatZSelf) == "translate(10px, 20px, 2.25px)");

    Require(ThrowsNotImplemented([&] { CreateFixed(Length{LengthType::Calculated}, Length{20, LengthType::Fixed}, Length{0, LengthType::Fixed}, OpType::Translate); }));

    auto unknownType = CreateFixed(Length{10, LengthType::Fixed}, Length{20, LengthType::Fixed}, Length{0, LengthType::Fixed}, OpType::Translate);
    auto* unknownTypeSelf = static_cast<WebCore::TranslateTransformOperation*>(unknownType.m_ptr);
    unknownTypeSelf->m_type = static_cast<OpType>(200);
    Require(DumpToString(unknownTypeSelf) == "(10px, 20px, 0px)");

    auto noneType = CreateFixed(Length{10, LengthType::Fixed}, Length{20, LengthType::Fixed}, Length{0, LengthType::Fixed}, OpType::Translate);
    auto* noneTypeSelf = static_cast<WebCore::TranslateTransformOperation*>(noneType.m_ptr);
    noneTypeSelf->m_type = OpType::None;
    Require(DumpToString(noneTypeSelf) == "none(10px, 20px, 0px)");
    noneTypeSelf->m_type = OpType::Translate;

    auto calculatedDump = CreateFixed(Length{10, LengthType::Fixed}, Length{20, LengthType::Fixed}, Length{0, LengthType::Fixed}, OpType::Translate);
    auto* calculatedDumpSelf = static_cast<WebCore::TranslateTransformOperation*>(calculatedDump.m_ptr);
    calculatedDumpSelf->m_x = Length{LengthType::Calculated};
    Require(ThrowsNotImplemented([&] { DumpToString(calculatedDumpSelf); }));
    calculatedDumpSelf->m_x = Length{10, LengthType::Fixed};

    unknownTypeSelf->m_type = OpType::Translate;

    auto relatives = CreateFixed(Length{3, LengthType::Relative}, Length{0, LengthType::Fixed}, Length{0, LengthType::Fixed}, OpType::Translate);
    auto* relativesSelf = static_cast<WebCore::TranslateTransformOperation*>(relatives.m_ptr);
    Require(DumpToString(relativesSelf) == "translate(relative 3, 0px, 0px)");

    auto translateX = CreateXY(Length{5, LengthType::Fixed}, Length{0, LengthType::Fixed}, OpType::TranslateX);
    auto* translateXSelf = static_cast<WebCore::TranslateTransformOperation*>(translateX.m_ptr);
    Require(DumpToString(translateXSelf) == "translateX(5px, 0px, 0px)");

    auto translateY = CreateXY(Length{0, LengthType::Fixed}, Length{6.5f, LengthType::Fixed}, OpType::TranslateY);
    auto* translateYSelf = static_cast<WebCore::TranslateTransformOperation*>(translateY.m_ptr);
    Require(DumpToString(translateYSelf) == "translateY(0px, 6.50px, 0px)");

    auto translateZ = CreateFixed(Length{1, LengthType::Fixed}, Length{2, LengthType::Fixed}, Length{3, LengthType::Fixed}, OpType::TranslateZ);
    auto* translateZSelf = static_cast<WebCore::TranslateTransformOperation*>(translateZ.m_ptr);
    Require(DumpToString(translateZSelf) == "translateZ(1px, 2px, 3px)");

    D0(translateZSelf);
    D0(translateYSelf);
    D0(translateXSelf);
    D0(relativesSelf);
    D0(calculatedDumpSelf);
    D0(noneTypeSelf);
    D0(unknownTypeSelf);
    D0(floatZSelf);
    D0(namedSelf);
    D0(intrinsicSelf);
    D0(quirkSelf);
    D0(percentSelf);
    D0(self);
}

void TestRefCounting() {
    auto operation = CreateFixed(Length{10, LengthType::Fixed}, Length{20, LengthType::Fixed}, Length{30, LengthType::Fixed}, OpType::Translate);
    auto* self = static_cast<WebCore::TranslateTransformOperation*>(operation.m_ptr);
    Require(self->m_refCount == 1);
    self->ref();
    Require(self->m_refCount == 2);
    self->deref();
    Require(self->m_refCount == 1);

    auto blended = BlendOp(self, nullptr, 0.25, false);
    Require(blended.m_ptr != nullptr && blended.m_ptr != self);
    Require(blended.m_ptr->m_refCount == 1);
    Require(self->m_refCount == 1);
    D0(static_cast<WebCore::TranslateTransformOperation*>(blended.m_ptr));
    D0(self);
}

void TestBlendToIdentity() {
    auto operation = CreateFixed(Length{10, LengthType::Fixed}, Length{50, LengthType::Percent}, Length{LengthType::Auto}, OpType::Translate3D);
    auto* self = static_cast<WebCore::TranslateTransformOperation*>(operation.m_ptr);

    auto half = BlendOp(self, nullptr, 0.5, true);
    auto* halfOp = static_cast<WebCore::TranslateTransformOperation*>(half.m_ptr);
    Require(halfOp->m_type == OpType::Translate3D);
    Require(SameFloatLength(halfOp->m_x, 5.0f, LengthType::Fixed));
    Require(SameFloatLength(halfOp->m_y, 25.0f, LengthType::Percent));
    Require(SameLength(halfOp->m_z, 0, LengthType::Fixed));
    D0(halfOp);

    auto from = CreateFixed(Length{100, LengthType::Fixed}, Length{100, LengthType::Fixed}, Length{100, LengthType::Fixed}, OpType::Translate);
    auto ignored = BlendOp(self, from.m_ptr, 0.5, true);
    auto* ignoredOp = static_cast<WebCore::TranslateTransformOperation*>(ignored.m_ptr);
    Require(SameFloatLength(ignoredOp->m_x, 5.0f, LengthType::Fixed));
    Require(SameFloatLength(ignoredOp->m_y, 25.0f, LengthType::Percent));
    D0(ignoredOp);
    D0(static_cast<WebCore::TranslateTransformOperation*>(from.m_ptr));

    auto zero = BlendOp(self, nullptr, 0.0, true);
    auto* zeroOp = static_cast<WebCore::TranslateTransformOperation*>(zero.m_ptr);
    Require(SameLength(zeroOp->m_x, 10, LengthType::Fixed));
    Require(SameLength(zeroOp->m_y, 50, LengthType::Percent));
    Require(SameLength(zeroOp->m_z, 0, LengthType::Auto));
    D0(zeroOp);

    auto one = BlendOp(self, nullptr, 1.0, true);
    auto* oneOp = static_cast<WebCore::TranslateTransformOperation*>(one.m_ptr);
    Require(SameLength(oneOp->m_x, 0, LengthType::Fixed));
    Require(SameLength(oneOp->m_y, 0, LengthType::Percent));
    Require(SameLength(oneOp->m_z, 0, LengthType::Fixed));
    D0(oneOp);

    auto quarterAuto = BlendOp(self, nullptr, 0.25, true);
    Require(SameLength(static_cast<WebCore::TranslateTransformOperation*>(quarterAuto.m_ptr)->m_z, 0, LengthType::Auto));
    auto threeQuarterAuto = BlendOp(self, nullptr, 0.75, true);
    Require(SameLength(static_cast<WebCore::TranslateTransformOperation*>(threeQuarterAuto.m_ptr)->m_z, 0, LengthType::Fixed));
    D0(static_cast<WebCore::TranslateTransformOperation*>(quarterAuto.m_ptr));
    D0(static_cast<WebCore::TranslateTransformOperation*>(threeQuarterAuto.m_ptr));

    Require(ThrowsNotImplemented([&] { CreateFixed(Length{LengthType::Calculated}, Length{20, LengthType::Fixed}, Length{30, LengthType::Fixed}, OpType::Translate); }));
    D0(self);
}

void TestBlendFromOperation() {
    auto to = CreateFixed(Length{10, LengthType::Fixed}, Length{20, LengthType::Fixed}, Length{30, LengthType::Fixed}, OpType::Translate);
    auto* toSelf = static_cast<WebCore::TranslateTransformOperation*>(to.m_ptr);
    auto from = CreateFixed(Length{4, LengthType::Fixed}, Length{8, LengthType::Fixed}, Length{12, LengthType::Fixed}, OpType::Translate);
    auto* fromSelf = static_cast<WebCore::TranslateTransformOperation*>(from.m_ptr);

    auto half = BlendOp(toSelf, from.m_ptr, 0.5, false);
    auto* halfOp = static_cast<WebCore::TranslateTransformOperation*>(half.m_ptr);
    Require(halfOp->m_type == OpType::Translate);
    Require(SameFloatLength(halfOp->m_x, 7.0f, LengthType::Fixed));
    Require(SameFloatLength(halfOp->m_y, 14.0f, LengthType::Fixed));
    Require(SameFloatLength(halfOp->m_z, 21.0f, LengthType::Fixed));
    Require(toSelf->m_refCount == 1);
    D0(halfOp);

    auto zero = BlendOp(toSelf, from.m_ptr, 0.0, false);
    Require(SameLength(static_cast<WebCore::TranslateTransformOperation*>(zero.m_ptr)->m_x, 4, LengthType::Fixed));
    D0(static_cast<WebCore::TranslateTransformOperation*>(zero.m_ptr));

    auto one = BlendOp(toSelf, from.m_ptr, 1.0, false);
    Require(SameLength(static_cast<WebCore::TranslateTransformOperation*>(one.m_ptr)->m_x, 10, LengthType::Fixed));
    D0(static_cast<WebCore::TranslateTransformOperation*>(one.m_ptr));

    auto fromNull = BlendOp(toSelf, nullptr, 0.25, false);
    auto* fromNullOp = static_cast<WebCore::TranslateTransformOperation*>(fromNull.m_ptr);
    Require(fromNullOp->m_type == OpType::Translate);
    Require(SameFloatLength(fromNullOp->m_x, 2.5f, LengthType::Fixed));
    Require(SameFloatLength(fromNullOp->m_y, 5.0f, LengthType::Fixed));
    Require(SameFloatLength(fromNullOp->m_z, 7.5f, LengthType::Fixed));
    D0(fromNullOp);

    auto to3dNull = CreateFixed(Length{10, LengthType::Fixed}, Length{20, LengthType::Fixed}, Length{30, LengthType::Fixed}, OpType::Translate3D);
    auto* to3dNullSelf = static_cast<WebCore::TranslateTransformOperation*>(to3dNull.m_ptr);
    auto fromNull3d = BlendOp(to3dNullSelf, nullptr, 0.5, false);
    auto* fromNull3dOp = static_cast<WebCore::TranslateTransformOperation*>(fromNull3d.m_ptr);
    Require(fromNull3dOp->m_type == OpType::Translate3D);
    Require(SameFloatLength(fromNull3dOp->m_z, 15.0f, LengthType::Fixed));
    D0(fromNull3dOp);
    D0(to3dNullSelf);

    auto percentTimesTo = CreateFixed(Length{50, LengthType::Percent}, Length{0, LengthType::Fixed}, Length{0, LengthType::Fixed}, OpType::Translate);
    auto* percentTimesToSelf = static_cast<WebCore::TranslateTransformOperation*>(percentTimesTo.m_ptr);
    auto percentTimesFrom = CreateFixed(Length{25, LengthType::Percent}, Length{0, LengthType::Fixed}, Length{0, LengthType::Fixed}, OpType::Translate);
    auto* percentTimesFromSelf = static_cast<WebCore::TranslateTransformOperation*>(percentTimesFrom.m_ptr);
    auto percentTimesBlend = BlendOp(percentTimesToSelf, percentTimesFrom.m_ptr, 0.5, false);
    auto* percentTimesBlendOp = static_cast<WebCore::TranslateTransformOperation*>(percentTimesBlend.m_ptr);
    Require(SameFloatLength(percentTimesBlendOp->m_x, 37.5f, LengthType::Percent));
    D0(percentTimesBlendOp);
    D0(percentTimesFromSelf);
    D0(percentTimesToSelf);

    auto translateX = CreateXY(Length{10, LengthType::Fixed}, Length{0, LengthType::Fixed}, OpType::TranslateX);
    auto* translateXSelf = static_cast<WebCore::TranslateTransformOperation*>(translateX.m_ptr);
    auto translateY = CreateXY(Length{20, LengthType::Fixed}, Length{0, LengthType::Fixed}, OpType::TranslateY);
    auto shared = BlendOp(translateXSelf, translateY.m_ptr, 0.5, false);
    auto* sharedOp = static_cast<WebCore::TranslateTransformOperation*>(shared.m_ptr);
    Require(sharedOp->m_type == OpType::Translate);
    Require(SameFloatLength(sharedOp->m_x, 15.0f, LengthType::Fixed));
    D0(sharedOp);

    auto translate3d = CreateFixed(Length{30, LengthType::Fixed}, Length{0, LengthType::Fixed}, Length{4, LengthType::Fixed}, OpType::Translate3D);
    auto* translate3dSelf = static_cast<WebCore::TranslateTransformOperation*>(translate3d.m_ptr);
    auto to3d = BlendOp(translate3dSelf, translateXSelf, 0.5, false);
    auto* to3dOp = static_cast<WebCore::TranslateTransformOperation*>(to3d.m_ptr);
    Require(to3dOp->m_type == OpType::Translate3D);
    Require(SameFloatLength(to3dOp->m_x, 20.0f, LengthType::Fixed));
    D0(to3dOp);
    D0(translate3dSelf);

    auto flat = CreateFixed(Length{10, LengthType::Fixed}, Length{0, LengthType::Fixed}, Length{0, LengthType::Fixed}, OpType::Translate);
    auto* flatSelf = static_cast<WebCore::TranslateTransformOperation*>(flat.m_ptr);
    auto deepFrom = CreateFixed(Length{20, LengthType::Fixed}, Length{0, LengthType::Fixed}, Length{7, LengthType::Fixed}, OpType::TranslateZ);
    auto promoted = BlendOp(flatSelf, deepFrom.m_ptr, 0.5, false);
    auto* promotedOp = static_cast<WebCore::TranslateTransformOperation*>(promoted.m_ptr);
    Require(promotedOp->m_type == OpType::Translate3D);
    Require(SameFloatLength(promotedOp->m_x, 15.0f, LengthType::Fixed));
    Require(SameFloatLength(promotedOp->m_z, 3.5f, LengthType::Fixed));
    D0(promotedOp);
    D0(static_cast<WebCore::TranslateTransformOperation*>(deepFrom.m_ptr));
    D0(flatSelf);

    fromSelf->m_type = OpType::Scale;
    auto foreign = BlendOp(toSelf, from.m_ptr, 0.5, false);
    Require(foreign.m_ptr == toSelf);
    Require(toSelf->m_refCount == 2);
    toSelf->deref();
    Require(toSelf->m_refCount == 1);
    fromSelf->m_type = OpType::Translate;

    auto percentFrom = CreateFixed(Length{50, LengthType::Percent}, Length{20, LengthType::Fixed}, Length{30, LengthType::Fixed}, OpType::Translate);
    auto* percentFromSelf = static_cast<WebCore::TranslateTransformOperation*>(percentFrom.m_ptr);
    auto mixed = BlendOp(toSelf, percentFrom.m_ptr, 0.5, false);
    auto* mixedOp = static_cast<WebCore::TranslateTransformOperation*>(mixed.m_ptr);
    const Length mixedX = GetX(mixedOp);
    Require(mixedX.isCalculated() && GetXSize(mixedOp, WebCore::FloatSize{200.0f, 100.0f}) == 50 + toSelf->m_x.m_intValue / 2.0);
    NKWebKit::Lengths::DerefCalculation(WebCore::FromProgramLength(mixedX).m_calculationValueHandle, __func__);
    D0(mixedOp);

    auto zeroProgress = BlendOp(toSelf, percentFrom.m_ptr, 0.0, false);
    Require(SameLength(static_cast<WebCore::TranslateTransformOperation*>(zeroProgress.m_ptr)->m_x, 50, LengthType::Percent));
    D0(static_cast<WebCore::TranslateTransformOperation*>(zeroProgress.m_ptr));

    auto percentTo = CreateFixed(Length{50, LengthType::Percent}, Length{0, LengthType::Fixed}, Length{0, LengthType::Fixed}, OpType::Translate);
    auto* percentToSelf = static_cast<WebCore::TranslateTransformOperation*>(percentTo.m_ptr);
    auto zeroFrom = CreateFixed(Length{0, LengthType::Fixed}, Length{0, LengthType::Fixed}, Length{0, LengthType::Fixed}, OpType::Translate);
    auto* zeroFromSelf = static_cast<WebCore::TranslateTransformOperation*>(zeroFrom.m_ptr);
    auto percentBlend = BlendOp(percentToSelf, zeroFrom.m_ptr, 0.5, false);
    auto* percentBlendOp = static_cast<WebCore::TranslateTransformOperation*>(percentBlend.m_ptr);
    Require(SameFloatLength(percentBlendOp->m_x, 25.0f, LengthType::Percent));
    D0(percentBlendOp);

    auto zeroTo = CreateFixed(Length{0, LengthType::Fixed}, Length{0, LengthType::Fixed}, Length{0, LengthType::Fixed}, OpType::Translate);
    auto* zeroToSelf = static_cast<WebCore::TranslateTransformOperation*>(zeroTo.m_ptr);
    auto fromZeroBlend = BlendOp(zeroToSelf, percentFrom.m_ptr, 0.5, false);
    auto* fromZeroBlendOp = static_cast<WebCore::TranslateTransformOperation*>(fromZeroBlend.m_ptr);
    Require(SameFloatLength(fromZeroBlendOp->m_x, 25.0f, LengthType::Percent));
    D0(fromZeroBlendOp);

    D0(percentToSelf);
    D0(zeroFromSelf);
    D0(zeroToSelf);
    D0(percentFromSelf);
    D0(translateXSelf);
    D0(static_cast<WebCore::TranslateTransformOperation*>(translateY.m_ptr));
    D0(fromSelf);
    D0(toSelf);
}

void TestSelfOrCopy() {
    using SelfOrCopy = Returning<WebCore::TranslateTransformOperation*, const WebCore::FloatSize&>;
    const WebCore::FloatSize borderBox{200.0f, 100.0f};

    auto operation = CreateFixed(Length{10, LengthType::Fixed}, Length{25, LengthType::Percent}, Length{5, LengthType::Fixed}, OpType::Translate3D);
    auto* self = static_cast<WebCore::TranslateTransformOperation*>(operation.m_ptr);
    const auto selfOrCopy = ReturningSlot<SelfOrCopy>(self, 3);
    auto same = selfOrCopy(self, borderBox);
    Require(same.m_ptr == self);
    Require(self->m_refCount == 2);
    self->deref();
    Require(self->m_refCount == 1);

    auto zCalculated = CreateFixed(Length{10, LengthType::Fixed}, Length{25, LengthType::Percent}, Length{5, LengthType::Fixed}, OpType::Translate3D);
    auto* zSelf = static_cast<WebCore::TranslateTransformOperation*>(zCalculated.m_ptr);
    zSelf->m_z = Length{LengthType::Calculated};
    Require(ThrowsNotImplemented([&] { selfOrCopy(zSelf, borderBox); }));
    zSelf->m_z = Length{5, LengthType::Fixed};
    D0(zSelf);
    D0(self);
}

void TestCalculatedMembers() {
    auto operation = CreateFixed(Length{10, LengthType::Fixed}, Length{20, LengthType::Fixed}, Length{30, LengthType::Fixed}, OpType::Translate);
    auto* self = static_cast<WebCore::TranslateTransformOperation*>(operation.m_ptr);

    self->m_x = Length{LengthType::Calculated};
    Require(ThrowsNotImplemented([&] { GetX(self); }));
    Require(ThrowsNotImplemented([&] { CloneOp(self); }));
    self->m_x = Length{10, LengthType::Fixed};

    self->m_y = Length{LengthType::Calculated};
    Require(ThrowsNotImplemented([&] { GetY(self); }));
    self->m_y = Length{20, LengthType::Fixed};

    self->m_z = Length{LengthType::Calculated};
    Require(ThrowsNotImplemented([&] { GetZ(self); }));
    Require(ThrowsNotImplemented([&] { D1(self); }));
    self->m_z = Length{30, LengthType::Fixed};

    self->m_x = Length{LengthType::Calculated};
    Require(ThrowsNotImplemented([&] { EqualOp(self, *self); }));
    self->m_x = Length{10, LengthType::Fixed};

    D0(self);
}

void TestNullThis() {
    const WebCore::FloatSize borderBox{200.0f, 100.0f};
    WebCore::TransformationMatrix matrix;
    TextStream stream{};

    Require(ThrowsInvalid([&] { GetX(nullptr); }));
    Require(ThrowsInvalid([&] { GetY(nullptr); }));
    Require(ThrowsInvalid([&] { GetZ(nullptr); }));
    Require(ThrowsInvalid([&] { GetXSize(nullptr, borderBox); }));
    Require(ThrowsInvalid([&] { GetYSize(nullptr, borderBox); }));
    Require(ThrowsInvalid([&] { GetZSize(nullptr, borderBox); }));
    Require(ThrowsInvalid([&] { IsIdentity(nullptr); }));
    Require(ThrowsInvalid([&] { IsRepresentableIn2D(nullptr); }));
    Require(ThrowsInvalid([&] { ApplyOp(nullptr, matrix, borderBox); }));
    Require(ThrowsInvalid([&] { DumpOp(nullptr, stream); }));
    Require(ThrowsInvalid([&] { CloneOp(nullptr); }));
    Require(ThrowsInvalid([&] { BlendOp(nullptr, nullptr, 0.5, false); }));

    auto operation = CreateFixed(Length{10, LengthType::Fixed}, Length{20, LengthType::Fixed}, Length{30, LengthType::Fixed}, OpType::Translate);
    auto* self = static_cast<WebCore::TranslateTransformOperation*>(operation.m_ptr);
    D0(self);
}

void TestVtableSlots() {
    auto operation = CreateFixed(Length{10, LengthType::Fixed}, Length{20, LengthType::Fixed}, Length{0, LengthType::Fixed}, OpType::Translate);
    auto* self = static_cast<WebCore::TranslateTransformOperation*>(operation.m_ptr);
    using PrimitiveType = OpType (APS5_VABI*)(const WebCore::TranslateTransformOperation*);
    auto vtable = static_cast<const void* const*>(self->m_vptr);

    auto primitiveType = reinterpret_cast<PrimitiveType>(const_cast<void*>(vtable[8]));
    Require(primitiveType(self) == OpType::Translate);
    using IsAffected = bool (APS5_VABI*)(const WebCore::TranslateTransformOperation*);
    auto isAffected = reinterpret_cast<IsAffected>(const_cast<void*>(vtable[9]));
    Require(!isAffected(self));

    WebCore::TransformationMatrix matrix;
    using ApplySlot = bool (APS5_VABI*)(const WebCore::TranslateTransformOperation*, WebCore::TransformationMatrix&, const WebCore::FloatSize&);
    auto applySlot = reinterpret_cast<ApplySlot>(const_cast<void*>(vtable[6]));
    Require(!applySlot(self, matrix, WebCore::FloatSize{200.0f, 100.0f}));
    Require(matrix.m_matrix[3][0] == 10.0 && matrix.m_matrix[3][1] == 20.0);

    const auto cloneSlot = ReturningSlot<Clone>(self, 2);
    auto clone = cloneSlot(self);
    Require(clone.m_ptr != nullptr && clone.m_ptr != self);

    using DumpSlot = void (APS5_VABI*)(const WebCore::TranslateTransformOperation*, TextStream&);
    auto dumpSlot = reinterpret_cast<DumpSlot>(const_cast<void*>(vtable[11]));
    Require(DumpedText([&](TextStream& stream) { dumpSlot(self, stream); }) == "translate(10px, 20px, 0px)");

    using BlendSlot = Returning<WebCore::TranslateTransformOperation*, const WebCore::TransformOperation*, const BlendingContext616&, bool>;
    const auto blendSlot = ReturningSlot<BlendSlot>(self, 7);
    auto blended = blendSlot(self, nullptr, {0.25}, false);
    Require(SameFloatLength(static_cast<WebCore::TranslateTransformOperation*>(blended.m_ptr)->m_x, 2.5f, LengthType::Fixed));
    D0(static_cast<WebCore::TranslateTransformOperation*>(blended.m_ptr));
    Require(ThrowsNotImplemented([&] { blendSlot(self, nullptr, {0.25, false, CompositeOperation::Add}, false); }));
    Require(ThrowsNotImplemented([&] { blendSlot(self, nullptr, {0.25, false, CompositeOperation::Replace, CompositeOperation::Accumulate, 2}, false); }));

    using D0Slot = void (APS5_VABI*)(WebCore::TranslateTransformOperation*);
    auto deletingSlot = reinterpret_cast<D0Slot>(const_cast<void*>(vtable[1]));
    deletingSlot(static_cast<WebCore::TranslateTransformOperation*>(clone.m_ptr));
    using D1Slot = void (APS5_VABI*)(WebCore::TranslateTransformOperation*);
    auto completeSlot = reinterpret_cast<D1Slot>(const_cast<void*>(vtable[0]));
    completeSlot(self);
    _ZN3WTF8fastFreeEPv(self);

    auto deep = CreateFixed(Length{10, LengthType::Fixed}, Length{20, LengthType::Fixed}, Length{5, LengthType::Fixed}, OpType::Translate3D);
    auto* deepSelf = static_cast<WebCore::TranslateTransformOperation*>(deep.m_ptr);
    auto deepVtable = static_cast<const void* const*>(deepSelf->m_vptr);
    Require(reinterpret_cast<PrimitiveType>(const_cast<void*>(deepVtable[8]))(deepSelf) == OpType::Translate3D);
    D0(deepSelf);
}

Length FixedLengthOf(std::uint32_t version, int value) {
    unsigned char bytes[8]{};
    std::memcpy(bytes, &value, sizeof(value));
    bytes[version < 0x06000000 ? 5 : 4] = 3;
    Length length;
    std::memcpy(&length, bytes, sizeof(bytes));
    return length;
}

void TestTenSlots(std::uint32_t version, std::uint32_t translate3D) {
    using namespace NKWebKit::Transforms;
    ProgramSdkVersion::Set(version);
    const Length ten = FixedLengthOf(version, 10);
    const auto type = static_cast<OpType>(translate3D);
    auto* const self = static_cast<WebCore::TranslateTransformOperation*>(CreateFixed(ten, FixedLengthOf(version, 20), FixedLengthOf(version, 5), type).m_ptr);
    auto* const flat = static_cast<WebCore::TranslateTransformOperation*>(CreateXY(ten, ten, OpType::Translate).m_ptr);
    using Self = const WebCore::TransformOperation;
    Require(self->m_type == type && !Slot<bool APS5_VABI(Self*)>(self, 4)(self) && !Slot<bool APS5_VABI(Self*)>(self, 7)(self));
    Require(!Slot<bool APS5_VABI(Self*)>(self, 8)(self) && Slot<bool APS5_VABI(Self*)>(flat, 8)(flat));
    WebCore::TransformationMatrix matrix;
    const WebCore::FloatSize box[2];
    Require(!Slot<bool APS5_VABI(Self*, WebCore::TransformationMatrix&, const WebCore::FloatSize&)>(self, 5)(self, matrix, *box) && matrix.m_matrix[3][2] == 5);
    auto* const copy = static_cast<WebCore::TranslateTransformOperation*>(ReturningSlot<Clone>(self, 2)(self).m_ptr);
    Require(copy != self && copy->m_vptr == self->m_vptr && Slot<bool APS5_VABI(Self*, Self&)>(self, 3)(self, *copy));
    Require(DumpedText([&](TextStream& stream) { Slot<void APS5_VABI(Self*, TextStream&)>(self, 9)(self, stream); }) == "translate3d(10px, 20px, 5px)");

    using BlendFrom6 = Returning<WebCore::TranslateTransformOperation*, Self*, const BlendingContext&, bool>;
    const auto blend = [&](WebCore::TranslateTransformOperation* to, Self* from, double progress) {
        const BlendingContext context{progress};
        return version < 0x06000000 ? ReturningSlot<Blend>(to, 6)(to, from, progress, false).m_ptr : ReturningSlot<BlendFrom6>(to, 6)(to, from, context, false).m_ptr;
    };
    auto* const quarter = static_cast<WebCore::TranslateTransformOperation*>(blend(self, nullptr, 0.25));
    Require(quarter->m_type == type && SameFloatOf(quarter, 2.5f, 5, 1.25f));
    Require(blend(self, flat, 0.25) == self && self->m_refCount == 2 && BlendOp(self, flat, 0.25, false).m_ptr == self);
    for (auto* item : {self, flat, copy, quarter}) Slot<void APS5_VABI(WebCore::TransformOperation*)>(item, 1)(item);

    const auto rotate = static_cast<OpType>(6);
    WebCore::TranslateTransformOperation storage;
    Construct(&storage, ten, ten, ten, rotate);
    Require(storage.m_type == rotate && storage.m_refCount == 1);
}

void TestLengthsBefore6() {
    ProgramSdkVersion::Set(0x05000000);
    const unsigned char undefinedWithQuirk[8] = {0, 0, 0, 0, 1, 11, 0, 0};
    const unsigned char half[8] = {0, 0, 0, 0x3F, 0, 3, 1, 0};
    Length first;
    Length second;
    std::memcpy(&first, undefinedWithQuirk, 8);
    std::memcpy(&second, half, 8);
    auto* const self = static_cast<WebCore::TranslateTransformOperation*>(CreateXY(first, second, OpType::Translate).m_ptr);
    const Length x = GetX(self);
    const Length y = GetY(self);
    Require(!std::memcmp(&x, undefinedWithQuirk, 7) && !std::memcmp(&y, half, 7) && !std::memcmp(&self->m_x, undefinedWithQuirk, 7));
    Require(GetYSize(self, WebCore::FloatSize{}) == 0.5 && DumpToString(self) == "translate(undefined has-quirk, 0.50px, 0px)");
    D0(self);
}

Length LengthBefore6(float value, std::uint8_t type, bool hasQuirk = false) {
    unsigned char bytes[8]{};
    std::memcpy(bytes, &value, sizeof(value));
    bytes[4] = hasQuirk;
    bytes[5] = type;
    bytes[6] = 1;
    Length length;
    std::memcpy(&length, bytes, sizeof(bytes));
    return length;
}

void TestBlendBefore6() {
    ProgramSdkVersion::Set(0x05000000);
    constexpr std::uint8_t percent = 2;
    constexpr std::uint8_t fixed = 3;
    constexpr std::uint8_t minContent = 6;
    constexpr std::uint8_t undefined = 11;
    const Length zero = LengthBefore6(0, fixed);
    const auto blended = [&](const Length& from, const Length& to, double progress, bool blendToIdentity = false) {
        auto* const source = static_cast<WebCore::TranslateTransformOperation*>(CreateXY(from, zero, OpType::Translate).m_ptr);
        auto* const target = static_cast<WebCore::TranslateTransformOperation*>(CreateXY(to, zero, OpType::Translate).m_ptr);
        auto* const byExport = static_cast<WebCore::TranslateTransformOperation*>(BlendOp(target, source, progress, blendToIdentity).m_ptr);
        auto* const bySlot = static_cast<WebCore::TranslateTransformOperation*>(ReturningSlot<Blend>(target, 6)(target, source, progress, blendToIdentity).m_ptr);
        const std::string text = DumpToString(byExport);
        Require(DumpToString(bySlot) == text);
        for (auto* operation : {source, target, byExport, bySlot}) D0(operation);
        return text;
    };
    const Length ten = LengthBefore6(10, fixed);
    const Length thirty = LengthBefore6(30, fixed);
    const Length forty = LengthBefore6(40, percent);
    Require(blended(ten, LengthBefore6(0, percent), 0.5) == "translate(5px, 0px, 0px)");
    Require(blended(thirty, forty, 1.1) == "translate(40%, 0px, 0px)" && blended(thirty, forty, -0.1) == "translate(30px, 0px, 0px)");
    Require(blended(thirty, forty, 0.5) == "translate(calc(blend(30px, 40%, 0.50)), 0px, 0px)");
    Require(blended(LengthBefore6(0, undefined), ten, 0.2) == "translate(10px, 0px, 0px)" && blended(ten, LengthBefore6(0, undefined), 0.2) == "translate(undefined, 0px, 0px)");
    Require(blended(LengthBefore6(10, fixed, true), LengthBefore6(20, fixed), 0) == "translate(10px, 0px, 0px)");
    Require(blended(LengthBefore6(5, minContent), ten, 0.5) == "translate(calc(blend(min-content 5, 10px, 0.50)), 0px, 0px)");
    Require(blended(zero, forty, 0.75, true) == "translate(10%, 0px, 0px)");

    auto* const from = static_cast<WebCore::TranslateTransformOperation*>(CreateXY(thirty, zero, OpType::Translate).m_ptr);
    auto* const to = static_cast<WebCore::TranslateTransformOperation*>(CreateXY(forty, zero, OpType::Translate).m_ptr);
    auto* const mixed = static_cast<WebCore::TranslateTransformOperation*>(BlendOp(to, from, 0.5, false).m_ptr);
    auto* const again = static_cast<WebCore::TranslateTransformOperation*>(BlendOp(from, mixed, 0, false).m_ptr);
    auto* const last = static_cast<WebCore::TranslateTransformOperation*>(BlendOp(from, mixed, 1, false).m_ptr);
    Require(GetXSize(mixed, WebCore::FloatSize{200, 0}) == 55 && EqualOp(mixed, *again) && DumpToString(last) == "translate(30px, 0px, 0px)");
    auto* const deep = static_cast<WebCore::TranslateTransformOperation*>(CreateFixed(zero, zero, LengthBefore6(0, 0), OpType::Translate).m_ptr);
    Require(IsRepresentableIn2D(deep));
    for (auto* operation : {from, to, mixed, again, last, deep}) D0(operation);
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

void TestGuestPointers() {
    GuardedPages pages;
    auto* guardOp = reinterpret_cast<WebCore::TranslateTransformOperation*>(pages.Guard());
    auto* roOp = reinterpret_cast<WebCore::TranslateTransformOperation*>(pages.ReadOnly());
    const auto* guardLength = reinterpret_cast<const Length*>(pages.Guard());
    const auto* guardBox = reinterpret_cast<const WebCore::FloatSize*>(pages.Guard());
    auto* guardMatrix = reinterpret_cast<WebCore::TransformationMatrix*>(pages.Guard());
    auto* roMatrix = reinterpret_cast<WebCore::TransformationMatrix*>(pages.ReadOnly());
    auto* guardStream = reinterpret_cast<TextStream*>(pages.Guard());
    auto* roStream = reinterpret_cast<TextStream*>(pages.ReadOnly());

    const Length ten{10, LengthType::Fixed};
    const Length twenty{20, LengthType::Fixed};
    const WebCore::FloatSize box{100.0f, 50.0f};
    WebCore::TransformationMatrix matrix;
    TextStream stream{};

    auto created = CreateFixed(ten, twenty, Length{5, LengthType::Fixed}, OpType::Translate3D);
    auto* valid = static_cast<WebCore::TranslateTransformOperation*>(created.m_ptr);

    RequireNotImplemented([&] { CreateXY(*guardLength, twenty, OpType::Translate); });
    RequireNotImplemented([&] { CreateXY(ten, *guardLength, OpType::Translate); });
    RequireNotImplemented([&] { CreateFixed(ten, twenty, *guardLength, OpType::Translate3D); });
    RequireNotImplemented([&] { Construct(guardOp, ten, twenty, ten, OpType::Translate); });
    RequireNotImplemented([&] { Construct(roOp, ten, twenty, ten, OpType::Translate); });
    RequireNotImplemented([&] { Construct(valid, *guardLength, twenty, ten, OpType::Translate); });
    RequireNotImplemented([&] { D1(guardOp); });
    RequireNotImplemented([&] { D2(guardOp); });
    RequireNotImplemented([&] { IsIdentity(guardOp); });
    RequireNotImplemented([&] { IsRepresentableIn2D(guardOp); });
    RequireNotImplemented([&] { GetX(guardOp); });
    RequireNotImplemented([&] { GetY(guardOp); });
    RequireNotImplemented([&] { GetZ(guardOp); });
    RequireNotImplemented([&] { GetXSize(guardOp, box); });
    RequireNotImplemented([&] { GetXSize(valid, *guardBox); });
    RequireNotImplemented([&] { GetYSize(guardOp, box); });
    RequireNotImplemented([&] { GetYSize(valid, *guardBox); });
    RequireNotImplemented([&] { GetZSize(guardOp, box); });
    RequireNotImplemented([&] { CloneOp(guardOp); });
    RequireNotImplemented([&] { EqualOp(guardOp, *valid); });
    RequireNotImplemented([&] { EqualOp(valid, *guardOp); });
    RequireNotImplemented([&] { ApplyOp(guardOp, matrix, box); });
    RequireNotImplemented([&] { ApplyOp(valid, *guardMatrix, box); });
    RequireNotImplemented([&] { ApplyOp(valid, *roMatrix, box); });
    RequireNotImplemented([&] { ApplyOp(valid, matrix, *guardBox); });
    RequireNotImplemented([&] { DumpOp(guardOp, stream); });
    RequireNotImplemented([&] { DumpOp(valid, *guardStream); });
    RequireNotImplemented([&] { DumpOp(valid, *roStream); });
    RequireNotImplemented([&] { BlendOp(guardOp, valid, 0.5, false); });
    RequireNotImplemented([&] { BlendOp(valid, guardOp, 0.5, false); });

    WebCore::TransformOperation foreign{};
    foreign.m_type = OpType::Scale;
    RequireNotImplemented([&] { BlendOp(roOp, &foreign, 0.5, false); });

    D0(valid);
}

}  // namespace

int main() {
    ProgramSdkVersion::Set(0x09000000);
    TestConstructors();
    TestCreate();
    TestFloatGetters();
    TestIdentityAnd2D();
    TestApply();
    TestCloneAndEquality();
    TestDump();
    TestRefCounting();
    TestBlendToIdentity();
    TestBlendFromOperation();
    TestSelfOrCopy();
    TestCalculatedMembers();
    TestNullThis();
    TestVtableSlots();
    TestGuestPointers();
    TestTenSlots(0x08000000, 14);
    TestTenSlots(0x05000000, 14);
    TestLengthsBefore6();
    TestBlendBefore6();
    return 0;
}
