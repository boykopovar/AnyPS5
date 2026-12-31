#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/ProgramLength.hpp"
#include "prx/libSceNKWebKit/tests/DumpedText.hpp"
#include "prx/libSceNKWebKit/tests/FreedMemory.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>

using NKWebKit::Lengths::CalcExpressionNode;
using NKWebKit::Lengths::CalcExpressionNodeType;
using NKWebKit::Lengths::CalculationValue;
using NKWebKit::Lengths::Length;
using NKWebKit::Lengths::ValueRange;
using NKWebKit::Transforms::CompositeOperation;

static void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "LengthValue check failed at line %d\n", line);
    std::abort();
}
#define Require(value) Check((value), __LINE__)

static int g_live = 0;

class Expression final : public CalcExpressionNode {
public:
    explicit Expression(float factor) : CalcExpressionNode(CalcExpressionNodeType::Number), m_factor(factor) { ++g_live; }
    APS5_VABI ~Expression() override { --g_live; }

    float APS5_VABI Evaluate(float maxValue) const override { return maxValue * m_factor; }
    bool APS5_VABI IsEqual(const CalcExpressionNode&) const override { return false; }
    void APS5_VABI Dump(NKWebKit::Lengths::TextStream&) const override {}

private:
    float m_factor;
};

static std::unique_ptr<CalculationValue> Create(float factor, ValueRange range) {
    std::unique_ptr<CalcExpressionNode> expression = std::make_unique<Expression>(factor);
    CalculationValue* result = nullptr;
    Require(_ZN7WebCore16CalculationValue6createESt10unique_ptrINS_18CalcExpressionNodeESt14default_deleteIS2_EENS_10ValueRangeE(&result, expression, range) == &result);
    Require(result && !expression);
    return std::unique_ptr<CalculationValue>(result);
}

static WebCore::Length MakeCalculated(float factor, ValueRange range) {
    Length length(Create(factor, range));
    const WebCore::Length storage = length.Storage();
    length.Release();
    return storage;
}

static float ValueOf(const WebCore::Length& length, float maximum) {
    return _ZN7WebCore19floatValueForLengthERKNS_6LengthEf(length, maximum);
}

template<typename TFunction>
static bool IsRefused(TFunction function) {
    const auto before = NotImplementedCalls_nid_no_patch();
    try {
        function();
    } catch (const std::runtime_error&) {
        return NotImplementedCalls_nid_no_patch() == before + 1;
    }
    return false;
}

template<typename TFunction>
static bool Throws(TFunction function) {
    try {
        function();
    } catch (...) {
        return true;
    }
    return false;
}

static std::string Text(const Length& length) {
    return DumpedText([&](NKWebKit::WtfAbi::TextStream& stream) { NKWebKit::Lengths::DumpLength(stream, length); });
}

static void TestBlend() {
    using WebCore::LengthType;
    const Length fixed(10.0f, LengthType::Fixed);
    const Length percent(50.0f, LengthType::Percent);
    const Length automatic{};
    Require(BlendLength(fixed, Length(20, LengthType::Fixed), {0.25}).Value() == 12.5f);
    Require(BlendLength(fixed, Length(20, LengthType::Fixed), {0.5, false, CompositeOperation::Add}).Value() == 25);
    Require(BlendLength(fixed, automatic, {0.25}) == fixed && BlendLength(fixed, automatic, {0.5}).IsAuto());
    Require(BlendLength(fixed, percent, {1}) == percent);
    const Length mixed = BlendLength(fixed, percent, {0.25});
    Require(mixed.IsCalculated() && FloatValueForLength(mixed, 200) == 32.5f && Text(mixed) == "calc(blend(10px, 50%, 0.25))");
    const Length nested = BlendLength(mixed, fixed, {0.5});
    Require(FloatValueForLength(nested, 200) == 10 && !(nested == mixed) && nested == Length(nested));
    const Length sum = BlendLength(fixed, percent, {1, false, CompositeOperation::Add});
    Require(sum.IsCalculated() && FloatValueForLength(sum, 200) == 110);
    Require(BlendNonNegativeLength(fixed, Length(-30, LengthType::Fixed), {0.5}).IsZero() && BlendLength(fixed, Length(-30, LengthType::Fixed), {0.5}).Value() == -10);

    WebCore::Length content(7, LengthType::Content, true);
    content.m_isFloat = true;
    const WebCore::Length copy = Length(reinterpret_cast<const Length&>(content)).Storage();
    Require(copy.m_type == LengthType::Content && copy.m_hasQuirk && !copy.m_isFloat && !copy.m_intValue);
}

