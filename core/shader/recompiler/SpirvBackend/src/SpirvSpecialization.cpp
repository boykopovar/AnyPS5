#define SPV_ENABLE_UTILITY_CODE
#include <spirv/unified1/spirv.hpp>
#undef SPV_ENABLE_UTILITY_CODE
#include <spirv/unified1/GLSL.std.450.h>
#include "SpirvBackend/SpirvSpecialization.hpp"
#include "SpirvInstructionOperands.hpp"
#include <algorithm>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace ShaderRecompiler {
namespace {

class WordArena {
public:
    explicit WordArena(std::size_t words) : next(std::max<std::size_t>(words, 1024u)) {}

    std::uint32_t* Allocate(std::size_t count) {
        if (count > available) {
            const auto size = std::max(count, next);
            chunks.push_back(std::make_unique<std::uint32_t[]>(size));
            cursor = chunks.back().get();
            available = size;
            next = size * 2u;
        }
        auto* words = cursor;
        cursor += count;
        available -= count;
        return words;
    }

private:
    std::vector<std::unique_ptr<std::uint32_t[]>> chunks;
    std::uint32_t* cursor = nullptr;
    std::size_t available = 0;
    std::size_t next;
};

template<typename T>
struct ArenaAllocator {
    using value_type = T;

    ArenaAllocator() = default;
    explicit ArenaAllocator(WordArena* arena) : arena(arena) {}
    template<typename U>
    ArenaAllocator(const ArenaAllocator<U>& other) : arena(other.arena) {}

    T* allocate(std::size_t count) {
        static_assert(std::is_same_v<T, std::uint32_t>);
        return arena != nullptr ? arena->Allocate(count) : std::allocator<T>{}.allocate(count);
    }

    void deallocate(T* words, std::size_t count) {
        if (arena == nullptr) std::allocator<T>{}.deallocate(words, count);
    }

    friend bool operator==(const ArenaAllocator& left, const ArenaAllocator& right) {
        return left.arena == right.arena;
    }

    WordArena* arena = nullptr;
};

using Instruction = std::vector<std::uint32_t, ArenaAllocator<std::uint32_t>>;

using SpirvInstructions::IdOnlyExtInstImports;
using SpirvInstructions::Opcode;
using SpirvInstructions::Result;
using SpirvInstructions::VisitIdOperands;

Instruction Make(spv::Op op, std::initializer_list<std::uint32_t> operands) {
    Instruction result{(static_cast<std::uint32_t>(operands.size() + 1u) << 16u) | op};
    result.insert(result.end(), operands);
    return result;
}

bool WritesThroughPointer(std::uint32_t glslInstruction) {
    return glslInstruction == GLSLstd450Modf || glslInstruction == GLSLstd450Frexp;
}

bool PureInstruction(const Instruction& instruction, const IdOnlyExtInstImports& extInstImports) {
    switch (Opcode(instruction)) {
    case spv::OpVectorExtractDynamic:
    case spv::OpVectorInsertDynamic:
    case spv::OpVectorShuffle:
    case spv::OpCompositeConstruct:
    case spv::OpCompositeExtract:
    case spv::OpCompositeInsert:
    case spv::OpCopyObject:
    case spv::OpTranspose:
    case spv::OpConvertFToU:
    case spv::OpConvertFToS:
    case spv::OpConvertSToF:
    case spv::OpConvertUToF:
    case spv::OpUConvert:
    case spv::OpSConvert:
    case spv::OpFConvert:
    case spv::OpQuantizeToF16:
    case spv::OpConvertPtrToU:
    case spv::OpSatConvertSToU:
    case spv::OpSatConvertUToS:
    case spv::OpConvertUToPtr:
    case spv::OpPtrCastToGeneric:
    case spv::OpGenericCastToPtr:
    case spv::OpGenericCastToPtrExplicit:
    case spv::OpBitcast:
    case spv::OpSNegate:
    case spv::OpFNegate:
    case spv::OpIAdd:
    case spv::OpFAdd:
    case spv::OpISub:
    case spv::OpFSub:
    case spv::OpIMul:
    case spv::OpFMul:
    case spv::OpUDiv:
    case spv::OpSDiv:
    case spv::OpFDiv:
    case spv::OpUMod:
    case spv::OpSRem:
    case spv::OpSMod:
    case spv::OpFRem:
    case spv::OpFMod:
    case spv::OpVectorTimesScalar:
    case spv::OpMatrixTimesScalar:
    case spv::OpVectorTimesMatrix:
    case spv::OpMatrixTimesVector:
    case spv::OpMatrixTimesMatrix:
    case spv::OpOuterProduct:
    case spv::OpDot:
    case spv::OpIAddCarry:
    case spv::OpISubBorrow:
    case spv::OpUMulExtended:
    case spv::OpSMulExtended:
    case spv::OpAny:
    case spv::OpAll:
    case spv::OpIsNan:
    case spv::OpIsInf:
    case spv::OpIsFinite:
    case spv::OpIsNormal:
    case spv::OpSignBitSet:
    case spv::OpLessOrGreater:
    case spv::OpOrdered:
    case spv::OpUnordered:
    case spv::OpLogicalEqual:
    case spv::OpLogicalNotEqual:
    case spv::OpLogicalOr:
    case spv::OpLogicalAnd:
    case spv::OpLogicalNot:
    case spv::OpSelect:
    case spv::OpIEqual:
    case spv::OpINotEqual:
    case spv::OpUGreaterThan:
    case spv::OpSGreaterThan:
    case spv::OpUGreaterThanEqual:
    case spv::OpSGreaterThanEqual:
    case spv::OpULessThan:
    case spv::OpSLessThan:
    case spv::OpULessThanEqual:
    case spv::OpSLessThanEqual:
    case spv::OpFOrdEqual:
    case spv::OpFUnordEqual:
    case spv::OpFOrdNotEqual:
    case spv::OpFUnordNotEqual:
    case spv::OpFOrdLessThan:
    case spv::OpFUnordLessThan:
    case spv::OpFOrdGreaterThan:
    case spv::OpFUnordGreaterThan:
    case spv::OpFOrdLessThanEqual:
    case spv::OpFUnordLessThanEqual:
    case spv::OpFOrdGreaterThanEqual:
    case spv::OpFUnordGreaterThanEqual:
    case spv::OpShiftRightLogical:
    case spv::OpShiftRightArithmetic:
    case spv::OpShiftLeftLogical:
    case spv::OpBitwiseOr:
    case spv::OpBitwiseXor:
    case spv::OpBitwiseAnd:
    case spv::OpNot:
    case spv::OpBitFieldInsert:
    case spv::OpBitFieldSExtract:
    case spv::OpBitFieldUExtract:
    case spv::OpBitReverse:
    case spv::OpBitCount:
    case spv::OpDPdx:
    case spv::OpDPdy:
    case spv::OpFwidth:
    case spv::OpDPdxFine:
    case spv::OpDPdyFine:
    case spv::OpFwidthFine:
    case spv::OpDPdxCoarse:
    case spv::OpDPdyCoarse:
    case spv::OpFwidthCoarse:
    case spv::OpAccessChain:
    case spv::OpInBoundsAccessChain:
    case spv::OpPtrAccessChain:
    case spv::OpInBoundsPtrAccessChain:
    case spv::OpArrayLength:
    case spv::OpPhi:
        return true;
    case spv::OpExtInst:
        return extInstImports.IsGlslStd450(instruction.at(3)) && !WritesThroughPointer(instruction.at(4));
    case spv::OpLoad:
        return instruction.size() == 4u || (instruction.size() == 5u && instruction[4] == spv::MemoryAccessMaskNone);
    default:
        return false;
    }
}

bool ReusableValue(const Instruction& instruction, const IdOnlyExtInstImports& extInstImports) {
    switch (Opcode(instruction)) {
    case spv::OpCopyObject:
    case spv::OpDPdx:
    case spv::OpDPdy:
    case spv::OpFwidth:
    case spv::OpDPdxFine:
    case spv::OpDPdyFine:
    case spv::OpFwidthFine:
    case spv::OpDPdxCoarse:
    case spv::OpDPdyCoarse:
    case spv::OpFwidthCoarse:
    case spv::OpPhi:
    case spv::OpLoad:
        return false;
    default:
        return PureInstruction(instruction, extInstImports);
    }
}

struct BlockScope {
    std::uint32_t parent = 0u;
    std::uint32_t lastPredecessor = 0u;
    std::uint32_t earlierPredecessors = 0u;
    std::uint32_t laterPredecessors = 0u;
    std::size_t first = 0u;
    std::size_t size = 1u;
    std::size_t nextChild = 0u;

    bool Contains(const BlockScope& other) const { return other.first - first < size; }
};

struct ScalarType {
    std::uint32_t width;
    bool boolean;
    bool signedInteger = false;

    std::uint32_t mask() const { return width >= 32u ? UINT32_MAX : (1u << width) - 1u; }

    std::uint32_t literal(std::uint32_t bits) const {
        if (signedInteger && width != 0u && width < 32u && (bits & (1u << (width - 1u))) != 0u) return bits | ~mask();
        return bits;
    }
};

template <typename T>
class IdTable {
public:
    void Reset(std::size_t bound) {
        items.assign(bound, T{});
        present.assign(bound, 0u);
        count = 0;
    }
    bool contains(std::uint32_t id) const { return id < present.size() && present[id] != 0u; }
    const T* find(std::uint32_t id) const { return contains(id) ? &items[id] : nullptr; }
    const T& at(std::uint32_t id) const {
        if (!contains(id)) throw std::out_of_range("prepared SPIR-V id has no entry");
        return items[id];
    }
    T& at(std::uint32_t id) {
        if (!contains(id)) throw std::out_of_range("prepared SPIR-V id has no entry");
        return items[id];
    }
    bool emplace(std::uint32_t id, T value) {
        check(id);
        if (present[id] != 0u) return false;
        items[id] = std::move(value);
        present[id] = 1u;
        ++count;
        return true;
    }
    T& operator[](std::uint32_t id) {
        check(id);
        if (present[id] == 0u) {
            items[id] = T{};
            present[id] = 1u;
            ++count;
        }
        return items[id];
    }
    void erase(std::uint32_t id) {
        if (!contains(id)) return;
        present[id] = 0u;
        items[id] = T{};
        --count;
    }
    std::size_t size() const { return count; }
    bool empty() const { return count == 0; }
    class Iterator {
    public:
        Iterator(IdTable& table, std::uint32_t id) : table(table), id(id) { skip(); }
        std::pair<std::uint32_t, T&> operator*() const { return {id, table.items[id]}; }
        Iterator& operator++() {
            ++id;
            skip();
            return *this;
        }
        bool operator!=(const Iterator& other) const { return id != other.id; }

