#ifndef CORE_SHADER_RECOMPILIER_SPIRVBACKEND_INCLUDE_SPIRVBACKEND_SPIRVIDTABLE_HPP
#define CORE_SHADER_RECOMPILIER_SPIRVBACKEND_INCLUDE_SPIRVBACKEND_SPIRVIDTABLE_HPP

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace ShaderRecompiler {

template<typename TValue>
class SpirvIdTable {
public:
    [[nodiscard]] const TValue* Find(std::uint32_t id) const {
        return id < entries.size() && entries[id].generation == generation ? &entries[id].value : nullptr;
    }

    [[nodiscard]] bool Contains(std::uint32_t id) const {
        return Find(id) != nullptr;
    }

    [[nodiscard]] bool Empty() const {
        return count == 0u;
    }

    bool Emplace(std::uint32_t id, TValue value) {
        if (Contains(id)) return false;
        Set(id, std::move(value));
        return true;
    }

    void Set(std::uint32_t id, TValue value) {
        if (id >= entries.size()) entries.resize(static_cast<std::size_t>(id) + 1u);
        auto& entry = entries[id];
        if (entry.generation != generation) ++count;
        entry.generation = generation;
        entry.value = std::move(value);
    }

    void Clear() {
        count = 0;
        if (++generation != 0u) return;
        entries.clear();
        generation = 1;
    }

private:
    struct Entry {
        std::uint32_t generation = 0;
        TValue value{};
    };
    std::vector<Entry> entries;
    std::uint32_t generation = 1;
    std::size_t count = 0;
};

}

#endif