static bool IsFaultOf(const char* name, const Length& from, const Length& to) {
    FillFreedMemory();
    try {
        BlendLength(from, to, {1, false, CompositeOperation::Add});
    } catch (const std::runtime_error& error) {
        return std::string(error.what()).starts_with(std::string(name) + " called with ");
    }
    return false;
}

static void TestSumOfUnknownCalculation() {
    WebCore::Length storage(0, WebCore::LengthType::Calculated);
    storage.m_calculationValueHandle = 0x7fffffff;
    const Length& unknown = NKWebKit::Lengths::Owned(storage);
    const Length fixed(10, WebCore::LengthType::Fixed);
    const Length known(Create(1, ValueRange::All));
    for (const Length* const length : {&fixed, &known}) {
        Require(IsFaultOf("Length", *length, unknown));
        Require(IsFaultOf("Length", unknown, *length));
    }
    Require(g_live == 1 && FloatValueForLength(known, 5) == 5);
}

static void TestBlendBefore6() {
    using WebCore::LengthType;
    ProgramSdkVersion::Set(0x05000000);
    const Length ten(10, LengthType::Fixed);
    const Length percent(40, LengthType::Percent);
    const Length undefined(LengthType::Undefined);
    const Length quirky = reinterpret_cast<const Length&>(static_cast<const WebCore::Length&>(WebCore::Length(10, LengthType::Fixed, true)));
    const auto text = [](const Length& from, const Length& to, double progress) { return Text(BlendLength(from, to, {progress})); };
    Require(text(ten, Length(0, LengthType::Percent), 0.5) == "5px" && text(ten, Length(0, LengthType::Percent), 1) == "0px");
    Require(text(Length(0, LengthType::Fixed), percent, 0.25) == "10%" && text(Length(0, LengthType::Fixed), Length(0, LengthType::Percent), 0.5) == "0px");
    Require(text(Length(30, LengthType::Fixed), percent, 1.1) == "40%" && text(ten, percent, -0.1) == "10px" && text(ten, percent, 1) == "40%");
    Require(text(ten, percent, 0.5) == "calc(blend(10px, 40%, 0.50))");
    Require(text(undefined, ten, 0.2) == "10px" && text(ten, undefined, 0.2) == "undefined" && text(undefined, Length(), 0.2) == "undefined");
    Require(text(Length(), ten, 0.4) == "auto" && text(Length(), ten, 0.5) == "10px");
    Require(text(quirky, Length(20, LengthType::Fixed), 0) == "10px" && text(quirky, percent, 0) == "10px has-quirk");
    Require(text(Length(LengthType::MinContent), ten, 0.5) == "5px" && text(Length(5, LengthType::MinContent), ten, 0.5) == "calc(blend(min-content 5, 10px, 0.50))");
    const Length mixed = BlendLength(ten, percent, {0.25});
    Require(text(mixed, ten, 0) == Text(mixed) && text(mixed, Length(0, LengthType::Fixed), 1) == "0px" && FloatValueForLength(BlendLength(mixed, ten, {0.5}), 200) == 10);
    Require(text(mixed, Length(0, LengthType::Fixed), 0.5) == "calc(blend(10px, 0px, 0.50))");
    Require(Length().IsZero());
    ProgramSdkVersion::Set(0x06000000);
    const Length towardsZero = BlendLength(ten, Length(0, LengthType::Percent), {0.5});
    const Length beyond = BlendLength(Length(30, LengthType::Fixed), percent, {1.1});
    Require(towardsZero.IsCalculated() && FloatValueForLength(towardsZero, 200) == 5 && text(undefined, ten, 0.2) == "undefined" && !Length().IsZero());
    Require(beyond.IsCalculated() && std::fabs(FloatValueForLength(beyond, 200) - 85) < 1e-4f);
}

