#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/FilterOperationAbi.hpp"
#include "prx/libSceNKWebKit/src/LengthValue.hpp"
#include "prx/libSceNKWebKit/src/ProgramLength.hpp"
#include "prx/libSceNKWebKit/tests/GuestPages.hpp"
#include "prx/libSceNKWebKit/tests/HeapUse.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"
#include "prx/libSceNKWebKit/tests/Returned.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using NKWebKit::Lengths::CalcExpressionNode;
using NKWebKit::Lengths::CalculationValue;
using NKWebKit::Lengths::ValueRange;
using NKWebKit::Transforms::BlendingContext;
using NKWebKit::Transforms::BlendingContext616;
using NKWebKit::WtfAbi::TextStream;
using WebCore::FilterOperation;
using WebCore::FloatSize;
using WebCore::Length;
using WebCore::TransformationMatrix;
using WebCore::TransformOperation;
using ColorComponents = WebCore::SRGBA<float>;

static void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "OperationGuestPointers check failed at line %d\n", line);
    std::abort();
}
#define Require(value) Check((value), __LINE__)
#define Named(function) #function, function

constexpr std::uint32_t Version5 = 0x05000000;
constexpr std::uint32_t Version6 = 0x06000000;
constexpr std::uint32_t Version8 = 0x08000000;
constexpr std::uint32_t Version9 = 0x09000000;
constexpr std::size_t StreamSizeFrom6 = 40;

static std::uint32_t g_version = Version8;

static bool IsFrom6() { return g_version >= Version6; }
static bool IsFrom9() { return g_version >= Version9; }

struct Header {
    void* const* table;
    std::uint32_t refCount;
    std::uint32_t type;
};

struct Address {
    void* value;

    template<typename T>
    operator T*() const { return static_cast<T*>(value); }
};

template<typename T>
struct PointerForm {
    using Type = T;
};
template<typename T>
struct PointerForm<T&> {
    using Type = T*;
};

template<typename TResult, typename... TParameters>
static auto WithPointers(TResult (APS5_VABI* function)(TParameters...)) {
    return reinterpret_cast<TResult (APS5_VABI*)(typename PointerForm<TParameters>::Type...)>(function);
}

template<typename TFunction>
static bool StopsAs(const char* name, TFunction function) {
    try {
        function();
    } catch (const std::runtime_error& error) {
        return std::string(error.what()) == std::string(name) + " not implemented";
    }
    return false;
}

template<typename TCall>
static void RefusesPointers(const char* name, std::vector<void*> addresses, TCall call) {
    addresses.push_back(reinterpret_cast<void*>(0x10));
    for (void* const address : addresses) {
        if (StopsAs(name, [&] { call(Address{address}); })) continue;
        std::fprintf(stderr, "%s of %x accepts %p\n", name, g_version, address);
        std::abort();
    }
}

template<typename TCall>
static void RefusesAddresses(const char* name, std::vector<void*> addresses, TCall call) {
    addresses.push_back(nullptr);
    RefusesPointers(name, addresses, call);
}

template<typename TFunction, typename... TArguments>
static void RefusesResults(const char* name, TFunction* function, const TArguments&... arguments) {
    GuestPages readOnly;
    readOnly.MakeReadOnly();
    RefusesAddresses(name, {readOnly.LastBytes(256), readOnly.LastBytes(8)}, [&](Address result) { function(result, arguments...); });
    constexpr std::size_t rounds = 256;
    const std::size_t before = LiveHeapBytes();
    for (std::size_t round = 0; round < rounds; ++round) StopsAs(name, [&] { function(Address{nullptr}, arguments...); });
    if (LiveHeapBytes() < before + rounds * sizeof(Header) / 2) return;
    std::fprintf(stderr, "%s of %x keeps memory\n", name, g_version);
    std::abort();
}

template<typename TCall>
static void RefusesArguments(const char* name, std::size_t readable, TCall call) {
    GuestPages pages;
    unsigned char* const last = pages.LastBytes(readable);
    std::memset(last, 0, readable);
    RefusesAddresses(name, {last}, call);
}

template<typename TCall>
static void RefusesOperands(const char* name, TCall call) {
    GuestPages pages;
    unsigned char* const last = pages.LastBytes(8);
    std::memset(last, 0, 8);
    RefusesPointers(name, {last}, call);
}

struct Object : Header {
    template<typename TFunction>
    TFunction* Slot(std::size_t index) const { return reinterpret_cast<TFunction*>(table[index]); }
    template<typename TOperation>
    TOperation* As() { return reinterpret_cast<TOperation*>(this); }
    void Free() {
        Require(refCount == 1);
        Slot<void APS5_VABI(Object*)>(1)(this);
    }
};

template<typename TOperation, typename TFunction, typename... TArguments>
static Object* Make(TFunction* function, TArguments&&... arguments) {
    TOperation* result = nullptr;
    Require(function(&result, arguments...) == &result && result);
    return reinterpret_cast<Object*>(result);
}

static Length FixedLength(int value) {
    unsigned char bytes[8]{};
    std::memcpy(bytes, &value, sizeof(value));
    bytes[IsFrom6() ? 4 : 5] = 3;
    Length length;
    std::memcpy(&length, bytes, sizeof(bytes));
    return length;
}

static int g_live = 0;

class Expression final : public CalcExpressionNode {
public:
    Expression() : CalcExpressionNode(NKWebKit::Lengths::CalcExpressionNodeType::Number) { ++g_live; }
    APS5_VABI ~Expression() override { --g_live; }

    float APS5_VABI Evaluate(float maxValue) const override { return maxValue; }
    bool APS5_VABI IsEqual(const CalcExpressionNode& other) const override { return &other == this; }
    void APS5_VABI Dump(TextStream&) const override {}
};

constexpr const char* CreateCalculationName = "_ZN7WebCore16CalculationValue6createESt10unique_ptrINS_18CalcExpressionNodeESt14default_deleteIS2_EENS_10ValueRangeE";
constexpr auto* CreateCalculation = _ZN7WebCore16CalculationValue6createESt10unique_ptrINS_18CalcExpressionNodeESt14default_deleteIS2_EENS_10ValueRangeE;

