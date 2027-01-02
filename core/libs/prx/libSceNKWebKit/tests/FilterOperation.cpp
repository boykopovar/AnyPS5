#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/TransformOperationAbi.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"
#include "prx/libSceNKWebKit/tests/Returned.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <stdexcept>
#include <type_traits>

namespace {

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "libSceNKWebKit FilterOperation check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

static_assert(sizeof(WTF::Ref<WebCore::DefaultFilterOperation>) == 8);
static_assert(sizeof(WTF::RefPtr<WebCore::FilterOperation>) == 8);
static_assert(!std::is_trivially_destructible_v<WTF::Ref<WebCore::DefaultFilterOperation>>);
static_assert(!std::is_trivially_destructible_v<WTF::RefPtr<WebCore::FilterOperation>>);
static_assert(!std::is_trivially_destructible_v<WTF::Ref<WebCore::FilterOperation>>);

bool Near(float actual, float expected, float tolerance = 1e-5f) {
    return std::fabs(actual - expected) <= tolerance;
}

bool NearColor(const WebCore::SRGBA<float>& color, float red, float green, float blue, float alpha) {
    return Near(color.red, red) && Near(color.green, green) && Near(color.blue, blue) && Near(color.alpha, alpha);
}

using Outsets = std::array<int, 4>;

template<typename TContext>
struct FilterOperationSlots {
    void (APS5_VABI* completeDestructor)(void*);
    void (APS5_VABI* deletingDestructor)(void*);
    WTF::Ref<WebCore::FilterOperation> (APS5_VABI* clone)(const void*);
    bool (APS5_VABI* equals)(const void*, const WebCore::FilterOperation&);
    WTF::RefPtr<WebCore::FilterOperation> (APS5_VABI* blend)(void*, const WebCore::FilterOperation*, TContext, bool);
    bool (APS5_VABI* transformColor)(const void*, WebCore::SRGBA<float>&);
    bool (APS5_VABI* inverseTransformColor)(const void*, WebCore::SRGBA<float>&);
};

struct FilterOperationQueries {
    bool (APS5_VABI* affectsOpacity)(const void*);
    bool (APS5_VABI* movesPixels)(const void*);
    bool (APS5_VABI* shouldBeRestrictedBySecurityOrigin)(const void*);
};

struct Table610 : FilterOperationSlots<double>, FilterOperationQueries {
    static constexpr std::uint32_t Version = 0x05000000;
    static constexpr double Halfway = 0.5;
    static constexpr float Lightest = 1.25f;
};

struct Table613 : FilterOperationSlots<const NKWebKit::Transforms::BlendingContext&>, FilterOperationQueries {
    static constexpr std::uint32_t Version = 0x08000000;
    static constexpr NKWebKit::Transforms::BlendingContext Halfway{0.5};
    static constexpr float Lightest = 1.0f;
};

struct IdentityQueries {
    bool (APS5_VABI* isIdentity)(const void*);
    Outsets (APS5_VABI* outsets)(const void*);
};

struct Table616 : FilterOperationSlots<const NKWebKit::Transforms::BlendingContext616&>, IdentityQueries, FilterOperationQueries {
    static constexpr std::uint32_t Version = 0x09000000;
    static constexpr NKWebKit::Transforms::BlendingContext616 Halfway{0.5};
    static constexpr float Lightest = 1.0f;
};

static_assert(sizeof(Table610) == 10 * sizeof(void*));
static_assert(sizeof(Table613) == 10 * sizeof(void*));
static_assert(sizeof(Table616) == 12 * sizeof(void*));

template<typename TTable>
const TTable& VtableOf(const void* object) {
    return **reinterpret_cast<const TTable* const*>(object);
}

template<typename TTable>
void RequireNoIdentity(const TTable& vtable, const void* object) {
    if constexpr (requires { vtable.isIdentity; }) {
        Require(!vtable.isIdentity(object));
        Require(vtable.outsets(object) == Outsets{});
    }
}

template<typename TTable>
void TestDefaultCreate() {
    auto operation = Returned(_ZN7WebCore22DefaultFilterOperation6createENS_15FilterOperation13OperationTypeE,
        static_cast<std::uint32_t>(WebCore::FilterOperationType::Blur));
    auto* blur = operation.get();
    Require(blur != nullptr);
    Require(_ZNK7WebCore22DefaultFilterOperation15representedTypeEv(blur) ==
            static_cast<std::uint32_t>(WebCore::FilterOperationType::Blur));
    Require(blur->m_type == WebCore::FilterOperationType::Default);
    Require(blur->m_refCount.load() == 1);
    Require(blur->m_vptr != nullptr);

    const auto& vtable = VtableOf<TTable>(blur);
    WebCore::SRGBA<float> color{0.25f, 0.5f, 0.75f, 0.5f};
    Require(!vtable.transformColor(blur, color));
    Require(color.red == 0.25f && color.green == 0.5f && color.blue == 0.75f && color.alpha == 0.5f);
    Require(!vtable.inverseTransformColor(blur, color));
    Require(color.red == 0.25f && color.green == 0.5f && color.blue == 0.75f && color.alpha == 0.5f);
    RequireNoIdentity(vtable, blur);
    Require(!vtable.affectsOpacity(blur));
    Require(!vtable.movesPixels(blur));
    Require(!vtable.shouldBeRestrictedBySecurityOrigin(blur));
    Require(!vtable.blend(blur, nullptr, TTable::Halfway, false).get());
    const auto clone = vtable.clone(blur);
    Require(clone->m_vptr == blur->m_vptr && clone->m_refCount.load() == 1);
    Require(vtable.equals(blur, *clone.get()));
}

void TestDefaultRepresentedTypes() {
    const std::uint32_t types[] = {
        static_cast<std::uint32_t>(WebCore::FilterOperationType::Reference),
        static_cast<std::uint32_t>(WebCore::FilterOperationType::Invert),
        static_cast<std::uint32_t>(WebCore::FilterOperationType::AppleInvertLightness),
        static_cast<std::uint32_t>(WebCore::FilterOperationType::None),
        300,
    };
    for (std::uint32_t type : types) {
        auto operation = Returned(_ZN7WebCore22DefaultFilterOperation6createENS_15FilterOperation13OperationTypeE, type);
        auto* operationPtr = operation.get();
        Require(operationPtr != nullptr);
        Require(_ZNK7WebCore22DefaultFilterOperation15representedTypeEv(operationPtr) == type);
        Require(operationPtr->m_type == WebCore::FilterOperationType::Default);
        Require(operationPtr->m_refCount.load() == 1);
    }
}

void TestDefaultConstructors() {
    alignas(8) std::byte second[24];
    auto* baseObject = reinterpret_cast<WebCore::DefaultFilterOperation*>(second);
    _ZN7WebCore22DefaultFilterOperationC2ENS_15FilterOperation13OperationTypeE(
        baseObject, static_cast<std::uint32_t>(WebCore::FilterOperationType::HueRotate));
    Require(_ZNK7WebCore22DefaultFilterOperation15representedTypeEv(baseObject) ==
            static_cast<std::uint32_t>(WebCore::FilterOperationType::HueRotate));
    Require(baseObject->m_type == WebCore::FilterOperationType::Default);
    Require(baseObject->m_refCount.load() == 1);
    WebCore::SRGBA<float> untouched{};
    Require(VtableOf<Table613>(baseObject).transformColor(baseObject, untouched) == false);

    alignas(8) std::byte complete[24];
    auto* completeObject = reinterpret_cast<WebCore::DefaultFilterOperation*>(complete);
    _ZN7WebCore22DefaultFilterOperationC1ENS_15FilterOperation13OperationTypeE(
        completeObject, static_cast<std::uint32_t>(WebCore::FilterOperationType::Opacity));
    Require(_ZNK7WebCore22DefaultFilterOperation15representedTypeEv(completeObject) ==
            static_cast<std::uint32_t>(WebCore::FilterOperationType::Opacity));
    Require(completeObject->m_type == WebCore::FilterOperationType::Default);
    Require(completeObject->m_refCount.load() == 1);
    WebCore::SRGBA<float> completeUntouched{};
    Require(VtableOf<Table613>(completeObject).transformColor(completeObject, completeUntouched) == false);

    bool threw = false;
    try {
        _ZN7WebCore22DefaultFilterOperationC1ENS_15FilterOperation13OperationTypeE(nullptr, 0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
    threw = false;
    try {
        _ZN7WebCore22DefaultFilterOperationC2ENS_15FilterOperation13OperationTypeE(nullptr, 0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

WebCore::InvertLightnessFilterOperation* FakeInvertLightness() {
    auto* fake = new WebCore::InvertLightnessFilterOperation();
    fake->m_vptr = nullptr;
    fake->m_type = WebCore::FilterOperationType::AppleInvertLightness;
    return fake;
}

void TestInvertLightnessBlend() {
    auto* self = FakeInvertLightness();
    auto defaultOperation = Returned(_ZN7WebCore22DefaultFilterOperation6createENS_15FilterOperation13OperationTypeE,
        static_cast<std::uint32_t>(WebCore::FilterOperationType::Grayscale));
    auto* defaultOperationPtr = defaultOperation.get();
    auto* other = FakeInvertLightness();

    {
        auto blended = Returned(_ZN7WebCore30InvertLightnessFilterOperation5blendEPKNS_15FilterOperationEdb, self, nullptr, 0.5, false);
        Require(blended.get() != nullptr);
        Require(blended.get() != self);
        Require(blended->m_type == WebCore::FilterOperationType::AppleInvertLightness);
        Require(blended->m_refCount.load() == 1);
    }

    {
        auto blended = Returned(_ZN7WebCore30InvertLightnessFilterOperation5blendEPKNS_15FilterOperationEdb, self, self, 0.0, true);
        Require(blended.get() != nullptr);
        Require(blended.get() != self);
        Require(blended->m_type == WebCore::FilterOperationType::AppleInvertLightness);
        Require(blended->m_refCount.load() == 1);
    }

    {
        auto blended = Returned(_ZN7WebCore30InvertLightnessFilterOperation5blendEPKNS_15FilterOperationEdb, self, other, 1.0, false);
        Require(blended.get() != nullptr);
        Require(blended.get() != self);
        Require(blended->m_type == WebCore::FilterOperationType::AppleInvertLightness);
        Require(blended->m_refCount.load() == 1);
    }

    {
        auto blended = Returned(_ZN7WebCore30InvertLightnessFilterOperation5blendEPKNS_15FilterOperationEdb, self, defaultOperationPtr, 0.25, true);
        Require(blended.get() == self);
        Require(self->m_refCount.load() == 2);
    }
    Require(self->m_refCount.load() == 1);

    bool threw = false;
    try {
        Returned(_ZN7WebCore30InvertLightnessFilterOperation5blendEPKNS_15FilterOperationEdb, nullptr, nullptr, 0.0, false);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
    threw = false;
    try {
        Returned(_ZN7WebCore30InvertLightnessFilterOperation5blendEPKNS_15FilterOperationEdb,
            reinterpret_cast<WebCore::InvertLightnessFilterOperation*>(std::uintptr_t{0x10}), nullptr, 0.0, false);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
    threw = false;
    try {
        Returned(_ZN7WebCore30InvertLightnessFilterOperation5blendEPKNS_15FilterOperationEdb,
            self, reinterpret_cast<const WebCore::FilterOperation*>(std::uintptr_t{0x10}), 0.0, false);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    delete other;
    delete self;
}

void TestInvertLightnessTransformColor() {
    auto* self = FakeInvertLightness();

    WebCore::SRGBA<float> white{1.0f, 1.0f, 1.0f, 1.0f};
    Require(_ZNK7WebCore30InvertLightnessFilterOperation14transformColorERNS_5SRGBAIfEE(self, white));
    Require(NearColor(white, 0.2f, 0.2f, 0.199f, 1.0f));

    WebCore::SRGBA<float> black{0.0f, 0.0f, 0.0f, 1.0f};
    Require(_ZNK7WebCore30InvertLightnessFilterOperation14transformColorERNS_5SRGBAIfEE(self, black));
    Require(NearColor(black, 1.0f, 1.0f, 1.0f, 1.0f));

    WebCore::SRGBA<float> red{1.0f, 0.0f, 0.0f, 1.0f};
    Require(_ZNK7WebCore30InvertLightnessFilterOperation14transformColorERNS_5SRGBAIfEE(self, red));
    Require(NearColor(red, 0.97f, 0.17f, 0.169f, 1.0f));

    WebCore::SRGBA<float> extended{1.5f, 0.0f, 0.0f, 1.0f};
    Require(_ZNK7WebCore30InvertLightnessFilterOperation14transformColorERNS_5SRGBAIfEE(self, extended));
    Require(NearColor(extended, 0.955f, -0.245f, -0.2465f, 1.0f));

    WebCore::SRGBA<float> magenta{1.0f, 0.0f, 1.0f, 1.0f};
    Require(_ZNK7WebCore30InvertLightnessFilterOperation14transformColorERNS_5SRGBAIfEE(self, magenta));
    Require(NearColor(magenta, 1.059f, 0.259f, 1.059f, 1.0f));

    WebCore::SRGBA<float> alphaChannel{0.0f, 0.0f, 0.0f, 0.25f};
    Require(_ZNK7WebCore30InvertLightnessFilterOperation14transformColorERNS_5SRGBAIfEE(self, alphaChannel));
    Require(NearColor(alphaChannel, 1.0f, 1.0f, 1.0f, 0.25f));

    WebCore::SRGBA<float> highAlpha{0.0f, 0.0f, 0.0f, 2.0f};
    Require(_ZNK7WebCore30InvertLightnessFilterOperation14transformColorERNS_5SRGBAIfEE(self, highAlpha));
    Require(NearColor(highAlpha, 1.0f, 1.0f, 1.0f, 2.0f));

    WebCore::SRGBA<float> lowAlpha{0.0f, 0.0f, 0.0f, -1.0f};
    Require(_ZNK7WebCore30InvertLightnessFilterOperation14transformColorERNS_5SRGBAIfEE(self, lowAlpha));
    Require(NearColor(lowAlpha, 1.0f, 1.0f, 1.0f, -1.0f));

    WebCore::SRGBA<float> nanAlpha{0.0f, 0.0f, 0.0f, std::nanf("")};
    Require(_ZNK7WebCore30InvertLightnessFilterOperation14transformColorERNS_5SRGBAIfEE(self, nanAlpha));
    Require(std::isnan(nanAlpha.red) && std::isnan(nanAlpha.green) && std::isnan(nanAlpha.blue) && std::isnan(nanAlpha.alpha));

    bool threw = false;
    WebCore::SRGBA<float> color{};
    try {
        _ZNK7WebCore30InvertLightnessFilterOperation14transformColorERNS_5SRGBAIfEE(nullptr, color);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

void TestInvertLightnessInverseTransformColor() {
    auto* self = FakeInvertLightness();

    WebCore::SRGBA<float> white{1.0f, 1.0f, 1.0f, 1.0f};
    Require(_ZNK7WebCore30InvertLightnessFilterOperation21inverseTransformColorERNS_5SRGBAIfEE(self, white));
    Require(NearColor(white, 0.0f, 0.0f, 0.0f, 1.0f));

    WebCore::SRGBA<float> black{0.0f, 0.0f, 0.0f, 1.0f};
    Require(_ZNK7WebCore30InvertLightnessFilterOperation21inverseTransformColorERNS_5SRGBAIfEE(self, black));
    Require(NearColor(black, 1.25f, 1.25f, 1.25f, 1.0f));

    WebCore::SRGBA<float> red{1.0f, 0.0f, 0.0f, 1.0f};
    Require(_ZNK7WebCore30InvertLightnessFilterOperation21inverseTransformColorERNS_5SRGBAIfEE(self, red));
    Require(NearColor(red, 1.201f, -0.05f, -0.05f, 1.0f));

    WebCore::SRGBA<float> alphaChannel{0.0f, 0.0f, 0.0f, 0.5f};
    Require(_ZNK7WebCore30InvertLightnessFilterOperation21inverseTransformColorERNS_5SRGBAIfEE(self, alphaChannel));
    Require(NearColor(alphaChannel, 1.25f, 1.25f, 1.25f, 0.5f));

    WebCore::SRGBA<float> nanAlpha{1.0f, 1.0f, 1.0f, std::nanf("")};
    Require(_ZNK7WebCore30InvertLightnessFilterOperation21inverseTransformColorERNS_5SRGBAIfEE(self, nanAlpha));
    Require(std::isnan(nanAlpha.red) && std::isnan(nanAlpha.green) && std::isnan(nanAlpha.blue) && std::isnan(nanAlpha.alpha));

    bool threw = false;
    WebCore::SRGBA<float> color{};
    try {
        _ZNK7WebCore30InvertLightnessFilterOperation21inverseTransformColorERNS_5SRGBAIfEE(nullptr, color);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

template<typename TTable>
void TestInvertLightnessVtable() {
    auto* self = FakeInvertLightness();
    auto blendedHolder = Returned(_ZN7WebCore30InvertLightnessFilterOperation5blendEPKNS_15FilterOperationEdb, self, nullptr, 0.5, false);
    auto* blended = blendedHolder.get();
    Require(blended != nullptr);
    Require(blended->m_vptr != nullptr);

    const auto& vtable = VtableOf<TTable>(blended);
    WebCore::SRGBA<float> white{1.0f, 1.0f, 1.0f, 1.0f};
    Require(vtable.transformColor(blended, white));
    Require(NearColor(white, 0.2f, 0.2f, 0.199f, 1.0f));

    WebCore::SRGBA<float> black{0.0f, 0.0f, 0.0f, 1.0f};
    Require(vtable.inverseTransformColor(blended, black));
    Require(NearColor(black, TTable::Lightest, TTable::Lightest, TTable::Lightest, 1.0f));

    RequireNoIdentity(vtable, blended);
    Require(!vtable.affectsOpacity(blended));
    Require(!vtable.movesPixels(blended));
    Require(!vtable.shouldBeRestrictedBySecurityOrigin(blended));
    {
        auto fromSameType = vtable.blend(blended, self, TTable::Halfway, false);
        Require(fromSameType.get() != nullptr);
        Require(fromSameType.get() != blended);
        Require(fromSameType->m_refCount.load() == 1);
    }
    {
        auto fromNull = vtable.blend(blended, nullptr, TTable::Halfway, false);
        Require(fromNull.get() != nullptr);
        Require(fromNull.get() != blended);
        Require(fromNull->m_refCount.load() == 1);
    }
    {
        auto defaultOperation = Returned(_ZN7WebCore22DefaultFilterOperation6createENS_15FilterOperation13OperationTypeE, 0);
        auto returnedThis = vtable.blend(blended, defaultOperation.get(), TTable::Halfway, false);
        Require(returnedThis.get() == blended);
        Require(blended->m_refCount.load() == 2);
    }
    Require(blended->m_refCount.load() == 1);
    const auto clone = vtable.clone(blended);
    Require(clone->m_vptr == blended->m_vptr && clone->m_refCount.load() == 1);
    Require(vtable.equals(blended, *clone.get()));

    delete self;
}

}

template<typename TTable>
void TestVersion() {
    ProgramSdkVersion::Set(TTable::Version);
    TestDefaultCreate<TTable>();
    TestInvertLightnessVtable<TTable>();
}

int main() {
    ProgramSdkVersion::Set(0x08000000);
    TestDefaultCreate<Table613>();
    TestDefaultRepresentedTypes();
    TestDefaultConstructors();
    TestInvertLightnessBlend();
    TestInvertLightnessTransformColor();
    TestInvertLightnessInverseTransformColor();
    TestInvertLightnessVtable<Table613>();
    TestVersion<Table610>();
    TestVersion<Table613>();
    TestVersion<Table616>();
    return 0;
}
