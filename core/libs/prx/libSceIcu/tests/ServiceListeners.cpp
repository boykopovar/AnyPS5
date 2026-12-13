#include "prx/libSceIcu/ServiceListeners.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace {

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "ServiceListeners test failed: %s\n", what);
    std::abort();
}

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());

    const void* eventStatic = _ZN6icu_6813EventListener16getStaticClassIDEv_nid_postfix();
    const void* serviceStatic = _ZN6icu_6815ServiceListener16getStaticClassIDEv_nid_postfix();
    Expect(eventStatic != nullptr && serviceStatic != nullptr && eventStatic != serviceStatic,
           "distinct non-null RTTI class IDs");

    alignas(8) std::uint8_t eventStorage[16]{};
    alignas(8) std::uint8_t serviceStorage[16]{};
    Expect(_ZNK6icu_6813EventListener17getDynamicClassIDEv_nid_postfix(eventStorage) == eventStatic,
           "EventListener dynamic class ID matches static");
    Expect(_ZNK6icu_6815ServiceListener17getDynamicClassIDEv_nid_postfix(serviceStorage) == serviceStatic,
           "ServiceListener dynamic class ID matches static");

    _ZN6icu_6813EventListenerD2Ev_nid_postfix(eventStorage);
    _ZN6icu_6813EventListenerD1Ev_nid_postfix(eventStorage);
    _ZN6icu_6815ServiceListenerD2Ev_nid_postfix(serviceStorage);
    _ZN6icu_6815ServiceListenerD1Ev_nid_postfix(serviceStorage);

    void* eventHeap = uprv_malloc_nid_postfix(16);
    void* serviceHeap = uprv_malloc_nid_postfix(16);
    Expect(eventHeap != nullptr && serviceHeap != nullptr, "allocate heap instances");
    _ZN6icu_6813EventListenerD0Ev_nid_postfix(eventHeap);
    _ZN6icu_6815ServiceListenerD0Ev_nid_postfix(serviceHeap);
    _ZN6icu_6813EventListenerD0Ev_nid_postfix(nullptr);
    _ZN6icu_6815ServiceListenerD0Ev_nid_postfix(nullptr);

    std::puts("service listeners tests passed");
    return 0;
}
