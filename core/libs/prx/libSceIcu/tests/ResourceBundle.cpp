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

std::int32_t NativeCppBundleInt(const UResourceBundle* bundle, UErrorCode* status) {
    return ures_getInt(bundle, status);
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

void CheckCppBundleInt() {
    using Getter = std::int32_t (APS5_VABI*)(const void*, std::int32_t*);
    static_assert(std::is_same_v<decltype(&_ZNK6icu_6814ResourceBundle6getIntER10UErrorCode_nid_postfix), Getter>);
    struct alignas(8) GuestIntResource {
        std::array<std::byte, 172> prefix;
        std::uint32_t resource;
        std::array<std::byte, 24> suffix;
    };
    struct CppIntObject {
        std::uintptr_t vtable;
        const void* resource;
        std::uintptr_t locale;
    };
    static_assert(sizeof(GuestIntResource) == 200);
    static_assert(offsetof(GuestIntResource, resource) == 172);
    static_assert(offsetof(CppIntObject, resource) == 8);
    const Getter getInt = _ZNK6icu_6814ResourceBundle6getIntER10UErrorCode_nid_postfix;
    GuestIntResource guest{};
    guest.prefix.fill(std::byte{0xa5});
    guest.suffix.fill(std::byte{0x5a});
    CppIntObject object{1, &guest, 1};
    UResourceBundle native{};
    NativeInit(&native);
    for (std::uint32_t type = 0; type < 16; ++type) {
        for (const auto payload : {0u, 1u, 0x04000000u, 0x07ffffffu, 0x08000000u, 0x08000001u, 0x0ffffffeu, 0x0fffffffu}) {
            guest.resource = (type << 28) | payload;
            native.fRes = guest.resource;
            for (const auto incoming : {0, -128, -127, 1, 15}) {
                auto nativeStatus = static_cast<UErrorCode>(incoming);
                std::int32_t guestStatus = incoming;
                const auto expected = NativeCppBundleInt(&native, &nativeStatus);
                const auto before = guest;
                errno = 73;
                Require(getInt(&object, &guestStatus) == expected);
                Require(guestStatus == nativeStatus && errno == 73);
                Require(guest.prefix == before.prefix && guest.resource == before.resource && guest.suffix == before.suffix);
                Require(object.vtable == 1 && object.resource == &guest && object.locale == 1);
            }
        }
    }
    for (const auto encoded : {0x78000000u, 0x77ffffffu, 0x7fffffffu}) {
        guest.resource = encoded;
        std::int32_t status = 0;
        const auto expected = encoded == 0x78000000u ? -134217728 : encoded == 0x77ffffffu ? 134217727 : -1;
        Require(getInt(&object, &status) == expected && status == 0);
    }
    object.resource = nullptr;
    for (const auto incoming : {0, -128, 15}) {
        auto nativeStatus = static_cast<UErrorCode>(incoming);
        std::int32_t status = incoming;
        Require(getInt(&object, &status) == NativeCppBundleInt(nullptr, &nativeStatus));
        Require(status == nativeStatus);
    }
    for (const auto address : {std::uintptr_t{1}, UINTPTR_MAX - 100}) {
        object.resource = reinterpret_cast<const void*>(address);
        std::int32_t failed = 15;
        Require(getInt(&object, &failed) == -1 && failed == 15);
        Require(getInt(&object, nullptr) == -1);
        std::int32_t status = 0;
        RequireThrows([&] { getInt(&object, &status); });
    }
    guest.resource = 0x78000001u;
    const auto* field = &guest;
    const auto* partialObject = reinterpret_cast<const void*>(reinterpret_cast<std::uintptr_t>(&field) - 8);
    std::int32_t status = 0;
    Require(getInt(partialObject, &status) == -134217727 && status == 0);
    const std::uint32_t isolatedResource = 0x7ffffffeu;
    object.resource = reinterpret_cast<const void*>(reinterpret_cast<std::uintptr_t>(&isolatedResource) - 172);
    Require(getInt(&object, &status) == -2 && status == 0);
    static const std::int32_t readOnlyWarning = -128;
    Require(getInt(&object, const_cast<std::int32_t*>(&readOnlyWarning)) == -2 && readOnlyWarning == -128);
    static const std::int32_t readOnlyFailed = 15;
    Require(getInt(&object, const_cast<std::int32_t*>(&readOnlyFailed)) == -1 && readOnlyFailed == 15);
    object.resource = nullptr;
    static const std::int32_t readOnlyZero = 0;
    RequireThrows([&] { getInt(&object, const_cast<std::int32_t*>(&readOnlyZero)); });
    Require(readOnlyZero == 0);
    object.resource = &guest;
    RequireThrows([&] { getInt(&object, reinterpret_cast<std::int32_t*>(std::uintptr_t{1})); });
    RequireThrows([&] { getInt(nullptr, &status); });
    RequireThrows([&] { getInt(reinterpret_cast<const void*>(std::uintptr_t{1}), &status); });
    RequireThrows([&] { getInt(reinterpret_cast<const void*>(UINTPTR_MAX - 4), &status); });
}

}

void CheckIcuResourceBundle() {
    UresClose::Run();
    UresHasNext::Run();
    CheckLocaleGetters();
    CheckCppBundleInt();
}
