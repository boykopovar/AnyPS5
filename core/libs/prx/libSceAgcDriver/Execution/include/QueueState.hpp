#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_QUEUESTATE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_QUEUESTATE_HPP

#include <bit>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <stdexcept>
#include <utility>
#include <map>
#include <memory>
#include <array>
#include <atomic>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace AgcDriver {

class Registers;

class RegisterUndoLog {
public:
    struct Entry {
        Registers* owner;
        std::uint32_t offset;
        std::uint32_t before;
        std::uint32_t after;
        bool wasPresent;
        bool isPresent;
    };
    void Track(Registers* first, Registers* second, Registers* third) {
        owners = {first, second, third};
    }
    bool Tracks(const Registers* owner) const {
        return owner == owners[0] || owner == owners[1] || owner == owners[2];
    }
    void Note(Registers* owner, std::uint32_t offset, bool wasPresent, std::uint32_t before, bool isPresent, std::uint32_t after) {
        entries.push_back({owner, offset, before, after, wasPresent, isPresent});
    }
    std::size_t Position() const { return entries.size(); }
    void Clear() {
        entries.clear();
        whole = false;
    }
    void NoteWholeChange() { whole = true; }
    bool WholeChanged() const { return whole; }
    void Undo(std::size_t position);
    void Redo(std::size_t position);
    void Truncate(std::size_t position) { entries.resize(position); }
    static RegisterUndoLog*& Active() {
        static thread_local RegisterUndoLog* active = nullptr;
        return active;
    }
    static void SetActive(RegisterUndoLog* log) {
        auto& active = Active();
        if (log != nullptr && active == nullptr) activeThreads.fetch_add(1, std::memory_order_relaxed);
        else if (log == nullptr && active != nullptr) activeThreads.fetch_sub(1, std::memory_order_relaxed);
        active = log;
    }
    static RegisterUndoLog* Current() {
        return activeThreads.load(std::memory_order_relaxed) == 0 ? nullptr : Active();
    }
    static bool AnyActive() { return activeThreads.load(std::memory_order_relaxed) != 0; }

private:
    std::vector<Entry> entries;
    std::array<Registers*, 3> owners{};
    bool whole = false;
    static inline std::atomic<std::uint32_t> activeThreads{0};
};

class Registers {
public:
    using key_type = std::uint32_t;
    using mapped_type = std::uint32_t;
    using value_type = std::pair<const std::uint32_t, std::uint32_t>;

    class Mask {
    public:
        explicit Mask(std::vector<std::uint64_t> bits) : bits(std::move(bits)) {}
        bool Contains(std::uint32_t offset) const { return offset / 64 < bits.size() && ((bits[offset / 64] >> (offset % 64)) & 1u) != 0; }
    private:
        std::vector<std::uint64_t> bits;
    };

    class Reference {
    public:
        Reference(Registers& owner, std::uint32_t offset) : owner(owner), offset(offset) {}
        operator std::uint32_t() const { return owner.values[offset]; }
        Reference& operator=(std::uint32_t value) { owner.insert_or_assign(offset, value); return *this; }
        Reference& operator=(const Reference& other) { return *this = static_cast<std::uint32_t>(other); }
        Reference& operator|=(std::uint32_t value) { return *this = static_cast<std::uint32_t>(*this) | value; }
        Reference& operator&=(std::uint32_t value) { return *this = static_cast<std::uint32_t>(*this) & value; }
        Reference& operator^=(std::uint32_t value) { return *this = static_cast<std::uint32_t>(*this) ^ value; }
        Reference& operator+=(std::uint32_t value) { return *this = static_cast<std::uint32_t>(*this) + value; }
    private:
        Registers& owner;
        std::uint32_t offset;
    };

    class const_iterator {
    public:
        using iterator_category = std::forward_iterator_tag;
        using value_type = Registers::value_type;
        using difference_type = std::ptrdiff_t;
        using pointer = const value_type*;
        using reference = value_type;
        struct Arrow {
            value_type entry;
            const value_type* operator->() const { return &entry; }
        };
        const_iterator() = default;
        const_iterator(const Registers* owner, std::size_t index) : owner(owner), index(index) {}
        value_type operator*() const { return {static_cast<std::uint32_t>(index), owner->values[index]}; }
        Arrow operator->() const { return {**this}; }
        const_iterator& operator++() {
            index = owner->nextPresent(index + 1);
            return *this;
        }
        const_iterator operator++(int) {
            auto previous = *this;
            ++*this;
            return previous;
        }
        bool operator==(const const_iterator& other) const { return index == other.index; }
        bool operator!=(const const_iterator& other) const { return index != other.index; }

    private:
        const Registers* owner = nullptr;
        std::size_t index = 0;
    };
    using iterator = const_iterator;

