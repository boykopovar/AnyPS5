#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/tests/DumpedText.hpp"
#include "prx/libSceNKWebKit/tests/FreedMemory.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <new>
#include <stdexcept>
#include <string>

using NKWebKit::Transforms::BlendingContext;
using NKWebKit::Transforms::BlendingContext616;
using NKWebKit::Transforms::CompositeOperation;
using NKWebKit::Transforms::OperationType;
using NKWebKit::WtfAbi::TextStream;
using WebCore::FloatSize;
using WebCore::TransformationMatrix;
using WebCore::TransformOperation;

static void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "TransformOperations check failed at line %d\n", line);
    std::abort();
}
#define Require(value) Check((value), __LINE__)

constexpr std::uint32_t Version5 = 0x05000000;
constexpr std::uint32_t Version8 = 0x08000000;
constexpr std::uint32_t Version9 = 0x09000000;

static std::uint32_t g_version = Version8;

static void SetVersion(std::uint32_t version) {
    g_version = version;
    ProgramSdkVersion::Set(version);
}

static std::uint32_t Number(OperationType type) {
    if (g_version == Version9) {
        switch (type) {
        case OperationType::Matrix:
            return 12;
        case OperationType::Matrix3D:
            return 19;
        case OperationType::Identity:
            return 21;
        default:
            break;
        }
    }
    return static_cast<std::uint32_t>(type);
}

struct Operation {
    void* const* table;
    std::uint32_t refCount;
    std::uint32_t type;

    template<typename TFunction>
    TFunction* Slot(std::size_t index) const {
        if (g_version == Version9) index += (index >= 3) + (index >= 7);
        return reinterpret_cast<TFunction*>(table[index]);
    }

    bool IsType(OperationType expected) const { return type == Number(expected); }
    Operation* Clone() const {
        Operation* result = nullptr;
        FillFreedMemory();
        Slot<Operation** APS5_VABI(Operation**, const Operation*)>(2)(&result, this);
        return result;
    }
    bool IsEqual(const Operation& other) const { return Slot<bool APS5_VABI(const Operation*, const Operation&)>(3)(this, other); }
    bool IsIdentity() const { return Slot<bool APS5_VABI(const Operation*)>(4)(this); }
    bool Apply(TransformationMatrix& matrix, const FloatSize& box) const { return Slot<bool APS5_VABI(const Operation*, TransformationMatrix&, const FloatSize&)>(5)(this, matrix, box); }
    template<typename TContext>
    Operation* Blend(const Operation* from, const TContext& context, bool toIdentity) {
        Operation* result = nullptr;
        FillFreedMemory();
        Slot<Operation** APS5_VABI(Operation**, Operation*, const Operation*, const TContext&, bool)>(6)(&result, this, from, context, toIdentity);
        return result;
    }
    Operation* BlendBefore6(const Operation* from, double progress, bool toIdentity) {
        Operation* result = nullptr;
        Slot<Operation** APS5_VABI(Operation**, Operation*, const Operation*, double, bool)>(6)(&result, this, from, progress, toIdentity);
        return result;
    }
    bool IsAffectedByTransformOrigin() const { return Slot<bool APS5_VABI(const Operation*)>(7)(this); }
    bool IsRepresentableIn2D() const { return Slot<bool APS5_VABI(const Operation*)>(8)(this); }
    void Dump(TextStream& stream) const { Slot<void APS5_VABI(const Operation*, TextStream&)>(9)(this, stream); }
    void Deref() {
        if (!--refCount) delete this;
    }

    static void operator delete(Operation* self, std::destroying_delete_t) { self->Slot<void APS5_VABI(Operation*)>(1)(self); }
};

