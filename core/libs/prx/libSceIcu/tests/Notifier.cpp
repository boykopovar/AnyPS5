#include "prx/libSceIcu/Notifier.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <vector>

namespace {

constexpr std::int32_t Success = 0;
constexpr std::int32_t IllegalArgument = 1;

using Slot = const void*;

struct FakeListener {
    int id = 0;
    bool accepted = true;
};

struct TestNotifier {
    const Slot* vtable = nullptr;
    void* listeners = nullptr;
    std::vector<int> notifiedIds;

    static std::int8_t APS5_VABI Accepts(const void*, const void* listenerPtr) {
        const auto* listener = static_cast<const FakeListener*>(listenerPtr);
        return listener->accepted ? 1 : 0;
    }

    static void APS5_VABI Notify(const void* self, void* listenerPtr) {
        auto* notifier = const_cast<TestNotifier*>(static_cast<const TestNotifier*>(self));
        const auto* listener = static_cast<const FakeListener*>(listenerPtr);
        notifier->notifiedIds.push_back(listener->id);
    }
};

const std::array<Slot, 7> TestVtable = {
    reinterpret_cast<Slot>(&_ZN6icu_6811ICUNotifierD1Ev_nid_postfix),
    reinterpret_cast<Slot>(&_ZN6icu_6811ICUNotifierD0Ev_nid_postfix),
    reinterpret_cast<Slot>(&_ZN6icu_6811ICUNotifier11addListenerEPKNS_13EventListenerER10UErrorCode_nid_postfix),
    reinterpret_cast<Slot>(&_ZN6icu_6811ICUNotifier14removeListenerEPKNS_13EventListenerER10UErrorCode_nid_postfix),
    reinterpret_cast<Slot>(&_ZN6icu_6811ICUNotifier13notifyChangedEv_nid_postfix),
    reinterpret_cast<Slot>(&TestNotifier::Accepts),
    reinterpret_cast<Slot>(&TestNotifier::Notify),
};

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "Notifier test failed: %s\n", what);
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

    TestNotifier notifier;
    _ZN6icu_6811ICUNotifierC2Ev_nid_postfix(&notifier);
    Expect(notifier.vtable != nullptr && notifier.listeners == nullptr, "C2 initializes base notifier");
    notifier.vtable = TestVtable.data();

    FakeListener a{1, true};
    FakeListener b{2, true};
    FakeListener rejected{3, false};
    std::int32_t status = Success;

    _ZN6icu_6811ICUNotifier11addListenerEPKNS_13EventListenerER10UErrorCode_nid_postfix(&notifier, &a, &status);
    _ZN6icu_6811ICUNotifier11addListenerEPKNS_13EventListenerER10UErrorCode_nid_postfix(&notifier, &a, &status);
    _ZN6icu_6811ICUNotifier11addListenerEPKNS_13EventListenerER10UErrorCode_nid_postfix(&notifier, &b, &status);
    _ZN6icu_6811ICUNotifier11addListenerEPKNS_13EventListenerER10UErrorCode_nid_postfix(&notifier, &rejected, &status);
    Expect(status == Success, "addListener accepts unique matching listeners and ignores rejected/duplicates");

    _ZN6icu_6811ICUNotifier13notifyChangedEv_nid_postfix(&notifier);
    Expect(notifier.notifiedIds.size() == 2 && notifier.notifiedIds[0] == 1 && notifier.notifiedIds[1] == 2,
           "notifyChanged dispatches to registered listeners");

    notifier.notifiedIds.clear();
    _ZN6icu_6811ICUNotifier14removeListenerEPKNS_13EventListenerER10UErrorCode_nid_postfix(&notifier, &a, &status);
    _ZN6icu_6811ICUNotifier14removeListenerEPKNS_13EventListenerER10UErrorCode_nid_postfix(&notifier, &rejected, &status);
    _ZN6icu_6811ICUNotifier13notifyChangedEv_nid_postfix(&notifier);
    Expect(status == Success && notifier.notifiedIds.size() == 1 && notifier.notifiedIds[0] == 2,
           "removeListener stops notifying removed listener");

    std::int32_t nullErr = Success;
    _ZN6icu_6811ICUNotifier11addListenerEPKNS_13EventListenerER10UErrorCode_nid_postfix(&notifier, nullptr, &nullErr);
    Expect(nullErr == IllegalArgument, "null addListener sets U_ILLEGAL_ARGUMENT_ERROR");
    nullErr = Success;
    _ZN6icu_6811ICUNotifier14removeListenerEPKNS_13EventListenerER10UErrorCode_nid_postfix(&notifier, nullptr, &nullErr);
    Expect(nullErr == IllegalArgument, "null removeListener sets U_ILLEGAL_ARGUMENT_ERROR");

    _ZN6icu_6811ICUNotifierD2Ev_nid_postfix(&notifier);
    _ZN6icu_6811ICUNotifierD1Ev_nid_postfix(&notifier);
    void* heapObj = uprv_malloc_nid_postfix(sizeof(TestNotifier));
    Expect(heapObj != nullptr, "allocate heap notifier");
    _ZN6icu_6811ICUNotifierC2Ev_nid_postfix(heapObj);
    _ZN6icu_6811ICUNotifierD0Ev_nid_postfix(heapObj);
    _ZN6icu_6811ICUNotifierD0Ev_nid_postfix(nullptr);

    ExpectThrow([&] { _ZN6icu_6811ICUNotifierC2Ev_nid_postfix(nullptr); }, "warm up");
    errno = ERANGE;
    ExpectThrow([&] { _ZN6icu_6811ICUNotifier13notifyChangedEv_nid_postfix(nullptr); }, "null notifyChanged throws");
    Expect(errno == ERANGE, "errno preserved on ICUNotifier throw");

    std::puts("notifier tests passed");
    return 0;
}
