#include "prx/libSceIcu/SimpleFactory.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/HashtableObject.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "unicode/unistr.h"
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace {

constexpr std::int32_t Success = 0;
constexpr std::int32_t MemoryAllocationError = 7;

using Slot = const void*;

struct FakeInstance {
    const Slot* vtable = nullptr;
    int value = 0;
    int* destroyedCount = nullptr;
};

void APS5_VABI DestroyInstance(void* raw) {
    auto* inst = static_cast<FakeInstance*>(raw);
    if (inst->destroyedCount) ++(*inst->destroyedCount);
    uprv_free_nid_postfix(inst);
}

const std::array<Slot, 3> InstanceVtable = {
    nullptr,
    reinterpret_cast<Slot>(&DestroyInstance),
    nullptr,
};

struct FakeKey {
    const Slot* vtable = nullptr;
    icu::UnicodeString id;
};

void* APS5_VABI KeyCurrentId(const void* self, void* result) {
    const auto* key = static_cast<const FakeKey*>(self);
    auto* out = static_cast<icu::UnicodeString*>(result);
    *out = key->id;
    return out;
}

const std::array<Slot, 6> KeyVtable = {
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    reinterpret_cast<Slot>(&KeyCurrentId),
};

struct FakeService {
    const Slot* vtable = nullptr;
    int cloneValueSeen = 0;
};

void* APS5_VABI CloneInstance(const void* self, void* instance) {
    auto* service = const_cast<FakeService*>(static_cast<const FakeService*>(self));
    const auto* inst = static_cast<const FakeInstance*>(instance);
    service->cloneValueSeen = inst->value;
    auto* copy = static_cast<FakeInstance*>(uprv_malloc_nid_postfix(sizeof(FakeInstance)));
    *copy = *inst;
    copy->destroyedCount = nullptr;
    return copy;
}

const std::array<Slot, 15> ServiceVtable = {
    nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
    nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
    reinterpret_cast<Slot>(&CloneInstance),
};

struct FactoryStorage {
    alignas(8) std::uint8_t bytes[88]{};
};

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "SimpleFactory test failed: %s\n", what);
    std::abort();
}