    private:
        void skip() {
            while (id < table.present.size() && table.present[id] == 0u) ++id;
        }
        IdTable& table;
        std::uint32_t id;
    };
    Iterator begin() { return Iterator(*this, 0u); }
    Iterator end() { return Iterator(*this, static_cast<std::uint32_t>(present.size())); }

private:
    void check(std::uint32_t id) const {
        if (id >= present.size()) throw std::runtime_error("prepared SPIR-V id exceeds the module bound");
    }
    std::vector<T> items;
    std::vector<std::uint8_t> present;
    std::size_t count = 0;
};

class IdSet {
public:
    void Reset(std::size_t bound) { present.assign(bound, 0u); }
    bool contains(std::uint32_t id) const { return id < present.size() && present[id] != 0u; }
    bool insert(std::uint32_t id) {
        if (id >= present.size()) throw std::runtime_error("prepared SPIR-V id exceeds the module bound");
        if (present[id] != 0u) return false;
        present[id] = 1u;
        return true;
    }

private:
    std::vector<std::uint8_t> present;
};

class Specialization {
public:
    explicit Specialization(std::span<const std::uint32_t> words) : arena(words.size()) {
        if (words.size() < 5u || words[0] != spv::MagicNumber) throw std::runtime_error("invalid prepared SPIR-V header");
        header.assign(words.begin(), words.begin() + 5);
        bound = header[3];
        types.Reset(bound);
        values.Reset(bound);
        resultTypes.Reset(bound);
        vectorTypes.Reset(bound);
        removed.Reset(bound);
        decoratedResults.Reset(bound);
        aliases.Reset(bound);
        composites.Reset(bound);
        privateTables.Reset(bound);
        for (std::size_t cursor = 5; cursor < words.size();) {
            const auto count = words[cursor] >> 16u;
            if (count == 0u || count > words.size() - cursor) throw std::runtime_error("truncated prepared SPIR-V instruction");
            instructions.emplace_back(words.begin() + cursor, words.begin() + cursor + count, ArenaAllocator<std::uint32_t>(&arena));
            const auto& instruction = instructions.back();
            const auto op = Opcode(instruction);
            if (op == spv::OpExtInstImport) extInstImports.Add(instruction);
            bool hasResult = false;
            bool hasType = false;
            spv::HasResultAndType(op, &hasResult, &hasType);
            if (hasResult && hasType) resultTypes.emplace(instruction.at(2), instruction.at(1));
            if (op == spv::OpDecorate || op == spv::OpDecorateId || op == spv::OpDecorateString) decoratedResults.insert(instruction.at(1));
            if (op == spv::OpGroupDecorate) for (std::size_t index = 2; index < instruction.size(); ++index) decoratedResults.insert(instruction[index]);
            if (op == spv::OpTypeBool) types.emplace(instruction.at(1), ScalarType{1u, true});
            if (op == spv::OpTypeInt) types.emplace(instruction.at(1), ScalarType{instruction.at(2), false, instruction.at(3) != 0u});
            if (op == spv::OpTypeVector) vectorTypes.insert(instruction.at(1));
            if (op == spv::OpConstant && types.contains(instruction.at(1)) && types.at(instruction[1]).width <= 32u) values.emplace(instruction.at(2), instruction.at(3) & types.at(instruction[1]).mask());
            if (op == spv::OpConstantTrue || op == spv::OpConstantFalse) values.emplace(instruction.at(2), op == spv::OpConstantTrue ? 1u : 0u);
            if ((op == spv::OpConstant || op == spv::OpConstantTrue || op == spv::OpConstantFalse) && values.contains(instruction.at(2))) canonical.emplace(std::pair{instruction.at(1), values.at(instruction[2])}, instruction[2]);
            if (op == spv::OpConstantComposite && instruction.size() >= 3u) composites.emplace(instruction.at(2), std::vector<std::uint32_t>(instruction.begin() + 3, instruction.end()));
            if (op == spv::OpVariable && instruction.size() == 5u && (instruction[3] == spv::StorageClassPrivate || instruction[3] == spv::StorageClassFunction) && composites.contains(instruction[4])) privateTables.emplace(instruction.at(2), instruction[4]);
            cursor += count;
        }
        IdTable<std::uint32_t> tablePointers;
        tablePointers.Reset(bound);
        for (const auto& instruction : instructions) {
            const auto op = Opcode(instruction);
            if ((op == spv::OpAccessChain || op == spv::OpInBoundsAccessChain) && instruction.size() == 5u && privateTables.contains(instruction[3])) {
                tablePointers.emplace(instruction[2], instruction[3]);
                continue;
            }
            if (op == spv::OpLoad && instruction.size() == 4u && tablePointers.contains(instruction[3])) continue;
            if (op == spv::OpVariable || op == spv::OpEntryPoint) continue;
            const auto escape = [&](std::size_t index) {
                privateTables.erase(instruction[index]);
                if (const auto* table = tablePointers.find(instruction[index])) privateTables.erase(*table);
            };
            if (!visitIds(instruction, escape)) {
                for (std::size_t index = 1; index < instruction.size(); ++index) escape(index);
            }
        }
    }

    std::vector<std::uint32_t> Run() {
        bool changed = true;
        while (changed) {
            changed = fold();
            if (!controlFlowSettled) changed |= prune();
            changed |= propagateCopies();
            if (!changed) {
                removeUnreachableBlocks();
                changed = mergeSinglePredecessorBlocks();
                controlFlowSettled &= !changed;
            }
            if (!changed) {
                shareConstants();
                changed = reuseValues();
            }
        }
        removeUncalledFunctions();
        removeDeadComputations();
        removeUnreachableBlocks();
        removeUnusedConstants();
        orderPhis();
        std::vector<std::uint32_t> words = header;
        bool inserted = false;
        for (const auto& instruction : instructions) {
            if (instruction.empty()) continue;
            if (!inserted && Opcode(instruction) == spv::OpFunction) {
                for (const auto& constant : constants) words.insert(words.end(), constant.begin(), constant.end());
                inserted = true;
            }
            if ((Opcode(instruction) == spv::OpName || Opcode(instruction) == spv::OpDecorate) && removed.contains(instruction.at(1))) continue;
            words.insert(words.end(), instruction.begin(), instruction.end());
        }
        return words;
    }

private:
    std::uint32_t switchLiteralWords(const Instruction& instruction) const {
        if (Opcode(instruction) != spv::OpSwitch) return 1u;
        const auto* selectorType = resultTypes.find(instruction.at(1));
        return selectorType != nullptr && types.contains(*selectorType) && types.at(*selectorType).width == 64u ? 2u : 1u;
    }

    template<typename TVisitor>
    bool visitIds(const Instruction& instruction, const TVisitor& visit) const {
        return VisitIdOperands(instruction, switchLiteralWords(instruction), extInstImports, visit);
    }

    template<typename TVisitor>
    bool visitInputs(const Instruction& instruction, const TVisitor& visit) const {
        bool hasResult = false;
        bool hasType = false;
        spv::HasResultAndType(Opcode(instruction), &hasResult, &hasType);
        const std::size_t first = hasResult ? (hasType ? 3u : 2u) : 1u;
        return visitIds(instruction, [&](std::size_t index) {
            if (index >= first) visit(index);
        });
    }

    std::optional<std::uint32_t> value(std::uint32_t id) const {
        const auto* found = values.find(id);
        return found != nullptr ? std::optional(*found) : std::nullopt;
    }

    bool sameType(std::uint32_t id, std::uint32_t type) const {
        const auto* found = resultTypes.find(id);
        return found != nullptr && *found == type;
    }

    std::optional<std::uint32_t> identityOperand(spv::Op op, const Instruction& instruction) const {
        const auto left = value(instruction[3]);
        const auto right = value(instruction[4]);
        if (left.has_value() == right.has_value()) return std::nullopt;
        const auto equals = [](const std::optional<std::uint32_t>& operand, std::uint32_t number) { return operand.has_value() && *operand == number; };
        const auto kept = [&](std::size_t index) { return sameType(instruction[index], instruction[1]) ? std::optional(instruction[index]) : std::nullopt; };
        switch (op) {
        case spv::OpIMul:
            if (equals(left, 0u)) return kept(3u);
            if (equals(right, 0u)) return kept(4u);
            if (equals(left, 1u)) return kept(4u);
            if (equals(right, 1u)) return kept(3u);
            return std::nullopt;
        case spv::OpBitwiseAnd:
            if (equals(left, 0u) || equals(right, UINT32_MAX)) return kept(3u);
            if (equals(right, 0u) || equals(left, UINT32_MAX)) return kept(4u);
            return std::nullopt;
        case spv::OpIAdd:
        case spv::OpBitwiseOr:
        case spv::OpBitwiseXor:
            if (equals(left, 0u)) return kept(4u);
            if (equals(right, 0u)) return kept(3u);
            return std::nullopt;
        case spv::OpISub:
        case spv::OpShiftLeftLogical:
        case spv::OpShiftRightLogical:
            if (equals(right, 0u)) return kept(3u);
            return std::nullopt;
        default:
            return std::nullopt;
        }
    }

    std::optional<std::uint32_t> evaluate(const Instruction& instruction, const IdTable<std::pair<std::uint32_t, std::uint32_t>>& constPointers) const {
        const auto op = Opcode(instruction);
        if (instruction.size() < 4u) return std::nullopt;
        const auto* type = types.find(instruction[1]);
        if (type == nullptr || type->width > 32u) return std::nullopt;
        if (op == spv::OpLoad && instruction.size() == 4u) {
            const auto* pointer = constPointers.find(instruction[3]);
            if (pointer == nullptr) return std::nullopt;
            const auto& elements = composites.at(pointer->first);
            return pointer->second < elements.size() ? value(elements[pointer->second]) : std::nullopt;
        }
        const auto left = value(instruction[3]);
        if (!left) return std::nullopt;
        if (op == spv::OpCopyObject) return left;
        if (op == spv::OpLogicalNot) return *left == 0u;
        if (op == spv::OpNot) return ~*left;
        if (instruction.size() < 5u) return std::nullopt;
        const auto right = value(instruction[4]);
        if (!right) return std::nullopt;
        switch (op) {
        case spv::OpIAdd: return *left + *right;
        case spv::OpISub: return *left - *right;
        case spv::OpIMul: return *left * *right;
        case spv::OpUDiv: return *right != 0u ? std::optional(*left / *right) : std::nullopt;
        case spv::OpUMod: return *right != 0u ? std::optional(*left % *right) : std::nullopt;
        case spv::OpBitwiseAnd: return *left & *right;
        case spv::OpBitwiseOr: return *left | *right;
        case spv::OpBitwiseXor: return *left ^ *right;
        case spv::OpShiftRightLogical: return *right < type->width ? std::optional(*left >> *right) : std::nullopt;
        case spv::OpShiftLeftLogical: return *right < type->width ? std::optional(*left << *right) : std::nullopt;
        case spv::OpIEqual: return *left == *right;
        case spv::OpINotEqual: return *left != *right;
        case spv::OpULessThan: return *left < *right;
        case spv::OpULessThanEqual: return *left <= *right;
        case spv::OpUGreaterThan: return *left > *right;
        case spv::OpUGreaterThanEqual: return *left >= *right;
        case spv::OpLogicalEqual: return (*left != 0u) == (*right != 0u);
        case spv::OpLogicalNotEqual: return (*left != 0u) != (*right != 0u);
        case spv::OpLogicalAnd: return *left != 0u && *right != 0u;
        case spv::OpLogicalOr: return *left != 0u || *right != 0u;
        case spv::OpBitFieldUExtract: {
            if (instruction.size() != 6u) throw std::runtime_error("invalid prepared bitfield instruction");
            const auto count = value(instruction[5]);
            if (!count || *right > 32u || *count > 32u - *right) return std::nullopt;
            if (*count == 0u) return 0u;
            const auto mask = *count == 32u ? UINT32_MAX : (1u << *count) - 1u;
            return (*left >> *right) & mask;
        }
        default: return std::nullopt;
        }
    }

