#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/tests/RecoveredSignatureChecks.hpp"
#include "uresimp.h"
#include "unicode/uloc.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <type_traits>

namespace {

std::int8_t NativeHasNext(const UResourceBundle* bundle) {
    return ures_hasNext(bundle);
}

void NativeInit(UResourceBundle* bundle) {
    ures_initStackObject(bundle);
}

}

#undef ures_close

namespace UresClose {

using IcuRecoveredTest::Require;

static_assert(std::is_same_v<decltype(&ures_close), void (APS5_VABI*)(UResourceBundle*)>);

namespace {

void RequireNonNullThrows(UResourceBundle* bundle) {
    try {
        ures_close(bundle);
    } catch (const std::runtime_error&) {
        return;
    }
    Require(false, "non-null UResourceBundle handle did not throw");
}

}

void Run() {
    UResourceBundle* bundle = nullptr;
    ures_close(bundle);
    for (int i = 0; i < 10; ++i) {
        ures_close(nullptr);
    }

    alignas(8) std::array<std::uint8_t, 64> storage{};
    storage.fill(0x5a);
    const auto expected = storage;
    RequireNonNullThrows(reinterpret_cast<UResourceBundle*>(storage.data()));
    Require(storage == expected, "non-null UResourceBundle handle was modified before the throw");
    RequireNonNullThrows(reinterpret_cast<UResourceBundle*>(static_cast<std::uintptr_t>(1)));
}

} // namespace UresClose

namespace UresHasNext {

using IcuRecoveredTest::Require;

static_assert(std::is_same_v<decltype(&ures_hasNext_nid_postfix),
                             std::int8_t (APS5_VABI*)(const UResourceBundle*)>);

namespace {

void RequireUnreadableThrows(const UResourceBundle* bundle) {
    try {
        static_cast<void>(ures_hasNext_nid_postfix(bundle));
    } catch (const std::runtime_error&) {
        return;
    }
    Require(false, "unreadable UResourceBundle handle did not throw");
}

}

void Run() {
    Require(ures_hasNext_nid_postfix(nullptr) == NativeHasNext(nullptr), "null resource iteration differs from ICU");

    UResourceBundle bundle{};
    NativeInit(&bundle);
    constexpr std::array<std::int32_t, 8> sizes{
        std::numeric_limits<std::int32_t>::min(), -1, 0, 1, 2, 7, 64, 4096};
    constexpr std::array<std::int32_t, 10> indices{
        std::numeric_limits<std::int32_t>::min(), -2, -1, 0, 1, 6, 63, 4094, 4095,
        std::numeric_limits<std::int32_t>::max()};
    for (const auto size : sizes) {
        bundle.fSize = size;
        for (const auto index : indices) {
            bundle.fIndex = index;
            const auto expected = static_cast<std::int64_t>(index) < static_cast<std::int64_t>(size) - 1;
            Require(ures_hasNext_nid_postfix(&bundle) == expected,
                    "resource iteration differs from ICU");
        }
    }

    std::array<std::int32_t, 2> iterator{3, 5};
    const auto iteratorAddress = reinterpret_cast<std::uintptr_t>(iterator.data());
    Require(iteratorAddress >= offsetof(UResourceBundle, fIndex), "iterator address cannot form a resource handle");
    const auto* partial = reinterpret_cast<const UResourceBundle*>(iteratorAddress - offsetof(UResourceBundle, fIndex));
    Require(ures_hasNext_nid_postfix(partial), "a readable iterator does not require the rest of the resource handle");

    RequireUnreadableThrows(reinterpret_cast<const UResourceBundle*>(std::uintptr_t{1}));
    RequireUnreadableThrows(reinterpret_cast<const UResourceBundle*>(
        std::numeric_limits<std::uintptr_t>::max() - offsetof(UResourceBundle, fIndex) + 1));
}

} // namespace UresHasNext