    Registers() = default;
    Registers(const Registers&) = default;
    Registers& operator=(const Registers& other) {
        if (this == &other) return *this;
        if (auto* log = RegisterUndoLog::Current(); log != nullptr && log->Tracks(this)) log->NoteWholeChange();
        values = other.values;
        present = other.present;
        entries = other.entries;
        mask = other.mask;
        fingerprint = other.fingerprint;
        return *this;
    }
    Registers(Registers&& other) noexcept : values(std::move(other.values)), present(std::move(other.present)), entries(std::exchange(other.entries, 0)), mask(std::move(other.mask)), fingerprint(std::exchange(other.fingerprint, 0)) {}
    Registers& operator=(Registers&& other) noexcept {
        if (this == &other) return *this;
        if (auto* log = RegisterUndoLog::Current(); log != nullptr && log->Tracks(this)) log->NoteWholeChange();
        values = std::move(other.values);
        present = std::move(other.present);
        entries = std::exchange(other.entries, 0);
        mask = std::move(other.mask);
        fingerprint = std::exchange(other.fingerprint, 0);
        return *this;
    }
    Registers(std::initializer_list<std::pair<std::uint32_t, std::uint32_t>> entries) {
        for (const auto& [offset, value] : entries) emplace(offset, value);
    }

    const_iterator begin() const { return {this, nextPresent(0)}; }
    const_iterator end() const { return {this, End}; }
    const_iterator find(std::uint32_t offset) const { return contains(offset) ? const_iterator{this, offset} : end(); }
    const_iterator lower_bound(std::uint32_t offset) const { return {this, nextPresent(offset)}; }
    const_iterator upper_bound(std::uint32_t offset) const { return {this, nextPresent(static_cast<std::size_t>(offset) + 1)}; }
    bool contains(std::uint32_t offset) const { return offset < values.size() && ((present[offset / 64] >> (offset % 64)) & 1u) != 0; }
    std::size_t count(std::uint32_t offset) const { return contains(offset) ? 1 : 0; }
    template <class TVisit>
    void ForEach(TVisit&& visit) const {
        for (std::size_t word = 0; word < present.size(); ++word) {
            for (auto bits = present[word]; bits != 0; bits &= bits - 1) {
                const auto offset = word * 64 + static_cast<std::size_t>(std::countr_zero(bits));
                visit(static_cast<std::uint32_t>(offset), values[offset]);
            }
        }
    }
    std::size_t size() const { return entries; }
    bool empty() const { return entries == 0; }
    void clear() {
        if (auto* log = RegisterUndoLog::Current(); log != nullptr && log->Tracks(this)) log->NoteWholeChange();
        values.clear();
        present.clear();
        entries = 0;
        fingerprint = 0;
    }
    std::pair<const_iterator, bool> emplace(std::uint32_t offset, std::uint32_t value) {
        if (contains(offset)) return {const_iterator{this, offset}, false};
        noteUndo(offset, false, 0, true, value);
        mark(offset) = value;
        changeFingerprint(offset, value);
        return {const_iterator{this, offset}, true};
    }
    std::pair<const_iterator, bool> insert_or_assign(std::uint32_t offset, std::uint32_t value) {
        if (contains(offset)) {
            if (values[offset] == value) return {const_iterator{this, offset}, false};
            noteUndo(offset, true, values[offset], true, value);
            changeFingerprint(offset, values[offset]);
            values[offset] = value;
            changeFingerprint(offset, value);
            return {const_iterator{this, offset}, false};
        }
        noteUndo(offset, false, 0, true, value);
        mark(offset) = value;
        changeFingerprint(offset, value);
        return {const_iterator{this, offset}, true};
    }
    void Restore(std::uint32_t offset, bool isPresent, std::uint32_t value) {
        auto* log = RegisterUndoLog::Active();
        RegisterUndoLog::SetActive(nullptr);
        if (isPresent) insert_or_assign(offset, value);
        else erase(offset);
        RegisterUndoLog::SetActive(log);
    }
    Reference operator[](std::uint32_t offset) {
        if (!contains(offset)) emplace(offset, 0);
        return {*this, offset};
    }
    Reference at(std::uint32_t offset) {
        if (!contains(offset)) throw std::out_of_range("register is not set");
        return {*this, offset};
    }
    const std::uint32_t& at(std::uint32_t offset) const {
        if (!contains(offset)) throw std::out_of_range("register is not set");
        return values[offset];
    }
    std::size_t erase(std::uint32_t offset) {
        if (!contains(offset)) return 0;
        noteUndo(offset, true, values[offset], false, 0);
        changeFingerprint(offset, values[offset]);
        present[offset / 64] &= ~(std::uint64_t{1} << (offset % 64));
        --entries;
        return 1;
    }
    bool operator==(const Registers& other) const {
        auto a = begin();
        auto b = other.begin();
        for (; a != end() && b != other.end(); ++a, ++b) {
            if ((*a).first != (*b).first || (*a).second != (*b).second) return false;
        }
        return a == end() && b == other.end();
    }
    std::uint64_t Fingerprint(const std::shared_ptr<const Mask>& selected) const {
        if (mask != selected) {
            fingerprint = RecomputeFingerprint(*selected);
            mask = selected;
        }
        return fingerprint;
    }
    std::uint64_t RecomputeFingerprint(const Mask& selected) const {
        std::uint64_t result = 0;
        for (const auto [offset, value] : *this) {
            if (selected.Contains(offset)) result ^= contribution(offset, value);
        }
        return result;
    }

private:
    void noteUndo(std::uint32_t offset, bool wasPresent, std::uint32_t before, bool isPresent, std::uint32_t after) {
        if (RegisterUndoLog::AnyActive()) noteUndoActive(offset, wasPresent, before, isPresent, after);
    }
    [[gnu::noinline]] void noteUndoActive(std::uint32_t offset, bool wasPresent, std::uint32_t before, bool isPresent, std::uint32_t after) {
        if (auto* log = RegisterUndoLog::Active(); log != nullptr && log->Tracks(this)) log->Note(this, offset, wasPresent, before, isPresent, after);
    }
    static std::uint64_t contribution(std::uint32_t offset, std::uint32_t value) {
        auto hash = ((static_cast<std::uint64_t>(offset) << 32u) | value) + 0x9e3779b97f4a7c15ull;
        hash = (hash ^ (hash >> 30u)) * 0xbf58476d1ce4e5b9ull;
        hash = (hash ^ (hash >> 27u)) * 0x94d049bb133111ebull;
        return hash ^ (hash >> 31u);
    }
    void changeFingerprint(std::uint32_t offset, std::uint32_t value) {
        if (mask != nullptr && mask->Contains(offset)) fingerprint ^= contribution(offset, value);
    }
    static constexpr std::size_t End = ~std::size_t{0};
    std::uint32_t& mark(std::uint32_t offset) {
        if (offset >= values.size()) {
            const auto words = static_cast<std::size_t>(offset) / 64 + 1;
            values.resize(words * 64, 0);
            present.resize(words, 0);
        }
        present[offset / 64] |= std::uint64_t{1} << (offset % 64);
        ++entries;
        return values[offset];
    }
    std::size_t nextPresent(std::size_t index) const {
        for (std::size_t word = index / 64; word < present.size(); ++word) {
            auto bits = present[word];
            if (word == index / 64) bits &= ~std::uint64_t{0} << (index % 64);
            if (bits != 0) return word * 64 + static_cast<std::size_t>(std::countr_zero(bits));
        }
        return End;
    }
    std::vector<std::uint32_t> values;
    std::vector<std::uint64_t> present;
    std::size_t entries = 0;
    mutable std::shared_ptr<const Mask> mask;
    mutable std::uint64_t fingerprint = 0;
};