static Length CalculatedLength() {
    std::unique_ptr<CalcExpressionNode> expression = std::make_unique<Expression>();
    CalculationValue* value = nullptr;
    Require(CreateCalculation(&value, expression, ValueRange::All) == &value);
    Length length{};
    length.m_calculationValueHandle = NKWebKit::Lengths::AddCalculation(*value);
    length.m_type = WebCore::LengthType::Calculated;
    return WebCore::ToProgramLength(length);
}

struct TransformSlots {
    std::size_t isEqual, apply, blend, dump;
};

static TransformSlots ProgramTransformSlots() {
    return IsFrom9() ? TransformSlots{4, 6, 7, 11} : TransformSlots{3, 5, 6, 9};
}

struct TransformExports {
    const char* cloneName;
    decltype(&_ZNK7WebCore24MatrixTransformOperation5cloneEv) clone;
    const char* isEqualName;
    decltype(&_ZNK7WebCore24MatrixTransformOperationeqERKNS_18TransformOperationE) isEqual;
    const char* applyName;
    decltype(&_ZNK7WebCore24MatrixTransformOperation5applyERNS_20TransformationMatrixERKNS_9FloatSizeE) apply;
    const char* dumpName;
    decltype(&_ZNK7WebCore24MatrixTransformOperation4dumpERN3WTF10TextStreamE) dump;
};

