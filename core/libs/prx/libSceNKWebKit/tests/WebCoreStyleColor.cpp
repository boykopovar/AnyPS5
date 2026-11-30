#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include <cstdlib>
#include <limits>

int main() {
    constexpr auto isSystemColor = &_ZN7WebCore10StyleColor13isSystemColorENS_10CSSValueIDE;
    for (std::uint32_t value = 111; value <= 149; ++value) {
        if (!isSystemColor(value)) return EXIT_FAILURE;
    }
    if (!isSystemColor(17) || !isSystemColor(305)) return EXIT_FAILURE;
    for (std::uint32_t value : {0U, 16U, 18U, 110U, 150U, 304U, 306U, std::numeric_limits<std::uint32_t>::max()}) {
        if (isSystemColor(value)) return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
