#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/tests/RecoveredSignatureChecks.hpp"
#include "uresimp.h"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <type_traits>

namespace {

std::int8_t NativeHasNext(const UResourceBundle* bundle) {
    return ures_hasNext(bundle);
}

void NativeInit(UResourceBundle* bundle) {
    ures_initStackObject(bundle);
}

const char* NativeCppBundleKey(const UResourceBundle* bundle) {
    return ures_getKey(bundle);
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

void CheckCppResourceKey() {
    using Getter = const char* (APS5_VABI*)(const void*);
    static_assert(std::is_same_v<decltype(&_ZNK6icu_6814ResourceBundle6getKeyEv_nid_postfix), Getter>);
    struct alignas(8) GuestKeyResource {
        const char* key;
        std::array<std::byte, 192> rest;
    };
    struct CppKeyObject {
        std::uintptr_t vtable;
        const UResourceBundle* resource;
        std::uintptr_t locale;
    };
    static_assert(sizeof(GuestKeyResource) == 200);
    static_assert(offsetof(GuestKeyResource, key) == 0);
    static_assert(offsetof(CppKeyObject, resource) == 8);
    const Getter getKey = _ZNK6icu_6814ResourceBundle6getKeyEv_nid_postfix;
    const char keyText[] = "resource-key";
    const std::array<const char*, 6> keys{nullptr, "", keyText, keyText + 9,
        reinterpret_cast<const char*>(std::uintptr_t{1}), reinterpret_cast<const char*>(UINTPTR_MAX)};
    GuestKeyResource guest{};
    guest.rest.fill(std::byte{0x5a});
    UResourceBundle native{};
    NativeInit(&native);
    const auto* guestResource = reinterpret_cast<const UResourceBundle*>(&guest);
    CppKeyObject object{1, guestResource, 1};
    for (const auto* key : keys) {
        guest.key = key;
        native.fKey = key;
        const auto before = guest;
        errno = 73;
        Require(getKey(&object) == NativeCppBundleKey(&native));
        Require(errno == 73);
        Require(guest.key == before.key && guest.rest == before.rest);
        Require(object.vtable == 1 && object.resource == guestResource && object.locale == 1);
    }
    object.resource = nullptr;
    Require(getKey(&object) == NativeCppBundleKey(nullptr));
    guest.key = keyText;
    const UResourceBundle* resourceField = guestResource;
    const auto* partialObject = reinterpret_cast<const void*>(reinterpret_cast<std::uintptr_t>(&resourceField) - 8);
    Require(getKey(partialObject) == keyText);
    const char* isolatedKey = keyText + 3;
    object.resource = reinterpret_cast<const UResourceBundle*>(&isolatedKey);
    Require(getKey(&object) == isolatedKey);
    RequireThrows([&] { getKey(nullptr); });
    RequireThrows([&] { getKey(reinterpret_cast<const void*>(std::uintptr_t{1})); });
    RequireThrows([&] { getKey(reinterpret_cast<const void*>(UINTPTR_MAX - 4)); });
    for (const auto address : {std::uintptr_t{1}, UINTPTR_MAX - 3}) {
        object.resource = reinterpret_cast<const UResourceBundle*>(address);
        RequireThrows([&] { getKey(&object); });
    }
}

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

void CheckIcuResourceBundle() {
    UresClose::Run();
    CheckCppResourceKey();
    UresHasNext::Run();
    CheckLocaleGetters();
}