inline Registers BuildInitialContextRegisters() {
    Registers result{
        {0x200, 0}, {0x201, 0}, {0x202, 0xcc0010}, {0x203, 0},
        {0x204, 0}, {0x205, 0}, {0x206, 1087}, {0x207, 0},
        {0x0, 0}, {0x1, 0}, {0x2, 0}, {0x3, 0}, {0x4, 0}, {0x8, 0}, {0x9, 0x3f800000}, {0xa, 0}, {0xb, 0}, {0x10, 0}, {0x11, 0},
        {0x80, 0}, {0x83, 0xffff}, {0x8c, 0xaa99aaaa}, {0x8d, 0}, {0x8e, 0}, {0x8f, 0},
        {0xc, 0}, {0xd, 0x40004000}, {0x81, 0x80000000}, {0x82, 0x40004000},
        {0x90, 0x80000000}, {0x91, 0x40004000},
        {0x105, 0}, {0x106, 0}, {0x107, 0}, {0x108, 0},
        {0x10b, 0}, {0x10c, 0}, {0x10d, 0},
        {0x1b1, 0}, {0x1b3, 0}, {0x1b4, 0}, {0x1b6, 0}, {0x1c3, 0}, {0x1c4, 0}, {0x1c5, 0},
        {0x1ff, 0}, {0x280, 0x00080008}, {0x281, 0xffff0000}, {0x282, 0x00000008}, {0x292, 2}, {0x293, 0}, {0x29b, 0},
        {0x2ce, 0}, {0x2d3, 0}, {0x2d5, 0}, {0x2d6, 0}, {0x2db, 0},
        {0x2dc, 0xaa00}, {0x2df, 0}, {0x2e0, 0}, {0x2e1, 0}, {0x2e2, 0}, {0x2e3, 0}, {0x2e4, 0}, {0x2f8, 0}, {0x2f9, 0x2d},
        {0x30e, 0xffffffff}, {0x30f, 0xffffffff}, {0x313, 0x6000},
        {0x318, 0}, {0x31b, 0}, {0x31c, 0}, {0x31d, 0},
        {0x390, 0}, {0x3b0, 0}, {0x3b8, 0}
    };
    for (std::uint32_t i = 0; i < 32; ++i) result.emplace(0x191 + i, 0);
    for (std::uint32_t i = 0; i < 8; ++i) {
        result.emplace(0x1e0 + i, 0x20010001);
        result.emplace(0x31c + 0xfu * i, 0);
    }
    for (std::uint32_t i = 0; i < 16; ++i) {
        result.emplace(0x2fe + i, 0);
        result.emplace(0x94 + 2 * i, 0x80000000);
        result.emplace(0x95 + 2 * i, 0x40004000);
        result.emplace(0xb4 + 2 * i, 0);
        result.emplace(0xb5 + 2 * i, 0);
        for (std::uint32_t j = 0; j < 6; ++j) result.emplace(0x10f + 6 * i + j, j % 2 == 0 ? 0x3f800000 : 0);
    }
    return result;
}

