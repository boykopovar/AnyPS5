#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_WRITEQUERYSPANS_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_WRITEQUERYSPANS_HPP

#include "prx/libSceAgcDriver/Graphics/include/KeptUnits.hpp"
#include <cstdint>
#include <span>
#include <vector>

namespace AgcDriver::Graphics {

struct WriteQuerySpan {
    std::uint32_t first = 0;
    std::uint32_t last = 0;
    std::uint64_t begin = 0;
    std::uint64_t end = 0;
    std::uint64_t since = 0;
    bool held = false;

    bool operator==(const WriteQuerySpan&) const = default;
};

template<typename THeld, typename TVisit>
void ForEachWriteQuerySpan(const UnitLayout& layout, const std::vector<bool>& active, std::span<const std::uint64_t> generations, const THeld& heldAt, const TVisit& visit) {
    const auto units = static_cast<std::uint32_t>(generations.size());
    for (std::uint32_t unit = 0; unit < units;) {
        if (!active[unit] || generations[unit] == 0) {
            ++unit;
            continue;
        }
        WriteQuerySpan span{unit, unit + 1, layout.Begin(unit), layout.End(unit), generations[unit], heldAt(unit)};
        while (span.last < units && active[span.last] && generations[span.last] == span.since && heldAt(span.last) == span.held && layout.Begin(span.last) == span.end) {
            span.end = layout.End(span.last);
            ++span.last;
        }
        visit(span);
        unit = span.last;
    }
}

}

#endif
