#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/ColorAbi.hpp"
#include "prx/libSceNKWebKit/src/FilterOperationAbi.hpp"
#include "prx/libSceNKWebKit/src/ProgramColor.hpp"
#include "prx/libSceNKWebKit/src/ProgramLength.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/tests/FreedMemory.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"
#include "prx/libSceNKWebKit/tests/Returned.hpp"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <stdexcept>
#include <type_traits>

using NKWebKit::Filters::BlendingContext;
using NKWebKit::Filters::Filter;
using NKWebKit::Filters::FilterRef;
using NKWebKit::Lengths::CalcExpressionNode;
using NKWebKit::Lengths::CalcExpressionNodeType;
using NKWebKit::Transforms::CompositeOperation;
using WebCore::FilterOperationType;

static void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "FilterOperationTable check failed at line %d\n", line);
    std::abort();
}
#define Require(value) Check((value), __LINE__)

static constexpr std::uint64_t InlineColor(std::uint32_t rgba) {
    return 0x1104000000000000ULL | rgba;
}

static BlendingContext At(double progress, CompositeOperation operation = CompositeOperation::Replace) {
    BlendingContext context{};
    context.progress = progress;
    context.compositeOperation = operation;
    return context;
}

template<typename TValue>
static TValue Read(const void* filter, std::size_t offset) {
    TValue value;
    std::memcpy(&value, static_cast<const char*>(filter) + offset, sizeof(value));
    return value;
}

template<typename TFunction>
static TFunction Slot(const Filter* filter, std::size_t slot) {
    return reinterpret_cast<TFunction>(Read<void* const*>(filter, 0)[slot]);
}

static Filter* Clone(const Filter* filter) {
    FillFreedMemory();
    return Slot<FilterRef (APS5_VABI*)(const Filter*)>(filter, 2)(filter).Leak();
}

static bool IsEqual(const Filter* filter, const Filter* other) {
    return Slot<bool (APS5_VABI*)(const Filter*, const Filter&)>(filter, 3)(filter, *other);
}

static Filter* Blend(Filter* filter, const Filter* from, const BlendingContext& context, bool blendToPassthrough) {
    FillFreedMemory();
    return Slot<FilterRef (APS5_VABI*)(Filter*, const Filter*, const BlendingContext&, bool)>(filter, 4)(filter, from, context, blendToPassthrough).Leak();
}

static bool TransformColor(const Filter* filter, WebCore::SRGBA<float>& color, std::size_t slot = 5) {
    return Slot<bool (APS5_VABI*)(const Filter*, WebCore::SRGBA<float>&)>(filter, slot)(filter, color);
}

static bool Answer(const Filter* filter, std::size_t slot) {
    return Slot<bool (APS5_VABI*)(const Filter*)>(filter, slot)(filter);
}

static bool IsFilter(const Filter* filter, FilterOperationType type, unsigned references = 1) {
    return filter && Read<std::uint32_t>(filter, 12) == static_cast<std::uint32_t>(type) && Read<std::uint32_t>(filter, 8) == references;
}

static bool Near(const WebCore::SRGBA<float>& color, float red, float green, float blue, float alpha) {
    return std::fabs(color.red - red) < 1e-5f && std::fabs(color.green - green) < 1e-5f && std::fabs(color.blue - blue) < 1e-5f && color.alpha == alpha;
}

static bool IsShadow(const Filter* filter, int x, int y, int stdDeviation, std::uint64_t color) {
    return IsFilter(filter, FilterOperationType::DropShadow) && Read<int>(filter, 16) == x && Read<int>(filter, 20) == y && Read<int>(filter, 24) == stdDeviation
        && Read<std::uint64_t>(filter, 32) == color;
}

static const WebCore::FilterOperation& Guest(const Filter& filter) {
    return reinterpret_cast<const WebCore::FilterOperation&>(filter);
}

static WebCore::FilterOperation* Guest(Filter* filter) {
    return reinterpret_cast<WebCore::FilterOperation*>(filter);
}

static WebCore::FilterOperation* Storage(unsigned char* storage) {
    return reinterpret_cast<WebCore::FilterOperation*>(storage);
}

static Filter* CreateShadow(int x, int y, int stdDeviation, std::uint64_t color) {
    const WebCore::IntPoint location{x, y};
    WebCore::FilterOperation* result = nullptr;
    FillFreedMemory();
    Require(_ZN7WebCore25DropShadowFilterOperation6createERKNS_8IntPointEiRKNS_5ColorE(&result, location, stdDeviation, reinterpret_cast<const WebCore::Color&>(color)) == &result);
    return reinterpret_cast<Filter*>(result);
}

static void TestNumbersBeyondInt() {
    constexpr int outOfRange = std::numeric_limits<int>::min();
    Filter* const shadow = CreateShadow(5, -7, 4, InlineColor(0xFF0000FF));
    for (const double progress : {std::nan(""), 1e300, -1e300, std::numeric_limits<double>::infinity(), 1e9}) {
        Filter* const blended = Blend(shadow, nullptr, At(progress), false);
        Filter* const passthrough = Blend(shadow, nullptr, At(progress), true);
        Require(Read<int>(blended, 16) == outOfRange && Read<int>(blended, 20) == outOfRange && Read<int>(blended, 24) == 0);
        Require(Read<int>(passthrough, 16) == outOfRange && Read<int>(passthrough, 24) == outOfRange);
        for (Filter* item : {blended, passthrough}) item->Deref();
    }
    Filter* const largest = Blend(shadow, nullptr, At(429496729.4), false);
    Require(Read<int>(largest, 16) == std::numeric_limits<int>::max() && Read<int>(largest, 24) == 1717986918);
    for (Filter* item : {shadow, largest}) item->Deref();
}

