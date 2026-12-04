#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/tests/RecoveredSignatureChecks.hpp"
#include "uresimp.h"
#include <algorithm>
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

void NativeCppBundleReset(UResourceBundle* bundle) {
    ures_resetIterator(bundle);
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

class CppResetPages {
public:
    CppResetPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        page = info.dwPageSize;
        data = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(data != nullptr);
        DWORD previous = 0;
        Require(VirtualProtect(data + page, page, PAGE_NOACCESS, &previous) != 0);
#else
        const auto size = sysconf(_SC_PAGESIZE);
        Require(size > 0);
        page = static_cast<std::size_t>(size);
        data = static_cast<std::uint8_t*>(mmap(nullptr, page * 2, PROT_READ | PROT_WRITE,
                                              MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        Require(data != MAP_FAILED);
        Require(mprotect(data + page, page, PROT_NONE) == 0);
#endif
    }

    ~CppResetPages() {
#ifdef _WIN32
        VirtualFree(data, 0, MEM_RELEASE);
#else
        munmap(data, page * 2);
#endif
    }

    void ReadOnly() {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(data, page, PAGE_READONLY, &previous) != 0);
#else
        Require(mprotect(data, page, PROT_READ) == 0);
#endif
    }

    std::uint8_t* data = nullptr;
    std::size_t page = 0;
};

void CheckCppBundleReset() {
    using Reset = void (APS5_VABI*)(void*);
    static_assert(std::is_same_v<decltype(&_ZN6icu_6814ResourceBundle13resetIteratorEv_nid_postfix), Reset>);
    struct alignas(8) GuestResetResource {
        std::array<std::uint8_t, 188> prefix;
        std::int32_t index;
        std::int32_t size;
        std::array<std::uint8_t, 4> tailPadding;
    };
    struct CppResetObject {
        std::uintptr_t vtable;
        void* resource;
        std::uintptr_t locale;
    };
    static_assert(sizeof(GuestResetResource) == 200);
    static_assert(offsetof(GuestResetResource, index) == 188);
    static_assert(offsetof(GuestResetResource, size) == 192);
    static_assert(offsetof(CppResetObject, resource) == 8);
    const Reset reset = _ZN6icu_6814ResourceBundle13resetIteratorEv_nid_postfix;
    GuestResetResource guest{};
    guest.prefix.fill(0xa5);
    guest.tailPadding.fill(0x5a);
    guest.size = 37;
    CppResetObject object{1, &guest, 1};
    UResourceBundle native{};
    NativeInit(&native);
    for (const auto index : {INT32_MIN, -2, -1, 0, 1, 36, 37, INT32_MAX}) {
        guest.index = index;
        native.fIndex = index;
        const auto before = guest;
        NativeCppBundleReset(&native);
        errno = 73;
        reset(&object);
        Require(errno == 73);
        Require(guest.index == native.fIndex && guest.index == -1);
        Require(guest.prefix == before.prefix && guest.size == before.size && guest.tailPadding == before.tailPadding);
        Require(object.vtable == 1 && object.resource == &guest && object.locale == 1);
    }
    object.resource = nullptr;
    NativeCppBundleReset(nullptr);
    reset(&object);
    void* resourceField = &guest;
    auto* partialObject = reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(&resourceField) - 8);
    guest.index = 3;
    reset(partialObject);
    Require(guest.index == -1);
    CppResetPages indexPages;
    auto* isolatedIndex = reinterpret_cast<std::int32_t*>(indexPages.data + indexPages.page - sizeof(std::int32_t));
    *isolatedIndex = 42;
    object.resource = reinterpret_cast<void*>(
        reinterpret_cast<std::uintptr_t>(isolatedIndex) - offsetof(GuestResetResource, index));
    reset(&object);
    Require(*isolatedIndex == -1);
    *isolatedIndex = 99;
    indexPages.ReadOnly();
    RequireThrows([&] { reset(&object); });
    Require(*isolatedIndex == 99);
    CppResetPages splitPages;
    for (const std::size_t accessible : {1u, 2u, 3u}) {
        auto* splitIndex = splitPages.data + splitPages.page - accessible;
        std::fill_n(splitIndex, accessible, std::uint8_t{0x35});
        object.resource = reinterpret_cast<void*>(
            reinterpret_cast<std::uintptr_t>(splitIndex) - offsetof(GuestResetResource, index));
        RequireThrows([&] { reset(&object); });
        Require(std::all_of(splitIndex, splitIndex + accessible, [](auto byte) { return byte == 0x35; }));
    }
    CppResetPages objectPages;
    auto* objectResourceField = reinterpret_cast<void**>(objectPages.data + objectPages.page - sizeof(void*));
    *objectResourceField = &guest;
    objectPages.ReadOnly();
    guest.index = 7;
    reset(reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(objectResourceField) - 8));
    Require(guest.index == -1);
    RequireThrows([&] { reset(nullptr); });
    RequireThrows([&] { reset(reinterpret_cast<void*>(std::uintptr_t{1})); });
    RequireThrows([&] { reset(reinterpret_cast<void*>(UINTPTR_MAX - 4)); });
    for (const auto address : {std::uintptr_t{1}, UINTPTR_MAX - 100, UINTPTR_MAX - offsetof(GuestResetResource, index)}) {
        object.resource = reinterpret_cast<void*>(address);
        RequireThrows([&] { reset(&object); });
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
    CheckCppBundleReset();
    UresClose::Run();
    UresHasNext::Run();
    CheckLocaleGetters();
}