template<typename TProgress>
static void TestBlendMembers(std::uint32_t sdkVersion, TProgress progress, float value) {
    using WebCore::LengthType;
    ProgramSdkVersion::Set(sdkVersion);
    const Length from(7, LengthType::Fixed);
    const Length to(30, LengthType::Percent);
    FillFreedMemory();
    const Length blended = BlendLength(from, to, {0.1});
    Require(FloatValueForLength(blended, 100) == value);
    Require(Text(blended) == "calc(blend(7px, 30%, 0.10))");
    const auto* const expression = reinterpret_cast<const char*>(&blended.Calculation().Expression());
    const auto holds = [expression](std::size_t offset, const auto& expected) { return !std::memcmp(expression + offset, &expected, sizeof(expected)); };
    Require(holds(8, std::uint8_t{6}) && holds(12, from.Storage().m_intValue) && holds(20, to.Storage().m_intValue) && holds(sizeof(TProgress) == 4 ? 28 : 32, progress));
    Require(BlendLength(from, to, {0.1}) == blended && !(BlendLength(from, to, {0.2}) == blended));
}

static void TestCalculatedConstructorsAndNonNan() {
    for (const std::uint32_t sdkVersion : {0x05000000u, 0x08000000u, 0x09000000u}) {
        ProgramSdkVersion::Set(sdkVersion);
        const bool isLegacy = sdkVersion < 0x06000000u;
        const std::size_t typeOffset = isLegacy ? 5 : 4;
        const std::size_t quirkOffset = isLegacy ? 4 : 5;
        for (const auto construct : {&_ZN7WebCore6LengthC1EON3WTF3RefINS_16CalculationValueENS1_13DumbPtrTraitsIS3_EEEE,
                 &_ZN7WebCore6LengthC2EON3WTF3RefINS_16CalculationValueENS1_13DumbPtrTraitsIS3_EEEE}) {
            const int liveBefore = g_live;
            CalculationValue* raw = Create(-0.5f, ValueRange::All).release();
            WebCore::Length length{};
            std::memset(&length, 0xAA, sizeof(length));
            construct(&length, &raw);
            Require(!raw && g_live == liveBefore + 1);
            const auto* const bytes = reinterpret_cast<const std::uint8_t*>(&length);
            Require(bytes[typeOffset] == static_cast<std::uint8_t>(WebCore::LengthType::Calculated));
            Require(bytes[quirkOffset] == 0 && bytes[6] == 0);
            Require(_ZNK7WebCore6Length21nonNanCalculatedValueEi(&length, 10) == -5.0f);
            Require(_ZNK7WebCore6Length21nonNanCalculatedValueEi(&length, std::numeric_limits<int>::max()) == -static_cast<float>(std::numeric_limits<int>::max()) * 0.5f);
            _ZNK7WebCore6Length3refEv(&length.m_calculationValueHandle);
            _ZNK7WebCore6Length5derefEv(&length.m_calculationValueHandle);
            Require(g_live == liveBefore + 1);
            _ZNK7WebCore6Length5derefEv(&length.m_calculationValueHandle);
            Require(g_live == liveBefore);
            Require(Throws([&] { _ZNK7WebCore6Length21nonNanCalculatedValueEi(&length, 10); }));

            CalculationValue* clamped = Create(-2.0f, ValueRange::NonNegative).release();
            WebCore::Length clampedLength{};
            construct(&clampedLength, &clamped);
            Require(!clamped && _ZNK7WebCore6Length21nonNanCalculatedValueEi(&clampedLength, 5) == 0.0f);
            _ZNK7WebCore6Length5derefEv(&clampedLength.m_calculationValueHandle);

            CalculationValue* nanValue = Create(std::numeric_limits<float>::quiet_NaN(), ValueRange::All).release();
            WebCore::Length nanLength{};
            construct(&nanLength, &nanValue);
            Require(!nanValue && _ZNK7WebCore6Length21nonNanCalculatedValueEi(&nanLength, 5) == 0.0f);
            _ZNK7WebCore6Length5derefEv(&nanLength.m_calculationValueHandle);

            CalculationValue* infValue = Create(std::numeric_limits<float>::infinity(), ValueRange::All).release();
            WebCore::Length infLength{};
            construct(&infLength, &infValue);
            Require(!infValue && _ZNK7WebCore6Length21nonNanCalculatedValueEi(&infLength, 1) == std::numeric_limits<float>::infinity());
            Require(_ZNK7WebCore6Length21nonNanCalculatedValueEi(&infLength, -1) == -std::numeric_limits<float>::infinity());
            _ZNK7WebCore6Length5derefEv(&infLength.m_calculationValueHandle);

            CalculationValue* nullValue = nullptr;
            WebCore::Length untouched(12, WebCore::LengthType::Fixed);
            Require(Throws([&] { construct(&untouched, &nullValue); }));
            Require(untouched.m_type == WebCore::LengthType::Fixed && untouched.m_intValue == 12);

            CalculationValue* aliased = Create(2.0f, ValueRange::All).release();
            auto* const aliasedSlot = reinterpret_cast<WebCore::Length*>(&aliased);
            construct(aliasedSlot, &aliased);
            Require(_ZNK7WebCore6Length21nonNanCalculatedValueEi(aliasedSlot, 3) == 6.0f);
            _ZNK7WebCore6Length5derefEv(&aliasedSlot->m_calculationValueHandle);

            CalculationValue* kept = Create(1.0f, ValueRange::All).release();
            for (const std::uintptr_t address : {std::uintptr_t{0}, std::uintptr_t{0x10}}) {
                auto* const badSelf = reinterpret_cast<WebCore::Length*>(address);
                auto* const badValue = reinterpret_cast<CalculationValue**>(address);
                Require(IsRefused([&] { construct(badSelf, &kept); }));
                Require(kept != nullptr);
                Require(IsRefused([&] { construct(&untouched, badValue); }));
                Require(IsRefused([&] { _ZNK7WebCore6Length21nonNanCalculatedValueEi(badSelf, 1); }));
            }
            kept->Deref();
            Require(g_live == liveBefore);

            const WebCore::Length nonCalc = WebCore::ToProgramLength(WebCore::Length(10, WebCore::LengthType::Fixed));
            Require(Throws([&] { _ZNK7WebCore6Length21nonNanCalculatedValueEi(&nonCalc, 10); }));
            WebCore::Length wrongOffset{};
            reinterpret_cast<std::uint8_t*>(&wrongOffset)[quirkOffset] = static_cast<std::uint8_t>(WebCore::LengthType::Calculated);
            Require(Throws([&] { _ZNK7WebCore6Length21nonNanCalculatedValueEi(&wrongOffset, 10); }));
        }
    }
    ProgramSdkVersion::Set(0x08000000);
}

