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
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

std::int8_t NativeHasNext(const UResourceBundle* bundle) {
    return ures_hasNext(bundle);
}

void NativeInit(UResourceBundle* bundle) {
    ures_initStackObject(bundle);
}

const char* NativeName(const UResourceBundle* bundle) {
    return ures_getName(bundle);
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

void CheckCppName() {
    using Getter = const char* (APS5_VABI*)(const void*);
    static_assert(std::is_same_v<decltype(&_ZNK6icu_6814ResourceBundle7getNameEv_nid_postfix), Getter>);
    struct GuestResource {
        const void* key;
        const char* const* entry;
    };
    struct GuestObject {
        const void* vtable;
        const GuestResource* resource;
    };
    static_assert(offsetof(GuestObject, resource) == 8);
    static_assert(offsetof(GuestResource, entry) == 8);
    const auto get = _ZNK6icu_6814ResourceBundle7getNameEv_nid_postfix;
    char name[] = "prefix_fr_FR";
    for (const char* expected : std::array<const char*, 5>{name, name + 7, name + sizeof(name) - 1, nullptr,
                                                         reinterpret_cast<const char*>(std::uintptr_t{1})}) {
        UResourceDataEntry nativeEntry{};
        nativeEntry.fName = const_cast<char*>(expected);
        UResourceBundle native{};
        native.fData = &nativeEntry;
        const char* entry = expected;
        const GuestResource resource{nullptr, &entry};
        const GuestObject object{nullptr, &resource};
        const auto objectBefore = object;
        const auto resourceBefore = resource;
        errno = EDOM;
        Require(get(&object) == NativeName(&native), "C++ name differs from native ICU");
        Require(errno == EDOM);
        Require(object.resource == objectBefore.resource && object.vtable == objectBefore.vtable);
        Require(resource.entry == resourceBefore.entry && resource.key == resourceBefore.key && entry == expected);
    }
    const GuestObject empty{};
    errno = EDOM;
    Require(get(&empty) == NativeName(nullptr) && errno == EDOM);
    for (const void* bad : std::array<const void*, 3>{nullptr, reinterpret_cast<const void*>(std::uintptr_t{1}),
                                                    reinterpret_cast<const void*>(UINTPTR_MAX - 7)}) {
        errno = EDOM;
        RequireThrows([&] { get(bad); });
        Require(errno == EDOM);
    }
    for (const GuestResource* bad : {reinterpret_cast<const GuestResource*>(std::uintptr_t{1}),
                                    reinterpret_cast<const GuestResource*>(UINTPTR_MAX - 7)}) {
        const GuestObject object{nullptr, bad};
        errno = EDOM;
        RequireThrows([&] { get(&object); });
        Require(errno == EDOM);
    }
    const GuestResource noEntry{};
    const GuestObject noEntryObject{nullptr, &noEntry};
    RequireThrows([&] { get(&noEntryObject); });
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t pageBytes = info.dwPageSize;
    auto* pages = static_cast<std::byte*>(VirtualAlloc(nullptr, pageBytes * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(pages != nullptr);
    DWORD previous{};
    Require(VirtualProtect(pages + pageBytes, pageBytes, PAGE_NOACCESS, &previous) != 0);
#else
    const long pageSize = sysconf(_SC_PAGESIZE);
    Require(pageSize > 0);
    const auto pageBytes = static_cast<std::size_t>(pageSize);
    auto* pages = static_cast<std::byte*>(mmap(nullptr, pageBytes * 2, PROT_READ | PROT_WRITE,
                                            MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(pages != MAP_FAILED);
    Require(mprotect(pages + pageBytes, pageBytes, PROT_NONE) == 0);
#endif
    for (std::size_t accessible = 0; accessible < sizeof(void*); ++accessible) {
        const auto* field = pages + pageBytes - accessible;
        const auto* partialObject = field - offsetof(GuestObject, resource);
        errno = EDOM;
        RequireThrows([&] { get(partialObject); });
        Require(errno == EDOM);
        const GuestObject partialResource{nullptr, reinterpret_cast<const GuestResource*>(field - offsetof(GuestResource, entry))};
        RequireThrows([&] { get(&partialResource); });
        const GuestResource partialEntry{nullptr, reinterpret_cast<const char* const*>(field)};
        const GuestObject partialEntryObject{nullptr, &partialEntry};
        RequireThrows([&] { get(&partialEntryObject); });
    }
#ifdef _WIN32
    Require(VirtualFree(pages, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(pages, pageBytes * 2) == 0);
#endif
}

}

void CheckIcuResourceBundle() {
    UresClose::Run();
    UresHasNext::Run();
    CheckLocaleGetters();
    CheckCppName();
}