namespace {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;
using LocaleGetter = const char* (APS5_VABI*)(const UResourceBundle*, std::int32_t*);

static_assert(std::is_same_v<decltype(&ures_getLocale_nid_postfix), LocaleGetter>);
static_assert(std::is_same_v<decltype(&ures_getLocaleInternal_nid_postfix), LocaleGetter>);

void CheckLocaleGetters() {
    const char name[] = "fr_FR";
    const char* entry = name;
    struct BundlePrefix {
        const char* key;
        const char* const* data;
    };
    static_assert(offsetof(BundlePrefix, data) == 8);
    const BundlePrefix prefix{"resource-key", &entry};
    const auto* bundle = reinterpret_cast<const UResourceBundle*>(&prefix);
    const auto* invalid = reinterpret_cast<const UResourceBundle*>(UINTPTR_MAX);

    for (const LocaleGetter get : {ures_getLocale_nid_postfix, ures_getLocaleInternal_nid_postfix}) {
        for (std::int32_t status : {0, -128}) {
            const auto incoming = status;
            Require(get(bundle, &status) == name && status == incoming);
        }
        std::int32_t status = 15;
        Require(get(invalid, &status) == nullptr && status == 15);
        Require(get(invalid, nullptr) == nullptr);
        status = -128;
        Require(get(nullptr, &status) == nullptr && status == 1);
        status = 0;
        RequireThrows([&] { get(invalid, &status); });
        const BundlePrefix empty{};
        RequireThrows([&] { get(reinterpret_cast<const UResourceBundle*>(&empty), &status); });
    }
}

}