int main() {
    ProgramSdkVersion::Set(0x08000000);
    TestBlend();
    TestSumOfUnknownCalculation();
    TestBlendMembers(0x05000000, 0.1f, 9.299999f);
    TestBlendMembers(0x08000000, 0.1f, 9.299999f);
    TestBlendMembers(0x09000000, 0.1, 9.3f);
    TestBlendBefore6();
    TestCalculatedConstructorsAndNonNan();
    const WebCore::Length length = MakeCalculated(-0.5f, ValueRange::All);
    Require(length.m_type == WebCore::LengthType::Calculated && !length.m_isFloat && !length.m_hasQuirk);
    Require(ValueOf(length, 7) == -3.5f);

    const WebCore::Length clamped = MakeCalculated(-0.5f, ValueRange::NonNegative);
    Require(clamped.m_calculationValueHandle != length.m_calculationValueHandle);
    Require(ValueOf(clamped, 7) == 0 && g_live == 2);

    const WebCore::Length invalid = MakeCalculated(std::numeric_limits<float>::quiet_NaN(), ValueRange::All);
    Require(ValueOf(invalid, 7) == 0);

    Require(ValueOf(length, 7.5f) == -3.75f);
    Require(_ZN7WebCore14valueForLengthERKNS_6LengthENS_10LayoutUnitE(length, WebCore::LayoutUnit{64 * 5}).m_value == -160);

    _ZNK7WebCore6Length3refEv(&length.m_calculationValueHandle);
    _ZNK7WebCore6Length5derefEv(&length.m_calculationValueHandle);
    Require(g_live == 3 && ValueOf(length, 2) == -1);
    for (const auto* item : {&length, &clamped, &invalid}) _ZNK7WebCore6Length5derefEv(&item->m_calculationValueHandle);
    Require(g_live == 0);
    for (const std::uintptr_t address : {std::uintptr_t{0}, std::uintptr_t{0x10}}) {
        const auto* const bad = reinterpret_cast<const std::uint32_t*>(address);
        Require(IsRefused([&] { _ZNK7WebCore6Length3refEv(bad); }));
        Require(IsRefused([&] { _ZNK7WebCore6Length5derefEv(bad); }));
    }
    Require(Throws([&] { _ZNK7WebCore6Length5derefEv(&length.m_calculationValueHandle); }));
    Require(Throws([&] { ValueOf(length, 2); }));
    return 0;
}