inline const Registers& InitialContextRegisterSet() {
    static const Registers& initial = *new Registers(BuildInitialContextRegisters());
    return initial;
}

inline Registers InitialContextRegisters() {
    return InitialContextRegisterSet();
}

struct SpareRegisters {
    Registers registers;
    SpareRegisters() = default;
    SpareRegisters(const SpareRegisters&) {}
    SpareRegisters& operator=(const SpareRegisters&) { return *this; }
    SpareRegisters(SpareRegisters&&) noexcept = default;
    SpareRegisters& operator=(SpareRegisters&&) noexcept = default;
};

inline Registers ClearStateContextRegisters() {
    static const Registers& cleared = *new Registers([] {
        auto registers = BuildInitialContextRegisters();
        registers[0x1b6] = 2;
        return registers;
    }());
    return cleared;
}

inline constexpr std::uint32_t AllSampleDumpBlocks = 0xffffu;

struct Predication {
    std::uint64_t address = 0;
    std::uint32_t operation = 0;
    bool executeWhenSet = false;
    bool runWhenUnwritten = false;
    std::optional<bool> snapshot;
};

inline void RegisterUndoLog::Undo(std::size_t position) {
    for (auto index = entries.size(); index > position; --index) {
        const auto& entry = entries[index - 1];
        entry.owner->Restore(entry.offset, entry.wasPresent, entry.before);
    }
}

inline void RegisterUndoLog::Redo(std::size_t position) {
    for (auto index = position; index < entries.size(); ++index) {
        const auto& entry = entries[index];
        entry.owner->Restore(entry.offset, entry.isPresent, entry.after);
    }
}

struct QueueState {
    static constexpr std::size_t ConstantRamWords = 0x3000;
    Registers shader;
    Registers context = InitialContextRegisters();
    Registers userConfig{{0x24a, 0}, {0x24b, 0}};
    std::optional<Registers> savedContext;
    SpareRegisters spareContext;
    std::vector<std::uint32_t> constantRam;
    std::uint64_t indexBase = 0;
    std::uint64_t drawIndirectBase = 0;
    std::uint64_t dispatchIndirectBase = 0;
    std::optional<std::uint32_t> indexBufferSize;
    std::uint32_t indexType = 0;
    std::uint32_t instanceCount = 1;
    std::vector<std::string> markers;
    Predication predication;
    std::uint32_t sampleDumpBlocks = AllSampleDumpBlocks;
    std::optional<std::array<std::uint32_t, 2>> splitRenderExtent;
    bool splitPrepare = false;
    bool splitCensusCounted = false;

    void ClearContext() {
        context = ClearStateContextRegisters();
    }

    void PushContext() {
        spareContext.registers = context;
        savedContext.emplace(std::move(spareContext.registers));
    }

    void PopContext() {
        std::swap(context, *savedContext);
        spareContext.registers = std::move(*savedContext);
        savedContext.reset();
    }

    std::span<const std::uint32_t> ConstantRam() const {
        static const std::array<std::uint32_t, ConstantRamWords> unwritten{};
        if (constantRam.empty()) return unwritten;
        return constantRam;
    }

    std::span<std::uint32_t> WritableConstantRam() {
        if (constantRam.empty()) constantRam.resize(ConstantRamWords);
        return constantRam;
    }
};

}

#endif