    bool fold() {
        bool changed = false;
        bool function = false;
        std::size_t decided = 0;
        IdTable<std::pair<std::uint32_t, std::uint32_t>> extracts;
        extracts.Reset(bound);
        IdTable<std::uint32_t> bitcasts;
        bitcasts.Reset(bound);
        IdTable<std::pair<std::uint32_t, std::uint32_t>> constPointers;
        constPointers.Reset(bound);
        for (auto& instruction : instructions) {
            if (instruction.empty()) continue;
            auto op = Opcode(instruction);
            if (op == spv::OpFunction) function = true;
            if (op == spv::OpFunctionEnd) function = false;
            if (!function) continue;
            if ((op == spv::OpBranchConditional || op == spv::OpSwitch) && value(instruction.at(1)).has_value()) ++decided;
            if ((op == spv::OpAccessChain || op == spv::OpInBoundsAccessChain) && instruction.size() == 5u && privateTables.contains(instruction[3])) {
                if (const auto index = value(instruction[4])) constPointers.emplace(instruction[2], std::pair{privateTables.at(instruction[3]), *index});
            }
            if (op == spv::OpSelect && instruction.size() == 6u) {
                if (const auto condition = value(instruction[3])) {
                    instruction = Make(spv::OpCopyObject, {instruction[1], instruction[2], instruction[*condition != 0u ? 4u : 5u]});
                    changed = true;
                } else if (instruction[4] == instruction[5]) {
                    instruction = Make(spv::OpCopyObject, {instruction[1], instruction[2], instruction[4]});
                    changed = true;
                }
            }
            if (op == spv::OpLogicalAnd && instruction.size() == 5u) {
                if (const auto left = value(instruction[3]); left) {
                    instruction = Make(spv::OpCopyObject, {instruction[1], instruction[2], *left != 0u ? instruction[4] : instruction[3]});
                    changed = true;
                } else if (const auto right = value(instruction[4]); right) {
                    instruction = Make(spv::OpCopyObject, {instruction[1], instruction[2], *right != 0u ? instruction[3] : instruction[4]});
                    changed = true;
                }
            }
            if (op == spv::OpLogicalOr && instruction.size() == 5u) {
                if (const auto left = value(instruction[3]); left) {
                    instruction = Make(spv::OpCopyObject, {instruction[1], instruction[2], *left == 0u ? instruction[4] : instruction[3]});
                    changed = true;
                } else if (const auto right = value(instruction[4]); right) {
                    instruction = Make(spv::OpCopyObject, {instruction[1], instruction[2], *right == 0u ? instruction[3] : instruction[4]});
                    changed = true;
                }
            }
            if (instruction.size() == 5u && !decoratedResults.contains(instruction[2])) {
                if (const auto kept = identityOperand(op, instruction)) {
                    instruction = Make(spv::OpCopyObject, {instruction[1], instruction[2], *kept});
                    changed = true;
                }
            }
            if (op == spv::OpVectorExtractDynamic && instruction.size() == 5u) {
                if (const auto index = value(instruction[4])) {
                    instruction = Make(spv::OpCompositeExtract, {instruction[1], instruction[2], instruction[3], *index});
                    changed = true;
                }
            }
            if (op == spv::OpBitcast && instruction.size() == 4u) {
                const auto* chained = bitcasts.find(instruction[3]);
                const auto source = chained != nullptr && sameType(*chained, instruction[1]) ? *chained : instruction[3];
                if (sameType(source, instruction[1])) {
                    instruction = Make(spv::OpCopyObject, {instruction[1], instruction[2], source});
                    changed = true;
                } else {
                    bitcasts.emplace(instruction[2], instruction[3]);
                }
            }
            op = Opcode(instruction);
            if (op == spv::OpCompositeExtract && instruction.size() == 5u) extracts.emplace(instruction[2], std::pair{instruction[3], instruction[4]});
            if (op == spv::OpCompositeConstruct && instruction.size() == 7u) {
                const auto* first = extracts.find(instruction[3]);
                bool shuffle = first != nullptr && vectorTypes.contains(instruction[1]) && resultTypes.contains(first->first) && vectorTypes.contains(resultTypes.at(first->first));
                for (std::size_t index = 4; shuffle && index < instruction.size(); ++index) {
                    const auto* found = extracts.find(instruction[index]);
                    shuffle = found != nullptr && found->first == first->first;
                }
                if (shuffle) {
                    const auto source = first->first;
                    bool identity = resultTypes.contains(source) && resultTypes.at(source) == instruction[1];
                    Instruction replacement = Make(spv::OpVectorShuffle, {instruction[1], instruction[2], source, source});
                    for (std::size_t index = 3; index < instruction.size(); ++index) {
                        const auto channel = extracts.at(instruction[index]).second;
                        replacement.push_back(channel);
                        identity &= channel == index - 3u;
                    }
                    replacement[0] = (static_cast<std::uint32_t>(replacement.size()) << 16u) | spv::OpVectorShuffle;
                    instruction = identity ? Make(spv::OpCopyObject, {instruction[1], instruction[2], source}) : std::move(replacement);
                    changed = true;
                }
            }
            if (op == spv::OpCopyObject && values.contains(instruction.at(2))) continue;
            const auto result = evaluate(instruction, constPointers);
            if (!result) continue;
            const auto type = types.at(instruction[1]);
            const auto bits = *result & type.mask();
            values[instruction[2]] = bits;
            const auto [existing, created] = canonical.emplace(std::pair{instruction[1], bits}, instruction[2]);
            if (!created) aliases.emplace(instruction[2], existing->second);
            constants.push_back(type.boolean ? Make(bits != 0u ? spv::OpConstantTrue : spv::OpConstantFalse, {instruction[1], instruction[2]}) : Make(spv::OpConstant, {instruction[1], instruction[2], type.literal(bits)}));
            instruction.clear();
            changed = true;
        }
        if (decided != decidedBranches) {
            decidedBranches = decided;
            controlFlowSettled = false;
        }
        return changed;
    }

    void appendBranchTargets(const Instruction& terminal, std::vector<std::uint32_t>& out) const {
        const auto op = Opcode(terminal);
        if (op == spv::OpBranch) {
            out.push_back(terminal.at(1));
        } else if (op == spv::OpBranchConditional) {
            out.push_back(terminal.at(2));
            out.push_back(terminal.at(3));
        } else if (op == spv::OpSwitch) {
            out.push_back(terminal.at(2));
            const auto stride = switchLiteralWords(terminal) + 1u;
            for (std::size_t index = 3; index + stride <= terminal.size(); index += stride) out.push_back(terminal[index + stride - 1u]);
        }
    }

