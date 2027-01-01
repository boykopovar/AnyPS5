#include "prx/libSceAgcDriver/Graphics/include/WriteQuerySpans.hpp"
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::ForEachWriteQuerySpan;
using AgcDriver::Graphics::UnitLayout;
using AgcDriver::Graphics::WriteQuerySpan;

constexpr std::uint64_t Block = 65536;
constexpr std::uint64_t Base = 0x400000000;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

std::vector<WriteQuerySpan> Collect(const UnitLayout& layout, const std::vector<bool>& active, const std::vector<std::uint64_t>& generations, const std::vector<bool>& held) {
    std::vector<WriteQuerySpan> spans;
    ForEachWriteQuerySpan(layout, active, generations, [&](std::uint32_t unit) { return static_cast<bool>(held[unit]); }, [&](const WriteQuerySpan& span) { spans.push_back(span); });
    return spans;
}

WriteQuerySpan Expected(const UnitLayout& layout, std::uint32_t first, std::uint32_t last, std::uint64_t since, bool held) {
    return {first, last, layout.Begin(first), layout.End(last - 1), since, held};
}

void CheckMixedStates() {
    const UnitLayout layout{Base, Block, 4 * Block};
    const std::vector<std::uint64_t> generations{1, 1, 2, 2};
    const std::vector<bool> held{true, true, true, false};
    const auto spans = Collect(layout, {true, true, true, true}, generations, held);
    Require(spans == std::vector{Expected(layout, 0, 2, 1, true), Expected(layout, 2, 3, 2, true), Expected(layout, 3, 4, 2, false)}, "mixed generations and snapshots must give three queries");
    const auto cleared = Collect(layout, {true, false, true, true}, generations, held);
    Require(cleared == std::vector{Expected(layout, 0, 1, 1, true), Expected(layout, 2, 3, 2, true), Expected(layout, 3, 4, 2, false)}, "an inactive unit must end the query before it");
}

void CheckOneQuery() {
    for (const bool held : {false, true}) {
        const UnitLayout layout{Base, Block, 5 * Block - 4096};
        const auto spans = Collect(layout, std::vector<bool>(5, true), std::vector<std::uint64_t>(5, 7), std::vector<bool>(5, held));
        Require(spans == std::vector{Expected(layout, 0, 5, 7, held)}, "units in one state must share one query");
        Require(spans.front().end == Base + layout.totalBytes, "a short last unit must end the query at the image's end");
    }
}

void CheckNothingToQuery() {
    const UnitLayout layout{Base, Block, 3 * Block};
    Require(Collect(layout, {false, false, false}, {1, 1, 1}, {true, true, true}).empty(), "inactive units were queried");
    Require(Collect(layout, {true, true, true}, {0, 0, 0}, {true, true, true}).empty(), "units the GPU never wrote were queried");
    Require(Collect({Base, 0, 0}, {}, {}, {}).empty(), "an image without units was queried");
}

void CheckEveryState() {
    constexpr std::uint32_t Units = 4;
    constexpr std::uint32_t StatesPerUnit = 12;
    const UnitLayout layout{Base, Block, Units * Block - 512};
    for (std::uint32_t code = 0; code < StatesPerUnit * StatesPerUnit * StatesPerUnit * StatesPerUnit; ++code) {
        std::vector<bool> active(Units);
        std::vector<bool> held(Units);
        std::vector<std::uint64_t> generations(Units);
        auto rest = code;
        for (std::uint32_t unit = 0; unit < Units; ++unit) {
            const auto state = rest % StatesPerUnit;
            rest /= StatesPerUnit;
            active[unit] = state % 2 != 0;
            held[unit] = state / 2 % 2 != 0;
            generations[unit] = state / 4;
        }
        const auto label = "state " + std::to_string(code) + ": ";
        const auto spans = Collect(layout, active, generations, held);
        std::vector<bool> queried(Units);
        for (std::size_t index = 0; index < spans.size(); ++index) {
            const auto& span = spans[index];
            Require(span.first < span.last && span.last <= Units, label + "a query covers no unit or too many");
            Require(span.begin == layout.Begin(span.first) && span.end == layout.End(span.last - 1), label + "a query's bytes differ from its units");
            for (auto unit = span.first; unit < span.last; ++unit) {
                Require(!queried[unit], label + "a unit was queried twice");
                queried[unit] = true;
                Require(generations[unit] == span.since && held[unit] == span.held, label + "a unit was queried with another unit's state");
            }
            if (index == 0) continue;
            const auto& before = spans[index - 1];
            Require(before.last <= span.first, label + "the queries are out of order");
            Require(before.last != span.first || before.since != span.since || before.held != span.held, label + "adjacent units in one state were queried apart");
        }
        for (std::uint32_t unit = 0; unit < Units; ++unit) Require(queried[unit] == (active[unit] && generations[unit] != 0), label + "the wrong units were queried");
    }
}

}

int main() {
    try {
        CheckMixedStates();
        CheckOneQuery();
        CheckNothingToQuery();
        CheckEveryState();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "write query span tests passed\n";
    return 0;
}
