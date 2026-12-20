#define SPV_ENABLE_UTILITY_CODE
#include <spirv/unified1/spirv.hpp>
#undef SPV_ENABLE_UTILITY_CODE
#include "SpirvBackend/SpirvSpecialization.hpp"
#include "SpirvInstructionOperands.hpp"
#include <algorithm>
#include <array>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <type_traits>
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

bool PureInstruction(const Instruction& instruction) {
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
    case spv::OpLoad:
        return instruction.size() == 4u || (instruction.size() == 5u && instruction[4] == spv::MemoryAccessMaskNone);
    default:
        return false;
    }
}

template<typename TVisitor>
bool VisitInputs(const Instruction& instruction, const TVisitor& visit) {
    std::size_t first = 3u;
    std::size_t end = instruction.size();
    switch (Opcode(instruction)) {
    case spv::OpVectorShuffle:
    case spv::OpCompositeInsert:
        end = 5u;
        break;
    case spv::OpCompositeExtract:
    case spv::OpGenericCastToPtrExplicit:
    case spv::OpArrayLength:
        end = 4u;
        break;
    case spv::OpLoad:
        if (instruction.size() > 5u) return false;
        end = 4u;
        break;
    case spv::OpStore:
        if (instruction.size() > 4u) return false;
        first = 1u;
        end = 3u;
        break;
    case spv::OpBranch:
    case spv::OpReturnValue:
        first = 1u;
        end = 2u;
        break;
    case spv::OpBranchConditional:
        first = 1u;
        end = 4u;
        break;
    case spv::OpSelectionMerge:
        first = 1u;
        end = 2u;
        break;
    case spv::OpLoopMerge:
        first = 1u;
        end = 3u;
        break;
    case spv::OpFunctionCall:
        break;
    case spv::OpReturn:
    case spv::OpUnreachable:
    case spv::OpKill:
    case spv::OpLabel:
    case spv::OpFunction:
    case spv::OpFunctionEnd:
    case spv::OpFunctionParameter:
    case spv::OpLine:
    case spv::OpNoLine:
        return true;
    default:
        if (!PureInstruction(instruction)) return false;
        break;
    }
    if (end > instruction.size()) throw std::runtime_error("truncated prepared instruction operands");
    for (auto index = first; index < end; ++index) visit(index);
    return true;
}