    bool prune() {
        const bool maximallyReconverges = std::any_of(instructions.begin(), instructions.end(), [](const auto& instruction) {
            return !instruction.empty() && Opcode(instruction) == spv::OpExecutionMode && instruction.size() >= 3u && instruction[2] == spv::ExecutionModeMaximallyReconvergesKHR;
        });
        IdTable<std::vector<std::size_t>> blocks;
        blocks.Reset(bound);
        std::vector<std::uint32_t> entries;
        std::uint32_t block = 0;
        bool entry = false;
        for (std::size_t index = 0; index < instructions.size(); ++index) {
            const auto& instruction = instructions[index];
            if (instruction.empty()) continue;
            const auto op = Opcode(instruction);
            if (op == spv::OpFunction) entry = true;
            if (op == spv::OpFunctionEnd) block = 0;
            if (op == spv::OpLabel) {
                block = instruction.at(1);
                if (entry) entries.push_back(block);
                entry = false;
            }
            if (block != 0u) blocks[block].push_back(index);
        }
        bool changed = false;
        IdSet selectionMerges;
        selectionMerges.Reset(bound);
        IdSet loopHeaders;
        loopHeaders.Reset(bound);
        IdSet loopMerges;
        loopMerges.Reset(bound);
        std::map<std::uint32_t, std::uint32_t> continueHeaders;
        std::size_t selectionProofBudget = instructions.size();
        bool selectionProofsComplete = true;
        for (const auto& [label, indices] : blocks) {
            selectionProofBudget += instructions[indices.back()].size();
            for (const auto index : indices) {
                const auto op = Opcode(instructions[index]);
                if (op == spv::OpSelectionMerge) {
                    selectionMerges.insert(instructions[index].at(1));
                } else if (op == spv::OpLoopMerge) {
                    loopHeaders.insert(label);
                    loopMerges.insert(instructions[index].at(1));
                    continueHeaders.emplace(instructions[index].at(2), label);
                }
            }
        }
        const auto chargeSelectionProof = [&](std::size_t cost) {
            if (cost > selectionProofBudget) {
                selectionProofsComplete = false;
                return false;
            }
            selectionProofBudget -= cost;
            return true;
        };
        const auto closedSelection = [&](std::uint32_t headerLabel, std::uint32_t innerMerge, std::uint32_t outerMerge) {
            if (innerMerge == outerMerge || innerMerge == headerLabel || !blocks.contains(innerMerge)) return false;
            const auto& headerIndices = blocks.at(headerLabel);
            const auto& headerTerminal = instructions[headerIndices.back()];
            const auto headerOp = Opcode(headerTerminal);
            if (headerOp != spv::OpBranchConditional && headerOp != spv::OpSwitch) return false;
            if (!chargeSelectionProof(headerTerminal.size())) return false;
            std::set<std::uint32_t> visited{headerLabel};
            std::set<std::uint32_t> localMerges{innerMerge};
            std::vector<std::uint32_t> queue;
            appendBranchTargets(headerTerminal, queue);
            std::vector<std::uint32_t> nextTargets;
            for (std::size_t cursor = 0; cursor < queue.size(); ++cursor) {
                const auto node = queue[cursor];
                if (node == innerMerge) continue;
                if (node == outerMerge || node == headerLabel || !blocks.contains(node)) return false;
                if (loopHeaders.contains(node) || loopMerges.contains(node) || continueHeaders.contains(node)) return false;
                if (selectionMerges.contains(node) && !localMerges.contains(node)) return false;
                if (!visited.insert(node).second) continue;
                const auto& indices = blocks.at(node);
                if (!chargeSelectionProof(indices.size() + instructions[indices.back()].size())) return false;
                for (const auto index : indices) {
                    const auto op = Opcode(instructions[index]);
                    if (op == spv::OpLoopMerge) return false;
                    if (op == spv::OpSelectionMerge) {
                        const auto nestedMerge = instructions[index].at(1);
                        if (nestedMerge == outerMerge || nestedMerge == node || !blocks.contains(nestedMerge)) return false;
                        localMerges.insert(nestedMerge);
                    }
                }
                nextTargets.clear();
                appendBranchTargets(instructions[indices.back()], nextTargets);
                if (nextTargets.empty()) return false;
                queue.insert(queue.end(), nextTargets.begin(), nextTargets.end());
            }
            return true;
        };
        const auto structuredLinearSelection = [&](std::uint32_t target, std::uint32_t merge) {
            std::set<std::uint32_t> visited;
            while (target != merge) {
                if (!visited.insert(target).second || !blocks.contains(target)) return false;
                const auto& indices = blocks.at(target);
                if (!chargeSelectionProof(indices.size())) return false;
                std::uint32_t innerMerge = 0;
                for (const auto index : indices) {
                    const auto op = Opcode(instructions[index]);
                    if (op == spv::OpLoopMerge) return false;
                    if (op == spv::OpSelectionMerge) innerMerge = instructions[index].at(1);
                }
                if (innerMerge != 0u) {
                    if (!closedSelection(target, innerMerge, merge)) return false;
                    target = innerMerge;
                    continue;
                }
                const auto& terminal = instructions[indices.back()];
                const auto op = Opcode(terminal);
                if (op == spv::OpBranchConditional || op == spv::OpSwitch) return false;
                if (op != spv::OpBranch) return true;
                target = terminal.at(1);
            }
            return true;
        };
        IdTable<std::vector<std::uint32_t>> edges;
        edges.Reset(bound);
        for (const auto& [label, indices] : blocks) {
            auto& terminal = instructions[indices.back()];
            auto op = Opcode(terminal);
            std::uint32_t target = 0;
            bool loop = false;
            for (const auto index : indices) loop |= Opcode(instructions[index]) == spv::OpLoopMerge;
            if (!loop && op == spv::OpBranchConditional) {
                if (terminal.at(2) == terminal.at(3)) {
                    target = terminal.at(2);
                } else if (const auto condition = value(terminal.at(1)); condition.has_value() && !loopHeaders.contains(terminal.at(*condition != 0u ? 3u : 2u))) {
                    target = terminal.at(*condition != 0u ? 2u : 3u);
                }
            } else if (!loop && op == spv::OpSwitch) {
                if (terminal.size() == 3u) {
                    target = terminal.at(2);
                } else if (const auto selector = value(terminal.at(1))) {
                    target = terminal.at(2);
                    if ((terminal.size() - 3u) % 2u != 0u) throw std::runtime_error("invalid prepared 32-bit switch");
                    for (std::size_t index = 3; index < terminal.size(); index += 2u) if (terminal[index] == *selector) target = terminal[index + 1u];
                }
            }
            if (target != 0u) {
                bool retainMerge = false;
                for (const auto index : indices) {
                    auto& instruction = instructions[index];
                    if (Opcode(instruction) != spv::OpSelectionMerge) continue;
                    retainMerge = !structuredLinearSelection(target, instruction.at(1));
                    if (!retainMerge) instruction.clear();
                }
                const auto replacement = !retainMerge ? Make(spv::OpBranch, {target}) : op == spv::OpSwitch ? Make(spv::OpSwitch, {terminal.at(1), target}) :
                    header.at(1) >= 0x00010600u || maximallyReconverges ? terminal : Make(spv::OpBranchConditional, {terminal.at(1), target, target});
                if (terminal != replacement) {
                    terminal = replacement;
                    changed = true;
                }
                op = Opcode(terminal);
            }
            appendBranchTargets(terminal, edges[label]);
        }
        IdSet live;
        live.Reset(bound);
        auto pending = entries;
        while (!pending.empty()) {
            const auto label = pending.back();
            pending.pop_back();
            if (!blocks.contains(label)) throw std::runtime_error("prepared branch references a missing block");
            if (!live.insert(label)) continue;
            const auto& successors = edges.at(label);
            pending.insert(pending.end(), successors.begin(), successors.end());
        }
        const auto backEdge = [&](std::uint32_t label) {
            const auto header = continueHeaders.find(label);
            return !live.contains(label) && header != continueHeaders.end() && live.contains(header->second) ? header->second : 0u;
        };
        for (const auto& [label, indices] : blocks) {
            if (const auto header = backEdge(label)) {
                const auto branch = Make(spv::OpBranch, {header});
                if (indices.size() == 2u && instructions[indices.back()] == branch) continue;
                for (std::size_t index = 1; index < indices.size(); ++index) {
                    auto& instruction = instructions[indices[index]];
                    if (const auto result = Result(instruction)) removed.insert(result);
                    instruction.clear();
                }
                instructions[indices.back()] = branch;
                changed = true;
                continue;
            }
            if (!live.contains(label)) {
                if (indices.size() == 2u && Opcode(instructions[indices.back()]) == spv::OpUnreachable) continue;
                for (std::size_t index = 1; index < indices.size(); ++index) {
                    auto& instruction = instructions[indices[index]];
                    if (const auto result = Result(instruction)) removed.insert(result);
                    instruction.clear();
                }
                instructions[indices.back()] = Make(spv::OpUnreachable, {});
                changed = true;
                continue;
            }
            for (const auto index : indices) {
                auto& instruction = instructions[index];
                if (instruction.empty() || Opcode(instruction) != spv::OpPhi) continue;
                Instruction phi(instruction.begin(), instruction.begin() + 3);
                for (std::size_t operand = 3; operand + 1u < instruction.size(); operand += 2u) {
                    const auto parent = instruction[operand + 1u];
                    if (live.contains(parent) && std::ranges::find(edges.at(parent), label) != edges.at(parent).end()) phi.insert(phi.end(), {instruction[operand], parent});
                    else if (backEdge(parent) == label) phi.insert(phi.end(), {instruction[2], parent});
                }
                if (phi.size() == 3u) throw std::runtime_error("reachable prepared phi has no predecessor");
                if (phi == instruction && phi.size() != 5u) continue;
                phi[0] = (static_cast<std::uint32_t>(phi.size()) << 16u) | spv::OpPhi;
                instruction = phi.size() == 5u ? Make(spv::OpCopyObject, {phi[1], phi[2], phi[3]}) : std::move(phi);
                changed = true;
            }
        }
        controlFlowSettled = !changed && selectionProofsComplete;
        return changed;
    }

    IdSet referencedIds() const {
        IdSet referenced;
        referenced.Reset(bound);
        for (const auto& instruction : instructions) {
            if (instruction.empty()) continue;
            if (!visitIds(instruction, [&](std::size_t index) { referenced.insert(instruction[index]); })) {
                for (std::size_t index = 1; index < instruction.size(); ++index) {
                    if (instruction[index] < bound) referenced.insert(instruction[index]);
                }
            }
        }
        return referenced;
    }

    void removeUncalledFunctions() {
        std::map<std::uint32_t, std::pair<std::size_t, std::size_t>> functions;
        std::map<std::uint32_t, std::vector<std::uint32_t>> calls;
        std::vector<std::uint32_t> pending;
        IdSet globals;
        globals.Reset(bound);
        bool entryPoint = false;
        std::uint32_t current = 0;
        for (std::size_t index = 0; index < instructions.size(); ++index) {
            const auto& instruction = instructions[index];
            if (instruction.empty()) continue;
            const auto op = Opcode(instruction);
            if (op == spv::OpEntryPoint) {
                pending.push_back(instruction.at(2));
                entryPoint = true;
            }
            if (op == spv::OpVariable && current == 0u) globals.insert(instruction.at(2));
            if (op == spv::OpFunction) {
                current = instruction.at(2);
                functions[current].first = index;
            }
            if (op == spv::OpFunctionCall) calls[current].push_back(instruction.at(3));
            if (op == spv::OpFunctionEnd) functions.at(current).second = index;
            if (current == 0u) continue;
            bool usesGlobal = false;
            if (!visitIds(instruction, [&](std::size_t operand) { usesGlobal |= globals.contains(instruction[operand]); }) || usesGlobal) pending.push_back(current);
        }
        if (!entryPoint) return;
        std::set<std::uint32_t> called;
        while (!pending.empty()) {
            const auto id = pending.back();
            pending.pop_back();
            if (called.insert(id).second) pending.insert(pending.end(), calls[id].begin(), calls[id].end());
        }
        for (const auto& [id, range] : functions) {
            if (called.contains(id)) continue;
            for (auto index = range.first; index <= range.second; ++index) {
                auto& instruction = instructions[index];
                if (instruction.empty()) continue;
                bool hasResult = false;
                bool hasType = false;
                spv::HasResultAndType(Opcode(instruction), &hasResult, &hasType);
                if (hasResult) removed.insert(instruction.at(hasType ? 2u : 1u));
                instruction.clear();
            }
        }
    }

    void removeUnreachableBlocks() {
        const auto referenced = referencedIds();
        const auto next = [&](std::size_t index) {
            while (++index < instructions.size() && instructions[index].empty()) {}
            return index;
        };
        std::size_t previous = instructions.size();
        for (std::size_t index = 0; index < instructions.size(); ++index) {
            if (instructions[index].empty()) continue;
            const auto op = Opcode(instructions[index]);
            const auto following = next(index);
            const bool entry = previous < instructions.size() && (Opcode(instructions[previous]) == spv::OpFunction || Opcode(instructions[previous]) == spv::OpFunctionParameter);
            if (op == spv::OpLabel && !entry && following < instructions.size() && Opcode(instructions[following]) == spv::OpUnreachable && !referenced.contains(instructions[index].at(1))) {
                removed.insert(instructions[index].at(1));
                instructions[index].clear();
                instructions[following].clear();
                index = following;
                continue;
            }
            previous = index;
        }
    }