static void TestExtendedShadow() {
    using namespace NKWebKit::ColorAbi;
    auto* const components = new (_ZN3WTF10fastMallocEm(sizeof(ColorComponents))) ColorComponents{1, {0.5f, 0, 1, 1}};
    {
        const Color color(reinterpret_cast<std::uintptr_t>(components) | ValidInlineColor | OutOfLineColorFlag);
        Filter* const shadow = CreateShadow(1, 2, 3, color.Value());
        Require(components->refCount == 2);
        Filter* const copy = Clone(shadow);
        Require(components->refCount == 3 && IsEqual(copy, shadow));
        Filter* const plain = CreateShadow(1, 2, 3, InlineColor(0x8000FFFF));
        Require(!IsEqual(plain, shadow) && !IsEqual(shadow, plain));
        Filter* const blended = Blend(shadow, plain, At(1), false);
        Require(IsShadow(blended, 1, 2, 3, InlineColor(0x8000FFFF)));
        Filter* const unknown = CreateShadow(1, 2, 3, reinterpret_cast<std::uintptr_t>(components) | 0x0C0CULL << 48);
        const auto before = NotImplementedCalls_nid_no_patch();
        bool isRefused = false;
        try {
            Blend(unknown, plain, At(1), false);
        } catch (const std::runtime_error&) {
            isRefused = NotImplementedCalls_nid_no_patch() == before + 1;
        }
        Require(isRefused);
        unknown->Deref();
        _ZN7WebCore25DropShadowFilterOperationD0Ev(Guest(copy));
        Require(components->refCount == 2);
        for (Filter* item : {shadow, plain, blended}) item->Deref();
        Require(components->refCount == 1);
    }
}

static void TestMissingComponents(std::uint32_t version) {
    using namespace NKWebKit::ColorAbi;
    ProgramSdkVersion::Set(version);
    const auto createShadow = [](float alpha) {
        auto* const components = new (_ZN3WTF10fastMallocEm(sizeof(ColorComponents))) ColorComponents{1, {0.5f, std::nanf(""), 1, alpha}};
        const Color color(reinterpret_cast<std::uintptr_t>(components) | ValidInlineColor | OutOfLineColorFlag);
        return CreateShadow(1, 2, 3, color.Value());
    };
    Filter* const first = createShadow(1);
    Filter* const second = createShadow(1);
    Filter* const other = createShadow(std::nanf(""));
    Require(IsEqual(first, second) == (version == 0x09000000) && !IsEqual(first, other));
    for (Filter* item : {first, second, other}) item->Deref();
}

static void TestDropShadow() {
    Filter* const shadow = CreateShadow(5, -7, 4, InlineColor(0xFF0000FF));
    Require(IsShadow(shadow, 5, -7, 4, InlineColor(0xFF0000FF)));
    Filter* const copy = Clone(shadow);
    Require(copy != shadow && IsShadow(copy, 5, -7, 4, InlineColor(0xFF0000FF)));
    Require(_ZNK7WebCore25DropShadowFilterOperationeqERKNS_15FilterOperationE(Guest(shadow), Guest(*copy)) && IsEqual(copy, shadow));
    for (Filter* other : {CreateShadow(6, -7, 4, InlineColor(0xFF0000FF)), CreateShadow(5, 7, 4, InlineColor(0xFF0000FF)),
             CreateShadow(5, -7, 3, InlineColor(0xFF0000FF)), CreateShadow(5, -7, 4, InlineColor(0xFF0000FE))}) {
        Require(!_ZNK7WebCore25DropShadowFilterOperationeqERKNS_15FilterOperationE(Guest(shadow), Guest(*other)));
        other->Deref();
    }

    Require(Answer(shadow, 7) && Answer(shadow, 8) && !Answer(shadow, 9));

    Filter* const faded = Blend(shadow, nullptr, At(0.5), true);
    Require(IsShadow(faded, 3, -3, 2, InlineColor(0xFF000080)));
    Filter* const target = CreateShadow(-3, 0, -9, InlineColor(0x0000FF00));
    Filter* const mixed = Blend(target, shadow, At(0.75), false);
    Require(IsShadow(mixed, -1, -2, 0, InlineColor(0xFF000040)));
    Filter* const unclamped = Blend(target, shadow, At(0), true);
    Require(IsShadow(unclamped, -3, 0, -9, InlineColor(0)));
    Filter* const sum = Blend(shadow, target, At(1, CompositeOperation::Add), false);
    Require(IsShadow(sum, 2, -7, 0, InlineColor(0xFF0000FF)));
    for (Filter* item : {shadow, copy, faded, target, mixed, unclamped, sum}) item->Deref();

    alignas(8) unsigned char storage[48];
    std::memset(storage, 0xAA, sizeof(storage));
    const WebCore::IntPoint origin{};
    const std::uint64_t color = InlineColor(0);
    _ZN7WebCore25DropShadowFilterOperationC1ERKNS_8IntPointEiRKNS_5ColorE(Storage(storage), origin, 0, reinterpret_cast<const WebCore::Color&>(color));
    const auto* const placed = reinterpret_cast<const Filter*>(storage);
    Require(IsShadow(placed, 0, 0, 0, color) && storage[40] == 0xAA);
    _ZN7WebCore25DropShadowFilterOperationD1Ev(Storage(storage));
}

static int g_live = 0;

class Half final : public CalcExpressionNode {
public:
    Half() : CalcExpressionNode(CalcExpressionNodeType::Number) { ++g_live; }
    APS5_VABI ~Half() override { --g_live; }

