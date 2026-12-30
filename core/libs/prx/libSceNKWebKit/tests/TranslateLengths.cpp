#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/tests/DumpedText.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>

using WebCore::TransformationMatrix;
using WebCore::TransformOperation;
using Operation = WebCore::TranslateTransformOperation;
using Type = TransformOperation::Type;

static unsigned sdkVersion;

static void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "TranslateLengths check failed at line %d with SDK version %08x\n", line, sdkVersion);
    std::abort();
}
#define Require(value) Check((value), __LINE__)

constexpr unsigned Version5 = 0x05000000, Version8 = 0x08000000, Version9 = 0x09000000;
constexpr std::uint8_t Auto = 0, Percent = 2, Fixed = 3, FillAvailable = 8, Calculated = 10;

struct Bytes {
    std::array<unsigned char, 8> data{};
    bool operator==(const Bytes&) const = default;
};

static bool HasTypeBehindQuirk() { return sdkVersion < 0x06000000; }
static std::uint8_t Undefined() { return HasTypeBehindQuirk() ? 11 : 12; }

static Bytes Encode(float value, std::uint8_t type, bool hasQuirk = false) {
    Bytes length;
    std::memcpy(length.data.data(), &value, sizeof(value));
    length.data[HasTypeBehindQuirk() ? 5 : 4] = type;
    length.data[HasTypeBehindQuirk() ? 4 : 5] = hasQuirk;
    length.data[6] = 1;
    return length;
}

static float ValueOf(const Bytes& length) {
    if (length.data[6]) {
        float value;
        std::memcpy(&value, length.data.data(), sizeof(value));
        return value;
    }
    std::int32_t value;
    std::memcpy(&value, length.data.data(), sizeof(value));
    return static_cast<float>(value);
}

static bool IsLength(const Bytes& length, float value, std::uint8_t type, bool hasQuirk = false) {
    return ValueOf(length) == value && length.data[HasTypeBehindQuirk() ? 5 : 4] == type && length.data[HasTypeBehindQuirk() ? 4 : 5] == hasQuirk;
}

struct Program {
    const void* vtable;
    unsigned refCount;
    unsigned type;
    Bytes x, y, z;
};

static_assert(sizeof(Program) == sizeof(Operation));

static const WebCore::Length& Given(const Bytes& length) { return reinterpret_cast<const WebCore::Length&>(length); }
static const Program& Stored(const Operation* operation) { return reinterpret_cast<const Program&>(*operation); }

template<typename TFunction, typename... TArguments>
static Operation* Taken(TFunction function, TArguments&&... arguments) {
    TransformOperation* result = nullptr;
    Require(function(&result, std::forward<TArguments>(arguments)...) == &result);
    return static_cast<Operation*>(result);
}

struct Size {
    std::array<float, 3> data;

    Size(float width, float height) : data{0, width, height} {}
    operator const WebCore::FloatSize&() const {
        const bool isLarge = sdkVersion >= 0x06000000 && sdkVersion < 0x09000000;
        return *reinterpret_cast<const WebCore::FloatSize*>(isLarge ? data.data() : data.data() + 1);
    }
};

static const WebCore::FloatSize& Box() {
    static const Size box(200, 100);
    return box;
}

static bool IsSame(const Bytes& first, const Bytes& second) { return ValueOf(first) == ValueOf(second) && first.data[4] == second.data[4] && first.data[5] == second.data[5]; }

template<typename TGetter>
static Bytes Returned(TGetter getter, const Operation* operation) {
    Bytes result;
    Require(getter(reinterpret_cast<WebCore::Length*>(&result), operation) == reinterpret_cast<WebCore::Length*>(&result));
    return result;
}