    bool mergeSinglePredecessorBlocks() {
        IdTable<std::vector<std::size_t>> blocks;
        blocks.Reset(bound);
        std::vector<std::uint32_t> blockOrder;
        IdSet entryBlocks;
        entryBlocks.Reset(bound);
        std::uint32_t currentBlock = 0;
        bool entry = false;
        for (std::size_t index = 0; index < instructions.size(); ++index) {
            const auto& instruction = instructions[index];
            if (instruction.empty()) continue;
            const auto op = Opcode(instruction);
            if (op == spv::OpFunction) entry = true;
            if (op == spv::OpFunctionEnd) currentBlock = 0;
            if (op == spv::OpLabel) {
                currentBlock = instruction.at(1);
                blockOrder.push_back(currentBlock);
                if (entry) entryBlocks.insert(currentBlock);
                entry = false;
            }
            if (currentBlock != 0u) blocks[currentBlock].push_back(index);
        }
        IdSet mergeHeaders;
        mergeHeaders.Reset(bound);
        IdSet loopHeaders;
        loopHeaders.Reset(bound);
        IdSet mergeTargets;
        mergeTargets.Reset(bound);
        IdSet continueTargets;
        continueTargets.Reset(bound);
        IdSet hasMultiInputPhi;
        hasMultiInputPhi.Reset(bound);
        IdTable<std::uint32_t> predCount;
        predCount.Reset(bound);
        std::vector<std::uint32_t> targets;
        for (const auto label : blockOrder) {
            const auto& indices = blocks.at(label);
            for (const auto index : indices) {
                const auto& instruction = instructions[index];
                const auto op = Opcode(instruction);
                if (op == spv::OpSelectionMerge) {
                    mergeHeaders.insert(label);
                    mergeTargets.insert(instruction.at(1));
                } else if (op == spv::OpLoopMerge) {
                    mergeHeaders.insert(label);
                    loopHeaders.insert(label);
                    mergeTargets.insert(instruction.at(1));
                    continueTargets.insert(instruction.at(2));
                } else if (op == spv::OpPhi && instruction.size() != 5u) {
                    hasMultiInputPhi.insert(label);
                }
            }
            targets.clear();
            appendBranchTargets(instructions[indices.back()], targets);
            for (const auto target : targets) ++predCount[target];
        }
        IdTable<std::uint32_t> mergedInto;
        mergedInto.Reset(bound);
        IdTable<std::vector<std::uint32_t>> absorbed;
        absorbed.Reset(bound);
        bool merged = false;
        for (const auto label : blockOrder) {
            if (mergedInto.contains(label)) continue;
            auto tail = label;
            while (true) {
                if (mergeHeaders.contains(tail) || continueTargets.contains(tail)) break;
                const auto& tailIndices = blocks.at(tail);
                const auto& terminal = instructions[tailIndices.back()];
                if (Opcode(terminal) != spv::OpBranch) break;
                const auto next = terminal.at(1);
                if (next == label || next == tail || !blocks.contains(next) || mergedInto.contains(next)) break;
                if (entryBlocks.contains(next) || loopHeaders.contains(next) || continueTargets.contains(next) || mergeTargets.contains(next) || hasMultiInputPhi.contains(next)) break;
                const auto* count = predCount.find(next);
                if (count == nullptr || *count != 1u) break;
                mergedInto.emplace(next, label);
                auto& chain = absorbed[label];
                chain.push_back(next);
                if (absorbed.contains(next)) {
                    for (const auto child : absorbed.at(next)) {
                        mergedInto[child] = label;
                        chain.push_back(child);
                    }
                    absorbed.erase(next);
                }
                tail = chain.back();
                merged = true;
            }
        }
        if (!merged) return false;
        std::vector<Instruction> rebuilt;
        rebuilt.reserve(instructions.size());
        std::uint32_t skipBlock = 0;
        for (std::size_t index = 0; index < instructions.size(); ++index) {
            auto& instruction = instructions[index];
            if (instruction.empty()) continue;
            const auto op = Opcode(instruction);
            if (op == spv::OpFunctionEnd) skipBlock = 0;
            if (op == spv::OpLabel) {
                const auto label = instruction.at(1);
                if (mergedInto.contains(label)) {
                    skipBlock = label;
                    removed.insert(label);
                    continue;
                }
                skipBlock = 0;
                if (absorbed.contains(label)) {
                    const auto& headIndices = blocks.at(label);
                    for (std::size_t i = 0; i + 1u < headIndices.size(); ++i) rebuilt.push_back(std::move(instructions[headIndices[i]]));
                    const auto& chain = absorbed.at(label);
                    for (std::size_t c = 0; c < chain.size(); ++c) {
                        const auto child = chain[c];
                        removed.insert(child);
                        const auto& childIndices = blocks.at(child);
                        const auto end = c + 1u < chain.size() ? childIndices.size() - 1u : childIndices.size();
                        for (std::size_t i = 1; i < end; ++i) {
                            auto& childInst = instructions[childIndices[i]];
                            if (Opcode(childInst) == spv::OpPhi) {
                                rebuilt.push_back(Make(spv::OpCopyObject, {childInst.at(1), childInst.at(2), childInst.at(3)}));
                            } else {
                                rebuilt.push_back(std::move(childInst));
                            }
                        }
                    }
                    skipBlock = label;
                    continue;
                }
            }
            if (skipBlock != 0u) continue;
            rebuilt.push_back(std::move(instruction));
        }
        for (auto& instruction : rebuilt) {
            if (instruction.empty()) continue;
            const auto op = Opcode(instruction);
            if (op == spv::OpPhi) {
                for (std::size_t operand = 4; operand < instruction.size(); operand += 2u) {
                    if (const auto* root = mergedInto.find(instruction[operand])) instruction[operand] = *root;
                }
            } else if (op == spv::OpSelectionMerge || op == spv::OpLoopMerge) {
                if (const auto* root = mergedInto.find(instruction.at(1))) instruction[1] = *root;
            }
        }
        instructions = std::move(rebuilt);
        return true;
    }

    void removeUnusedConstants() {
        const auto referenced = referencedIds();
        std::erase_if(constants, [&](const Instruction& constant) {
            const auto id = Result(constant);
            if (referenced.contains(id)) return false;
            removed.insert(id);
            return true;
        });
    }

    void orderPhis() {
        std::vector<Instruction> ordered;
        std::vector<Instruction> copies;
        bool prefix = false;
        for (auto& instruction : instructions) {
            if (instruction.empty()) continue;
            const auto op = Opcode(instruction);
            if (op == spv::OpLabel) prefix = true;
            else if (prefix && op == spv::OpCopyObject) {
                copies.push_back(std::move(instruction));
                continue;
            } else if (prefix && op != spv::OpPhi && op != spv::OpLine && op != spv::OpNoLine) {
                for (auto& copy : copies) ordered.push_back(std::move(copy));
                copies.clear();
                prefix = false;
            }
            ordered.push_back(std::move(instruction));
        }
        if (!copies.empty()) throw std::runtime_error("unterminated prepared phi block");
        instructions = std::move(ordered);
    }

    void shareConstants() {
        if (aliases.empty()) return;
        bool function = false;
        for (auto& instruction : instructions) {
            if (instruction.empty()) continue;
            const auto op = Opcode(instruction);
            if (op == spv::OpFunction) function = true;
            if (op == spv::OpFunctionEnd) function = false;
            if (!function) continue;
            visitInputs(instruction, [&](std::size_t index) {
                const auto* found = aliases.find(instruction[index]);
                if (found != nullptr) instruction[index] = *found;
            });
        }
    }

    IdTable<BlockScope> blockScopes() const {
        IdTable<BlockScope> scopes;
        scopes.Reset(bound);
        IdTable<std::uint32_t> headers;
        headers.Reset(bound);
        IdSet loopHeaders;
        loopHeaders.Reset(bound);
        IdSet placed;
        placed.Reset(bound);
        std::vector<std::uint32_t> order;
        std::vector<std::uint32_t> targets;
        for (const auto& instruction : instructions) {
            const auto op = Opcode(instruction);
            if (op == spv::OpLabel) {
                order.push_back(instruction.at(1));
                placed.insert(order.back());
                static_cast<void>(scopes[order.back()]);
            }
            if ((op == spv::OpSelectionMerge || op == spv::OpLoopMerge) && !placed.contains(instruction.at(1))) headers.emplace(instruction.at(1), order.back());
            if (op == spv::OpLoopMerge) loopHeaders.insert(order.back());
            targets.clear();
            appendBranchTargets(instruction, targets);
            for (const auto target : targets) {
                auto& scope = scopes[target];
                if (scope.lastPredecessor == order.back()) continue;
                scope.lastPredecessor = order.back();
                if (placed.contains(target)) {
                    ++scope.laterPredecessors;
                } else {
                    ++scope.earlierPredecessors;
                    scope.parent = order.back();
                }
            }
        }
        for (const auto label : order) {
            auto& scope = scopes.at(label);
            if (const auto* header = headers.find(label)) scope.parent = *header;
            else if (scope.earlierPredecessors != 1u || scope.laterPredecessors != (loopHeaders.contains(label) ? 1u : 0u)) scope.parent = 0u;
        }
        for (auto label = order.rbegin(); label != order.rend(); ++label) {
            const auto& scope = scopes.at(*label);
            if (scope.parent != 0u) scopes.at(scope.parent).size += scope.size;
        }
        std::size_t nextRoot = 0u;
        for (const auto label : order) {
            auto& scope = scopes.at(label);
            auto& next = scope.parent != 0u ? scopes.at(scope.parent).nextChild : nextRoot;
            scope.first = next;
            scope.nextChild = next + 1u;
            next += scope.size;
        }
        return scopes;
    }

    bool reuseValues() {
        struct Available {
            const Instruction* instruction;
            const BlockScope* scope;
        };
        constexpr std::size_t hashFactor = 0x9e3779b97f4a7c15ull;
        const auto scopes = blockScopes();
        std::unordered_map<std::size_t, Available> available;
        IdTable<std::uint32_t> reused;
        reused.Reset(bound);
        const BlockScope* scope = nullptr;
        for (auto& instruction : instructions) {
            if (instruction.empty()) continue;
            const auto op = Opcode(instruction);
            if (op == spv::OpFunctionEnd) scope = nullptr;
            if (op == spv::OpLabel) scope = scopes.find(instruction.at(1));
            if (scope == nullptr) continue;
            visitInputs(instruction, [&](std::size_t index) {
                if (const auto* earlier = reused.find(instruction[index])) instruction[index] = *earlier;
            });
            if (!ReusableValue(instruction, extInstImports) || decoratedResults.contains(instruction.at(2))) continue;
            std::size_t hash = instruction[0];
            for (std::size_t index = 1; index < instruction.size(); ++index) {
                if (index != 2u) hash = (hash ^ instruction[index]) * hashFactor;
            }
            const auto [entry, added] = available.try_emplace(hash, Available{&instruction, scope});
            if (added) continue;
            const auto& candidate = *entry->second.instruction;
            if (!entry->second.scope->Contains(*scope) || candidate[0] != instruction[0] || candidate[1] != instruction[1] || !std::equal(candidate.begin() + 3, candidate.end(), instruction.begin() + 3, instruction.end())) {
                entry->second = {&instruction, scope};
                continue;
            }
            const auto earlier = candidate[2];
            reused.emplace(instruction[2], earlier);
            instruction = Make(spv::OpCopyObject, {instruction[1], instruction[2], earlier});
        }
        return !reused.empty();
    }