namespace BundleAccessors {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;

static_assert(std::is_same_v<decltype(&ures_getType_nid_postfix),
                             std::int32_t (APS5_VABI*)(const UResourceBundle*)>);
static_assert(std::is_same_v<decltype(&ures_getSize_nid_postfix),
                             std::int32_t (APS5_VABI*)(const UResourceBundle*)>);
static_assert(std::is_same_v<decltype(&ures_getKey_nid_postfix),
                             const char* (APS5_VABI*)(const UResourceBundle*)>);
static_assert(std::is_same_v<decltype(&ures_getInt_nid_postfix),
                             std::int32_t (APS5_VABI*)(const UResourceBundle*, std::int32_t*)>);
static_assert(std::is_same_v<decltype(&ures_getIntVector_nid_postfix),
                             const std::int32_t* (APS5_VABI*)(const UResourceBundle*, std::int32_t*, std::int32_t*)>);
static_assert(std::is_same_v<decltype(&ures_getBinary_nid_postfix),
                             const std::uint8_t* (APS5_VABI*)(const UResourceBundle*, std::int32_t*, std::int32_t*)>);
static_assert(std::is_same_v<decltype(&ures_getString_nid_postfix),
                             const char16_t* (APS5_VABI*)(const UResourceBundle*, std::int32_t*, std::int32_t*)>);
static_assert(std::is_same_v<decltype(&ures_getStringByIndex_nid_postfix),
                             const char16_t* (APS5_VABI*)(const UResourceBundle*, std::int32_t, std::int32_t*, std::int32_t*)>);
static_assert(std::is_same_v<decltype(&ures_getByIndex_nid_postfix),
                             UResourceBundle* (APS5_VABI*)(const UResourceBundle*, std::int32_t, UResourceBundle*, std::int32_t*)>);
static_assert(std::is_same_v<decltype(&ures_getLocaleByType_nid_postfix),
                             const char* (APS5_VABI*)(const UResourceBundle*, std::int32_t, std::int32_t*)>);
static_assert(std::is_same_v<decltype(&ures_getVersionNumberInternal_nid_postfix),
                             const char* (APS5_VABI*)(const UResourceBundle*)>);

void Run() {
    UResourceBundle ours{};
    UResourceBundle native{};
    ours.fKey = const_cast<char*>("tag");
    native.fKey = const_cast<char*>("tag");
    ours.fSize = 7;
    native.fSize = 7;

    Require(ures_getType_nid_postfix(nullptr) == ures_getType(nullptr), "null resource type differs from ICU");
    Require(ures_getSize_nid_postfix(nullptr) == ures_getSize(nullptr), "null resource size differs from ICU");
    Require(ures_getKey_nid_postfix(nullptr) == ures_getKey(nullptr), "null resource key differs from ICU");

    for (const std::uint32_t resource : { 0x00000000u, 0x21234567u, 0x71234567u, 0x7ffffffbu }) {
        ours.fRes = static_cast<Resource>(resource);
        native.fRes = static_cast<Resource>(resource);
        Require(ures_getType_nid_postfix(&ours) == ures_getType(&native), "resource type differs from ICU");
        Require(ures_getSize_nid_postfix(&ours) == ures_getSize(&native), "resource size differs from ICU");
        Require(std::string_view(ures_getKey_nid_postfix(&ours)) == std::string_view(ures_getKey(&native)),
                "resource key differs from ICU");
        std::int32_t oursStatus = 0;
        UErrorCode nativeStatus = U_ZERO_ERROR;
        const std::int32_t oursInt = ures_getInt_nid_postfix(&ours, &oursStatus);
        const std::int32_t nativeInt = ures_getInt(&native, &nativeStatus);
        Require(oursInt == nativeInt, "integer resource differs from ICU");
        Require(oursStatus == static_cast<std::int32_t>(nativeStatus), "integer resource status differs from ICU");
    }

    std::int32_t oursStatus = 0;
    UErrorCode nativeStatus = U_ZERO_ERROR;
    Require(ures_getInt_nid_postfix(nullptr, &oursStatus) == ures_getInt(nullptr, &nativeStatus),
            "null integer resource differs from ICU");
    Require(oursStatus == static_cast<std::int32_t>(nativeStatus), "null integer resource status differs from ICU");
    Require(ures_getInt_nid_postfix(&ours, nullptr) == ures_getInt(&native, nullptr),
            "integer resource without a status differs from ICU");

    UResourceDataEntry actual{};
    UResourceDataEntry valid{};
    actual.fName = const_cast<char*>("fr_FR");
    valid.fName = const_cast<char*>("fr");
    ours.fData = &actual;
    native.fData = &actual;
    ours.fValidLocaleDataEntry = &valid;
    native.fValidLocaleDataEntry = &valid;
    for (const std::int32_t type : { 0, 1, 2, -1 }) {
        const auto nativeType = static_cast<ULocDataLocaleType>(type);
        oursStatus = 0;
        nativeStatus = U_ZERO_ERROR;
        const char* oursName = ures_getLocaleByType_nid_postfix(&ours, type, &oursStatus);
        const char* nativeName = ures_getLocaleByType(&native, nativeType, &nativeStatus);
        Require((oursName == nullptr) == (nativeName == nullptr), "locale lookup result differs from ICU");
        Require(oursStatus == static_cast<std::int32_t>(nativeStatus), "locale lookup status differs from ICU");
        if (oursName && nativeName) {
            Require(std::string_view(oursName) == std::string_view(nativeName), "locale lookup name differs from ICU");
        }
    }
    oursStatus = 0;
    nativeStatus = U_ZERO_ERROR;
    Require(ures_getLocaleByType_nid_postfix(nullptr, 0, &oursStatus) == nullptr, "null locale lookup returned a name");
    Require(ures_getLocaleByType(nullptr, ULOC_ACTUAL_LOCALE, &nativeStatus) == nullptr,
            "ICU null locale lookup returned a name");
    Require(oursStatus == static_cast<std::int32_t>(nativeStatus), "null locale lookup status differs from ICU");

    RequireThrows([] {
        static_cast<void>(ures_getType_nid_postfix(reinterpret_cast<const UResourceBundle*>(std::uintptr_t{1})));
    });
    RequireThrows([] {
        static_cast<void>(ures_getSize_nid_postfix(reinterpret_cast<const UResourceBundle*>(std::uintptr_t{1})));
    });
    RequireThrows([] {
        std::int32_t status = 0;
        static_cast<void>(ures_getString_nid_postfix(
            reinterpret_cast<const UResourceBundle*>(std::uintptr_t{1}), nullptr, &status));
    });
}

} // namespace BundleAccessors

void CheckIcuResourceBundle() {
    UresClose::Run();
    UresHasNext::Run();
    CheckLocaleGetters();
    BundleAccessors::Run();
}
