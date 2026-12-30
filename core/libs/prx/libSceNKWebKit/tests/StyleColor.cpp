#include "prx/libSceNKWebKit/include/StyleColorExports.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>

namespace {

constexpr auto IsSystemColor = &_ZN7WebCore10StyleColor13isSystemColorENS_10CSSValueIDE;

struct Program {
    std::uint32_t sdk;
    unsigned focusRing;
    unsigned text;
    unsigned accepted;
};

void Check(const Program& program) {
    ProgramSdkVersion::Set(program.sdk);
    unsigned accepted = 0;
    for (std::uint32_t id = 0; id <= 0xffffu; ++id) {
        const bool actual = IsSystemColor(id);
        if (actual) ++accepted;
        const bool expected = id == 17 || (id >= 111 && id <= program.focusRing) || id == program.text;
        if (actual != expected) {
            std::fprintf(stderr, "SDK %08x CSSValueID %u returned %d, expected %d\n", program.sdk, id, actual, expected);
            std::abort();
        }
    }
    if (accepted != program.accepted) std::abort();
    for (const auto id : {0x10011u, 0x1006fu, 0x80000011u, 0xffffffffu}) {
        if (!IsSystemColor(id)) continue;
        std::fprintf(stderr, "SDK %08x accepted out-of-range CSSValueID %u\n", program.sdk, id);
        std::abort();
    }
}

}  // namespace

int main() {
    constexpr Program programs[] = {
        {0x01000000, 142, 299, 34},
        {0x02300000, 142, 299, 34},
        {0x02ffffff, 142, 299, 34},
        {0x03000000, 149, 305, 41},
        {0x05000000, 149, 305, 41},
        {0x06000000, 149, 305, 41},
        {0x09000000, 149, 305, 41},
        {0, 149, 305, 41},
    };
    for (const auto& program : programs) Check(program);
}