    bool propagateCopies() {
        IdTable<std::uint32_t> copies;
        copies.Reset(bound);
        for (const auto& instruction : instructions) {
            if (Opcode(instruction) != spv::OpCopyObject || decoratedResults.contains(instruction.at(2))) continue;
            if (instruction.size() != 4u) throw std::runtime_error("invalid prepared copy instruction");
            copies.emplace(instruction[2], instruction[3]);
        }
        if (copies.empty()) return false;
        for (const auto& instruction : instructions) {
            if (instruction.empty()) continue;
            const auto op = Opcode(instruction);
            if (op == spv::OpName || op == spv::OpMemberName) continue;
            if (visitInputs(instruction, [](std::size_t) {})) continue;
            bool hasResult = false;
            bool hasType = false;
            spv::HasResultAndType(op, &hasResult, &hasType);
            const auto resultIndex = hasResult ? (hasType ? 2u : 1u) : 0u;
            for (std::size_t index = 1; index < instruction.size(); ++index) if (index != resultIndex) copies.erase(instruction[index]);
        }
        if (copies.empty()) return false;
        const auto resolve = [&](std::uint32_t id) {
            std::size_t count = 0;
            while (copies.contains(id)) {
                if (++count > copies.size()) throw std::runtime_error("cyclic prepared copy chain");
                id = copies.at(id);
            }
            return id;
        };
        bool function = false;
        for (auto& instruction : instructions) {
            if (instruction.empty()) continue;
            const auto op = Opcode(instruction);
            if (op == spv::OpFunction) function = true;
            if (op == spv::OpFunctionEnd) function = false;
            if (!function) continue;
            if (op == spv::OpCopyObject && copies.contains(instruction[2])) {
                removed.insert(instruction[2]);
                instruction.clear();
                continue;
            }
            visitInputs(instruction, [&](std::size_t index) { instruction[index] = resolve(instruction[index]); });
        }
        return true;
    }

    void removeDeadComputations() {
        IdTable<std::size_t> definitions;
        definitions.Reset(bound);
        std::vector<std::uint32_t> pending;
        bool function = false;
        for (std::size_t index = 0; index < instructions.size(); ++index) {
            const auto& instruction = instructions[index];
            if (instruction.empty()) continue;
            const auto op = Opcode(instruction);
            if (op == spv::OpFunction) function = true;
            if (op == spv::OpFunctionEnd) function = false;
            if (!function) {
                if (op == spv::OpDecorateId || op == spv::OpGroupDecorate || op == spv::OpGroupMemberDecorate) {
                    for (std::size_t operand = 1; operand < instruction.size(); ++operand) pending.push_back(instruction[operand]);
                }
                continue;
            }
            if (PureInstruction(instruction, extInstImports)) {
                definitions.emplace(Result(instruction), index);
                continue;
            }
            if (visitInputs(instruction, [&](std::size_t operand) { pending.push_back(instruction[operand]); })) continue;
            bool hasResult = false;
            bool hasType = false;
            spv::HasResultAndType(op, &hasResult, &hasType);
            const auto resultIndex = hasResult ? (hasType ? 2u : 1u) : 0u;
            for (std::size_t operand = 1; operand < instruction.size(); ++operand) if (operand != resultIndex) pending.push_back(instruction[operand]);
        }
        IdSet live;
        live.Reset(bound);
        while (!pending.empty()) {
            const auto id = pending.back();
            pending.pop_back();
            const auto* found = definitions.find(id);
            if (found == nullptr || !live.insert(id)) continue;
            const auto& instruction = instructions[*found];
            if (!visitInputs(instruction, [&](std::size_t operand) { pending.push_back(instruction[operand]); })) throw std::runtime_error("missing prepared pure instruction operands");
        }
        for (const auto& [id, index] : definitions) {
            if (live.contains(id)) continue;
            removed.insert(id);
            instructions[index].clear();
        }
    }

    std::vector<std::uint32_t> header;
    WordArena arena;
    std::vector<Instruction> instructions;
    std::vector<Instruction> constants;
    IdOnlyExtInstImports extInstImports;
    std::uint32_t bound = 0;
    std::size_t decidedBranches = 0;
    bool controlFlowSettled = false;
    IdTable<ScalarType> types;
    IdTable<std::uint32_t> values;
    IdTable<std::uint32_t> resultTypes;
    IdSet vectorTypes;
    IdSet removed;
    IdSet decoratedResults;
    IdTable<std::uint32_t> aliases;
    IdTable<std::vector<std::uint32_t>> composites;
    IdTable<std::uint32_t> privateTables;
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> canonical;
};

}

std::vector<std::uint32_t> StripUnusedInt64(std::span<const std::uint32_t> words) {
    if (words.size() < 5u || words[0] != spv::MagicNumber) return std::vector<std::uint32_t>(words.begin(), words.end());
    struct Instruction {
        std::size_t offset;
        std::size_t length;
        std::uint32_t opcode;
    };
    std::vector<Instruction> instructions;
    std::vector<std::uint32_t> types;
    for (std::size_t offset = 5u; offset < words.size();) {
        const auto length = static_cast<std::size_t>(words[offset] >> spv::WordCountShift);
        if (length == 0u || length > words.size() - offset) return std::vector<std::uint32_t>(words.begin(), words.end());
        const auto opcode = words[offset] & spv::OpCodeMask;
        instructions.push_back({offset, length, opcode});
        if (opcode == spv::OpTypeInt && length >= 4u && words[offset + 2u] == 64u) types.push_back(words[offset + 1u]);
        offset += length;
    }
    if (types.empty()) return std::vector<std::uint32_t>(words.begin(), words.end());
    bool signedType = false;
    for (const auto& instruction : instructions) {
        if (instruction.opcode == spv::OpTypeInt && instruction.length >= 4u && words[instruction.offset + 2u] == 64u && words[instruction.offset + 3u] == 1u) signedType = true;
    }
    if (!signedType) return std::vector<std::uint32_t>(words.begin(), words.end());
    const auto isType = [&](std::uint32_t id) { return std::find(types.begin(), types.end(), id) != types.end(); };
    const auto attached = [](std::uint32_t opcode) {
        return opcode == spv::OpName || opcode == spv::OpMemberName || opcode == spv::OpDecorate || opcode == spv::OpMemberDecorate || opcode == spv::OpDecorateId || opcode == spv::OpDecorateString || opcode == spv::OpGroupDecorate || opcode == spv::OpGroupMemberDecorate;
    };
    IdOnlyExtInstImports extInstImports;
    for (const auto& instruction : instructions) {
        if (instruction.opcode == spv::OpExtInstImport) extInstImports.Add(std::span<const std::uint32_t>(words.data() + instruction.offset, instruction.length));
    }
    const auto wideConstant = [&](const Instruction& instruction) { return instruction.opcode == spv::OpConstant && instruction.length == 5u && isType(words[instruction.offset + 1u]); };
    std::unordered_set<std::uint32_t> constantIds;
    for (const auto& instruction : instructions) {
        if (wideConstant(instruction)) constantIds.insert(words[instruction.offset + 2u]);
    }
    std::vector<std::uint32_t> used;
    std::unordered_set<std::uint32_t> usedConstants;
    for (const auto& instruction : instructions) {
        if (instruction.opcode == spv::OpTypeInt && instruction.length >= 4u && words[instruction.offset + 2u] == 64u) continue;
        if (wideConstant(instruction)) continue;
        if (instruction.opcode == spv::OpDecorateId || instruction.opcode == spv::OpGroupDecorate || instruction.opcode == spv::OpGroupMemberDecorate) {
            for (std::size_t index = 2u; index < instruction.length; ++index) {
                if (constantIds.contains(words[instruction.offset + index])) usedConstants.insert(words[instruction.offset + index]);
            }
        }
        if (attached(instruction.opcode)) continue;
        const auto operands = std::span<const std::uint32_t>(words.data() + instruction.offset, instruction.length);
        bool hasResult = false;
        bool hasType = false;
        spv::HasResultAndType(static_cast<spv::Op>(instruction.opcode), &hasResult, &hasType);
        const auto resultIndex = hasResult ? (hasType ? 2u : 1u) : 0u;
        const auto mark = [&](std::size_t index) {
            if (index == resultIndex) return;
            if (isType(operands[index])) used.push_back(operands[index]);
            if (constantIds.contains(operands[index])) usedConstants.insert(operands[index]);
        };
        if (hasType && instruction.length >= 2u) mark(1u);
        if (!VisitIdOperands(operands, 1u, extInstImports, mark)) return std::vector<std::uint32_t>(words.begin(), words.end());
    }
    for (const auto& instruction : instructions) {
        if (wideConstant(instruction) && usedConstants.contains(words[instruction.offset + 2u])) used.push_back(words[instruction.offset + 1u]);
    }
    const auto removeConstant = [&](std::uint32_t id) { return constantIds.contains(id) && !usedConstants.contains(id); };
    const auto removeType = [&](std::uint32_t id) { return isType(id) && std::find(used.begin(), used.end(), id) == used.end(); };
    bool removed = false;
    for (const auto id : types) removed |= removeType(id);
    if (!removed && usedConstants.size() == constantIds.size()) return std::vector<std::uint32_t>(words.begin(), words.end());
    bool remainingType = false;
    for (const auto& instruction : instructions) {
        if (instruction.opcode == spv::OpTypeInt && instruction.length >= 4u && words[instruction.offset + 2u] == 64u && !removeType(words[instruction.offset + 1u])) remainingType = true;
    }
    bool otherInt64Capability = false;
    for (const auto& instruction : instructions) {
        if (instruction.opcode != spv::OpCapability || instruction.length < 2u) continue;
        const auto capability = words[instruction.offset + 1u];
        if (capability == spv::CapabilityInt64Atomics || capability == spv::CapabilityInt64ImageEXT) otherInt64Capability = true;
    }
    std::vector<std::uint32_t> result(words.begin(), words.begin() + 5);
    result.reserve(words.size());
    for (const auto& instruction : instructions) {
        if (instruction.opcode == spv::OpTypeInt && instruction.length >= 4u && words[instruction.offset + 2u] == 64u && removeType(words[instruction.offset + 1u])) continue;
        if (wideConstant(instruction) && removeConstant(words[instruction.offset + 2u])) continue;
        if (attached(instruction.opcode) && instruction.length >= 2u && (removeType(words[instruction.offset + 1u]) || removeConstant(words[instruction.offset + 1u]))) continue;
        if (!remainingType && !otherInt64Capability && instruction.opcode == spv::OpCapability && instruction.length >= 2u && words[instruction.offset + 1u] == spv::CapabilityInt64) continue;
        result.insert(result.end(), words.begin() + static_cast<std::ptrdiff_t>(instruction.offset), words.begin() + static_cast<std::ptrdiff_t>(instruction.offset + instruction.length));
    }
    return result;
}

std::vector<std::uint32_t> SpecializeSpirv(std::span<const std::uint32_t> words) {
    return StripUnusedInt64(Specialization(words).Run());
}