    float APS5_VABI Evaluate(float maxValue) const override { return maxValue / 2 + 4; }
    bool APS5_VABI IsEqual(const CalcExpressionNode& other) const override { return &other == this; }
    void APS5_VABI Dump(NKWebKit::Lengths::TextStream&) const override {}
};

static WebCore::Length CalculatedLength() {
    std::unique_ptr<CalcExpressionNode> expression = std::make_unique<Half>();
    NKWebKit::Lengths::CalculationValue* value = nullptr;
    _ZN7WebCore16CalculationValue6createESt10unique_ptrINS_18CalcExpressionNodeESt14default_deleteIS2_EENS_10ValueRangeE(&value, expression, NKWebKit::Lengths::ValueRange::All);
    WebCore::Length length{};
    length.m_calculationValueHandle = NKWebKit::Lengths::AddCalculation(*value);
    length.m_type = WebCore::LengthType::Calculated;
    return length;
}

static Filter* CreateBlur(WebCore::Length length) {
    WebCore::FilterOperation* result = nullptr;
    FillFreedMemory();
    Require(_ZN7WebCore19BlurFilterOperation6createENS_6LengthE(&result, length) == &result);
    auto* const blur = reinterpret_cast<Filter*>(result);
    Require(length.m_type == WebCore::LengthType::Auto && IsFilter(blur, FilterOperationType::Blur));
    return blur;
}

static std::uint32_t BlendedColor(std::uint32_t from, std::uint32_t to, double progress) {
    Filter* const source = CreateShadow(0, 0, 0, InlineColor(from));
    Filter* const target = CreateShadow(0, 0, 0, InlineColor(to));
    Filter* const blended = Blend(target, source, At(progress), false);
    const auto color = Read<std::uint64_t>(blended, 32);
    Require(color >> 32 == InlineColor(0) >> 32);
    for (Filter* item : {source, target, blended}) item->Deref();
    return static_cast<std::uint32_t>(color);
}

static void TestShadowColors() {
    Require(BlendedColor(0xFF0000FF, 0x0000FF40, 0.75) == 0x91006E70);
    Require(BlendedColor(0x09C84D32, 0x0008FF7F, 0.25) == 0x05709F45);

    Filter* const red = CreateShadow(0, 0, 0, InlineColor(0xFF0000FF));
    Filter* const invalid = CreateShadow(1, 1, 1, 0);
    Filter* const end = Blend(invalid, red, At(1), false);
    Require(IsShadow(end, 1, 1, 1, 0));
    Filter* const blur = CreateBlur({4.0f, WebCore::LengthType::Fixed});
    Filter* const same = Blend(red, blur, At(0.5), false);
    Require(same == red && Read<std::uint32_t>(red, 8) == 2);
    for (Filter* item : {red, invalid, end, blur, same}) item->Deref();
}

static void TestBlur() {
    Filter* const blur = CreateBlur({4.0f, WebCore::LengthType::Fixed});
    Require(Read<float>(blur, 16) == 4 && Read<WebCore::LengthType>(blur, 20) == WebCore::LengthType::Fixed);
    Require(Answer(blur, 7) && Answer(blur, 8));
    Filter* const none = CreateBlur({0.0f, WebCore::LengthType::Fixed});
    Require(!_ZNK7WebCore19BlurFilterOperationeqERKNS_15FilterOperationE(Guest(blur), Guest(*none)));
    Filter* const blended = Blend(blur, nullptr, At(-1), false);
    Require(Read<float>(blended, 16) == 0);
    Filter* const passthrough = Blend(blur, nullptr, At(0.25), true);
    Require(Read<float>(passthrough, 16) == 3);
    Filter* const unclamped = Blend(blur, nullptr, At(2), true);
    Require(Read<float>(unclamped, 16) == -4);

    Filter* const content = CreateBlur({4.0f, WebCore::LengthType::Content});
    Filter* const blendedContent = Blend(content, nullptr, At(0.5), true);
    Require(Read<std::uint32_t>(blendedContent, 16) == 0 && Read<WebCore::LengthType>(blendedContent, 20) == WebCore::LengthType::Content);
    Require(!Read<bool>(blendedContent, 22));
    Filter* const calculated = CreateBlur(CalculatedLength());
    Filter* const copy = Clone(calculated);
    Require(IsEqual(copy, calculated) && g_live == 1);
    calculated->Deref();
    Require(g_live == 1);
    _ZN7WebCore19BlurFilterOperationD0Ev(Guest(copy));
    Require(g_live == 0);
    for (Filter* item : {blur, none, blended, passthrough, unclamped, content, blendedContent}) item->Deref();
}

static WebCore::SRGBA<float> Transformed(const Filter* filter, WebCore::SRGBA<float> color) {
    Require(TransformColor(filter, color));
    return color;
}

static Filter* CreateInvertLightness() {
    WebCore::FilterOperation* result = nullptr;
    FillFreedMemory();
    Require(_ZN7WebCore30InvertLightnessFilterOperation6createEv(&result) == &result);
    return reinterpret_cast<Filter*>(result);
}

