#pragma once
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace AgcDriver::Graphics {

class SpirvStoreReach {
public:
    explicit SpirvStoreReach(std::span<const std::uint32_t> module);

    bool LeavesGuestMemory(std::uint32_t pointer) const;

private:
    struct Range {
        std::uint64_t low = 0;
        std::uint64_t high = std::numeric_limits<std::uint64_t>::max();
    };
    struct Entries {
        std::uint32_t forward = 0;
        std::uint32_t later = 0;
        std::uint32_t from = 0;
        std::uint32_t condition = 0;
        bool taken = false;
    };
    struct Clamp {
        std::uint32_t bound = 0;
        std::uint32_t value = 0;
        bool minimum = false;
    };
    struct Term {
        std::uint32_t id = 0;
        bool added = true;
    };
    struct Parameter {
        std::uint32_t function = 0;
        std::uint32_t index = 0;
    };
    using Facts = std::unordered_map<std::uint32_t, bool>;

    void read();
    void enter(std::uint32_t target, std::uint32_t condition, bool taken);
    std::span<const std::uint32_t> instruction(std::uint32_t id) const;
    std::span<const std::uint32_t> instruction(std::uint32_t id, std::uint32_t opcode, std::size_t size) const;
    std::uint32_t width(std::uint32_t id) const;
    std::optional<std::uint64_t> constant(std::uint32_t id) const;
    std::span<const std::uint32_t> addressLookup(std::uint32_t pointer) const;
    void learn(Facts& facts, std::uint32_t condition, bool value, std::uint32_t depth) const;
    Facts factsIn(std::uint32_t block) const;
    std::optional<Clamp> clamp(std::uint32_t id, std::uint32_t depth) const;
    void sum(std::uint32_t id, bool added, std::uint32_t depth, std::vector<Term>& terms) const;
    std::optional<Range> median(std::uint32_t id) const;
    Range range(std::uint32_t id, const Facts& facts, std::uint32_t& budget) const;

    std::span<const std::uint32_t> words;
    bool valid = true;
    std::uint32_t block = 0;
    std::vector<std::uint32_t> offsets;
    std::vector<std::uint32_t> blocks;
    std::vector<std::uint32_t> types;
    std::unordered_map<std::uint32_t, Entries> entries;
    std::unordered_map<std::uint32_t, std::uint32_t> headers;
    std::unordered_set<std::uint32_t> loops;
    std::unordered_map<std::uint32_t, Parameter> parameters;
    std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> calls;
};

}