std::vector<std::uint32_t> UseIncoherentReadOnlyLoads(std::span<const std::uint32_t> words) {
    if (words.empty()) return {};
    if (words.size() < 5u || words[0] != spv::MagicNumber) throw std::runtime_error("invalid SPIR-V header for incoherent read-only loads");
    std::vector<std::uint32_t> result(words.begin(), words.end());
    const auto bound = words[3];
    constexpr std::uint32_t none = UINT32_MAX;
    const auto checkId = [&](std::uint32_t id) {
        if (id >= bound) throw std::runtime_error("a SPIR-V id reaches its bound in incoherent read-only loads");
        return id;
    };
    struct Block {
        std::uint32_t function = none;
        std::vector<std::uint32_t> successors;
        std::vector<std::uint32_t> callees;
        std::uint32_t merge = none;
        bool writes = false;
        bool coherentLoads = false;
    };
    std::vector<std::uint32_t> typeOf(bound, 0u);
    std::vector<std::uint32_t> pointerClass(bound, none);
    std::vector<std::uint32_t> imageDim(bound, none);
    std::vector<std::uint32_t> descriptorSet(bound, none);
    std::vector<std::uint32_t> binding(bound, none);
    std::vector<bool> coherent(bound, false);
    std::vector<bool> boolType(bound, false);
    std::vector<std::uint32_t> intWidth(bound, 0u);
    std::vector<std::int8_t> known(bound, -1);
    std::vector<bool> pastEveryBuffer(bound, false);
    std::vector<bool> discardsStores(bound, false);
    std::vector<std::uint32_t> derivedFrom(bound, none);
    std::vector<std::uint32_t> storageBuffers;
    std::map<std::uint32_t, Block> blocks;
    std::map<std::uint32_t, std::uint32_t> functionEntry;
    std::vector<std::size_t> chains;
    std::vector<std::size_t> loads;
    std::uint32_t entryFunction = none;
    std::uint32_t function = none;
    std::uint32_t label = none;
    bool abandon = false;
    const auto derived = [&](std::uint32_t id) { return id < bound && derivedFrom[id] != none; };
    const auto bufferPointer = [&](std::uint32_t pointer) {
        const auto storage = pointer < bound ? pointerClass[typeOf[pointer]] : none;
        return storage == spv::StorageClassStorageBuffer || storage == spv::StorageClassPhysicalStorageBuffer || storage == spv::StorageClassImage;
    };
    const auto value = [&](std::uint32_t id) { return id < bound ? known[id] : std::int8_t{-1}; };
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = SpirvInstructions::InstructionWordCount(words, cursor);
        const auto op = static_cast<spv::Op>(words[cursor] & 0xffffu);
        const auto operand = [&](std::uint32_t index) {
            if (index >= count) throw std::runtime_error("truncated SPIR-V instruction in incoherent read-only loads");
            return words[cursor + index];
        };
        bool hasResult = false;
        bool hasType = false;
        spv::HasResultAndType(op, &hasResult, &hasType);
        if (hasResult && hasType) typeOf[checkId(operand(2u))] = operand(1u);
        const auto atomicPointer = [&]() -> std::optional<std::uint32_t> {
            switch (op) {
            case spv::OpAtomicStore:
            case spv::OpAtomicFlagClear: return operand(1u);
            case spv::OpAtomicLoad:
            case spv::OpAtomicExchange:
            case spv::OpAtomicCompareExchange:
            case spv::OpAtomicCompareExchangeWeak:
            case spv::OpAtomicIIncrement:
            case spv::OpAtomicIDecrement:
            case spv::OpAtomicIAdd:
            case spv::OpAtomicISub:
            case spv::OpAtomicSMin:
            case spv::OpAtomicUMin:
            case spv::OpAtomicSMax:
            case spv::OpAtomicUMax:
            case spv::OpAtomicAnd:
            case spv::OpAtomicOr:
            case spv::OpAtomicXor:
            case spv::OpAtomicFlagTestAndSet:
            case spv::OpAtomicFAddEXT:
            case spv::OpAtomicFMinEXT:
            case spv::OpAtomicFMaxEXT: return operand(3u);
            default: return std::nullopt;
            }
        }();
        switch (op) {
        case spv::OpCapability:
            if (operand(1u) == spv::CapabilityVariablePointers || operand(1u) == spv::CapabilityVariablePointersStorageBuffer) abandon = true;
            break;
        case spv::OpEntryPoint:
            if (entryFunction != none) abandon = true;
            entryFunction = operand(2u);
            break;
        case spv::OpDecorate:
            if (operand(2u) == spv::DecorationCoherent) coherent[checkId(operand(1u))] = true;
            if (operand(2u) == spv::DecorationDescriptorSet) descriptorSet[checkId(operand(1u))] = operand(3u);
            if (operand(2u) == spv::DecorationBinding) binding[checkId(operand(1u))] = operand(3u);
            break;
        case spv::OpTypeBool: boolType[checkId(operand(1u))] = true; break;
        case spv::OpTypeInt: intWidth[checkId(operand(1u))] = operand(2u); break;
        case spv::OpTypePointer: pointerClass[checkId(operand(1u))] = operand(2u); break;
        case spv::OpTypeImage: imageDim[checkId(operand(1u))] = operand(3u); break;
        case spv::OpConstantTrue: known[checkId(operand(2u))] = 1; break;
        case spv::OpConstantFalse: known[checkId(operand(2u))] = 0; break;
        case spv::OpConstant: pastEveryBuffer[checkId(operand(2u))] = intWidth[checkId(operand(1u))] == 32u && operand(3u) == UINT32_MAX; break;
        case spv::OpVariable:
            if (function == none && operand(3u) == spv::StorageClassStorageBuffer) storageBuffers.push_back(operand(2u));
            break;
        case spv::OpFunction:
            function = operand(2u);
            break;
        case spv::OpFunctionEnd:
            function = none;
            label = none;
            break;
        case spv::OpLabel:
            label = checkId(operand(1u));
            blocks[label].function = function;
            functionEntry.try_emplace(function, label);
            break;
        case spv::OpLoopMerge:
            blocks[label].merge = operand(1u);
            break;
        case spv::OpBranch:
            blocks[label].successors.push_back(operand(1u));
            break;
        case spv::OpBranchConditional:
            if (value(operand(1u)) != 0) blocks[label].successors.push_back(operand(2u));
            if (value(operand(1u)) != 1) blocks[label].successors.push_back(operand(3u));
            break;
        case spv::OpSwitch: {
            const auto literalWords = intWidth[typeOf[checkId(operand(1u))]] > 32u ? 2u : 1u;
            blocks[label].successors.push_back(operand(2u));
            for (auto index = 3u + literalWords; index < count; index += literalWords + 1u) blocks[label].successors.push_back(operand(index));
            break;
        }
        case spv::OpLogicalAnd:
            known[checkId(operand(2u))] = value(operand(3u)) == 0 || value(operand(4u)) == 0 ? 0 : value(operand(3u)) == 1 && value(operand(4u)) == 1 ? 1 : -1;
            break;
        case spv::OpLogicalOr:
            known[checkId(operand(2u))] = value(operand(3u)) == 1 || value(operand(4u)) == 1 ? 1 : value(operand(3u)) == 0 && value(operand(4u)) == 0 ? 0 : -1;
            break;
        case spv::OpLogicalNot:
            known[checkId(operand(2u))] = value(operand(3u)) < 0 ? -1 : static_cast<std::int8_t>(1 - value(operand(3u)));
            break;
        case spv::OpLogicalEqual:
        case spv::OpLogicalNotEqual:
            if (value(operand(3u)) >= 0 && value(operand(4u)) >= 0) known[checkId(operand(2u))] = (value(operand(3u)) == value(operand(4u))) == (op == spv::OpLogicalEqual) ? 1 : 0;
            break;
        case spv::OpSelect:
            if (boolType[checkId(operand(1u))]) {
                const auto chosen = value(operand(3u));
                known[checkId(operand(2u))] = chosen == 1 ? value(operand(4u)) : chosen == 0 ? value(operand(5u)) : value(operand(4u)) == value(operand(5u)) ? value(operand(4u)) : std::int8_t{-1};
            } else {
                const auto chosen = value(operand(3u));
                pastEveryBuffer[checkId(operand(2u))] = (chosen == 0 || pastEveryBuffer[checkId(operand(4u))]) && (chosen == 1 || pastEveryBuffer[checkId(operand(5u))]);
            }
            if (derived(operand(4u)) || derived(operand(5u))) abandon = true;
            break;
        case spv::OpAccessChain:
        case spv::OpInBoundsAccessChain:
        case spv::OpPtrAccessChain:
        case spv::OpInBoundsPtrAccessChain:
            discardsStores[checkId(operand(2u))] = op == spv::OpAccessChain && count > 4u && pointerClass[checkId(operand(1u))] == spv::StorageClassStorageBuffer && pastEveryBuffer[checkId(operand(count - 1u))];
            if (derived(operand(3u))) derivedFrom[checkId(operand(2u))] = derivedFrom[operand(3u)];
            else if (std::ranges::find(storageBuffers, operand(3u)) != storageBuffers.end()) {
                derivedFrom[checkId(operand(2u))] = operand(3u);
                chains.push_back(cursor);
            }
            break;
        case spv::OpCopyObject:
            if (derived(operand(3u))) derivedFrom[checkId(operand(2u))] = derivedFrom[operand(3u)];
            break;
        case spv::OpPhi:
            for (std::uint32_t index = 3u; index < count; index += 2u) abandon = abandon || derived(operand(index));
            break;
        case spv::OpFunctionCall:
            blocks[label].callees.push_back(operand(3u));
            for (std::uint32_t index = 4u; index < count; ++index) abandon = abandon || derived(operand(index)) || std::ranges::find(storageBuffers, operand(index)) != storageBuffers.end();
            break;
        case spv::OpLoad:
            if (derived(operand(3u))) {
                loads.push_back(cursor);
                blocks[label].coherentLoads = blocks[label].coherentLoads || coherent[derivedFrom[operand(3u)]];
            }
            break;
        case spv::OpStore:
            if (bufferPointer(operand(1u)) && !discardsStores[operand(1u)]) blocks[label].writes = true;
            break;
        case spv::OpCopyMemory:
        case spv::OpCopyMemorySized:
            if (bufferPointer(operand(1u))) blocks[label].writes = true;
            break;
        case spv::OpImageWrite:
            if (imageDim[typeOf[checkId(operand(1u))]] == spv::DimBuffer) blocks[label].writes = true;
            break;
        default:
            break;
        }
        if (atomicPointer) {
            if (derived(*atomicPointer)) abandon = true;
            if (op != spv::OpAtomicLoad && bufferPointer(*atomicPointer)) blocks[label].writes = true;
        }
        cursor += count;
    }
    std::map<std::uint32_t, std::uint32_t> partners;
    for (const auto variable : storageBuffers) {
        if (!coherent[variable]) continue;
        for (const auto plain : storageBuffers) {
            if (!coherent[plain] && typeOf[plain] == typeOf[variable] && descriptorSet[plain] == descriptorSet[variable] && binding[plain] == binding[variable] && binding[plain] != none) partners.emplace(variable, plain);
        }
    }
    if (abandon || partners.empty() || entryFunction == none || !functionEntry.contains(entryFunction)) return result;
    std::set<std::uint32_t> reachable;
    std::vector<std::uint32_t> pending{functionEntry.at(entryFunction)};
    while (!pending.empty()) {
        const auto block = pending.back();
        pending.pop_back();
        if (!reachable.insert(block).second) continue;
        const auto& info = blocks.at(block);
        for (const auto successor : info.successors) pending.push_back(successor);
        for (const auto callee : info.callees) {
            if (const auto found = functionEntry.find(callee); found != functionEntry.end()) pending.push_back(found->second);
        }
    }
    std::set<std::uint32_t> inLoop;
    for (const auto header : reachable) {
        const auto merge = blocks.at(header).merge;
        if (merge == none) continue;
        std::set<std::uint32_t> visited;
        std::vector<std::uint32_t> body{header};
        while (!body.empty()) {
            const auto block = body.back();
            body.pop_back();
            if (block == merge || !reachable.contains(block) || !visited.insert(block).second) continue;
            inLoop.insert(block);
            for (const auto successor : blocks.at(block).successors) body.push_back(successor);
        }
    }
    std::set<std::uint32_t> loopFunctions;
    std::vector<std::uint32_t> called;
    for (const auto block : inLoop) {
        for (const auto callee : blocks.at(block).callees) called.push_back(callee);
    }
    while (!called.empty()) {
        const auto callee = called.back();
        called.pop_back();
        if (!loopFunctions.insert(callee).second) continue;
        for (const auto block : reachable) {
            if (blocks.at(block).function != callee) continue;
            for (const auto next : blocks.at(block).callees) called.push_back(next);
        }
    }
    bool coherentLoads = false;
    for (const auto block : reachable) {
        const auto& info = blocks.at(block);
        if (info.writes) return result;
        if (!info.coherentLoads) continue;
        if (inLoop.contains(block) || loopFunctions.contains(info.function)) return result;
        coherentLoads = true;
    }
    if (!coherentLoads) return result;
    for (const auto at : chains) {
        if (const auto found = partners.find(result[at + 3u]); found != partners.end()) result[at + 3u] = found->second;
    }
    for (const auto at : loads) {
        const auto count = result[at] >> 16u;
        if (count > 4u && partners.contains(derivedFrom[result[at + 3u]])) result[at + 4u] &= ~static_cast<std::uint32_t>(spv::MemoryAccessVolatileMask);
    }
    return result;
}