static void TestInvertLightness() {
    Filter* const filter = CreateInvertLightness();
    Require(IsFilter(filter, FilterOperationType::AppleInvertLightness));
    Require(Near(Transformed(filter, {1, 0, 0, 1}), 0.97f, 0.17f, 0.169f, 1));
    Require(Near(Transformed(filter, {1, 0, 1, 1}), 1, 0.259f, 1, 1));
    WebCore::SRGBA<float> black{0, 0, 0, 1};
    Require(TransformColor(filter, black, 6) && Near(black, 1, 1, 1, 1));
    Filter* const copy = Clone(filter);
    Require(IsFilter(copy, FilterOperationType::AppleInvertLightness) && _ZNK7WebCore30InvertLightnessFilterOperationeqERKNS_15FilterOperationE(Guest(filter), Guest(*copy)));
    Filter* const blended = Blend(filter, copy, At(0.5), false);
    Require(IsFilter(blended, FilterOperationType::AppleInvertLightness) && blended != filter);
    alignas(8) unsigned char storage[24];
    std::memset(storage, 0xAA, sizeof(storage));
    _ZN7WebCore30InvertLightnessFilterOperationC1Ev(Storage(storage));
    Require(IsFilter(reinterpret_cast<const Filter*>(storage), FilterOperationType::AppleInvertLightness) && storage[16] == 0xAA);
    for (Filter* item : {filter, copy, blended}) item->Deref();
}

static void TestTable() {
    const auto create = [](std::uint32_t type) { return Returned(_ZN7WebCore22DefaultFilterOperation6createENS_15FilterOperation13OperationTypeE, type); };
    FillFreedMemory();
    auto operation = create(300);
    WebCore::FilterOperation* result = nullptr;
    Require(_ZNK7WebCore22DefaultFilterOperation5cloneEv(&result, operation.get()) == &result);
    auto* const copy = reinterpret_cast<Filter*>(result);
    Require(IsFilter(copy, FilterOperationType::Default) && Read<std::uint32_t>(copy, 16) == 300);
    Require(_ZNK7WebCore22DefaultFilterOperation15representedTypeEv(copy) == 300);
    Require(_ZNK7WebCore22DefaultFilterOperationeqERKNS_15FilterOperationE(result, *operation));
    Require(!_ZNK7WebCore22DefaultFilterOperationeqERKNS_15FilterOperationE(result, *create(44)));
    copy->Deref();

    Filter* const inverted = CreateInvertLightness();
    for (Filter* item : {CreateShadow(0, 0, 0, InlineColor(0)), CreateBlur({4.0f, WebCore::LengthType::Fixed}), inverted}) {
        WebCore::SRGBA<float> color{0, 0, 0, 1};
        const auto type = Read<std::uint32_t>(item, 12);
        const bool isInverted = item == inverted;
        Filter* const blended = Blend(item, item, At(0.5), false);
        Require(blended && blended != item && Read<std::uint32_t>(blended, 12) == type);
        blended->Deref();
        Require(TransformColor(item, color) == isInverted && TransformColor(item, color, 6) == isInverted);
        Require(Answer(item, 7) == !isInverted && Answer(item, 8) == !isInverted && !Answer(item, 9));
        item->Deref();
    }
}

template<typename TFunction>
static bool Stops(TFunction function) {
    const auto before = NotImplementedCalls_nid_no_patch();
    try {
        function();
    } catch (const std::runtime_error&) {
        return NotImplementedCalls_nid_no_patch() == before + 1;
    }
    return false;
}

template<typename TContext>
static Filter* BlendThroughSlot(Filter* self, const TContext& context, const Filter* from = nullptr) {
    using BlendSlot = FilterRef (APS5_VABI*)(Filter*, const Filter*, std::conditional_t<std::is_same_v<TContext, double>, double, const TContext&>, bool);
    return Slot<BlendSlot>(self, 4)(self, from, context, false).Leak();
}

static Filter* CreateProgramBlur(float value) {
    const bool isLegacy = NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V610;
    const unsigned char kind[4] = {static_cast<unsigned char>(isLegacy ? 0 : 3), static_cast<unsigned char>(isLegacy ? 3 : 0), 1, 0};
    WebCore::Length length;
    std::memcpy(&length, &value, sizeof(value));
    std::memcpy(reinterpret_cast<unsigned char*>(&length) + 4, kind, sizeof(kind));
    WebCore::FilterOperation* result = nullptr;
    _ZN7WebCore19BlurFilterOperation6createENS_6LengthE(&result, length);
    auto* const blur = reinterpret_cast<Filter*>(result);
    Require(Read<float>(blur, 16) == value && !std::memcmp(reinterpret_cast<const char*>(blur) + 20, kind, 3));
    return blur;
}

static void TestBlurOfVersion(std::uint32_t version) {
    ProgramSdkVersion::Set(version);
    Filter* const blur = CreateProgramBlur(4);
    WebCore::FilterOperation* result = nullptr;
    _ZNK7WebCore19BlurFilterOperation5cloneEv(&result, Guest(blur));
    auto* const copy = reinterpret_cast<Filter*>(result);
    Require(!std::memcmp(reinterpret_cast<const char*>(copy) + 16, reinterpret_cast<const char*>(blur) + 16, 7));
    Require(_ZNK7WebCore19BlurFilterOperationeqERKNS_15FilterOperationE(Guest(blur), Guest(*copy)));
    copy->Deref();
    blur->Deref();
}

static void TestCalculatedBlur(std::uint32_t version) {
    ProgramSdkVersion::Set(version);
    WebCore::Length length = WebCore::ToProgramLength(CalculatedLength());
    WebCore::FilterOperation* result = nullptr;
    _ZN7WebCore19BlurFilterOperation6createENS_6LengthE(&result, length);
    auto* const blur = reinterpret_cast<Filter*>(result);
    Filter* last = Clone(blur);
    blur->Deref();
    Require(g_live == 1);
    if (version != 0x05000000) {
        Filter* const copy = last;
        last = version == 0x09000000 ? BlendThroughSlot(copy, NKWebKit::Transforms::BlendingContext616{0.5}, copy) : Blend(copy, copy, At(0.5), false);
        copy->Deref();
        Require(g_live == 1);
    }
    last->Deref();
    Require(!g_live);
}