struct ScalarType {
    std::uint32_t width;
    bool boolean;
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
            if (op == spv::OpTypeInt) types.emplace(instruction.at(1), ScalarType{instruction.at(2), false});
            if (op == spv::OpTypeVector) vectorTypes.insert(instruction.at(1));
            if (op == spv::OpConstant && types.contains(instruction.at(1)) && types.at(instruction[1]).width <= 32u) values.emplace(instruction.at(2), instruction.at(3));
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
            std::uint32_t switchLiteralWords = 1u;
            if (op == spv::OpSwitch && instruction.size() > 1u) {
                const auto* selectorType = resultTypes.find(instruction[1]);
                if (selectorType != nullptr && types.contains(*selectorType) && types.at(*selectorType).width == 64u) switchLiteralWords = 2u;
            }
            const auto escape = [&](std::size_t index) {
                privateTables.erase(instruction[index]);
                if (const auto* table = tablePointers.find(instruction[index])) privateTables.erase(*table);
            };
            if (!VisitIdOperands(instruction, switchLiteralWords, extInstImports, escape)) {
                for (std::size_t index = 1; index < instruction.size(); ++index) escape(index);
            }
        }
    }

    std::vector<std::uint32_t> Run() {
        bool changed = true;
        while (changed) {
            changed = fold();
            changed |= prune();
            changed |= propagateCopies();
        }
        shareConstants();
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
            if (equals(left, 0u)) return kept(3u);
            if (equals(right, 0u)) return kept(4u);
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
        IdTable<std::pair<std::uint32_t, std::uint32_t>> extracts;
        extracts.Reset(bound);
        IdTable<std::uint32_t> bitcasts;
        bitcasts.Reset(bound);
        std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> blockBitcasts;
        std::map<std::array<std::uint32_t, 4>, std::uint32_t> blockNanTests;
        IdTable<std::pair<std::uint32_t, std::uint32_t>> constPointers;
        constPointers.Reset(bound);
        for (auto& instruction : instructions) {
            if (instruction.empty()) continue;
            auto op = Opcode(instruction);
            if (op == spv::OpFunction || op == spv::OpLabel) {
                blockBitcasts.clear();
                blockNanTests.clear();
            }
            if (op == spv::OpFunction) function = true;
            if (op == spv::OpFunctionEnd) function = false;
            if (!function) continue;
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
                if (const auto left = value(instruction[3]); left && *left != 0u) {
                    instruction = Make(spv::OpCopyObject, {instruction[1], instruction[2], instruction[4]});
                    changed = true;
                } else if (const auto right = value(instruction[4]); right && *right != 0u) {
                    instruction = Make(spv::OpCopyObject, {instruction[1], instruction[2], instruction[3]});
                    changed = true;
                }
            }
            if (op == spv::OpLogicalOr && instruction.size() == 5u) {
                if (const auto left = value(instruction[3]); left && *left == 0u) {
                    instruction = Make(spv::OpCopyObject, {instruction[1], instruction[2], instruction[4]});
                    changed = true;
                } else if (const auto right = value(instruction[4]); right && *right == 0u) {
                    instruction = Make(spv::OpCopyObject, {instruction[1], instruction[2], instruction[3]});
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
                    const auto [found, inserted] = decoratedResults.contains(instruction[2])
                        ? std::pair{blockBitcasts.end(), true}
                        : blockBitcasts.try_emplace(std::pair{instruction[1], instruction[3]}, instruction[2]);
                    if (inserted) {
                        bitcasts.emplace(instruction[2], instruction[3]);
                    } else {
                        instruction = Make(spv::OpCopyObject, {instruction[1], instruction[2], found->second});
                        changed = true;
                    }
                }
            }
            const bool nanTest = (op == spv::OpIsNan && instruction.size() == 4u) || (op == spv::OpFUnordNotEqual && instruction.size() == 5u && instruction[3] == instruction[4]);
            const bool nanBits = instruction.size() == 5u && ((op == spv::OpBitwiseAnd && value(instruction[4]) == 0x7fffffffu) || (op == spv::OpUGreaterThan && value(instruction[4]) == 0x7f800000u));
            const bool nanSelect = op == spv::OpSelect && instruction.size() == 6u && value(instruction[5]) == 0xffc00000u;
            if ((nanTest || nanBits || nanSelect) && !decoratedResults.contains(instruction[2])) {
                const auto [found, inserted] = blockNanTests.try_emplace(std::array<std::uint32_t, 4>{op, instruction[1], instruction[3], nanSelect ? instruction[4] : 0u}, instruction[2]);
                if (!inserted) {
                    instruction = Make(spv::OpCopyObject, {instruction[1], instruction[2], found->second});
                    changed = true;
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
            const auto bits = type.width == 32u ? *result : *result & ((1u << type.width) - 1u);
            values[instruction[2]] = bits;
            const auto [existing, created] = canonical.emplace(std::pair{instruction[1], bits}, instruction[2]);
            if (!created) aliases.emplace(instruction[2], existing->second);
            constants.push_back(type.boolean ? Make(bits != 0u ? spv::OpConstantTrue : spv::OpConstantFalse, {instruction[1], instruction[2]}) : Make(spv::OpConstant, {instruction[1], instruction[2], bits}));
            instruction.clear();
            changed = true;
        }
        return changed;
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
        const auto linearSelection = [&](std::uint32_t target, std::uint32_t merge) {
            std::set<std::uint32_t> visited;
            while (target != merge) {
                if (!visited.insert(target).second) return false;
                const auto& indices = blocks.at(target);
                for (const auto index : indices) {
                    const auto op = Opcode(instructions[index]);
                    if (op == spv::OpSelectionMerge || op == spv::OpLoopMerge) return false;
                }
                const auto& terminal = instructions[indices.back()];
                const auto op = Opcode(terminal);
                if (op == spv::OpBranchConditional || op == spv::OpSwitch) return false;
                if (op != spv::OpBranch) return true;
                target = terminal.at(1);
            }
            return true;
        };
        IdSet loopHeaders;
        loopHeaders.Reset(bound);
        std::map<std::uint32_t, std::uint32_t> continueHeaders;
        for (const auto& [label, indices] : blocks) {
            for (const auto index : indices) {
                if (Opcode(instructions[index]) != spv::OpLoopMerge) continue;
                loopHeaders.insert(label);
                continueHeaders.emplace(instructions[index].at(2), label);
            }
        }
        IdTable<std::vector<std::uint32_t>> edges;
        edges.Reset(bound);
        for (const auto& [label, indices] : blocks) {
            auto& terminal = instructions[indices.back()];
            auto op = Opcode(terminal);
            std::uint32_t target = 0;
            bool loop = false;
            for (const auto index : indices) loop |= Opcode(instructions[index]) == spv::OpLoopMerge;
            if (!loop && op == spv::OpBranchConditional) {
                if (const auto condition = value(terminal.at(1)); condition.has_value() && !loopHeaders.contains(terminal.at(*condition != 0u ? 3u : 2u))) target = terminal.at(*condition != 0u ? 2u : 3u);
            } else if (!loop && op == spv::OpSwitch) {
                if (const auto selector = value(terminal.at(1))) {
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
                    retainMerge = !linearSelection(target, instruction.at(1));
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
            auto& successors = edges[label];
            if (op == spv::OpBranch) successors.push_back(terminal.at(1));
            else if (op == spv::OpBranchConditional) successors = {terminal.at(2), terminal.at(3)};
            else if (op == spv::OpSwitch) {
                successors.push_back(terminal.at(2));
                const auto* selectorType = resultTypes.find(terminal.at(1));
                const auto stride = selectorType != nullptr && types.contains(*selectorType) && types.at(*selectorType).width == 64u ? 3u : 2u;
                for (std::size_t index = 3; index + stride <= terminal.size(); index += stride) successors.push_back(terminal[index + stride - 1u]);
            }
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
        return changed;
    }

    IdSet referencedIds() const {
        IdSet referenced;
        referenced.Reset(bound);
        for (const auto& instruction : instructions) {
            if (instruction.empty()) continue;
            std::uint32_t switchLiteralWords = 1u;
            if (Opcode(instruction) == spv::OpSwitch && instruction.size() > 1u) {
                const auto* selectorType = resultTypes.find(instruction[1]);
                if (selectorType != nullptr && types.contains(*selectorType) && types.at(*selectorType).width == 64u) switchLiteralWords = 2u;
            }
            if (!VisitIdOperands(instruction, switchLiteralWords, extInstImports, [&](std::size_t index) { referenced.insert(instruction[index]); })) {
                for (std::size_t index = 1; index < instruction.size(); ++index) {
                    if (instruction[index] < bound) referenced.insert(instruction[index]);
                }
            }
        }
        return referenced;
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
            VisitInputs(instruction, [&](std::size_t index) {
                const auto* found = aliases.find(instruction[index]);
                if (found != nullptr) instruction[index] = *found;
            });
        }
    }

    bool propagateCopies() {
        IdTable<std::uint32_t> copies;
        copies.Reset(bound);
        for (const auto& instruction : instructions) {
            if (Opcode(instruction) != spv::OpCopyObject) continue;
            if (instruction.size() != 4u) throw std::runtime_error("invalid prepared copy instruction");
            copies.emplace(instruction[2], instruction[3]);
        }
        if (copies.empty()) return false;
        for (const auto& instruction : instructions) {
            if (instruction.empty()) continue;
            const auto op = Opcode(instruction);
            if (op == spv::OpName || op == spv::OpMemberName) continue;
            if (VisitInputs(instruction, [](std::size_t) {})) continue;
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
            VisitInputs(instruction, [&](std::size_t index) { instruction[index] = resolve(instruction[index]); });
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
            if (PureInstruction(instruction)) {
                definitions.emplace(Result(instruction), index);
                continue;
            }
            if (VisitInputs(instruction, [&](std::size_t operand) { pending.push_back(instruction[operand]); })) continue;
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
            if (!VisitInputs(instruction, [&](std::size_t operand) { pending.push_back(instruction[operand]); })) throw std::runtime_error("missing prepared pure instruction operands");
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

std::vector<std::uint32_t> SpecializeSpirv(std::span<const std::uint32_t> words) {
    return Specialization(words).Run();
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
            }
            if (derived(operand(4u)) || derived(operand(5u))) abandon = true;
            break;
        case spv::OpAccessChain:
        case spv::OpInBoundsAccessChain:
        case spv::OpPtrAccessChain:
        case spv::OpInBoundsPtrAccessChain:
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