std::vector<std::uint32_t> NormalizeSpirvConstants(std::span<const std::uint32_t> words) {
    if (words.size() < 5u || words[0] != spv::MagicNumber) throw std::runtime_error("invalid specialized SPIR-V header");
    const auto bound = words[3];
    constexpr std::uint32_t none = UINT32_MAX;
    struct Line {
        std::size_t at;
        std::uint32_t count;
        spv::Op op;
        bool function;
        std::size_t result;
    };
    std::vector<Line> lines;
    IdOnlyExtInstImports extInstImports;
    std::vector<std::uint32_t> resultTypes(bound, 0u);
    std::vector<std::uint32_t> intWidths(bound, 0u);
    std::vector<bool> decorated(bound, false);
    const auto checkId = [&](std::uint32_t id) {
        if (id >= bound) throw std::runtime_error("a specialized SPIR-V id reaches its bound");
        return id;
    };
    bool function = false;
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = words[cursor] >> 16u;
        const auto op = static_cast<spv::Op>(words[cursor] & 0xffffu);
        if (count == 0u || count > words.size() - cursor) throw std::runtime_error("truncated specialized SPIR-V instruction");
        if (op == spv::OpFunction) function = true;
        bool hasResult = false;
        bool hasType = false;
        spv::HasResultAndType(op, &hasResult, &hasType);
        const std::size_t result = hasResult ? (hasType ? 2u : 1u) : 0u;
        if (result != 0u && result >= count) throw std::runtime_error("truncated specialized SPIR-V instruction");
        if ((op == spv::OpName || op == spv::OpMemberName || op == spv::OpDecorate || op == spv::OpDecorateId || op == spv::OpDecorateString) && count < 2u) throw std::runtime_error("truncated specialized SPIR-V instruction");
        lines.push_back({cursor, count, op, function, result});
        if (result != 0u) checkId(words[cursor + result]);
        if (op == spv::OpExtInstImport) extInstImports.Add(words.subspan(cursor, count));
        if (hasResult && hasType) resultTypes[words[cursor + 2u]] = words[cursor + 1u];
        if (op == spv::OpTypeInt && count >= 3u) intWidths[checkId(words[cursor + 1u])] = words[cursor + 2u];
        if (op == spv::OpDecorate || op == spv::OpDecorateId || op == spv::OpDecorateString) decorated[checkId(words[cursor + 1u])] = true;
        if (op == spv::OpGroupDecorate) for (std::uint32_t index = 2u; index < count; ++index) decorated[checkId(words[cursor + index])] = true;
        if (op == spv::OpFunctionEnd) function = false;
        cursor += count;
    }
    const auto visit = [&](const Line& line, const auto& use) {
        const std::span<const std::uint32_t> instruction(words.data() + line.at, line.count);
        std::uint32_t switchLiteralWords = 1u;
        if (line.op == spv::OpSwitch) {
            if (line.count < 3u) return false;
            const auto width = intWidths[checkId(resultTypes[checkId(instruction[1])])];
            if (width == 64u) switchLiteralWords = 2u;
            else if (width != 8u && width != 16u && width != 32u) return false;
        }
        return VisitIdOperands(instruction, switchLiteralWords, extInstImports, [&](std::size_t index) {
            if (index != line.result) use(line.at + index);
        });
    };
    const auto removable = [](spv::Op op) {
        return op == spv::OpConstant || op == spv::OpConstantTrue || op == spv::OpConstantFalse || op == spv::OpConstantNull || op == spv::OpConstantComposite;
    };
    std::vector<std::uint32_t> uses(bound, 0u);
    std::vector<std::uint32_t> definitions(bound, none);
    for (std::size_t index = 0; index < lines.size(); ++index) {
        const auto& line = lines[index];
        if (!visit(line, [&](std::size_t at) { ++uses[checkId(words[at])]; })) return {words.begin(), words.end()};
        if (!line.function && removable(line.op)) definitions[words[line.at + line.result]] = static_cast<std::uint32_t>(index);
    }
    std::vector<bool> dropped(lines.size(), false);
    std::vector<std::uint32_t> dead;
    const auto unused = [&](std::uint32_t id) {
        return uses[id] == 0u && definitions[id] != none && !decorated[id] && !dropped[definitions[id]];
    };
    for (std::uint32_t id = 0; id < bound; ++id) {
        if (unused(id)) dead.push_back(id);
    }
    while (!dead.empty()) {
        const auto id = dead.back();
        dead.pop_back();
        if (!unused(id)) continue;
        dropped[definitions[id]] = true;
        visit(lines[definitions[id]], [&](std::size_t at) {
            const auto operand = words[at];
            if (--uses[operand] == 0u && unused(operand)) dead.push_back(operand);
        });
    }
    std::vector<bool> pinned(bound, false);
    std::vector<bool> usedInFunctions(bound, false);
    for (std::size_t index = 0; index < lines.size(); ++index) {
        const auto& line = lines[index];
        if (dropped[index]) continue;
        visit(line, [&](std::size_t at) {
            if (line.function) usedInFunctions[words[at]] = true;
            else pinned[words[at]] = true;
        });
    }
    const auto scalar = [](spv::Op op) {
        return op == spv::OpConstant || op == spv::OpConstantTrue || op == spv::OpConstantFalse;
    };
    const auto keyOf = [&](const Line& line) {
        std::vector<std::uint32_t> key{words[line.at + 1u], static_cast<std::uint32_t>(line.op)};
        key.insert(key.end(), words.begin() + static_cast<std::ptrdiff_t>(line.at + 3u), words.begin() + static_cast<std::ptrdiff_t>(line.at + line.count));
        return key;
    };
    std::map<std::vector<std::uint32_t>, std::uint32_t> canonical;
    for (std::size_t index = 0; index < lines.size(); ++index) {
        const auto& line = lines[index];
        if (dropped[index] || line.function || !scalar(line.op)) continue;
        const auto id = words[line.at + line.result];
        if (decorated[id] || !pinned[id]) continue;
        const auto [found, created] = canonical.emplace(keyOf(line), id);
        if (!created) found->second = std::min(found->second, id);
    }
    std::vector<bool> moved(lines.size(), false);
    std::vector<std::pair<std::uint32_t, std::vector<std::uint32_t>>> remapped;
    std::map<std::vector<std::uint32_t>, std::uint32_t> allocated;
    for (std::size_t index = 0; index < lines.size(); ++index) {
        const auto& line = lines[index];
        if (dropped[index] || line.function || !scalar(line.op)) continue;
        const auto id = words[line.at + line.result];
        if (decorated[id] || !usedInFunctions[id]) continue;
        auto key = keyOf(line);
        if (!canonical.contains(key)) allocated.emplace(key, 0u);
        remapped.emplace_back(id, std::move(key));
        moved[index] = !pinned[id];
    }
    std::vector<bool> occupied(bound, false);
    for (std::size_t index = 0; index < lines.size(); ++index) {
        const auto& line = lines[index];
        if (dropped[index]) continue;
        if (!moved[index] && line.result != 0u) occupied[words[line.at + line.result]] = true;
    }
    std::uint32_t free = 1u;
    for (auto& [key, id] : allocated) {
        while (free < bound && occupied[free]) ++free;
        if (free >= bound) throw std::runtime_error("normalized specialized SPIR-V has no free id for a constant");
        id = free++;
        canonical.emplace(key, id);
    }
    std::vector<std::uint32_t> remap(bound, 0u);
    for (const auto& [id, key] : remapped) {
        if (const auto target = canonical.at(key); target != id) remap[id] = target;
    }
    std::vector<bool> gone(bound, false);
    for (std::size_t index = 0; index < lines.size(); ++index) {
        if (dropped[index] || moved[index]) gone[words[lines[index].at + lines[index].result]] = true;
    }
    std::vector<std::uint32_t> normalized(words.begin(), words.begin() + 5);
    normalized.reserve(words.size());
    std::uint32_t highest = 0u;
    bool inserted = false;
    for (std::size_t index = 0; index < lines.size(); ++index) {
        const auto& line = lines[index];
        if (dropped[index] || moved[index]) continue;
        if ((line.op == spv::OpName || line.op == spv::OpMemberName) && gone[checkId(words[line.at + 1u])]) continue;
        if (!inserted && line.op == spv::OpFunction) {
            for (const auto& [key, id] : allocated) {
                normalized.push_back((static_cast<std::uint32_t>(key.size() + 1u) << 16u) | key[1]);
                normalized.push_back(key[0]);
                normalized.push_back(id);
                normalized.insert(normalized.end(), key.begin() + 2, key.end());
                highest = std::max(highest, id);
            }
            inserted = true;
        }
        if (line.result != 0u) highest = std::max(highest, words[line.at + line.result]);
        const auto start = normalized.size();
        normalized.insert(normalized.end(), words.begin() + static_cast<std::ptrdiff_t>(line.at), words.begin() + static_cast<std::ptrdiff_t>(line.at + line.count));
        if (line.function) visit(line, [&](std::size_t at) {
            if (remap[words[at]] != 0u) normalized[start + (at - line.at)] = remap[words[at]];
        });
    }
    if (!inserted && !allocated.empty()) throw std::runtime_error("specialized SPIR-V uses constants outside a function");
    normalized[3] = highest + 1u;
    return normalized;
}

}