static void TestTableBefore6() {
    TestBlurOfVersion(0x05000000);
    Filter* const blur = CreateProgramBlur(4);
    Filter* const half = BlendThroughSlot(blur, 0.5);
    Require(IsFilter(half, FilterOperationType::Blur) && Read<float>(half, 16) == 2 && Read<std::uint32_t>(blur, 8) == 1);
    half->Deref();
    blur->Deref();
    Require(Stops([] { CreateShadow(5, -7, 4, InlineColor(0)); }));
}

static void TestTableFrom9() {
    using OutsetsSlot = std::array<int, 4> (APS5_VABI*)(const Filter*);
    using BlendingContext616 = NKWebKit::Transforms::BlendingContext616;
    TestBlurOfVersion(0x09000000);
    Filter* const shadow = CreateShadow(5, -7, 4, InlineColor(0));
    Filter* const blur = CreateProgramBlur(4);
    for (Filter* item : {shadow, blur}) {
        Require(!Answer(item, 7) && Answer(item, 9) && Answer(item, 10) && !Answer(item, 11));
        Require(Stops([item] { BlendThroughSlot(item, BlendingContext616{0.5, false, CompositeOperation::Add}); }));
    }
    const std::array<int, 4> shadowOutsets{19, 17, 5, 7};
    const std::array<int, 4> blurOutsets{12, 12, 12, 12};
    Require(Slot<OutsetsSlot>(shadow, 8)(shadow) == shadowOutsets && Slot<OutsetsSlot>(blur, 8)(blur) == blurOutsets);
    Require(Stops([shadow] { BlendThroughSlot(shadow, BlendingContext616{0.5}); }));
    Filter* const half = BlendThroughSlot(blur, BlendingContext616{0.5});
    Require(IsFilter(half, FilterOperationType::Blur) && Read<float>(half, 16) == 2);

    Filter* const none = CreateShadow(0, 0, 0, InlineColor(0));
    Filter* const moved = CreateShadow(0, 1, 0, InlineColor(0));
    Filter* const negative = CreateShadow(3, 1, -1, InlineColor(0));
    Filter* const sharp = CreateProgramBlur(0);
    Require(Answer(none, 7) && !Answer(moved, 7) && Answer(negative, 7) && Answer(sharp, 7));
    for (Filter* item : {shadow, blur, half, none, moved, negative, sharp}) item->Deref();

    alignas(8) unsigned char filter[16]{};
    filter[12] = static_cast<unsigned char>(FilterOperationType::Default);
    filter[13] = 9;
    Require(_ZNK7WebCore22DefaultFilterOperation15representedTypeEv(filter) == 9);
    WebCore::FilterOperation* result = nullptr;
    _ZNK7WebCore22DefaultFilterOperation5cloneEv(&result, reinterpret_cast<const WebCore::FilterOperation*>(filter));
    auto* const copy = reinterpret_cast<Filter*>(result);
    Require(Read<std::uint32_t>(copy, 12) == Read<std::uint32_t>(filter, 12) && _ZNK7WebCore22DefaultFilterOperation15representedTypeEv(copy) == 9);
    Require(_ZNK7WebCore22DefaultFilterOperationeqERKNS_15FilterOperationE(result, *reinterpret_cast<const WebCore::FilterOperation*>(filter)));
    filter[13] = 8;
    Require(!_ZNK7WebCore22DefaultFilterOperationeqERKNS_15FilterOperationE(result, *reinterpret_cast<const WebCore::FilterOperation*>(filter)));
    copy->Deref();
}

