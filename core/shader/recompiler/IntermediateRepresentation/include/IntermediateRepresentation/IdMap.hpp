#ifndef CORE_SHADER_RECOMPILIER_INTERMEDIATEREPRESENTATION_INCLUDE_INTERMEDIATEREPRESENTATION_IDMAP_HPP
#define CORE_SHADER_RECOMPILIER_INTERMEDIATEREPRESENTATION_INCLUDE_INTERMEDIATEREPRESENTATION_IDMAP_HPP

#include <cstddef>
#include <stdexcept>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ShaderRecompiler {

template<typename TNode, typename TValue>
class IdMap {
public:
    bool Emplace(const TNode* node, TValue value) {
        const auto id = static_cast<std::size_t>(node->Id());
        if (id >= entries.size()) entries.resize(id + 1u);
        auto& entry = entries[id];
        if (entry.node == node) return false;
        if (entry.node != nullptr) return others.emplace(node, std::move(value)).second;
        entry.node = node;
        entry.value = std::move(value);
        return true;
    }

    [[nodiscard]] const TValue* Find(const TNode* node) const {
        const auto id = static_cast<std::size_t>(node->Id());
        if (id < entries.size() && entries[id].node == node) return &entries[id].value;
        if (others.empty()) return nullptr;
        const auto found = others.find(node);
        return found != others.end() ? &found->second : nullptr;
    }

    [[nodiscard]] TValue* Find(const TNode* node) {
        return const_cast<TValue*>(std::as_const(*this).Find(node));
    }

    [[nodiscard]] bool Contains(const TNode* node) const {
        return Find(node) != nullptr;
    }

    [[nodiscard]] const TValue& At(const TNode* node) const {
        const auto* found = Find(node);
        if (found == nullptr) throw std::out_of_range("IdMap::At node is not in the map");
        return *found;
    }

private:
    struct Entry {
        const TNode* node = nullptr;
        TValue value{};
    };
    std::vector<Entry> entries;
    std::unordered_map<const TNode*, TValue> others;
};

}

#endif