#define ExportsOf(name)                                                                      \
    TransformExports {                                                                       \
        Named(_ZNK7WebCore##name##5cloneEv), Named(_ZNK7WebCore##name##eqERKNS_18TransformOperationE), \
            Named(_ZNK7WebCore##name##5applyERNS_20TransformationMatrixERKNS_9FloatSizeE),   \
            Named(_ZNK7WebCore##name##4dumpERN3WTF10TextStreamE)                             \
    }

struct Transform {
    Object* object;
    std::size_t size;
    TransformExports exports;
};

static std::vector<Transform> MakeTransforms() {
    const TransformationMatrix matrix;
    std::vector<Transform> transforms{
        {Make<TransformOperation>(_ZN7WebCore26IdentityTransformOperation6createEv), 16, ExportsOf(26IdentityTransformOperation)},
        {Make<TransformOperation>(_ZN7WebCore24MatrixTransformOperation6createERKNS_20TransformationMatrixE, matrix), 64, ExportsOf(24MatrixTransformOperation)},
        {Make<TransformOperation>(_ZN7WebCore26Matrix3DTransformOperation6createERKNS_20TransformationMatrixE, matrix), 144, ExportsOf(26Matrix3DTransformOperation)},
    };
    if (IsFrom9()) return transforms;
    transforms.push_back({Make<TransformOperation>(_ZN7WebCore24RotateTransformOperation6createEdNS_18TransformOperation13OperationTypeE, 90, 6), 48, ExportsOf(24RotateTransformOperation)});
    transforms.push_back({Make<TransformOperation>(_ZN7WebCore23ScaleTransformOperation6createEddNS_18TransformOperation13OperationTypeE, 3, 5, 2), 40, ExportsOf(23ScaleTransformOperation)});
    transforms.push_back({Make<TransformOperation>(_ZN7WebCore22SkewTransformOperation6createEddNS_18TransformOperation13OperationTypeE, 45, 0, 7), 32, ExportsOf(22SkewTransformOperation)});
    return transforms;
}

constexpr const char* TransformClone = "WebCore::TransformOperation::clone() const";
constexpr const char* TransformBlend = "WebCore::TransformOperation::blend";
constexpr const char* TransformSelfOrCopy = "WebCore::TransformOperation::selfOrCopyWithResolvedCalculatedValues(FloatSize const&)";
constexpr const char* TransformIsEqual = "WebCore::TransformOperation::operator== const";
constexpr const char* TransformApply = "WebCore::TransformOperation::apply(TransformationMatrix&, FloatSize const&) const";
constexpr const char* TransformDump = "WebCore::TransformOperation::dump(WTF::TextStream&) const";
constexpr const char* NodeDump = "WebCore::CalcExpressionNode::dump(WTF::TextStream&) const";

template<typename TContext>
using TransformBlendSlot = Object** APS5_VABI(Object**, Object*, const Object*, const TContext&, bool);

template<typename TContext>
static void RefusesTransformBlends(const Transform& transform, const Object* foreign, const TContext& context) {
    auto* const blend = transform.object->Slot<TransformBlendSlot<TContext>>(ProgramTransformSlots().blend);
    for (const Object* const from : {static_cast<const Object*>(nullptr), foreign, static_cast<const Object*>(transform.object)}) RefusesResults(TransformBlend, blend, transform.object, from, context, false);
    if (transform.size == 16) return;
    Object* result = nullptr;
    RefusesOperands(TransformBlend, [&](Address from) { blend(&result, transform.object, from, context, false); });
    RefusesArguments(TransformBlend, 8, [&](Address broken) { WithPointers(blend)(&result, transform.object, nullptr, broken, false); });
    GuestPages pages;
    auto* const header = reinterpret_cast<Object*>(pages.LastBytes(sizeof(Object)));
    *header = *transform.object;
    Require(StopsAs(TransformBlend, [&] { blend(&result, transform.object, header, context, false); }) && !result);
    header->type = foreign->type;
    Require(blend(&result, transform.object, header, context, false) == &result && result == transform.object);
    --transform.object->refCount;
}

static void RefusesTransformArguments(const Transform& transform, const Object* foreign) {
    const auto slots = ProgramTransformSlots();
    auto* const self = transform.object->As<TransformOperation>();
    auto* const isEqual = transform.object->Slot<bool APS5_VABI(const TransformOperation*, const TransformOperation&)>(slots.isEqual);
    RefusesArguments(transform.exports.isEqualName, 8, [&](Address other) { WithPointers(transform.exports.isEqual)(self, other); });
    RefusesArguments(TransformIsEqual, 8, [&](Address other) { WithPointers(isEqual)(self, other); });
    GuestPages pages;
    auto* const header = reinterpret_cast<Object*>(pages.LastBytes(sizeof(Object)));
    *header = *transform.object;
    const auto compare = [&] { return isEqual(self, *header->As<const TransformOperation>()); };
    if (transform.size > sizeof(Object)) Require(StopsAs(TransformIsEqual, compare));
    else Require(compare());
    if (header->type != foreign->type) {
        header->type = foreign->type;
        Require(!compare());
    }

    const FloatSize box[2];
    auto* const apply = WithPointers(transform.object->Slot<bool APS5_VABI(const TransformOperation*, TransformationMatrix&, const FloatSize&)>(slots.apply));
    auto* const applyExport = WithPointers(transform.exports.apply);
    if (transform.size == sizeof(Object)) {
        Require(!apply(self, nullptr, box) && !applyExport(self, nullptr, box));
        return;
    }
    GuestPages readOnly;
    readOnly.MakeReadOnly();
    void* const matrix = readOnly.LastBytes(sizeof(TransformationMatrix));
    RefusesAddresses(transform.exports.applyName, {matrix, pages.LastBytes(64)}, [&](Address target) { applyExport(self, target, box); });
    RefusesAddresses(TransformApply, {matrix, pages.LastBytes(64)}, [&](Address target) { apply(self, target, box); });
}

static void TestTransforms() {
    const TransformationMatrix matrix;
    RefusesResults(Named(_ZN7WebCore26IdentityTransformOperation6createEv));
    RefusesResults(Named(_ZN7WebCore26IdentityTransformOperationC1Ev));
    RefusesResults(Named(_ZN7WebCore26IdentityTransformOperationC2Ev));
    RefusesResults(Named(_ZN7WebCore24MatrixTransformOperation6createERKNS_20TransformationMatrixE), matrix);
    RefusesResults(Named(_ZN7WebCore24MatrixTransformOperationC1ERKNS_20TransformationMatrixE), matrix);
    RefusesResults(Named(_ZN7WebCore24MatrixTransformOperationC2ERKNS_20TransformationMatrixE), matrix);
    RefusesResults(Named(_ZN7WebCore24MatrixTransformOperation6createEdddddd), 1, 0, 0, 1, 0, 0);
    RefusesResults(Named(_ZN7WebCore24MatrixTransformOperationC1Edddddd), 1, 0, 0, 1, 0, 0);
    RefusesResults(Named(_ZN7WebCore24MatrixTransformOperationC2Edddddd), 1, 0, 0, 1, 0, 0);
    RefusesResults(Named(_ZN7WebCore26Matrix3DTransformOperation6createERKNS_20TransformationMatrixE), matrix);
    RefusesResults(Named(_ZN7WebCore26Matrix3DTransformOperationC1ERKNS_20TransformationMatrixE), matrix);
    RefusesResults(Named(_ZN7WebCore26Matrix3DTransformOperationC2ERKNS_20TransformationMatrixE), matrix);
    if (!IsFrom9()) {
        RefusesResults(Named(_ZN7WebCore24RotateTransformOperation6createEdNS_18TransformOperation13OperationTypeE), 90, 6);
        RefusesResults(Named(_ZN7WebCore24RotateTransformOperation6createEddddNS_18TransformOperation13OperationTypeE), 0, 0, 1, 90, 6);
        RefusesResults(Named(_ZN7WebCore24RotateTransformOperationC1EddddNS_18TransformOperation13OperationTypeE), 0, 0, 1, 90, 6);
        RefusesResults(Named(_ZN7WebCore24RotateTransformOperationC2EddddNS_18TransformOperation13OperationTypeE), 0, 0, 1, 90, 6);
        RefusesResults(Named(_ZN7WebCore23ScaleTransformOperation6createEddNS_18TransformOperation13OperationTypeE), 3, 5, 2);
        RefusesResults(Named(_ZN7WebCore23ScaleTransformOperation6createEdddNS_18TransformOperation13OperationTypeE), 3, 5, 1, 2);
        RefusesResults(Named(_ZN7WebCore23ScaleTransformOperationC1EdddNS_18TransformOperation13OperationTypeE), 3, 5, 1, 2);
        RefusesResults(Named(_ZN7WebCore23ScaleTransformOperationC2EdddNS_18TransformOperation13OperationTypeE), 3, 5, 1, 2);
        RefusesResults(Named(_ZN7WebCore22SkewTransformOperation6createEddNS_18TransformOperation13OperationTypeE), 45, 0, 7);
        RefusesResults(Named(_ZN7WebCore22SkewTransformOperationC1EddNS_18TransformOperation13OperationTypeE), 45, 0, 7);
        RefusesResults(Named(_ZN7WebCore22SkewTransformOperationC2EddNS_18TransformOperation13OperationTypeE), 45, 0, 7);
    }

    const auto transforms = MakeTransforms();
    for (const Transform& transform : transforms) {
        Object* const object = transform.object;
        const Object* const foreign = transforms[transform.size == sizeof(Object) ? 1 : 0].object;
        RefusesResults(transform.exports.cloneName, transform.exports.clone, object->As<TransformOperation>());
        RefusesResults(TransformClone, object->Slot<Object** APS5_VABI(Object**, const Object*)>(2), object);
        if (IsFrom9()) {
            RefusesResults(TransformSelfOrCopy, object->Slot<Object** APS5_VABI(Object**, Object*, const FloatSize&)>(3), object, FloatSize{});
            RefusesTransformBlends(transform, foreign, BlendingContext616{0.5});
        } else if (IsFrom6()) RefusesTransformBlends(transform, foreign, BlendingContext{0.5});
        else if (transform.size == sizeof(Object)) RefusesResults(TransformBlend, object->Slot<Object** APS5_VABI(Object**, Object*, const Object*, double, bool)>(6), object, foreign, 0.5, false);
        RefusesTransformArguments(transform, foreign);
    }
    RefusesResults(Named(_ZNK7WebCore26Matrix3DTransformOperation6matrixEv), transforms[2].object->As<TransformOperation>());
    for (const Transform& transform : transforms) transform.object->Free();

    TransformOperation* result = nullptr;
    unsigned char storage[sizeof(Object) + sizeof(TransformationMatrix)];
    std::memset(storage, 0xAA, sizeof(storage));
    auto* const self = reinterpret_cast<TransformOperation*>(storage);
    const auto refusesMatrix = [](const char* name, auto* function, auto* destination) {
        RefusesArguments(name, sizeof(TransformationMatrix) - 8, [&](Address broken) { WithPointers(function)(destination, broken); });
    };
    refusesMatrix(Named(_ZN7WebCore24MatrixTransformOperation6createERKNS_20TransformationMatrixE), &result);
    refusesMatrix(Named(_ZN7WebCore24MatrixTransformOperationC1ERKNS_20TransformationMatrixE), self);
    refusesMatrix(Named(_ZN7WebCore24MatrixTransformOperationC2ERKNS_20TransformationMatrixE), self);
    refusesMatrix(Named(_ZN7WebCore26Matrix3DTransformOperation6createERKNS_20TransformationMatrixE), &result);
    refusesMatrix(Named(_ZN7WebCore26Matrix3DTransformOperationC1ERKNS_20TransformationMatrixE), self);
    refusesMatrix(Named(_ZN7WebCore26Matrix3DTransformOperationC2ERKNS_20TransformationMatrixE), self);
    Require(!result && std::all_of(std::begin(storage), std::end(storage), [](unsigned char byte) { return byte == 0xAA; }));
}

static void TestTranslate() {
    using WebCore::TranslateTransformOperation;
    const Length ten = FixedLength(10);
    constexpr auto type = TransformOperation::Type::Translate;
    RefusesResults(Named(_ZN7WebCore27TranslateTransformOperation6createERKNS_6LengthES3_NS_18TransformOperation13OperationTypeE), ten, ten, type);
    RefusesResults(Named(_ZN7WebCore27TranslateTransformOperation6createERKNS_6LengthES3_S3_NS_18TransformOperation13OperationTypeE), ten, ten, ten, type);
    const Length calculated = CalculatedLength();
    Object* const object = Make<TransformOperation>(_ZN7WebCore27TranslateTransformOperation6createERKNS_6LengthES3_NS_18TransformOperation13OperationTypeE, calculated, ten, type);
    Object* const foreign = Make<TransformOperation>(_ZN7WebCore26IdentityTransformOperation6createEv);
    auto* const self = object->As<TranslateTransformOperation>();
    RefusesResults(Named(_ZNK7WebCore27TranslateTransformOperation5cloneEv), self);
    for (const Object* const from : {static_cast<const Object*>(nullptr), static_cast<const Object*>(foreign), static_cast<const Object*>(object)})
        RefusesResults(Named(_ZN7WebCore27TranslateTransformOperation5blendEPKNS_18TransformOperationEdb), self, reinterpret_cast<const TransformOperation*>(from), 0.5, false);
    if (IsFrom9()) {
        const FloatSize box;
        RefusesResults("SelfOrCopyWithResolvedCalculatedValues", object->Slot<Object** APS5_VABI(Object**, Object*, const FloatSize&)>(3), object, box);
        RefusesResults("Blend616", object->Slot<TransformBlendSlot<BlendingContext616>>(7), object, foreign, BlendingContext616{0.5}, false);
    } else if (IsFrom6()) RefusesResults("Blend613", object->Slot<TransformBlendSlot<BlendingContext>>(6), object, foreign, BlendingContext{0.5}, false);
    Require(g_live == 1);
    object->Free();
    foreign->Free();
    const Length program = WebCore::FromProgramLength(calculated);
    NKWebKit::Lengths::DerefCalculation(program.m_calculationValueHandle, __func__);
    Require(!g_live);
}

static void TestCalculation() {
    GuestPages readOnly;
    readOnly.MakeReadOnly();
    for (void* const address : {static_cast<void*>(nullptr), reinterpret_cast<void*>(0x10), static_cast<void*>(readOnly.LastBytes(8))}) {
        std::unique_ptr<CalcExpressionNode> expression = std::make_unique<Expression>();
        CalculationValue* value = nullptr;
        Require(StopsAs(CreateCalculationName, [&] { CreateCalculation(static_cast<CalculationValue**>(address), expression, ValueRange::All); }));
        Require(StopsAs(CreateCalculationName, [&] { WithPointers(CreateCalculation)(&value, Address{address}, ValueRange::All); }));
        Require(!expression && !g_live && !value);
    }
}

constexpr const char* FilterDestroy = "WebCore::FilterOperation::~FilterOperation()";
constexpr const char* FilterClone = "WebCore::FilterOperation::clone() const";
constexpr const char* FilterBlend = "WebCore::FilterOperation::blend";
constexpr const char* FilterIsEqual = "WebCore::FilterOperation::operator== const";
constexpr std::uint64_t InvalidColor = 0;
constexpr std::uint64_t ExtendedColor = 0x110CULL << 48;

struct FilterExports {
    const char* cloneName;
    decltype(&_ZNK7WebCore19BlurFilterOperation5cloneEv) clone;
    const char* isEqualName;
    decltype(&_ZNK7WebCore19BlurFilterOperationeqERKNS_15FilterOperationE) isEqual;
};

#define FilterExportsOf(name) \
    FilterExports { Named(_ZNK7WebCore##name##5cloneEv), Named(_ZNK7WebCore##name##eqERKNS_15FilterOperationE) }

struct ProgramFilter {
    Object* object;
    std::size_t size;
    FilterExports exports;
};

template<typename TContext>
static void RefusesFilterBlends(const ProgramFilter& filter, const Object* foreign, const TContext& context) {
    using BlendSlot = Object** APS5_VABI(Object**, Object*, const Object*, const TContext&, bool);
    auto* const blend = filter.object->Slot<BlendSlot>(4);
    for (const Object* const from : {static_cast<const Object*>(nullptr), foreign, static_cast<const Object*>(filter.object)}) RefusesResults(FilterBlend, blend, filter.object, from, context, false);
    Object* result = nullptr;
    RefusesOperands(FilterBlend, [&](Address from) { blend(&result, filter.object, from, context, false); });
    Require(!result && filter.object->refCount == 1);
    if (filter.size > sizeof(Object)) RefusesArguments(FilterBlend, 8, [&](Address broken) { WithPointers(blend)(&result, filter.object, nullptr, broken, false); });
    if (filter.size == sizeof(Object)) return;
    GuestPages pages;
    auto* const header = reinterpret_cast<Object*>(pages.LastBytes(sizeof(Object)));
    *header = *filter.object;
    Require(StopsAs(FilterBlend, [&] { blend(&result, filter.object, header, context, false); }) && !result);
    header->type = foreign->type;
    Require(blend(&result, filter.object, header, context, false) == &result && result == filter.object);
    --filter.object->refCount;
}

static void RefusesTransformedColors(const char* name, const char* slotName, Object* inverted, decltype(&_ZNK7WebCore30InvertLightnessFilterOperation14transformColorERNS_5SRGBAIfEE) transform, std::size_t slot) {
    GuestPages readOnly;
    readOnly.MakeReadOnly();
    auto* const self = inverted->As<const WebCore::InvertLightnessFilterOperation>();
    auto* const bySlot = inverted->Slot<bool APS5_VABI(const Object*, ColorComponents&)>(slot);
    const std::vector<void*> colors{readOnly.LastBytes(sizeof(ColorComponents)), readOnly.LastBytes(8)};
    RefusesAddresses(name, colors, [&](Address color) { WithPointers(transform)(self, color); });
    RefusesAddresses(slotName, colors, [&](Address color) { WithPointers(bySlot)(inverted, color); });
}

static void RefusesBlurArguments() {
    GuestPages readOnly;
    const Length calculated = CalculatedLength();
    auto* const argument = reinterpret_cast<Length*>(readOnly.LastBytes(sizeof(Length)));
    std::memcpy(static_cast<void*>(argument), &calculated, sizeof(calculated));
    readOnly.MakeReadOnly();
    FilterOperation* result = nullptr;
    alignas(8) unsigned char storage[24];
    std::memset(storage, 0xAA, sizeof(storage));
    auto* const self = reinterpret_cast<FilterOperation*>(storage);
    const std::vector<void*> lengths{argument, readOnly.LastBytes(4)};
    RefusesAddresses("_ZN7WebCore19BlurFilterOperation6createENS_6LengthE", lengths, [&](Address length) { WithPointers(_ZN7WebCore19BlurFilterOperation6createENS_6LengthE)(&result, length); });
    RefusesAddresses("_ZN7WebCore19BlurFilterOperationC1ENS_6LengthE", lengths, [&](Address length) { WithPointers(_ZN7WebCore19BlurFilterOperationC1ENS_6LengthE)(self, length); });
    RefusesAddresses("_ZN7WebCore19BlurFilterOperationC2ENS_6LengthE", lengths, [&](Address length) { WithPointers(_ZN7WebCore19BlurFilterOperationC2ENS_6LengthE)(self, length); });
    Require(!result && std::all_of(std::begin(storage), std::end(storage), [](unsigned char byte) { return byte == 0xAA; }));
    Require(g_live == 1 && !std::memcmp(argument, &calculated, sizeof(calculated)));

    Length owned = calculated;
    Require(StopsAs("_ZN7WebCore19BlurFilterOperation6createENS_6LengthE", [&] { _ZN7WebCore19BlurFilterOperation6createENS_6LengthE(nullptr, owned); }));
    Require(!g_live && WebCore::FromProgramLength(owned).m_type == WebCore::LengthType::Auto);
    owned = CalculatedLength();
    Require(StopsAs("_ZN7WebCore19BlurFilterOperationC1ENS_6LengthE", [&] { _ZN7WebCore19BlurFilterOperationC1ENS_6LengthE(nullptr, owned); }));
    Require(!g_live && WebCore::FromProgramLength(owned).m_type == WebCore::LengthType::Auto);
}

static void RefusesShadowArguments() {
    const WebCore::IntPoint location{};
    const auto& color = reinterpret_cast<const WebCore::Color&>(InvalidColor);
    RefusesResults(Named(_ZN7WebCore25DropShadowFilterOperation6createERKNS_8IntPointEiRKNS_5ColorE), location, 3, color);
    RefusesResults(Named(_ZN7WebCore25DropShadowFilterOperationC1ERKNS_8IntPointEiRKNS_5ColorE), location, 3, color);
    RefusesResults(Named(_ZN7WebCore25DropShadowFilterOperationC2ERKNS_8IntPointEiRKNS_5ColorE), location, 3, color);
    FilterOperation* result = nullptr;
    alignas(8) unsigned char storage[40];
    std::memset(storage, 0xAA, sizeof(storage));
    auto* const self = reinterpret_cast<FilterOperation*>(storage);
    const auto refuses = [&](const char* name, auto* function, auto* destination) {
        RefusesArguments(name, 4, [&](Address broken) { WithPointers(function)(destination, broken, 3, &color); });
        RefusesArguments(name, 0, [&](Address broken) { WithPointers(function)(destination, &location, 3, broken); });
    };
    refuses(Named(_ZN7WebCore25DropShadowFilterOperation6createERKNS_8IntPointEiRKNS_5ColorE), &result);
    refuses(Named(_ZN7WebCore25DropShadowFilterOperationC1ERKNS_8IntPointEiRKNS_5ColorE), self);
    refuses(Named(_ZN7WebCore25DropShadowFilterOperationC2ERKNS_8IntPointEiRKNS_5ColorE), self);
    Require(!result && std::all_of(std::begin(storage), std::end(storage), [](unsigned char byte) { return byte == 0xAA; }));
}

static void RefusesShadowColors() {
    GuestPages pages;
    GuestPages readOnly;
    readOnly.MakeReadOnly();
    alignas(8) unsigned char writable[32]{};
    std::vector<std::uint64_t> colors{ExtendedColor, ExtendedColor | 8};
    for (const unsigned char* const components : {pages.LastBytes(16), readOnly.LastBytes(20), writable + 1, writable + 2}) colors.push_back(ExtendedColor | reinterpret_cast<std::uintptr_t>(components));
    const auto refuses = [](const char* name, auto call) {
        if (StopsAs(name, call)) return;
        std::fprintf(stderr, "%s of %x accepts a color without usable components\n", name, g_version);
        std::abort();
    };
    const WebCore::IntPoint location{};
    FilterOperation* result = nullptr;
    alignas(8) unsigned char storage[40];
    std::memset(storage, 0xAA, sizeof(storage));
    auto* const self = reinterpret_cast<FilterOperation*>(storage);
    auto* const shadow = Make<FilterOperation>(_ZN7WebCore25DropShadowFilterOperation6createERKNS_8IntPointEiRKNS_5ColorE, location, 3, reinterpret_cast<const WebCore::Color&>(InvalidColor));
    auto* const filter = shadow->As<FilterOperation>();
    alignas(8) unsigned char bytes[40];
    std::memcpy(bytes, static_cast<const void*>(shadow), sizeof(bytes));
    auto* const broken = reinterpret_cast<FilterOperation*>(bytes);
    for (const std::uint64_t& value : colors) {
        const auto& color = reinterpret_cast<const WebCore::Color&>(value);
        std::memcpy(bytes + 32, &value, sizeof(value));
        refuses("_ZN7WebCore25DropShadowFilterOperation6createERKNS_8IntPointEiRKNS_5ColorE", [&] { _ZN7WebCore25DropShadowFilterOperation6createERKNS_8IntPointEiRKNS_5ColorE(&result, location, 3, color); });
        refuses("_ZN7WebCore25DropShadowFilterOperationC1ERKNS_8IntPointEiRKNS_5ColorE", [&] { _ZN7WebCore25DropShadowFilterOperationC1ERKNS_8IntPointEiRKNS_5ColorE(self, location, 3, color); });
        refuses("_ZN7WebCore25DropShadowFilterOperationC2ERKNS_8IntPointEiRKNS_5ColorE", [&] { _ZN7WebCore25DropShadowFilterOperationC2ERKNS_8IntPointEiRKNS_5ColorE(self, location, 3, color); });
        refuses("_ZNK7WebCore25DropShadowFilterOperation5cloneEv", [&] { _ZNK7WebCore25DropShadowFilterOperation5cloneEv(&result, broken); });
        refuses("_ZNK7WebCore25DropShadowFilterOperationeqERKNS_15FilterOperationE", [&] { _ZNK7WebCore25DropShadowFilterOperationeqERKNS_15FilterOperationE(filter, *broken); });
        refuses("_ZNK7WebCore25DropShadowFilterOperationeqERKNS_15FilterOperationE", [&] { _ZNK7WebCore25DropShadowFilterOperationeqERKNS_15FilterOperationE(broken, *filter); });
        refuses("_ZN7WebCore25DropShadowFilterOperationD0Ev", [&] { _ZN7WebCore25DropShadowFilterOperationD0Ev(broken); });
        refuses("_ZN7WebCore25DropShadowFilterOperationD1Ev", [&] { _ZN7WebCore25DropShadowFilterOperationD1Ev(broken); });
        refuses("_ZN7WebCore25DropShadowFilterOperationD2Ev", [&] { _ZN7WebCore25DropShadowFilterOperationD2Ev(broken); });
        auto* const brokenObject = reinterpret_cast<Object*>(broken);
        refuses(FilterDestroy, [&] { shadow->Slot<void APS5_VABI(Object*)>(0)(brokenObject); });
        refuses(FilterDestroy, [&] { shadow->Slot<void APS5_VABI(Object*)>(1)(brokenObject); });
        refuses(FilterClone, [&] { shadow->Slot<Object** APS5_VABI(Object**, const Object*)>(2)(reinterpret_cast<Object**>(&result), brokenObject); });
        refuses(FilterIsEqual, [&] { shadow->Slot<bool APS5_VABI(const FilterOperation*, const FilterOperation&)>(3)(broken, *filter); });
        if (IsFrom9()) continue;
        using BlendSlot = Object** APS5_VABI(Object**, Object*, const Object*, const BlendingContext&, bool);
        refuses(FilterBlend, [&] { shadow->Slot<BlendSlot>(4)(reinterpret_cast<Object**>(&result), brokenObject, nullptr, BlendingContext{0.5}, false); });
        refuses(FilterBlend, [&] { shadow->Slot<BlendSlot>(4)(reinterpret_cast<Object**>(&result), shadow, reinterpret_cast<const Object*>(broken), BlendingContext{0.5}, false); });
    }
    Require(!result && std::all_of(std::begin(storage), std::end(storage), [](unsigned char byte) { return byte == 0xAA; }));
    Require(std::all_of(std::begin(writable), std::end(writable), [](unsigned char byte) { return byte == 0; }));
    shadow->Free();
}

static void TestFilters() {
    RefusesResults(Named(_ZN7WebCore30InvertLightnessFilterOperation6createEv));
    RefusesResults(Named(_ZN7WebCore30InvertLightnessFilterOperationC1Ev));
    RefusesResults(Named(_ZN7WebCore30InvertLightnessFilterOperationC2Ev));
    RefusesBlurArguments();

    RefusesResults(Named(_ZN7WebCore22DefaultFilterOperation6createENS_15FilterOperation13OperationTypeE), 9);
    GuestPages readOnly;
    auto* const header = static_cast<void*>(readOnly.LastBytes(IsFrom9() ? 16 : 24));
    _ZN7WebCore22DefaultFilterOperationC1ENS_15FilterOperation13OperationTypeE(static_cast<WebCore::DefaultFilterOperation*>(header), 9);
    _ZN7WebCore22DefaultFilterOperationC2ENS_15FilterOperation13OperationTypeE(static_cast<WebCore::DefaultFilterOperation*>(header), 9);
    readOnly.MakeReadOnly();
    RefusesPointers("_ZN7WebCore22DefaultFilterOperationC1ENS_15FilterOperation13OperationTypeE", {header, readOnly.LastBytes(8)},
        [](Address self) { _ZN7WebCore22DefaultFilterOperationC1ENS_15FilterOperation13OperationTypeE(self, 9); });
    RefusesPointers("_ZN7WebCore22DefaultFilterOperationC2ENS_15FilterOperation13OperationTypeE", {header, readOnly.LastBytes(8)},
        [](Address self) { _ZN7WebCore22DefaultFilterOperationC2ENS_15FilterOperation13OperationTypeE(self, 9); });

    auto plain = Returned(_ZN7WebCore22DefaultFilterOperation6createENS_15FilterOperation13OperationTypeE, 9);
    RefusesResults(Named(_ZNK7WebCore22DefaultFilterOperation5cloneEv), static_cast<const FilterOperation*>(plain.get()));
    RefusesArguments("_ZNK7WebCore22DefaultFilterOperationeqERKNS_15FilterOperationE", 8,
        [&](Address other) { WithPointers(_ZNK7WebCore22DefaultFilterOperationeqERKNS_15FilterOperationE)(plain.get(), other); });

    Length length = FixedLength(4);
    std::vector<ProgramFilter> filters{
        {Make<FilterOperation>(_ZN7WebCore30InvertLightnessFilterOperation6createEv), 16, FilterExportsOf(30InvertLightnessFilterOperation)},
        {Make<FilterOperation>(_ZN7WebCore19BlurFilterOperation6createENS_6LengthE, length), 24, FilterExportsOf(19BlurFilterOperation)},
    };
    if (IsFrom6()) {
        RefusesShadowArguments();
        RefusesShadowColors();
        filters.push_back({Make<FilterOperation>(_ZN7WebCore25DropShadowFilterOperation6createERKNS_8IntPointEiRKNS_5ColorE, WebCore::IntPoint{}, 3, reinterpret_cast<const WebCore::Color&>(InvalidColor)), 40,
            FilterExportsOf(25DropShadowFilterOperation)});
    }
    for (std::size_t i = 0; i < filters.size(); ++i) {
        const ProgramFilter& filter = filters[i];
        const Object* const foreign = filters[i ? 0 : 1].object;
        auto* const self = filter.object->As<FilterOperation>();
        RefusesResults(filter.exports.cloneName, filter.exports.clone, self);
        RefusesResults(FilterClone, filter.object->Slot<Object** APS5_VABI(Object**, const Object*)>(2), filter.object);
        auto* const isEqual = filter.object->Slot<bool APS5_VABI(const FilterOperation*, const FilterOperation&)>(3);
        RefusesArguments(filter.exports.isEqualName, 8, [&](Address other) { WithPointers(filter.exports.isEqual)(self, other); });
        RefusesArguments(FilterIsEqual, 8, [&](Address other) { WithPointers(isEqual)(self, other); });
        const bool isShadow = i == 2;
        const bool isInverted = i == 0;
        if (IsFrom9() && !isShadow) RefusesFilterBlends(filter, foreign, BlendingContext616{0.5});
        else if (IsFrom6() && !IsFrom9()) RefusesFilterBlends(filter, foreign, BlendingContext{0.5});
        else if (!IsFrom6() && isInverted) RefusesResults(FilterBlend, filter.object->Slot<Object** APS5_VABI(Object**, Object*, const Object*, double, bool)>(4), filter.object, foreign, 0.5, false);
    }
    for (const Object* const from : {static_cast<const Object*>(nullptr), static_cast<const Object*>(filters[0].object), static_cast<const Object*>(filters[1].object)})
        RefusesResults(Named(_ZN7WebCore30InvertLightnessFilterOperation5blendEPKNS_15FilterOperationEdb), filters[0].object->As<WebCore::InvertLightnessFilterOperation>(), reinterpret_cast<const FilterOperation*>(from), 0.5, false);
    RefusesTransformedColors("_ZNK7WebCore30InvertLightnessFilterOperation14transformColorERNS_5SRGBAIfEE", "WebCore::FilterOperation::transformColor(SRGBA<float>&) const", filters[0].object,
        _ZNK7WebCore30InvertLightnessFilterOperation14transformColorERNS_5SRGBAIfEE, 5);
    RefusesTransformedColors("_ZNK7WebCore30InvertLightnessFilterOperation21inverseTransformColorERNS_5SRGBAIfEE", "WebCore::FilterOperation::inverseTransformColor(SRGBA<float>&) const", filters[0].object,
        _ZNK7WebCore30InvertLightnessFilterOperation21inverseTransformColorERNS_5SRGBAIfEE, 6);
    for (const ProgramFilter& filter : filters) filter.object->Free();
}

template<typename TContext>
static void RefusesBasicBlends(const char* name, Object* sepia, Object* opacity, const TContext& context) {
    using BlendSlot = Object** APS5_VABI(Object**, Object*, const Object*, const TContext&, bool);
    for (Object* const object : {sepia, opacity}) {
        auto* const blend = object->Slot<BlendSlot>(4);
        for (const Object* const from : {static_cast<const Object*>(nullptr), static_cast<const Object*>(sepia), static_cast<const Object*>(opacity)}) RefusesResults(name, blend, object, from, context, false);
        Object* result = nullptr;
        RefusesArguments(name, 8, [&](Address broken) { WithPointers(blend)(&result, object, nullptr, broken, false); });
        RefusesOperands(name, [&](Address from) { blend(&result, object, from, context, false); });
        Require(!result && object->refCount == 1);
    }
}

static void TestBasicFilters() {
    const auto sepia = Returned(_ZN7WebCore31BasicColorMatrixFilterOperation6createEdNS_15FilterOperation13OperationTypeE, 0.5, 2);
    const auto opacity = Returned(_ZN7WebCore37BasicComponentTransferFilterOperation6createEdNS_15FilterOperation13OperationTypeE, 0.5, 7);
    auto* const first = reinterpret_cast<Object*>(sepia.get());
    auto* const second = reinterpret_cast<Object*>(opacity.get());
    RefusesResults(Named(_ZN7WebCore31BasicColorMatrixFilterOperation6createEdNS_15FilterOperation13OperationTypeE), 0.5, 2);
    RefusesResults(Named(_ZN7WebCore37BasicComponentTransferFilterOperation6createEdNS_15FilterOperation13OperationTypeE), 0.5, 7);
    RefusesResults(Named(_ZNK7WebCore31BasicColorMatrixFilterOperation5cloneEv), sepia.get());
    RefusesResults(Named(_ZNK7WebCore37BasicComponentTransferFilterOperation5cloneEv), opacity.get());
    for (const Object* const from : {static_cast<const Object*>(nullptr), static_cast<const Object*>(first), static_cast<const Object*>(second)}) {
        RefusesResults(Named(_ZN7WebCore31BasicColorMatrixFilterOperation5blendEPKNS_15FilterOperationEdb), sepia.get(), reinterpret_cast<const FilterOperation*>(from), 0.5, false);
        RefusesResults(Named(_ZN7WebCore37BasicComponentTransferFilterOperation5blendEPKNS_15FilterOperationEdb), opacity.get(), reinterpret_cast<const FilterOperation*>(from), 0.5, false);
    }
    Require(first->refCount == 1 && second->refCount == 1);
    if (IsFrom9()) RefusesBasicBlends("WebCore::FilterOperation::blend with a composite operation", first, second, BlendingContext616{0.5});
    else if (IsFrom6()) RefusesBasicBlends("WebCore::FilterOperation::blend(FilterOperation const*, BlendingContext const&, bool)", first, second, BlendingContext{0.5});
}

template<typename TDump>
static void LeavesStreamAlone(const char* name, TDump dump) {
    GuestPages pages;
    unsigned char* const last = pages.LastBytes(StreamSizeFrom6);
    std::memset(last, 0, StreamSizeFrom6);
    if (!IsFrom6()) {
        last[25] = 1;
        last[32] = 1;
        const std::vector<unsigned char> before(last, last + StreamSizeFrom6);
        Require(StopsAs(name, [&] { dump(*reinterpret_cast<TextStream*>(last)); }) && std::equal(before.begin(), before.end(), last));
        return;
    }
    unsigned char guard[8];
    std::memset(guard, 0xAA, sizeof(guard));
    Require(!std::memcmp(last - sizeof(guard), guard, sizeof(guard)));
    auto& stream = *reinterpret_cast<TextStream*>(last);
    dump(stream);
    unsigned length = 0;
    std::memcpy(&length, last + 16, sizeof(length));
    Require(length && !std::memcmp(last - sizeof(guard), guard, sizeof(guard)));
    NKWebKit::WtfAbi::Clear(stream.text);
}

static void TestDumps() {
    const auto slot = ProgramTransformSlots().dump;
    for (const Transform& transform : MakeTransforms()) {
        auto* const self = transform.object->As<const TransformOperation>();
        auto* const dump = transform.object->Slot<void APS5_VABI(const TransformOperation*, TextStream&)>(slot);
        LeavesStreamAlone(transform.exports.dumpName, [&](TextStream& stream) { transform.exports.dump(self, stream); });
        LeavesStreamAlone(TransformDump, [&](TextStream& stream) { dump(self, stream); });
        transform.object->Free();
    }
    const Length ten = FixedLength(10);
    const Length calculated = CalculatedLength();
    Object* const translate = Make<TransformOperation>(_ZN7WebCore27TranslateTransformOperation6createERKNS_6LengthES3_NS_18TransformOperation13OperationTypeE, ten, calculated, TransformOperation::Type::Translate);
    LeavesStreamAlone("_ZNK7WebCore27TranslateTransformOperation4dumpERN3WTF10TextStreamE",
        [&](TextStream& stream) { _ZNK7WebCore27TranslateTransformOperation4dumpERN3WTF10TextStreamE(translate->As<const WebCore::TranslateTransformOperation>(), stream); });
    translate->Free();
    NKWebKit::Lengths::DerefCalculation(WebCore::FromProgramLength(calculated).m_calculationValueHandle, __func__);
    Require(!g_live);
}

static void TestNodeDumps() {
    using ProgramLength = NKWebKit::Lengths::Length;
    const ProgramLength ten(10, WebCore::LengthType::Fixed);
    const ProgramLength half(50, WebCore::LengthType::Percent);
    const ProgramLength blended = NKWebKit::Lengths::BlendLength(ten, half, {0.5});
    const ProgramLength sum = NKWebKit::Lengths::BlendLength(ten, half, {1, false, NKWebKit::Transforms::CompositeOperation::Add});
    const CalcExpressionNode& operation = sum.Calculation().Expression();
    CalcExpressionNode* const* children = nullptr;
    std::memcpy(&children, reinterpret_cast<const char*>(&operation) + sizeof(CalcExpressionNode), sizeof(children));
    for (const CalcExpressionNode* node : {&blended.Calculation().Expression(), &operation, static_cast<const CalcExpressionNode*>(children[0])}) LeavesStreamAlone(NodeDump, [&](TextStream& stream) { node->Dump(stream); });
}

int main() {
    for (const std::uint32_t version : {Version5, Version6, Version8, Version9}) {
        g_version = version;
        ProgramSdkVersion::Set(version);
        TestTransforms();
        TestTranslate();
        TestCalculation();
        TestFilters();
        TestBasicFilters();
        TestDumps();
        if (IsFrom6()) TestNodeDumps();
    }
    return 0;
}