static void TestBlurBlend610Export() {
    ProgramSdkVersion::Set(0x05000000);
    Filter* const self = CreateProgramBlur(4);
    Filter* const from = CreateProgramBlur(2);
    WebCore::FilterOperation* result = nullptr;

    for (const std::uint32_t version : {0x08000000U, 0x09000000U}) {
        ProgramSdkVersion::Set(version);
        Require(Stops([self] {
            WebCore::FilterOperation* out = nullptr;
            _ZN7WebCore19BlurFilterOperation5blendEPKNS_15FilterOperationEdb(&out, Guest(self), nullptr, 0.5, false);
        }));
    }
    ProgramSdkVersion::Set(0x05000000);

    FillFreedMemory();
    Require(_ZN7WebCore19BlurFilterOperation5blendEPKNS_15FilterOperationEdb(&result, Guest(self), nullptr, 0.5, false) == &result);
    auto* const fromNull = reinterpret_cast<Filter*>(result);
    Require(IsFilter(fromNull, FilterOperationType::Blur) && Read<float>(fromNull, 16) == 2.0f);
    Require(Read<std::uint8_t>(fromNull, 21) == 3 && Read<std::uint8_t>(fromNull, 22) == 1);

    result = nullptr;
    Require(_ZN7WebCore19BlurFilterOperation5blendEPKNS_15FilterOperationEdb(&result, Guest(from), Guest(self), 2.0, false) == &result);
    auto* const negative = reinterpret_cast<Filter*>(result);
    Require(IsFilter(negative, FilterOperationType::Blur) && Read<float>(negative, 16) == 0.0f);

    result = nullptr;
    Require(_ZN7WebCore19BlurFilterOperation5blendEPKNS_15FilterOperationEdb(&result, Guest(from), Guest(self), 3.0, false) == &result);
    auto* const unclamped = reinterpret_cast<Filter*>(result);
    Require(IsFilter(unclamped, FilterOperationType::Blur) && Read<float>(unclamped, 16) == -2.0f);

    result = nullptr;
    Require(_ZN7WebCore19BlurFilterOperation5blendEPKNS_15FilterOperationEdb(&result, Guest(self), Guest(from), 0.25, true) == &result);
    auto* const passthrough = reinterpret_cast<Filter*>(result);
    Require(IsFilter(passthrough, FilterOperationType::Blur) && Read<float>(passthrough, 16) == 3.0f);

    result = nullptr;
    Require(_ZN7WebCore19BlurFilterOperation5blendEPKNS_15FilterOperationEdb(&result, Guest(self), Guest(from), 2.0, true) == &result);
    auto* const passthroughUnclamped = reinterpret_cast<Filter*>(result);
    Require(IsFilter(passthroughUnclamped, FilterOperationType::Blur) && Read<float>(passthroughUnclamped, 16) == -4.0f);

    auto otherType = Returned(_ZN7WebCore22DefaultFilterOperation6createENS_15FilterOperation13OperationTypeE, 0);
    result = nullptr;
    Require(_ZN7WebCore19BlurFilterOperation5blendEPKNS_15FilterOperationEdb(&result, Guest(self), otherType.get(), 0.5, false) == &result);
    Require(reinterpret_cast<Filter*>(result) == self && Read<std::uint32_t>(self, 8) == 2);
    self->Deref();
    Require(Read<std::uint32_t>(self, 8) == 1);

    WebCore::Length calcLength = WebCore::ToProgramLength(CalculatedLength());
    WebCore::FilterOperation* calcRaw = nullptr;
    _ZN7WebCore19BlurFilterOperation6createENS_6LengthE(&calcRaw, calcLength);
    auto* const calcBlur = reinterpret_cast<Filter*>(calcRaw);
    Require(g_live == 1);
    result = nullptr;
    Require(_ZN7WebCore19BlurFilterOperation5blendEPKNS_15FilterOperationEdb(&result, Guest(calcBlur), Guest(self), 0.5, false) == &result);
    auto* const calcBlended = reinterpret_cast<Filter*>(result);
    Require(IsFilter(calcBlended, FilterOperationType::Blur) && Read<std::uint8_t>(calcBlended, 21) == 10);
    calcBlur->Deref();
    Require(g_live == 1);
    calcBlended->Deref();
    Require(g_live == 0);

    Require(Stops([self] {
        WebCore::FilterOperation* out = nullptr;
        _ZN7WebCore19BlurFilterOperation5blendEPKNS_15FilterOperationEdb(&out, nullptr, Guest(self), 0.5, false);
    }));
    Require(Stops([self] {
        WebCore::FilterOperation* out = nullptr;
        _ZN7WebCore19BlurFilterOperation5blendEPKNS_15FilterOperationEdb(&out, Guest(self), reinterpret_cast<const WebCore::FilterOperation*>(std::uintptr_t{0x10}), 0.5, false);
    }));
    Require(Stops([self] {
        _ZN7WebCore19BlurFilterOperation5blendEPKNS_15FilterOperationEdb(nullptr, Guest(self), nullptr, 0.5, false);
    }));

    Filter* const vtableBlur = BlendThroughSlot(self, 0.5, from);
    Require(IsFilter(vtableBlur, FilterOperationType::Blur) && Read<float>(vtableBlur, 16) == 3.0f);

    alignas(8) std::byte unalignedBlur[sizeof(WebCore::FilterOperation) + sizeof(WebCore::Length) + 1]{};
    std::memcpy(unalignedBlur + 1, self, sizeof(WebCore::FilterOperation) + sizeof(WebCore::Length));
    Require(Stops([&unalignedBlur, &otherType] {
        WebCore::FilterOperation* out = nullptr;
        _ZN7WebCore19BlurFilterOperation5blendEPKNS_15FilterOperationEdb(&out, reinterpret_cast<WebCore::FilterOperation*>(unalignedBlur + 1), otherType.get(), 0.5, false);
    }));

    for (Filter* item : {self, from, fromNull, negative, unclamped, passthrough, passthroughUnclamped, vtableBlur}) item->Deref();
}

static constexpr std::uint64_t InlineColor610(std::uint32_t rgba, bool semantic = false) {
    return (static_cast<std::uint64_t>(rgba) << 32) | (semantic ? 7ULL : 3ULL);
}

struct FakeDropShadow610 {
    void* vptr{nullptr};
    std::uint32_t refCount{1};
    std::uint32_t type{static_cast<std::uint32_t>(FilterOperationType::DropShadow)};
    int x{0};
    int y{0};
    int stdDeviation{0};
    std::uint32_t padding{0};
    std::uint64_t color{InlineColor610(0)};
};

static_assert(sizeof(FakeDropShadow610) == 40);

static bool IsShadow610(const Filter* filter, int x, int y, int stdDeviation, std::uint64_t color) {
    return IsFilter(filter, FilterOperationType::DropShadow) && Read<int>(filter, 16) == x && Read<int>(filter, 20) == y && Read<int>(filter, 24) == stdDeviation
        && Read<std::uint64_t>(filter, 32) == color;
}