template <typename Function>
void ExpectThrow(Function function, const char* what) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return;
    }
    Expect(false, what);
}

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());

    int destroyedCount = 0;
    auto* owned = static_cast<FakeInstance*>(uprv_malloc_nid_postfix(sizeof(FakeInstance)));
    owned->vtable = InstanceVtable.data();
    owned->value = 42;
    owned->destroyedCount = &destroyedCount;

    const icu::UnicodeString id(u"en_US");
    FactoryStorage factory;
    _ZN6icu_6813SimpleFactoryC1EPNS_7UObjectERKNS_13UnicodeStringEa_nid_postfix(&factory, owned, &id, 1);

    FakeKey matchKey{KeyVtable.data(), icu::UnicodeString(u"en_US")};
    FakeKey missKey{KeyVtable.data(), icu::UnicodeString(u"fr_FR")};
    FakeService service{ServiceVtable.data(), 0};
    std::int32_t status = Success;

    auto* cloned = static_cast<FakeInstance*>(
        _ZNK6icu_6813SimpleFactory6createERKNS_13ICUServiceKeyEPKNS_10ICUServiceER10UErrorCode_nid_postfix(
            &factory, &matchKey, &service, &status));
    Expect(status == Success && cloned != nullptr && cloned->value == 42 && service.cloneValueSeen == 42,
           "create clones instance on matching key");
    uprv_free_nid_postfix(cloned);

    Expect(_ZNK6icu_6813SimpleFactory6createERKNS_13ICUServiceKeyEPKNS_10ICUServiceER10UErrorCode_nid_postfix(
               &factory, &missKey, &service, &status) == nullptr &&
               status == Success,
           "create returns null on mismatched key");

    std::int32_t failed = MemoryAllocationError;
    Expect(_ZNK6icu_6813SimpleFactory6createERKNS_13ICUServiceKeyEPKNS_10ICUServiceER10UErrorCode_nid_postfix(
               &factory, &matchKey, &service, &failed) == nullptr &&
               failed == MemoryAllocationError,
           "create returns null on pre-failed status");

    icu::UnicodeString displayName(u"stale");
    const int fakeLocale = 0;
    Expect(_ZNK6icu_6813SimpleFactory14getDisplayNameERKNS_13UnicodeStringERKNS_6LocaleERS1__nid_postfix(
               &factory, &id, &fakeLocale, &displayName) == &displayName &&
               displayName == id,
           "getDisplayName returns id when visible and matching");
    const icu::UnicodeString otherId(u"de_DE");
    _ZNK6icu_6813SimpleFactory14getDisplayNameERKNS_13UnicodeStringERKNS_6LocaleERS1__nid_postfix(
        &factory, &otherId, &fakeLocale, &displayName);
    Expect(displayName.isBogus(), "getDisplayName sets bogus for non-matching id");

    UHashtableObject visibleTable{};
    _ZN6icu_689HashtableC1ER10UErrorCode_nid_postfix(&visibleTable, &status);
    Expect(status == Success, "construct hashtable");
    _ZNK6icu_6813SimpleFactory16updateVisibleIDsERNS_9HashtableER10UErrorCode_nid_postfix(&factory, &visibleTable, &status);
    Expect(status == Success && _ZNK6icu_689Hashtable3getERKNS_13UnicodeStringE_nid_postfix(&visibleTable, &id) == &factory,
           "updateVisibleIDs inserts visible factory");

    FactoryStorage hiddenFactory;
    _ZN6icu_6813SimpleFactoryC2EPNS_7UObjectERKNS_13UnicodeStringEa_nid_postfix(&hiddenFactory, nullptr, &id, 0);
    _ZNK6icu_6813SimpleFactory16updateVisibleIDsERNS_9HashtableER10UErrorCode_nid_postfix(
        &hiddenFactory, &visibleTable, &status);
    Expect(_ZNK6icu_689Hashtable3getERKNS_13UnicodeStringE_nid_postfix(&visibleTable, &id) == nullptr,
           "hidden factory removes id from visible table");
    _ZN6icu_689HashtableD1Ev_nid_postfix(&visibleTable);

    const void* staticId = _ZN6icu_6813SimpleFactory16getStaticClassIDEv_nid_postfix();
    Expect(staticId != nullptr && _ZNK6icu_6813SimpleFactory17getDynamicClassIDEv_nid_postfix(&factory) == staticId,
           "static and dynamic class IDs match");

    _ZN6icu_6813SimpleFactoryD2Ev_nid_postfix(&hiddenFactory);
    _ZN6icu_6813SimpleFactoryD1Ev_nid_postfix(&factory);
    Expect(destroyedCount == 1, "SimpleFactory destructor destroys adopted instance");

    void* heapFactory = uprv_malloc_nid_postfix(sizeof(FactoryStorage));
    _ZN6icu_6813SimpleFactoryC1EPNS_7UObjectERKNS_13UnicodeStringEa_nid_postfix(heapFactory, nullptr, &id, 1);
    _ZN6icu_6813SimpleFactoryD0Ev_nid_postfix(heapFactory);
    _ZN6icu_6813SimpleFactoryD0Ev_nid_postfix(nullptr);
    _ZN6icu_6817ICUServiceFactoryD2Ev_nid_postfix(nullptr);
    _ZN6icu_6817ICUServiceFactoryD1Ev_nid_postfix(nullptr);
    _ZN6icu_6817ICUServiceFactoryD0Ev_nid_postfix(nullptr);

    ExpectThrow([&] {
        _ZNK6icu_6813SimpleFactory14getDisplayNameERKNS_13UnicodeStringERKNS_6LocaleERS1__nid_postfix(
            nullptr, &id, &fakeLocale, &displayName);
    }, "warm up");
    errno = ERANGE;
    ExpectThrow([&] {
        _ZNK6icu_6813SimpleFactory16updateVisibleIDsERNS_9HashtableER10UErrorCode_nid_postfix(&factory, nullptr, &status);
    }, "null hashtable throws");
    Expect(errno == ERANGE, "errno preserved on SimpleFactory throw");

    std::puts("simple factory tests passed");
    return 0;
}