template<typename TFunction>
static bool Stops(TFunction function) {
    try {
        function();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

static bool Near(double value, double expected) {
    return std::fabs(value - expected) < 1e-9;
}

template<typename TCreate>
static Operation* Make(TCreate create) {
    TransformOperation* result = nullptr;
    FillFreedMemory();
    create(&result);
    Require(result && result->m_vptr && result->m_refCount == 1);
    return reinterpret_cast<Operation*>(result);
}

static const double* Values(const Operation* operation) {
    return reinterpret_cast<const double*>(operation + 1);
}

static Operation* Blend(Operation* self, const Operation* from, const BlendingContext& context, bool toIdentity) {
    return self->Blend(from, context, toIdentity);
}

static bool Holds(const Operation* operation, OperationType type, std::initializer_list<double> expected) {
    if (!operation->IsType(type)) return false;
    const double* value = Values(operation);
    for (const double item : expected) {
        if (!Near(*value++, item)) return false;
    }
    return true;
}

static TransformationMatrix Applied(const Operation* operation, FloatSize box = {}, bool dependsOnBox = false) {
    TransformationMatrix matrix;
    Require(operation->Apply(matrix, box) == dependsOnBox);
    return matrix;
}

static TransformationMatrix MatrixOf(const TransformOperation* operation) {
    TransformationMatrix matrix;
    Require(_ZNK7WebCore26Matrix3DTransformOperation6matrixEv(&matrix, operation) == &matrix);
    return matrix;
}

static void TestIdentity() {
    alignas(8) unsigned char storage[sizeof(TransformOperation)];
    std::memset(storage, 0xAB, sizeof(storage));
    auto* operation = reinterpret_cast<TransformOperation*>(storage);
    _ZN7WebCore26IdentityTransformOperationC1Ev(operation);
    Require(static_cast<std::uint32_t>(operation->m_type) == Number(OperationType::Identity) && _ZNK7WebCore26IdentityTransformOperation10isIdentityEv(operation));
    _ZN7WebCore26IdentityTransformOperationD1Ev(operation);
    Operation* const created = Make([](auto result) { _ZN7WebCore26IdentityTransformOperation6createEv(result); });
    Require(created->IsType(OperationType::Identity) && Blend(created, nullptr, {0.5}, true) == created);
    created->Deref();
    created->Deref();
}

static bool StopsBlendBefore6(Operation* operation, const Operation* from, bool toIdentity) {
    try {
        operation->BlendBefore6(from, 0.5, toIdentity);
    } catch (const std::runtime_error& error) {
        return error.what() == std::string("WebCore::TransformOperation::blend(TransformOperation const*, double, bool) not implemented");
    }
    return false;
}

static void TestTable() {
    TransformationMatrix matrix;
    matrix.m_matrix[0][0] = 3;
    TransformOperation* created = nullptr;
    _ZN7WebCore24MatrixTransformOperation6createERKNS_20TransformationMatrixE(&created, matrix);
    const auto* const table = static_cast<void* const*>(created->m_vptr);
    const BlendingContext context{0.5, false, CompositeOperation::Accumulate};
    TransformOperation* blended = nullptr;
    reinterpret_cast<TransformOperation** (APS5_VABI*)(TransformOperation**, TransformOperation*, const TransformOperation*, const BlendingContext&, bool)>(table[6])(&blended, created, nullptr, context, false);
    Require(Holds(reinterpret_cast<Operation*>(blended), OperationType::Matrix, {2, 0, 0, 1, 0, 0}));
    Require(reinterpret_cast<bool (APS5_VABI*)(const TransformOperation*)>(table[7])(created));
    Require(reinterpret_cast<bool (APS5_VABI*)(const TransformOperation*)>(table[8])(created));
    Require(!reinterpret_cast<bool (APS5_VABI*)(const TransformOperation*)>(table[4])(created));
    for (TransformOperation* item : {created, blended}) reinterpret_cast<void (APS5_VABI*)(TransformOperation*)>(table[1])(item);
}

static void TestMatrix() {
    Operation* const operation = Make([](auto result) { _ZN7WebCore24MatrixTransformOperation6createEdddddd(result, 2, 3, 4, 5, 6, 7.5); });
    Require(Holds(operation, OperationType::Matrix, {2, 3, 4, 5, 6, 7.5}));
    Require(!operation->IsIdentity() && operation->IsAffectedByTransformOrigin() && operation->IsRepresentableIn2D());
    const TransformationMatrix matrix = Applied(operation);
    Require(matrix.m_matrix[0][1] == 3 && matrix.m_matrix[1][0] == 4 && matrix.m_matrix[3][1] == 7.5 && matrix.m_matrix[2][2] == 1);

    Operation* const shift = Make([](auto result) { _ZN7WebCore24MatrixTransformOperation6createEdddddd(result, 1, 0, 0, 1, 10, 20); });
    Operation* const halfway = Blend(shift, nullptr, {0.25}, false);
    Require(Holds(halfway, OperationType::Matrix, {1, 0, 0, 1, 2.5, 5}));
    Operation* const back = Blend(shift, nullptr, {0.25}, true);
    Require(Holds(back, OperationType::Matrix, {1, 0, 0, 1, 7.5, 15}));
    Operation* const copy = shift->Clone();
    Require(copy != shift && copy->IsEqual(*shift) && !copy->IsEqual(*operation));
    Require(!shift->IsIdentity() && !halfway->IsIdentity());
    Operation* const down = Make([](auto result) { _ZN7WebCore24MatrixTransformOperation6createEdddddd(result, 1, 0, 0, 1, 0, 20); });
    Operation* const still = Make([](auto result) { _ZN7WebCore24MatrixTransformOperation6createEdddddd(result, 1, 0, 0, 1, 0, 0); });
    Require(!down->IsIdentity() && down->IsAffectedByTransformOrigin() && still->IsIdentity() && !still->IsAffectedByTransformOrigin());
    for (Operation* item : {operation, shift, halfway, back, copy, down, still}) delete item;

    TransformationMatrix source;
    source.m_matrix[3][2] = 9;
    alignas(8) unsigned char storage[144];
    auto* const matrix3d = reinterpret_cast<TransformOperation*>(storage);
    _ZN7WebCore26Matrix3DTransformOperationC2ERKNS_20TransformationMatrixE(matrix3d, source);
    auto* const spatial = reinterpret_cast<Operation*>(matrix3d);
    Require(spatial->IsType(OperationType::Matrix3D) && !_ZNK7WebCore26Matrix3DTransformOperation19isRepresentableIn2DEv(matrix3d));
    auto* const third = reinterpret_cast<TransformOperation*>(Blend(spatial, nullptr, {1.0 / 3}, false));
    const TransformationMatrix read = MatrixOf(third);
    Require(Near(read.m_matrix[3][2], 3) && read.m_matrix[0][0] == 1);
    _ZN7WebCore26Matrix3DTransformOperationD0Ev(third);
    auto* const rest = reinterpret_cast<TransformOperation*>(Blend(spatial, nullptr, {1.0 / 3}, true));
    Require(Near(MatrixOf(rest).m_matrix[3][2], 6));
    _ZN7WebCore26Matrix3DTransformOperationD0Ev(rest);
    _ZN7WebCore26Matrix3DTransformOperationD2Ev(matrix3d);
}

static Operation* MakeShift(double x) {
    return Make([&](auto result) { _ZN7WebCore24MatrixTransformOperation6createEdddddd(result, 1, 0, 0, 1, x, 0); });
}

static void TestMatrixBlendAtBothEnds() {
    const double infinity = std::numeric_limits<double>::infinity();
    Operation* const reachable = MakeShift(8);
    Operation* const endless = MakeShift(infinity);
    Operation* const last = Blend(reachable, endless, {1}, false);
    Operation* const first = Blend(endless, reachable, {0}, false);
    Require(Holds(last, OperationType::Matrix, {1, 0, 0, 1, 8, 0}) && Holds(first, OperationType::Matrix, {1, 0, 0, 1, 8, 0}));
    for (Operation* item : {reachable, endless, last, first}) delete item;

    TransformationMatrix source;
    source.m_matrix[3][2] = infinity;
    TransformationMatrix target;
    target.m_matrix[3][2] = 8;
    alignas(8) unsigned char storage[2][144];
    auto* const from = reinterpret_cast<TransformOperation*>(storage[0]);
    auto* const to = reinterpret_cast<TransformOperation*>(storage[1]);
    _ZN7WebCore26Matrix3DTransformOperationC1ERKNS_20TransformationMatrixE(from, source);
    _ZN7WebCore26Matrix3DTransformOperationC1ERKNS_20TransformationMatrixE(to, target);
    Operation* const exact = Blend(reinterpret_cast<Operation*>(to), reinterpret_cast<Operation*>(from), {1}, false);
    Require(MatrixOf(reinterpret_cast<TransformOperation*>(exact)).m_matrix[3][2] == 8);
    delete exact;
    _ZN7WebCore26Matrix3DTransformOperationD1Ev(from);
    _ZN7WebCore26Matrix3DTransformOperationD1Ev(to);
}

static Operation* MakeRotate(double x, double y, double z, double angle, OperationType type) {
    return Make([&](auto result) { _ZN7WebCore24RotateTransformOperation6createEddddNS_18TransformOperation13OperationTypeE(result, x, y, z, angle, static_cast<std::uint32_t>(type)); });
}

static Operation* MakeScale(double x, double y, double z, OperationType type) {
    return Make([&](auto result) { _ZN7WebCore23ScaleTransformOperation6createEdddNS_18TransformOperation13OperationTypeE(result, x, y, z, static_cast<std::uint32_t>(type)); });
}

static Operation* MakeSkew(double angleX, double angleY, OperationType type) {
    return Make([&](auto result) { _ZN7WebCore22SkewTransformOperation6createEddNS_18TransformOperation13OperationTypeE(result, angleX, angleY, static_cast<std::uint32_t>(type)); });
}

static void TestDumps() {
    TransformationMatrix source;
    source.m_matrix[3][2] = 9;
    const struct {
        Operation* operation;
        const char* text;
    } dumps[] = {
        {Make([](auto result) { _ZN7WebCore26IdentityTransformOperation6createEv(result); }), "identity"},
        {Make([](auto result) { _ZN7WebCore24MatrixTransformOperation6createEdddddd(result, 2, 3, 4, 5, 6, 7.5); }), "(2, 3, 4, 5, 6, 7.50)"},
        {Make([&](auto result) { _ZN7WebCore26Matrix3DTransformOperation6createERKNS_20TransformationMatrixE(result, source); }),
            "matrix3d(\n  [1.00 0.00 0.00 0.00]\n  [0.00 1.00 0.00 0.00]\n  [0.00 0.00 1.00 0.00]\n  [0.00 0.00 9.00 1.00])"},
        {MakeRotate(0, 0, 1, 90, OperationType::Rotate), "rotate(0, 0, 1, 90deg)"},
        {MakeRotate(1, 0, 0, 30, OperationType::RotateX), "rotateX(1, 0, 0, 30deg)"},
        {MakeRotate(0, 1, 0, 30, OperationType::RotateY), "rotateY(0, 1, 0, 30deg)"},
        {MakeScale(1, 1, 0.5, OperationType::ScaleZ), "scaleX(1, 1, 0.50)"},
        {MakeSkew(45, 0, OperationType::SkewX), "skewX(45deg, 0deg)"},
        {MakeSkew(0, 45, OperationType::SkewY), "skewY(0deg, 45deg)"},
    };
    for (const auto& [operation, text] : dumps) {
        const std::string dumped = DumpedText([&](TextStream& stream) {
            stream.multiLineMode = true;
            operation->Dump(stream);
        });
        Require(dumped == text);
        delete operation;
    }
}

static void TestRotate() {
    Operation* const plain = Make([](auto result) { _ZN7WebCore24RotateTransformOperation6createEdNS_18TransformOperation13OperationTypeE(result, 90, static_cast<std::uint32_t>(OperationType::Rotate)); });
    Require(Holds(plain, OperationType::Rotate, {0, 0, 1, 90}) && plain->IsRepresentableIn2D());
    Require(Near(Applied(plain).m_matrix[0][1], 1) && Near(Applied(plain).m_matrix[1][0], -1));
    Operation* const third = Blend(plain, nullptr, {1.0 / 3}, false);
    Require(Holds(third, OperationType::Rotate, {0, 0, 1, 30}));
    Operation* const fading = Blend(plain, nullptr, {1.0 / 3}, true);
    Require(Holds(fading, OperationType::Rotate, {0, 0, 1, 60}));

    Operation* const axis = MakeRotate(1, 0, 0, 90, OperationType::Rotate3D);
    Require(!axis->IsRepresentableIn2D() && Near(Applied(axis).m_matrix[1][2], 1) && Near(Applied(axis).m_matrix[2][1], -1));
    Operation* const other = MakeRotate(0, 2, 0, 40, OperationType::Rotate3D);
    Operation* const target = MakeRotate(0, 5, 0, 80, OperationType::Rotate3D);
    Operation* const general = Blend(target, other, {0.25}, false);
    Require(Holds(general, OperationType::Rotate3D, {0, 1, 0, 50}));
    Operation* const summed = Blend(target, other, {1, false, CompositeOperation::Add}, false);
    Require(Holds(summed, OperationType::Rotate3D, {0, 1, 0, 120}));
    Operation* const quarterTurn = MakeRotate(0, 0, 4, 90, OperationType::Rotate3D);
    Operation* const tilted = Blend(axis, quarterTurn, {0.5}, false);
    const double root = std::sqrt(0.5);
    Require(Holds(tilted, OperationType::Rotate3D, {root, 0, root, 2 * std::acos(std::sqrt(2.0 / 3)) * 180 / 3.14159265358979323846}));
    Operation* const fromRest = Blend(axis, MakeRotate(0, 3, 0, 0, OperationType::Rotate3D), {0.5}, false);
    Require(Holds(fromRest, OperationType::Rotate3D, {1, 0, 0, 45}));
    Operation* const resting = MakeRotate(1, 1, 0, 0, OperationType::Rotate3D);
    Require(resting->IsIdentity() && resting->IsRepresentableIn2D() && !other->IsRepresentableIn2D());
    Operation* const unturned = Blend(resting, resting, {0.5}, false);
    Require(Holds(unturned, OperationType::Rotate3D, {std::sqrt(0.5f), std::sqrt(0.5f), 0, 0}));
    const double notANumber = std::numeric_limits<double>::quiet_NaN();
    Operation* const lost = MakeRotate(3, 0, 0, notANumber, OperationType::Rotate3D);
    Operation* const reached = Blend(target, lost, {1}, false);
    Require(Holds(reached, OperationType::Rotate3D, {0, 1, 0, 80}));
    Operation* const lostTurn = MakeRotate(0, 0, 1, notANumber, OperationType::Rotate);
    const TransformationMatrix turned = Applied(lostTurn);
    Require(std::isnan(turned.m_matrix[0][0]) && std::isnan(turned.m_matrix[1][3]) && turned.m_matrix[2][2] == 1 && turned.m_matrix[3][3] == 1 && turned.m_matrix[2][0] == 0);
    for (Operation* item : {lost, reached, lostTurn}) delete item;
    Operation* const unrelated = Blend(plain, axis, {0.5}, false);
    Require(unrelated == plain);
    plain->Deref();
    for (Operation* item : {plain, third, fading, axis, other, target, general, summed, quarterTurn, tilted, fromRest, resting, unturned}) delete item;
}

static void TestScaleAndSkew() {
    Operation* const scale = Make([](auto result) { _ZN7WebCore23ScaleTransformOperation6createEddNS_18TransformOperation13OperationTypeE(result, 3, 5, static_cast<std::uint32_t>(OperationType::Scale)); });
    Require(Holds(scale, OperationType::Scale, {3, 5, 1}) && scale->IsRepresentableIn2D() && !scale->IsIdentity());
    Require(Applied(scale).m_matrix[0][0] == 3 && Applied(scale).m_matrix[1][1] == 5);
    Operation* const half = Blend(scale, nullptr, {0.5}, false);
    Require(Holds(half, OperationType::Scale, {2, 3, 1}));
    Operation* const quarter = Blend(scale, half, {0.25}, true);
    Require(Holds(quarter, OperationType::Scale, {2.5, 4, 1}));
    Operation* const depth = MakeScale(1, 1, 0.5, OperationType::ScaleZ);
    Require(!depth->IsRepresentableIn2D());

    Operation* const skew = MakeSkew(45, 0, OperationType::SkewX);
    Require(Near(Applied(skew).m_matrix[1][0], 1) && Applied(skew).m_matrix[0][1] == 0 && skew->IsRepresentableIn2D());
    Operation* const third = Blend(skew, nullptr, {0.2}, false);
    Require(Holds(third, OperationType::SkewX, {9, 0}));
    Operation* const rest = Blend(skew, third, {0.2}, true);
    Require(Holds(rest, OperationType::SkewX, {36, 0}) && !skew->IsEqual(*rest) && !skew->IsEqual(*scale));
    Operation* const vertical = MakeSkew(0, 45, OperationType::SkewY);
    Require(Near(Applied(vertical).m_matrix[0][1], 1));
    Operation* const product = Blend(scale, half, {1, false, CompositeOperation::Add}, false);
    Require(Holds(product, OperationType::Scale, {6, 15, 1}));
    Operation* const accumulated = Blend(scale, half, {1, false, CompositeOperation::Accumulate}, false);
    Require(Holds(accumulated, OperationType::Scale, {4, 7, 1}));
    Operation* const mixed = Blend(scale, depth, {0.5}, false);
    Require(Holds(mixed, OperationType::Scale, {2, 3, 0.75}));
    Require(Blend(scale, skew, {0.5}, false) == scale);
    scale->Deref();
    for (Operation* item : {scale, half, quarter, depth, skew, third, rest, vertical, product, accumulated, mixed}) delete item;
}

static bool HasFormOf616(Operation* operation) {
    const auto selfOrCopy = reinterpret_cast<Operation** (APS5_VABI*)(Operation**, Operation*, const FloatSize&)>(operation->table[3]);
    const auto primitiveType = reinterpret_cast<std::uint8_t (APS5_VABI*)(const Operation*)>(operation->table[8]);
    Operation* same = nullptr;
    selfOrCopy(&same, operation, FloatSize{});
    operation->Deref();
    return same == operation && operation->refCount == 1 && primitiveType(operation) == operation->type;
}

static void TestVersion(std::uint32_t version) {
    SetVersion(version);
    TransformationMatrix source;
    source.m_matrix[3][2] = 9;
    Operation* const identity = Make([](auto result) { _ZN7WebCore26IdentityTransformOperation6createEv(result); });
    Operation* const shift = Make([](auto result) { _ZN7WebCore24MatrixTransformOperation6createEdddddd(result, 1, 0, 0, 1, 30, 40); });
    Operation* const depth = Make([&](auto result) { _ZN7WebCore26Matrix3DTransformOperation6createERKNS_20TransformationMatrixE(result, source); });
    Require(identity->IsType(OperationType::Identity) && shift->IsType(OperationType::Matrix) && depth->IsType(OperationType::Matrix3D));
    Require(identity->IsIdentity() && !shift->IsIdentity() && !depth->IsIdentity());
    Require(Applied(shift).m_matrix[3][0] == 30 && Applied(shift).m_matrix[3][1] == 40 && Applied(depth).m_matrix[3][2] == 9 && Applied(identity).m_matrix[3][0] == 0);
    Require(!identity->IsAffectedByTransformOrigin() && shift->IsAffectedByTransformOrigin() && depth->IsAffectedByTransformOrigin());
    Require(identity->IsRepresentableIn2D() && shift->IsRepresentableIn2D() && !depth->IsRepresentableIn2D());
    for (Operation* item : {identity, shift, depth}) {
        Operation* const copy = item->Clone();
        Require(copy != item && copy->table == item->table && copy->IsEqual(*item) && (version != Version9 || HasFormOf616(item)));
        delete copy;
    }
    Require(!shift->IsEqual(*identity));
    if (version == Version5) {
        Require(identity->BlendBefore6(nullptr, 0.5, false) == identity);
        for (Operation* item : {shift, depth}) Require(StopsBlendBefore6(item, nullptr, false));
    } else {
        Require(version == Version9 ? identity->Blend(nullptr, BlendingContext616{0.5}, false) == identity : Blend(identity, nullptr, {0.5}, false) == identity);
        Operation* const half = version == Version9 ? shift->Blend(nullptr, BlendingContext616{0.5}, false) : Blend(shift, nullptr, {0.5}, false);
        Require(Holds(half, OperationType::Matrix, {1, 0, 0, 1, 15, 20}));
        delete half;
    }
    if (version == Version9) {
        Require(Stops([&] { shift->Blend(nullptr, BlendingContext616{0.5, false, CompositeOperation::Add}, false); }));
        Require(Stops([&] { depth->Blend(nullptr, BlendingContext616{0.5, false, CompositeOperation::Replace, CompositeOperation::Accumulate, 1}, false); }));
    }
    identity->Deref();
    for (Operation* item : {identity, shift, depth}) delete item;
}

static void TestTurnsOfVersion(std::uint32_t version) {
    SetVersion(version);
    const auto rotate = [](TransformOperation** result) { _ZN7WebCore24RotateTransformOperation6createEdNS_18TransformOperation13OperationTypeE(result, 90, 6); };
    const auto scale = [](TransformOperation** result) { _ZN7WebCore23ScaleTransformOperation6createEddNS_18TransformOperation13OperationTypeE(result, 3, 5, 2); };
    const auto skew = [](TransformOperation** result) { _ZN7WebCore22SkewTransformOperation6createEddNS_18TransformOperation13OperationTypeE(result, 45, 0, 7); };
    if (version == Version9) {
        TransformOperation* none = nullptr;
        Require(Stops([&] { rotate(&none); }) && Stops([&] { scale(&none); }) && Stops([&] { skew(&none); }) && !none);
        return;
    }
    Operation* const operations[] = {Make(rotate), Make(scale), Make(skew)};
    Require(Near(Applied(operations[0]).m_matrix[0][1], 1) && Applied(operations[1]).m_matrix[1][1] == 5 && Near(Applied(operations[2]).m_matrix[1][0], 1));
    for (Operation* item : operations) {
        Operation* const copy = item->Clone();
        Require(copy->type == item->type && copy->IsEqual(*item) && !copy->IsIdentity());
        if (version == Version5) Require(StopsBlendBefore6(item, nullptr, false) && StopsBlendBefore6(item, copy, true));
        delete copy;
        delete item;
    }
}

int main() {
    for (const std::uint32_t version : {Version5, Version8, Version9}) {
        TestVersion(version);
        TestTurnsOfVersion(version);
    }
    SetVersion(Version5);
    TestDumps();
    SetVersion(Version8);
    TestTable();
    TestIdentity();
    TestMatrix();
    TestMatrixBlendAtBothEnds();
    TestRotate();
    TestScaleAndSkew();
    return 0;
}