static void TestDropShadowBlend610Export() {
    FakeDropShadow610 self{nullptr, 1, static_cast<std::uint32_t>(FilterOperationType::DropShadow), 0, -5, -9, 0, InlineColor610(0x0000FF40)};
    FakeDropShadow610 from{nullptr, 1, static_cast<std::uint32_t>(FilterOperationType::DropShadow), 0, 0, 4, 0, InlineColor610(0xFF0000FF)};

    for (const std::uint32_t version : {0x08000000U, 0x09000000U}) {
        ProgramSdkVersion::Set(version);
        Require(Stops([&self, &from] {
            WebCore::FilterOperation* out = nullptr;
            _ZN7WebCore25DropShadowFilterOperation5blendEPKNS_15FilterOperationEdb(&out, reinterpret_cast<WebCore::FilterOperation*>(&self), reinterpret_cast<const WebCore::FilterOperation*>(&from), 0.5, false);
        }));
    }

    ProgramSdkVersion::Set(0x05000000);
    WebCore::FilterOperation* result = nullptr;
    FillFreedMemory();
    Require(_ZN7WebCore25DropShadowFilterOperation5blendEPKNS_15FilterOperationEdb(&result, reinterpret_cast<WebCore::FilterOperation*>(&self), nullptr, 0.5, false) == &result);
    auto* const fromNull = reinterpret_cast<Filter*>(result);
    Require(IsShadow610(fromNull, 0, -3, -5, InlineColor610(0x0000FF20)));

    result = nullptr;
    Require(_ZN7WebCore25DropShadowFilterOperation5blendEPKNS_15FilterOperationEdb(&result, reinterpret_cast<WebCore::FilterOperation*>(&self), reinterpret_cast<const WebCore::FilterOperation*>(&from), 0.75, false) == &result);
    auto* const mixed = reinterpret_cast<Filter*>(result);
    Require(IsShadow610(mixed, 0, -4, -6, InlineColor610(0x92006E70)));

    result = nullptr;
    Require(_ZN7WebCore25DropShadowFilterOperation5blendEPKNS_15FilterOperationEdb(&result, reinterpret_cast<WebCore::FilterOperation*>(&from), reinterpret_cast<const WebCore::FilterOperation*>(&self), 0.5, true) == &result);
    auto* const passthrough = reinterpret_cast<Filter*>(result);
    Require(IsShadow610(passthrough, 0, 0, 2, InlineColor610(0xFF000080)));

    FakeDropShadow610 invalidTo{nullptr, 1, static_cast<std::uint32_t>(FilterOperationType::DropShadow), 2, 4, 6, 0, 1ULL};
    result = nullptr;
    Require(_ZN7WebCore25DropShadowFilterOperation5blendEPKNS_15FilterOperationEdb(&result, reinterpret_cast<WebCore::FilterOperation*>(&invalidTo), reinterpret_cast<const WebCore::FilterOperation*>(&from), 1.0, false) == &result);
    auto* const invalidResult = reinterpret_cast<Filter*>(result);
    Require(IsShadow610(invalidResult, 2, 4, 6, 1ULL));

    result = nullptr;
    Require(_ZN7WebCore25DropShadowFilterOperation5blendEPKNS_15FilterOperationEdb(&result, reinterpret_cast<WebCore::FilterOperation*>(&from), reinterpret_cast<const WebCore::FilterOperation*>(&invalidTo), 0.5, false) == &result);
    auto* const fromInvalid = reinterpret_cast<Filter*>(result);
    Require(IsShadow610(fromInvalid, 1, 2, 5, InlineColor610(0xFF000080)));

    auto* const ext = new (_ZN3WTF10fastMallocEm(sizeof(WebCore::StoredColor610))) WebCore::StoredColor610{{1, {1.0f, 0.0f, 0.0f, 1.0f}}, static_cast<std::uint8_t>(WebCore::ColorSpace610::SRGB)};
    FakeDropShadow610 extendedFrom{nullptr, 1, static_cast<std::uint32_t>(FilterOperationType::DropShadow), 0, 0, 0, 0, reinterpret_cast<std::uintptr_t>(ext)};
    result = nullptr;
    Require(_ZN7WebCore25DropShadowFilterOperation5blendEPKNS_15FilterOperationEdb(&result, reinterpret_cast<WebCore::FilterOperation*>(&self), reinterpret_cast<const WebCore::FilterOperation*>(&extendedFrom), 0.75, false) == &result);
    auto* const fromExtended = reinterpret_cast<Filter*>(result);
    Require(IsShadow610(fromExtended, 0, -4, -7, InlineColor610(0x92006E70)) && ext->refCount == 1);
    _ZN3WTF8fastFreeEPv(ext);

    auto* const extLinear = new (_ZN3WTF10fastMallocEm(sizeof(WebCore::StoredColor610))) WebCore::StoredColor610{{1, {1.0f, 0.0f, 0.0f, 1.0f}}, static_cast<std::uint8_t>(WebCore::ColorSpace610::LinearRGB)};
    auto* const extP3 = new (_ZN3WTF10fastMallocEm(sizeof(WebCore::StoredColor610))) WebCore::StoredColor610{{1, {0.0f, 0.0f, 1.0f, 1.0f}}, static_cast<std::uint8_t>(WebCore::ColorSpace610::DisplayP3)};
    FakeDropShadow610 linearFrom{nullptr, 1, static_cast<std::uint32_t>(FilterOperationType::DropShadow), 0, 0, 0, 0, reinterpret_cast<std::uintptr_t>(extLinear)};
    FakeDropShadow610 p3Self{nullptr, 1, static_cast<std::uint32_t>(FilterOperationType::DropShadow), 0, 0, 0, 0, reinterpret_cast<std::uintptr_t>(extP3)};
    result = nullptr;
    Require(_ZN7WebCore25DropShadowFilterOperation5blendEPKNS_15FilterOperationEdb(&result, reinterpret_cast<WebCore::FilterOperation*>(&p3Self), reinterpret_cast<const WebCore::FilterOperation*>(&linearFrom), 0.5, false) == &result);
    auto* const fromSpaces = reinterpret_cast<Filter*>(result);
    Require(IsFilter(fromSpaces, FilterOperationType::DropShadow) && extLinear->refCount == 1 && extP3->refCount == 1);
    fromSpaces->Deref();
    _ZN3WTF8fastFreeEPv(extP3);
    _ZN3WTF8fastFreeEPv(extLinear);

    auto otherType = Returned(_ZN7WebCore22DefaultFilterOperation6createENS_15FilterOperation13OperationTypeE, 0);
    result = nullptr;
    Require(_ZN7WebCore25DropShadowFilterOperation5blendEPKNS_15FilterOperationEdb(&result, reinterpret_cast<WebCore::FilterOperation*>(&self), otherType.get(), 0.5, false) == &result);
    Require(result == reinterpret_cast<WebCore::FilterOperation*>(&self) && self.refCount == 2);
    self.refCount = 1;

    alignas(8) std::byte unalignedStorage[sizeof(FakeDropShadow610) + 1]{};
    std::memcpy(unalignedStorage + 1, &self, sizeof(self));
    Require(Stops([&unalignedStorage, &otherType] {
        WebCore::FilterOperation* out = nullptr;
        _ZN7WebCore25DropShadowFilterOperation5blendEPKNS_15FilterOperationEdb(&out, reinterpret_cast<WebCore::FilterOperation*>(unalignedStorage + 1), otherType.get(), 0.5, false);
    }));
    Require(!std::memcmp(unalignedStorage + 1, &self, sizeof(self)));
    alignas(8) std::byte fourAlignedStorage[sizeof(FakeDropShadow610) + 4]{};
    std::memcpy(fourAlignedStorage + 4, &self, sizeof(self));
    Require(Stops([&fourAlignedStorage, &otherType] {
        WebCore::FilterOperation* out = nullptr;
        _ZN7WebCore25DropShadowFilterOperation5blendEPKNS_15FilterOperationEdb(&out, reinterpret_cast<WebCore::FilterOperation*>(fourAlignedStorage + 4), otherType.get(), 0.5, false);
    }));
    Require(!std::memcmp(fourAlignedStorage + 4, &self, sizeof(self)));
    Require(Stops([&self, &otherType] {
        _ZN7WebCore25DropShadowFilterOperation5blendEPKNS_15FilterOperationEdb(nullptr, reinterpret_cast<WebCore::FilterOperation*>(&self), otherType.get(), 0.5, false);
    }) && self.refCount == 1);

    Require(Answer(mixed, 7) && Answer(mixed, 8) && !Answer(mixed, 9));
    WebCore::SRGBA<float> untouched{0.25f, 0.5f, 0.75f, 1.0f};
    Require(!TransformColor(mixed, untouched, 5) && !TransformColor(mixed, untouched, 6));
    Filter* const copy = Clone(mixed);
    Require(copy != mixed && IsEqual(mixed, copy) && !IsEqual(mixed, passthrough));
    Filter* const vtableBlend = BlendThroughSlot(mixed, 0.5, passthrough);
    Require(IsShadow610(vtableBlend, 0, -2, -2, InlineColor610(0xCF003678)));

    FakeDropShadow610 badExt{nullptr, 1, static_cast<std::uint32_t>(FilterOperationType::DropShadow), 0, 0, 0, 0, 0x10ULL};
    FakeDropShadow610 large{nullptr, 1, static_cast<std::uint32_t>(FilterOperationType::DropShadow), 1500000000, 0, 0, 0, InlineColor610(0)};
    Require(Stops([&large] {
        WebCore::FilterOperation* out = nullptr;
        _ZN7WebCore25DropShadowFilterOperation5blendEPKNS_15FilterOperationEdb(&out, reinterpret_cast<WebCore::FilterOperation*>(&large), nullptr, 2.0, false);
    }));
    Require(Stops([&self, &badExt] {
        WebCore::FilterOperation* out = nullptr;
        _ZN7WebCore25DropShadowFilterOperation5blendEPKNS_15FilterOperationEdb(&out, reinterpret_cast<WebCore::FilterOperation*>(&self), reinterpret_cast<const WebCore::FilterOperation*>(&badExt), 0.5, false);
    }));
    Require(Stops([&from] {
        WebCore::FilterOperation* out = nullptr;
        _ZN7WebCore25DropShadowFilterOperation5blendEPKNS_15FilterOperationEdb(&out, nullptr, reinterpret_cast<const WebCore::FilterOperation*>(&from), 0.5, false);
    }));
    Require(Stops([&self] {
        _ZN7WebCore25DropShadowFilterOperation5blendEPKNS_15FilterOperationEdb(nullptr, reinterpret_cast<WebCore::FilterOperation*>(&self), nullptr, 0.5, false);
    }));

    for (Filter* item : {fromNull, mixed, passthrough, invalidResult, fromInvalid, fromExtended, copy, vtableBlend}) item->Deref();
}

int main() {
    ProgramSdkVersion::Set(0x08000000);
    TestDropShadow();
    TestNumbersBeyondInt();
    TestExtendedShadow();
    TestShadowColors();
    TestBlur();
    TestInvertLightness();
    TestTable();
    TestBlurOfVersion(0x08000000);
    TestTableBefore6();
    TestTableFrom9();
    for (const std::uint32_t version : {0x08000000U, 0x09000000U}) TestMissingComponents(version);
    for (const std::uint32_t version : {0x05000000U, 0x08000000U, 0x09000000U}) TestCalculatedBlur(version);
    TestBlurBlend610Export();
    TestDropShadowBlend610Export();
    return 0;
}
