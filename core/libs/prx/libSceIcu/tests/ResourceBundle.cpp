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

std::uint32_t NativeCppBundleUInt(const UResourceBundle* bundle, UErrorCode* status) {
    return ures_getUInt(bundle, status);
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

void CheckCppBundleUInt() {
    using Getter = std::uint32_t (APS5_VABI*)(const void*, std::int32_t*);
    static_assert(std::is_same_v<decltype(&_ZNK6icu_6814ResourceBundle7getUIntER10UErrorCode_nid_postfix), Getter>);
    struct alignas(8) GuestUIntResource {
        std::array<std::byte, 172> prefix;
        std::uint32_t resource;
        std::array<std::byte, 24> suffix;
    };
    struct CppUIntObject {
        std::uintptr_t vtable;
        const UResourceBundle* resource;
        std::uintptr_t locale;
    };
    static_assert(sizeof(GuestUIntResource) == 200);
    static_assert(offsetof(GuestUIntResource, resource) == 172);
    static_assert(offsetof(CppUIntObject, resource) == 8);
    const Getter getUInt = _ZNK6icu_6814ResourceBundle7getUIntER10UErrorCode_nid_postfix;
    GuestUIntResource guest{};
    guest.prefix.fill(std::byte{0xa5});
    guest.suffix.fill(std::byte{0x5a});
    const auto* guestResource = reinterpret_cast<const UResourceBundle*>(&guest);
    CppUIntObject object{1, guestResource, 1};
    UResourceBundle native{};
    NativeInit(&native);
    for (std::uint32_t type = 0; type < 16; ++type) {
        for (const auto payload : {0u, 1u, 0x07ffffffu, 0x08000000u, 0x0fffffffu}) {
            guest.resource = (type << 28) | payload;
            native.fRes = guest.resource;
            for (const auto incoming : {U_ZERO_ERROR, U_USING_FALLBACK_WARNING, U_USING_DEFAULT_WARNING,
                                       U_ILLEGAL_ARGUMENT_ERROR, U_INVALID_CHAR_FOUND}) {
                auto nativeStatus = incoming;
                const auto expected = NativeCppBundleUInt(&native, &nativeStatus);
                struct Status {
                    std::uint32_t before;
                    std::int32_t value;
                    std::uint32_t after;
                } status{0xa5a5a5a5, incoming, 0x5a5a5a5a};
                const auto before = guest;
                errno = 73;
                Require(getUInt(&object, &status.value) == expected);
                Require(status.value == nativeStatus && status.before == 0xa5a5a5a5 && status.after == 0x5a5a5a5a);
                Require(errno == 73);
                Require(guest.prefix == before.prefix && guest.resource == before.resource && guest.suffix == before.suffix);
                Require(object.vtable == 1 && object.resource == guestResource && object.locale == 1);
            }
        }
    }
    for (const auto incoming : {U_ZERO_ERROR, U_USING_DEFAULT_WARNING, U_INVALID_CHAR_FOUND}) {
        object.resource = nullptr;
        std::int32_t status = incoming;
        auto nativeStatus = incoming;
        Require(getUInt(&object, &status) == NativeCppBundleUInt(nullptr, &nativeStatus));
        Require(status == nativeStatus);
    }
    guest.resource = 0x7abcdef0;
    object.resource = guestResource;
    const UResourceBundle* isolatedObjectField = guestResource;
    const auto* partialObject = reinterpret_cast<const void*>(reinterpret_cast<std::uintptr_t>(&isolatedObjectField) - 8);
    std::int32_t status = 0;
    Require(getUInt(partialObject, &status) == 0x0abcdef0 && status == 0);
    const std::uint32_t isolatedResource = 0x70000035;
    object.resource = reinterpret_cast<const UResourceBundle*>(reinterpret_cast<std::uintptr_t>(&isolatedResource) - 172);
    Require(getUInt(&object, &status) == 53 && status == 0);
    for (const auto address : {std::uintptr_t{1}, UINTPTR_MAX - 100}) {
        object.resource = reinterpret_cast<const UResourceBundle*>(address);
        status = U_INVALID_CHAR_FOUND;
        Require(getUInt(&object, &status) == UINT32_MAX && status == U_INVALID_CHAR_FOUND);
        Require(getUInt(&object, nullptr) == NativeCppBundleUInt(nullptr, nullptr));
        for (const auto incoming : {U_ZERO_ERROR, U_USING_DEFAULT_WARNING}) {
            status = incoming;
            RequireThrows([&] { getUInt(&object, &status); });
            Require(status == incoming);
        }
    }
    object.resource = guestResource;
    static const std::int32_t readOnlyStatus = 0;
    Require(getUInt(&object, const_cast<std::int32_t*>(&readOnlyStatus)) == 0x0abcdef0);
    Require(readOnlyStatus == 0);
    const auto* unreadableObject = reinterpret_cast<const void*>(std::uintptr_t{1});
    errno = 73;
    Require(getUInt(unreadableObject, nullptr) == UINT32_MAX, "null status skips the unreadable object field");
    status = U_INVALID_CHAR_FOUND;
    Require(getUInt(unreadableObject, &status) == UINT32_MAX, "failed status skips the unreadable object field");
    Require(status == U_INVALID_CHAR_FOUND && errno == 73, "skipping the object preserves status and errno");
    status = 0;
    RequireThrows([&] { getUInt(nullptr, &status); });
    RequireThrows([&] { getUInt(unreadableObject, &status); });
    RequireThrows([&] { getUInt(reinterpret_cast<const void*>(UINTPTR_MAX - 4), &status); });
    RequireThrows([&] { getUInt(&object, reinterpret_cast<std::int32_t*>(std::uintptr_t{1})); });
}

}

void CheckIcuResourceBundle() {
    UresClose::Run();
    UresHasNext::Run();
    CheckLocaleGetters();
    CheckCppBundleUInt();
}