template<typename TFunction>
static bool Stops(TFunction function) {
    try {
        function();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

static bool Moves(const Operation* operation, double x, double y, double z, bool dependsOnBox = false) {
    TransformationMatrix matrix;
    const bool result = _ZNK7WebCore27TranslateTransformOperation5applyERNS_20TransformationMatrixERKNS_9FloatSizeE(operation, matrix, Box());
    return result == dependsOnBox && matrix.m_matrix[3][0] == x && matrix.m_matrix[3][1] == y && matrix.m_matrix[3][2] == z && matrix.m_matrix[0][0] == 1;
}

struct Expected {
    float x, y, z;
    bool dependsOnBox, isIdentity, isFlat;
    const char* text;
};

static std::string Dumped(const Operation* operation) {
    return DumpedText([&](NKWebKit::WtfAbi::TextStream& stream) { _ZNK7WebCore27TranslateTransformOperation4dumpERN3WTF10TextStreamE(operation, stream); });
}

static void RequireReads(const Operation* operation, const Bytes& x, const Bytes& y, const Bytes& z, const Expected& expected) {
    Require(IsSame(Stored(operation).x, x) && IsSame(Stored(operation).y, y) && IsSame(Stored(operation).z, z));
    Require(IsSame(Returned(_ZNK7WebCore27TranslateTransformOperation1xEv, operation), x));
    Require(IsSame(Returned(_ZNK7WebCore27TranslateTransformOperation1yEv, operation), y));
    Require(IsSame(Returned(_ZNK7WebCore27TranslateTransformOperation1zEv, operation), z));
    Require(_ZNK7WebCore27TranslateTransformOperation1xERKNS_9FloatSizeE(operation, Box()) == expected.x);
    Require(_ZNK7WebCore27TranslateTransformOperation1yERKNS_9FloatSizeE(operation, Box()) == expected.y);
    Require(_ZNK7WebCore27TranslateTransformOperation1zERKNS_9FloatSizeE(operation, Box()) == expected.z);
    Require(Moves(operation, expected.x, expected.y, expected.z, expected.dependsOnBox));
    Require(_ZNK7WebCore27TranslateTransformOperation10isIdentityEv(operation) == expected.isIdentity);
    Require(_ZNK7WebCore27TranslateTransformOperation19isRepresentableIn2DEv(operation) == expected.isFlat);
    Require(Dumped(operation) == expected.text);
}

static void TestOperation(const Bytes& x, const Bytes& y, const Bytes& z, const Expected& expected) {
    auto* const created = Taken(_ZN7WebCore27TranslateTransformOperation6createERKNS_6LengthES3_S3_NS_18TransformOperation13OperationTypeE, Given(x), Given(y), Given(z), Type::Translate);
    const Program program{created->m_vptr, 1, static_cast<unsigned>(Type::Translate), x, y, z};
    const auto* const made = reinterpret_cast<const Operation*>(&program);
    auto* const cloned = Taken(_ZNK7WebCore27TranslateTransformOperation5cloneEv, made);
    auto* const clonedAgain = Taken(_ZNK7WebCore27TranslateTransformOperation5cloneEv, created);
    for (const Operation* operation : {made, static_cast<const Operation*>(created), static_cast<const Operation*>(cloned), static_cast<const Operation*>(clonedAgain)}) {
        RequireReads(operation, x, y, z, expected);
        Require(_ZNK7WebCore27TranslateTransformOperationeqERKNS_18TransformOperationE(operation, *created));
        Require(_ZNK7WebCore27TranslateTransformOperationeqERKNS_18TransformOperationE(created, *operation));
    }
    for (const auto construct : {&_ZN7WebCore27TranslateTransformOperationC1ERKNS_6LengthES3_S3_NS_18TransformOperation13OperationTypeE,
             &_ZN7WebCore27TranslateTransformOperationC2ERKNS_6LengthES3_S3_NS_18TransformOperation13OperationTypeE}) {
        Program constructed{};
        auto* const self = reinterpret_cast<Operation*>(&constructed);
        construct(self, Given(x), Given(y), Given(z), Type::Translate);
        RequireReads(self, x, y, z, expected);
        _ZN7WebCore27TranslateTransformOperationD1Ev(self);
        _ZN7WebCore27TranslateTransformOperationD2Ev(self);
    }
    for (Operation* operation : {created, cloned, clonedAgain}) _ZN7WebCore27TranslateTransformOperationD0Ev(operation);
}

static void TestReaders() {
    const Bytes zero = Encode(0, Fixed);
    TestOperation(Encode(10, Fixed), Encode(20, Fixed), zero, {10, 20, 0, false, false, true, "translate(10px, 20px, 0px)"});
    TestOperation(Encode(50, Percent), Encode(25, Percent), Encode(5, Fixed), {100, 25, 5, true, false, false, "translate(50%, 25%, 5px)"});
    TestOperation(zero, zero, zero, {0, 0, 0, false, true, true, "translate(0px, 0px, 0px)"});
    TestOperation(Encode(10, Fixed, true), Encode(0, Percent), zero, {10, 0, 0, true, false, true, "translate(10px has-quirk, 0%, 0px)"});
    TestOperation(Encode(7, FillAvailable), Encode(0, Auto), zero, {200, 100, 0, false, false, true, "translate(fill-available 7, auto, 0px)"});
    TestOperation(zero, Encode(3, Fixed), Encode(0, Auto), {0, 3, 1, false, false, sdkVersion == Version5, "translate(0px, 3px, auto)"});
}

static void TestLengthFunctions() {
    struct Case {
        std::uint8_t type;
        float result;
    };
    const std::uint8_t relative = 1, intrinsic = 4, minIntrinsic = 5, minContent = 6, maxContent = 7, fitContent = 9;
    for (const Case& test : {Case{Fixed, 12.5f}, Case{Percent, 25}, Case{Auto, 200}, Case{FillAvailable, 200}, Case{relative, 0}, Case{intrinsic, 0},
             Case{minIntrinsic, 0}, Case{minContent, 0}, Case{maxContent, 0}, Case{fitContent, 0}, Case{Undefined(), 0}}) {
        for (const bool hasQuirk : {false, true}) {
            const Bytes length = Encode(12.5f, test.type, hasQuirk);
            Require(_ZN7WebCore19floatValueForLengthERKNS_6LengthEf(Given(length), 200) == test.result);
            Require(_ZN7WebCore14valueForLengthERKNS_6LengthENS_10LayoutUnitE(Given(length), WebCore::LayoutUnit{200 * 64}).m_value == static_cast<int>(test.result * 64));
        }
    }
    const Bytes calculated = Encode(0, Calculated);
    Require(Stops([&] { _ZN7WebCore19floatValueForLengthERKNS_6LengthEf(Given(calculated), 200); }));
    Require(Stops([&] { _ZN7WebCore14valueForLengthERKNS_6LengthENS_10LayoutUnitE(Given(calculated), WebCore::LayoutUnit{64}); }));

    const Bytes fixed = Encode(10, Fixed), percent = Encode(25, Percent);
    auto* const operation = Taken(_ZN7WebCore27TranslateTransformOperation6createERKNS_6LengthES3_NS_18TransformOperation13OperationTypeE, Given(fixed), Given(percent), Type::Translate);
    Require(_ZN7WebCore19floatValueForLengthERKNS_6LengthEf(Given(Returned(_ZNK7WebCore27TranslateTransformOperation1xEv, operation)), 200) == 10);
    Require(_ZN7WebCore19floatValueForLengthERKNS_6LengthEf(Given(Returned(_ZNK7WebCore27TranslateTransformOperation1yEv, operation)), 200) == 50);
    operation->deref();
}

static void TestCreateWithoutDepth() {
    const Bytes x = Encode(10, Fixed), y = Encode(20, Fixed);
    auto* const operation = Taken(_ZN7WebCore27TranslateTransformOperation6createERKNS_6LengthES3_NS_18TransformOperation13OperationTypeE, Given(x), Given(y), Type::Translate);
    Require(Moves(operation, 10, 20, 0));
    Require(IsSame(Stored(operation).x, x) && IsSame(Stored(operation).y, y) && IsLength(Stored(operation).z, 0, Fixed));
    Require(_ZNK7WebCore27TranslateTransformOperation19isRepresentableIn2DEv(operation) && Dumped(operation) == "translate(10px, 20px, 0px)");
    _ZN7WebCore27TranslateTransformOperationD0Ev(operation);
}

static void TestUndefined() {
    const Bytes undefined = Encode(0, Undefined()), zero = Encode(0, Fixed), quirky = Encode(10, Fixed, true), plain = Encode(10, Fixed);
    auto* const operation = Taken(_ZN7WebCore27TranslateTransformOperation6createERKNS_6LengthES3_S3_NS_18TransformOperation13OperationTypeE, Given(undefined), Given(plain), Given(zero), Type::Translate);
    auto* const clone = Taken(_ZNK7WebCore27TranslateTransformOperation5cloneEv, operation);
    Require(Dumped(clone) == "translate(undefined, 10px, 0px)" && IsSame(Stored(clone).x, undefined));
    Require(_ZNK7WebCore27TranslateTransformOperationeqERKNS_18TransformOperationE(clone, *operation));
    const Program program{operation->m_vptr, 1, static_cast<unsigned>(Type::Translate), undefined, quirky, zero};
    Require(!_ZNK7WebCore27TranslateTransformOperationeqERKNS_18TransformOperationE(operation, reinterpret_cast<const Operation&>(program)));
    _ZN7WebCore27TranslateTransformOperationD0Ev(operation);
    _ZN7WebCore27TranslateTransformOperationD0Ev(clone);
}

struct Blended {
    Operation* operation;

    Blended(Operation* self, const TransformOperation* from, double progress, bool toIdentity)
        : operation(Taken(_ZN7WebCore27TranslateTransformOperation5blendEPKNS_18TransformOperationEdb, self, from, progress, toIdentity)) {}
    Blended(const Blended&) = delete;
    Blended& operator=(const Blended&) = delete;
    ~Blended() { operation->deref(); }
};

static void TestBlend(Operation* self, Operation* from) {
    for (const double progress : {0.0, 0.25, 1.0}) {
        const Blended toIdentity(self, nullptr, progress, true), fromNothing(self, nullptr, progress, false), between(self, from, progress, false);
        const auto rest = static_cast<float>(1 - progress), part = static_cast<float>(progress);
        Require(Moves(toIdentity.operation, 10 * rest, 20 * rest, 0));
        Require(Moves(fromNothing.operation, 10 * part, 20 * part, 0));
        Require(Moves(between.operation, 30 - 20 * part, 40 - 20 * part, 0));
        Require(IsLength(Stored(toIdentity.operation).x, 10 * rest, Fixed) && IsLength(Stored(toIdentity.operation).y, 20 * rest, Fixed) && IsLength(Stored(toIdentity.operation).z, 0, Fixed));
        Require(IsLength(Stored(between.operation).x, 30 - 20 * part, Fixed) && Stored(between.operation).type == static_cast<unsigned>(Type::Translate));
        Require(_ZNK7WebCore27TranslateTransformOperation10isIdentityEv(toIdentity.operation) == (progress == 1));
        Require(_ZNK7WebCore27TranslateTransformOperation19isRepresentableIn2DEv(between.operation));
    }
}

static void TestBlends() {
    const Bytes ten = Encode(10, Fixed), twenty = Encode(20, Fixed), thirty = Encode(30, Fixed), forty = Encode(40, Fixed), zero = Encode(0, Fixed);
    auto* const created = Taken(_ZN7WebCore27TranslateTransformOperation6createERKNS_6LengthES3_NS_18TransformOperation13OperationTypeE, Given(ten), Given(twenty), Type::Translate);
    auto* const source = Taken(_ZN7WebCore27TranslateTransformOperation6createERKNS_6LengthES3_NS_18TransformOperation13OperationTypeE, Given(thirty), Given(forty), Type::Translate);
    Program self{created->m_vptr, 1, static_cast<unsigned>(Type::Translate), ten, twenty, zero}, from{created->m_vptr, 1, static_cast<unsigned>(Type::Translate), thirty, forty, zero};
    auto* const madeSelf = reinterpret_cast<Operation*>(&self);
    auto* const madeFrom = reinterpret_cast<Operation*>(&from);
    for (Operation* first : {created, madeSelf}) {
        for (Operation* second : {source, madeFrom}) TestBlend(first, second);
    }

    Program percent{created->m_vptr, 1, static_cast<unsigned>(Type::Translate), Encode(50, Percent), Encode(10, Percent), zero};
    const Blended half(reinterpret_cast<Operation*>(&percent), nullptr, 0.5, true);
    Require(IsLength(Stored(half.operation).x, 25, Percent) && Moves(half.operation, 50, 5, 0, true));

    self.type = static_cast<unsigned>(Type::TranslateX);
    from.type = static_cast<unsigned>(Type::TranslateY);
    if (sdkVersion == Version9) {
        const Blended flat(madeSelf, madeFrom, 0.5, false);
        Require(Stored(flat.operation).type == static_cast<unsigned>(Type::Translate));
        from.z = ten;
        const Blended deep(madeSelf, madeFrom, 0.5, false);
        Require(Stored(deep.operation).type == static_cast<unsigned>(Type::Translate3D));
    }
    created->deref();
    source->deref();
}

static float ValueFor(const Bytes& length, float maximum) { return length.data[HasTypeBehindQuirk() ? 5 : 4] == Percent ? ValueOf(length) * maximum / 100 : ValueOf(length); }

static void TestBlendRules() {
    struct Rule {
        Bytes from, to;
        double progress;
        bool isPlain;
        float value;
        std::uint8_t type;
    };
    const bool isEarly = sdkVersion == Version5;
    const Bytes zeroPixels = Encode(0, Fixed), zeroPercent = Encode(0, Percent), ten = Encode(10, Fixed), half = Encode(50, Percent), undefined = Encode(0, Undefined()), automatic = Encode(0, Auto);
    const Rule rules[] = {
        {zeroPixels, half, 0.5, true, 25, Percent},
        {half, zeroPixels, 0.5, true, 25, Percent},
        {zeroPercent, ten, 0.5, isEarly, 5, Fixed},
        {ten, zeroPercent, 0.5, isEarly, 5, Fixed},
        {zeroPixels, zeroPercent, 0.5, true, 0, isEarly ? Fixed : Percent},
        {ten, half, 0, isEarly, 10, Fixed},
        {ten, half, 0.5, false, 0, Fixed},
        {ten, half, 1, true, 50, Percent},
        {ten, half, -0.5, isEarly, 10, Fixed},
        {ten, half, 1.5, isEarly, 50, Percent},
        {undefined, ten, 0.25, true, isEarly ? 10.0f : 0.0f, isEarly ? Fixed : Undefined()},
        {ten, undefined, 0.25, true, isEarly ? 0.0f : 10.0f, isEarly ? Undefined() : Fixed},
        {automatic, ten, 0.25, true, 0, Auto},
        {automatic, ten, 0.75, true, 10, Fixed},
    };
    for (const Rule& rule : rules) {
        auto* const from = Taken(_ZN7WebCore27TranslateTransformOperation6createERKNS_6LengthES3_NS_18TransformOperation13OperationTypeE, Given(rule.from), Given(rule.from), Type::Translate);
        auto* const to = Taken(_ZN7WebCore27TranslateTransformOperation6createERKNS_6LengthES3_NS_18TransformOperation13OperationTypeE, Given(rule.to), Given(rule.to), Type::Translate);
        if (rule.isPlain) {
            const Blended blended(to, from, rule.progress, false);
            Require(IsLength(Stored(blended.operation).x, rule.value, rule.type) && IsLength(Stored(blended.operation).y, rule.value, rule.type));
        } else {
            const Blended blended(to, from, rule.progress, false);
            const auto calculated = [&](float maximum) { return static_cast<float>(1 - rule.progress) * ValueFor(rule.from, maximum) + static_cast<float>(rule.progress) * ValueFor(rule.to, maximum); };
            Require(Stored(blended.operation).x.data[isEarly ? 5 : 4] == Calculated && Moves(blended.operation, calculated(200), calculated(100), 0));
        }
        from->deref();
        to->deref();
    }
}

static int liveExpressions = 0;

class Half final : public NKWebKit::Lengths::CalcExpressionNode {
public:
    Half() : CalcExpressionNode(NKWebKit::Lengths::CalcExpressionNodeType::Number) { ++liveExpressions; }
    APS5_VABI ~Half() override { --liveExpressions; }

    float APS5_VABI Evaluate(float maxValue) const override { return maxValue / 2; }
    bool APS5_VABI IsEqual(const CalcExpressionNode& other) const override { return &other == this; }
    void APS5_VABI Dump(NKWebKit::WtfAbi::TextStream&) const override {}
};

static Bytes MakeCalculated() {
    std::unique_ptr<NKWebKit::Lengths::CalcExpressionNode> expression = std::make_unique<Half>();
    NKWebKit::Lengths::CalculationValue* value = nullptr;
    _ZN7WebCore16CalculationValue6createESt10unique_ptrINS_18CalcExpressionNodeESt14default_deleteIS2_EENS_10ValueRangeE(&value, expression, NKWebKit::Lengths::ValueRange::All);
    Bytes length = Encode(0, Calculated);
    const unsigned handle = NKWebKit::Lengths::AddCalculation(*value);
    std::memcpy(length.data.data(), &handle, sizeof(handle));
    length.data[6] = 0;
    return length;
}

static void Release(const Bytes& length) { _ZNK7WebCore6Length5derefEv(reinterpret_cast<const unsigned*>(length.data.data())); }

static void TestCalculatedRelease() {
    const Bytes ten = Encode(10, Fixed), percent = Encode(50, Percent), zero = Encode(0, Fixed), calculated = MakeCalculated();
    auto* const created = Taken(_ZN7WebCore27TranslateTransformOperation6createERKNS_6LengthES3_S3_NS_18TransformOperation13OperationTypeE, Given(calculated), Given(ten), Given(calculated), Type::Translate);
    auto* const target = Taken(_ZN7WebCore27TranslateTransformOperation6createERKNS_6LengthES3_S3_NS_18TransformOperation13OperationTypeE, Given(percent), Given(ten), Given(zero), Type::Translate);
    Release(calculated);
    Require(liveExpressions == 1);
    auto* const cloned = Taken(_ZNK7WebCore27TranslateTransformOperation5cloneEv, created);
    created->deref();
    const Bytes returned = Returned(_ZNK7WebCore27TranslateTransformOperation1xEv, cloned);
    Program placed[2];
    std::memset(static_cast<void*>(placed), 0xAA, sizeof(placed));
    auto* const first = reinterpret_cast<Operation*>(&placed[0]);
    auto* const second = reinterpret_cast<Operation*>(&placed[1]);
    _ZN7WebCore27TranslateTransformOperationC1ERKNS_6LengthES3_S3_NS_18TransformOperation13OperationTypeE(first, Given(returned), Given(ten), Given(ten), Type::Translate);
    _ZN7WebCore27TranslateTransformOperationC2ERKNS_6LengthES3_S3_NS_18TransformOperation13OperationTypeE(second, Given(ten), Given(returned), Given(ten), Type::Translate);
    Release(returned);
    auto* const blended = Taken(_ZN7WebCore27TranslateTransformOperation5blendEPKNS_18TransformOperationEdb, target, cloned, 0.25, false);
    cloned->deref();
    Require(liveExpressions == 1 && Moves(first, 100, 10, 10) && Moves(second, 10, 50, 10));
    _ZN7WebCore27TranslateTransformOperationD1Ev(first);
    _ZN7WebCore27TranslateTransformOperationD2Ev(second);
    Require(liveExpressions == 1 && Moves(blended, 100, 10, 0.375));
    blended->deref();
    Require(!liveExpressions && Stops([&] { Release(calculated); }));
    target->deref();
}

static void TestCalculatedBox() {
    const bool isWhole = sdkVersion == Version5;
    const Size box(101.5f, -7.5f);
    const Bytes ten = Encode(10, Fixed), percent = Encode(50, Percent), calculated = MakeCalculated();
    const auto value = [&](float maximum) { return _ZN7WebCore19floatValueForLengthERKNS_6LengthEf(Given(calculated), maximum); };
    const auto units = [&](int maximum) { return _ZN7WebCore14valueForLengthERKNS_6LengthENS_10LayoutUnitE(Given(calculated), WebCore::LayoutUnit{maximum}).m_value; };
    Require(value(101.5f) == (isWhole ? 50.5f : 50.75f) && value(-7.5f) == (isWhole ? -3.5f : -3.75f) && value(1e10f) == (isWhole ? -1073741824.0f : 5e9f));
    Require(units(101 * 64 + 32) == (isWhole ? 3232 : 3248) && units(-7 * 64 - 32) == (isWhole ? -224 : -240) && units((1 << 30) + 127) == (isWhole ? 536870912 : 536870976));
    auto* const operation = Taken(_ZN7WebCore27TranslateTransformOperation6createERKNS_6LengthES3_S3_NS_18TransformOperation13OperationTypeE, Given(calculated), Given(calculated), Given(ten), Type::Translate);
    Release(calculated);
    Require(_ZNK7WebCore27TranslateTransformOperation1xERKNS_9FloatSizeE(operation, box) == (isWhole ? 50.5f : 50.75f));
    Require(_ZNK7WebCore27TranslateTransformOperation1yERKNS_9FloatSizeE(operation, box) == (isWhole ? -3.5f : -3.75f));
    operation->deref();
    auto* const from = Taken(_ZN7WebCore27TranslateTransformOperation6createERKNS_6LengthES3_NS_18TransformOperation13OperationTypeE, Given(ten), Given(ten), Type::Translate);
    auto* const to = Taken(_ZN7WebCore27TranslateTransformOperation6createERKNS_6LengthES3_NS_18TransformOperation13OperationTypeE, Given(percent), Given(percent), Type::Translate);
    auto* const blended = Taken(_ZN7WebCore27TranslateTransformOperation5blendEPKNS_18TransformOperationEdb, to, from, 0.5, false);
    Require(_ZNK7WebCore27TranslateTransformOperation1xERKNS_9FloatSizeE(blended, box) == (isWhole ? 30.25f : 30.375f));
    for (Operation* item : {from, to, blended}) item->deref();
    Require(!liveExpressions);
}

static void TestStoredBytes() {
    const Bytes fixed = Encode(10, Fixed, true), automatic = Encode(5, Auto, true);
    auto* const operation = Taken(_ZN7WebCore27TranslateTransformOperation6createERKNS_6LengthES3_NS_18TransformOperation13OperationTypeE, Given(fixed), Given(automatic), Type::Translate);
    auto* const clone = Taken(_ZNK7WebCore27TranslateTransformOperation5cloneEv, operation);
    Bytes expected = automatic;
    if (sdkVersion != Version5) {
        expected = Encode(0, Auto, true);
        expected.data[6] = 0;
    }
    for (const Operation* item : {operation, clone}) {
        Require(!std::memcmp(&Stored(item).x, &fixed, 7) && !std::memcmp(&Stored(item).y, &expected, 7));
        const Bytes returned = Returned(_ZNK7WebCore27TranslateTransformOperation1yEv, item);
        Require(!std::memcmp(&returned, &expected, 7));
    }
    for (Operation* item : {operation, clone}) item->deref();
}

static void TestResolvedValues() {
    using Resolve = TransformOperation** APS5_VABI(TransformOperation**, Operation*, const WebCore::FloatSize&);
    const Bytes ten = Encode(10, Fixed), percent = Encode(25, Percent), zero = Encode(0, Fixed), calculated = Encode(0, Calculated);
    auto* const operation = Taken(_ZN7WebCore27TranslateTransformOperation6createERKNS_6LengthES3_S3_NS_18TransformOperation13OperationTypeE, Given(ten), Given(percent), Given(zero), Type::Translate);
    if (sdkVersion == Version9) {
        auto* const resolve = reinterpret_cast<Resolve*>(static_cast<void* const*>(const_cast<void*>(operation->m_vptr))[3]);
        Require(Taken(resolve, operation, Box()) == operation && operation->m_refCount == 2);
        operation->deref();
    }
    const Program unknown{operation->m_vptr, 1, static_cast<unsigned>(Type::Translate), calculated, ten, zero};
    const auto* const made = reinterpret_cast<const Operation*>(&unknown);
    Require(Stops([&] { Taken(_ZNK7WebCore27TranslateTransformOperation5cloneEv, made); }));
    Require(Stops([&] { Returned(_ZNK7WebCore27TranslateTransformOperation1xEv, made); }));
    Require(Stops([&] { Dumped(made); }));
    Require(Stops([&] { Moves(made, 0, 0, 0); }));
    Require(Stops([&] { Taken(_ZN7WebCore27TranslateTransformOperation6createERKNS_6LengthES3_NS_18TransformOperation13OperationTypeE, Given(calculated), Given(ten), Type::Translate); }));
    operation->deref();
}

int main() {
    for (const unsigned version : {Version5, Version8, Version9}) {
        sdkVersion = version;
        ProgramSdkVersion::Set(version);
        TestLengthFunctions();
        TestCreateWithoutDepth();
        TestReaders();
        TestUndefined();
        TestBlends();
        TestBlendRules();
        TestCalculatedRelease();
        TestCalculatedBox();
        TestStoredBytes();
        TestResolvedValues();
    }
    std::puts("TranslateLengths passed");
    return 0;
}
