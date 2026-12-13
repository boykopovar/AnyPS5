#include "prx/libSceIcu/ReplaceableAndSymbolTable.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <stdexcept>

namespace {

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "ReplaceableAndSymbolTable test failed: %s\n", what);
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

    alignas(8) std::uint8_t dummy[16]{};
    Expect(_ZNK6icu_6811Replaceable11hasMetaDataEv_nid_postfix(dummy) == 1, "Replaceable::hasMetaData defaults true");
    Expect(_ZNK6icu_6811Replaceable5cloneEv_nid_postfix(dummy) == nullptr, "Replaceable::clone defaults null");

    _ZN6icu_6811ReplaceableD2Ev_nid_postfix(dummy);
    _ZN6icu_6811ReplaceableD1Ev_nid_postfix(dummy);
    _ZN6icu_6811SymbolTableD2Ev_nid_postfix(dummy);
    _ZN6icu_6811SymbolTableD1Ev_nid_postfix(dummy);

    for (auto dtor : {_ZN6icu_6811ReplaceableD0Ev_nid_postfix, _ZN6icu_6811SymbolTableD0Ev_nid_postfix}) {
        void* p = uprv_malloc_nid_postfix(16);
        Expect(p != nullptr, "allocate object");
        dtor(p);
        dtor(nullptr);
    }

    ExpectThrow([&] { _ZNK6icu_6811Replaceable5cloneEv_nid_postfix(nullptr); }, "warm up");
    errno = ERANGE;
    ExpectThrow([&] { _ZNK6icu_6811Replaceable11hasMetaDataEv_nid_postfix(nullptr); }, "null hasMetaData throws");
    Expect(errno == ERANGE, "errno preserved on Replaceable throw");

    std::puts("replaceable and symbol table tests passed");
    return 0;
}
