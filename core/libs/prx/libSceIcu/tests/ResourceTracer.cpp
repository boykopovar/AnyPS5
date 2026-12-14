#include "prx/libSceIcu/libSceIcu.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace {

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "icu resource tracer: %s\n", message);
    std::abort();
}

}

int main() {
    std::array<unsigned char, 32> object{};
    object.fill(0xa5);
    const auto before = object;
    std::array<unsigned char, 32> parent{};
    void* self = object.data();
    const void* other = parent.data();
    _ZN6icu_6814ResourceTracerC1Ev_nid_postfix(self);
    _ZN6icu_6814ResourceTracerC2Ev_nid_postfix(self);
    _ZN6icu_6814ResourceTracerC1EPKv_nid_postfix(self, other);
    _ZN6icu_6814ResourceTracerC2EPKv_nid_postfix(self, nullptr);
    _ZN6icu_6814ResourceTracerC1EPKvPKc_nid_postfix(self, other, "key");
    _ZN6icu_6814ResourceTracerC2EPKvPKc_nid_postfix(self, nullptr, nullptr);
    _ZN6icu_6814ResourceTracerC1EPKvi_nid_postfix(self, other, 3);
    _ZN6icu_6814ResourceTracerC2EPKvi_nid_postfix(self, nullptr, -1);
    _ZN6icu_6814ResourceTracerC1ERKS0_PKc_nid_postfix(self, other, "key");
    _ZN6icu_6814ResourceTracerC2ERKS0_PKc_nid_postfix(self, other, nullptr);
    _ZN6icu_6814ResourceTracerC1ERKS0_i_nid_postfix(self, other, 2);
    _ZN6icu_6814ResourceTracerC2ERKS0_i_nid_postfix(self, other, 7);
    _ZNK6icu_6814ResourceTracer5traceEPKc_nid_postfix(self, "string");
    _ZNK6icu_6814ResourceTracer10maybeTraceEPKc_nid_postfix(self, "int");
    _ZNK6icu_6814ResourceTracer9traceOpenEv_nid_postfix(self);
    Require(object == before, "a tracing-disabled ResourceTracer member wrote to its object");
    std::puts("ICU resource tracer tests passed");
    return 0;
}
