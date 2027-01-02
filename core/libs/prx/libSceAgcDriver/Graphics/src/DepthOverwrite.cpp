#include "prx/libSceAgcDriver/Graphics/include/DepthOverwrite.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RenderOverride.hpp"
#include <spirv/unified1/spirv.hpp>
#include <algorithm>
#include <bit>
#include <cmath>
#include <map>
#include <mutex>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace AgcDriver::Graphics {
namespace {

constexpr std::size_t HeaderWords = 5u;
constexpr std::size_t MaxInstructions = 4096u;
constexpr std::uint32_t MaxValueWords = 64u;
constexpr std::size_t MaxRememberedShaders = 256u;

struct Instruction {
    spv::Op op = spv::OpNop;
    std::span<const std::uint32_t> words;
};

std::optional<std::vector<Instruction>> instructions(std::span<const std::uint32_t> module) {
    if (module.size() < HeaderWords || module[0] != spv::MagicNumber) return std::nullopt;
    std::vector<Instruction> result;
    for (std::size_t at = HeaderWords; at < module.size();) {
        const auto count = module[at] >> spv::WordCountShift;
        if (count == 0u || count > module.size() - at) return std::nullopt;
        result.push_back({static_cast<spv::Op>(module[at] & spv::OpCodeMask), module.subspan(at + 1u, count - 1u)});
        at += count;
    }
    return result;
}

class VertexEvaluator {
public:
    explicit VertexEvaluator(std::span<const Instruction> code) : code(code) {}

    bool Prepare() {
        for (std::size_t at = 0; at < code.size(); ++at) {
            if (!declare(at)) return false;
        }
        return entry != 0u && functions.contains(entry) && functions.size() == 1u && positions.size() == 1u;
    }

    std::optional<std::array<float, 4>> Position(std::uint32_t vertex, std::uint32_t instance) {
        values = constants;
        memory.clear();
        for (const auto& [id, type] : variables) {
            if (const auto words = wordsOf(type)) memory[id].assign(*words, std::nullopt);
        }
        for (const auto& [id, builtIn] : builtIns) {
            if (!variables.contains(id)) continue;
            if (builtIn == spv::BuiltInVertexIndex) memory[id].assign(1u, vertex);
            else if (builtIn == spv::BuiltInInstanceIndex) memory[id].assign(1u, instance);
        }
        if (!run()) return std::nullopt;
        for (const auto& [id, builtIn] : builtIns) {
            if (builtIn != spv::BuiltInClipDistance && builtIn != spv::BuiltInCullDistance) continue;
            const auto& distances = memory[id];
            for (const auto& word : distances) {
                if (!word || !(std::bit_cast<float>(*word) >= 0.0f)) return std::nullopt;
            }
            if (clipDistances.try_emplace(id, distances).first->second != distances) return std::nullopt;
        }
        const auto [variable, offset] = positions.front();
        const auto& stored = memory[variable];
        if (stored.size() < offset + 4u) return std::nullopt;
        std::array<float, 4> position{};
        for (std::size_t component = 0; component < 4u; ++component) {
            if (!stored[offset + component]) return std::nullopt;
            position[component] = std::bit_cast<float>(*stored[offset + component]);
            if (!std::isfinite(position[component]) || !survivesFlush(*stored[offset + component])) return std::nullopt;
        }
        return position;
    }

private:
    using Value = std::vector<std::uint32_t>;

    static bool survivesFlush(std::uint32_t word) {
        const auto magnitude = word & 0x7fffffffu;
        return magnitude == 0u || magnitude > 0x00800000u;
    }

    struct Type {
        spv::Op op = spv::OpNop;
        std::vector<std::uint32_t> operands;
    };

    struct Pointer {
        std::uint32_t variable = 0;
        std::uint32_t offset = 0;
        std::uint32_t type = 0;
    };

    std::optional<std::uint32_t> wordsOf(std::uint32_t id) const {
        const auto found = types.find(id);
        if (found == types.end()) return std::nullopt;
        const auto& [op, operands] = found->second;
        if (op == spv::OpTypeInt || op == spv::OpTypeFloat) return operands.at(0) == 32u ? std::optional(1u) : std::nullopt;
        if (op == spv::OpTypeBool) return 1u;
        std::uint64_t total = 0;
        if (op == spv::OpTypeVector || op == spv::OpTypeArray) {
            const auto element = wordsOf(operands.at(0));
            std::uint64_t count = operands.at(1);
            if (op == spv::OpTypeArray) {
                const auto length = constants.find(operands.at(1));
                if (length == constants.end() || length->second.size() != 1u) return std::nullopt;
                count = length->second.front();
            }
            if (!element) return std::nullopt;
            total = *element * count;
        } else if (op == spv::OpTypeStruct) {
            for (const auto member : operands) {
                const auto words = wordsOf(member);
                if (!words) return std::nullopt;
                total += *words;
            }
        } else {
            return std::nullopt;
        }
        return total <= MaxValueWords ? std::optional(static_cast<std::uint32_t>(total)) : std::nullopt;
    }

    std::optional<std::pair<std::uint32_t, std::uint32_t>> member(std::uint32_t id, std::uint32_t index) const {
        const auto found = types.find(id);
        if (found == types.end()) return std::nullopt;
        const auto& [op, operands] = found->second;
        if (op == spv::OpTypeVector || op == spv::OpTypeArray) {
            const auto whole = wordsOf(id);
            const auto element = wordsOf(operands.at(0));
            if (!whole || !element || std::uint64_t{index} * *element >= *whole) return std::nullopt;
            return std::pair{operands[0], index * *element};
        }
        if (op != spv::OpTypeStruct || index >= operands.size()) return std::nullopt;
        std::uint32_t offset = 0;
        for (std::uint32_t before = 0; before < index; ++before) {
            const auto words = wordsOf(operands[before]);
            if (!words) return std::nullopt;
            offset += *words;
        }
        return std::pair{operands[index], offset};
    }

    bool declare(std::size_t at) {
        const auto& [op, words] = code[at];
        switch (op) {
            case spv::OpCapability:
            case spv::OpExtension:
            case spv::OpMemoryModel:
            case spv::OpExecutionMode:
            case spv::OpName:
            case spv::OpMemberName:
            case spv::OpSource: return true;
            case spv::OpEntryPoint:
                if (entry != 0u || words.size() < 2u || words[0] != spv::ExecutionModelVertex) return false;
                entry = words[1];
                return true;
            case spv::OpDecorate:
                if (words.size() < 2u) return false;
                if (words[1] == spv::DecorationBuiltIn) {
                    if (words.size() != 3u) return false;
                    builtIns[words[0]] = words[2];
                }
                return true;
            case spv::OpMemberDecorate:
                if (words.size() < 3u) return false;
                if (words[2] == spv::DecorationBuiltIn) {
                    if (words.size() != 4u || (words[3] != spv::BuiltInPosition && words[3] != spv::BuiltInPointSize)) return false;
                    if (words[3] == spv::BuiltInPosition) positionMembers.emplace_back(words[0], words[1]);
                }
                return true;
            case spv::OpTypeVoid:
            case spv::OpTypeBool:
            case spv::OpTypeInt:
            case spv::OpTypeFloat:
            case spv::OpTypeVector:
            case spv::OpTypeArray:
            case spv::OpTypeStruct:
            case spv::OpTypeFunction:
            case spv::OpTypePointer:
                if (words.empty()) return false;
                types[words[0]] = {op, {words.begin() + 1, words.end()}};
                return shaped(types[words[0]]);
            case spv::OpConstant:
                if (words.size() != 3u) return false;
                constants[words[1]] = {words[2]};
                return true;
            case spv::OpConstantTrue:
            case spv::OpConstantFalse:
                if (words.size() != 2u) return false;
                constants[words[1]] = {op == spv::OpConstantTrue ? 1u : 0u};
                return true;
            case spv::OpConstantComposite: {
                if (words.size() < 2u) return false;
                Value value;
                for (const auto part : words.subspan(2)) {
                    const auto found = constants.find(part);
                    if (found == constants.end()) return false;
                    value.insert(value.end(), found->second.begin(), found->second.end());
                }
                constants[words[1]] = std::move(value);
                return true;
            }
            case spv::OpVariable: return declareVariable(words);
            case spv::OpFunction:
                if (words.size() != 4u) return false;
                functions[words[1]] = at;
                return true;
            case spv::OpLabel:
                if (words.size() != 1u) return false;
                labels[words[0]] = at;
                return true;
            default: return !functions.empty();
        }
    }

    static bool shaped(const Type& type) {
        switch (type.op) {
            case spv::OpTypeInt:
            case spv::OpTypeVector:
            case spv::OpTypeArray:
            case spv::OpTypePointer: return type.operands.size() == 2u;
            case spv::OpTypeFloat: return !type.operands.empty();
            default: return true;
        }
    }

    bool declareVariable(std::span<const std::uint32_t> words) {
        if (words.size() != 3u) return false;
        const auto pointer = types.find(words[0]);
        if (pointer == types.end() || pointer->second.op != spv::OpTypePointer) return false;
        const auto type = pointer->second.operands[1];
        if (!wordsOf(type)) return false;
        variables[words[1]] = type;
        if (words[2] == spv::StorageClassInput) {
            const auto builtIn = builtIns.find(words[1]);
            return builtIn != builtIns.end() && (builtIn->second == spv::BuiltInVertexIndex || builtIn->second == spv::BuiltInInstanceIndex) && wordsOf(type) == 1u;
        }
        if (words[2] == spv::StorageClassFunction || words[2] == spv::StorageClassPrivate) return true;
        if (words[2] != spv::StorageClassOutput) return false;
        if (const auto builtIn = builtIns.find(words[1]); builtIn != builtIns.end()) {
            if (builtIn->second == spv::BuiltInPosition) positions.emplace_back(words[1], 0u);
            else if (builtIn->second != spv::BuiltInClipDistance && builtIn->second != spv::BuiltInCullDistance && builtIn->second != spv::BuiltInPointSize) return false;
        }
        for (const auto& [structure, index] : positionMembers) {
            if (structure != type) continue;
            const auto place = member(type, index);
            if (!place) return false;
            positions.emplace_back(words[1], place->second);
        }
        return true;
    }

    const Value* value(std::uint32_t id) const {
        const auto found = values.find(id);
        return found == values.end() ? nullptr : &found->second;
    }

    template<typename Operation>
    bool each(std::span<const std::uint32_t> words, std::size_t operands, const Operation& operation) {
        if (words.size() != 2u + operands) return false;
        std::array<const Value*, 3> parts{};
        for (std::size_t operand = 0; operand < operands; ++operand) {
            parts[operand] = value(words[2u + operand]);
            if (parts[operand] == nullptr || parts[operand]->size() != parts[0]->size()) return false;
        }
        Value result(parts[0]->size());
        for (std::size_t lane = 0; lane < result.size(); ++lane) {
            std::array<std::uint32_t, 3> lanes{};
            for (std::size_t operand = 0; operand < operands; ++operand) lanes[operand] = (*parts[operand])[lane];
            result[lane] = operation(lanes);
        }
        values[words[1]] = std::move(result);
        return true;
    }

    bool access(std::span<const std::uint32_t> words) {
        if (words.size() < 3u) return false;
        Pointer pointer;
        if (const auto parent = pointers.find(words[2]); parent != pointers.end()) pointer = parent->second;
        else if (const auto variable = variables.find(words[2]); variable != variables.end()) pointer = {words[2], 0u, variable->second};
        else return false;
        for (const auto id : words.subspan(3)) {
            const auto* index = value(id);
            if (index == nullptr || index->size() != 1u) return false;
            const auto place = member(pointer.type, index->front());
            if (!place) return false;
            pointer.type = place->first;
            pointer.offset += place->second;
        }
        pointers[words[1]] = pointer;
        return true;
    }

    std::span<std::optional<std::uint32_t>> place(std::uint32_t id) {
        Pointer pointer;
        if (const auto found = pointers.find(id); found != pointers.end()) pointer = found->second;
        else if (const auto variable = variables.find(id); variable != variables.end()) pointer = {id, 0u, variable->second};
        else return {};
        const auto words = wordsOf(pointer.type);
        auto& stored = memory[pointer.variable];
        if (!words || stored.size() < pointer.offset + *words) return {};
        return std::span(stored).subspan(pointer.offset, *words);
    }

    bool load(std::span<const std::uint32_t> words) {
        if (words.size() != 3u) return false;
        const auto source = place(words[2]);
        if (source.empty() || !std::ranges::all_of(source, [](const auto& word) { return word.has_value(); })) return false;
        Value loaded;
        for (const auto& word : source) loaded.push_back(*word);
        values[words[1]] = std::move(loaded);
        return true;
    }

    bool store(std::span<const std::uint32_t> words) {
        if (words.size() != 2u) return false;
        const auto target = place(words[0]);
        const auto* source = value(words[1]);
        if (source == nullptr || target.empty() || target.size() != source->size()) return false;
        std::ranges::copy(*source, target.begin());
        return true;
    }

    bool compose(std::span<const std::uint32_t> words) {
        if (words.size() < 3u) return false;
        Value result;
        for (const auto id : words.subspan(2)) {
            const auto* part = value(id);
            if (part == nullptr) return false;
            result.insert(result.end(), part->begin(), part->end());
        }
        if (result.size() != wordsOf(words[0])) return false;
        values[words[1]] = std::move(result);
        return true;
    }

    bool extract(std::span<const std::uint32_t> words) {
        if (words.size() != 4u) return false;
        const auto* source = value(words[2]);
        if (source == nullptr || wordsOf(words[0]) != 1u || words[3] >= source->size()) return false;
        const auto word = (*source)[words[3]];
        values[words[1]] = {word};
        return true;
    }

    bool select(std::span<const std::uint32_t> words) {
        if (words.size() != 5u) return false;
        const auto* condition = value(words[2]);
        const auto* taken = value(words[3]);
        const auto* other = value(words[4]);
        if (condition == nullptr || taken == nullptr || other == nullptr || condition->size() != 1u) return false;
        auto result = condition->front() != 0u ? *taken : *other;
        values[words[1]] = std::move(result);
        return true;
    }

    template <typename Operation>
    bool eachFloatPair(std::span<const std::uint32_t> words, const Operation& operation) {
        bool survives = true;
        const bool evaluated = each(words, 2u, [&](const auto& in) {
            const auto result = operation(in);
            survives = survives && survivesFlush(in[0]) && survivesFlush(in[1]) && survivesFlush(result);
            return result;
        });
        return evaluated && survives;
    }

    bool compute(const Instruction& instruction) {
        const auto& [op, words] = instruction;
        const auto real = [](std::uint32_t word) { return std::bit_cast<float>(word); };
        const auto bits = [](float number) { return std::bit_cast<std::uint32_t>(number); };
        switch (op) {
            case spv::OpBitcast:
            case spv::OpCopyObject: return each(words, 1u, [](const auto& in) { return in[0]; });
            case spv::OpConvertSToF: return each(words, 1u, [&](const auto& in) { return bits(static_cast<float>(static_cast<std::int32_t>(in[0]))); });
            case spv::OpConvertUToF: return each(words, 1u, [&](const auto& in) { return bits(static_cast<float>(in[0])); });
            case spv::OpFNegate: return each(words, 1u, [](const auto& in) { return in[0] ^ 0x80000000u; });
            case spv::OpNot: return each(words, 1u, [](const auto& in) { return ~in[0]; });
            case spv::OpIAdd: return each(words, 2u, [](const auto& in) { return in[0] + in[1]; });
            case spv::OpISub: return each(words, 2u, [](const auto& in) { return in[0] - in[1]; });
            case spv::OpIMul: return each(words, 2u, [](const auto& in) { return in[0] * in[1]; });
            case spv::OpFAdd: return eachFloatPair(words, [&](const auto& in) { return bits(real(in[0]) + real(in[1])); });
            case spv::OpFSub: return eachFloatPair(words, [&](const auto& in) { return bits(real(in[0]) - real(in[1])); });
            case spv::OpFMul: return eachFloatPair(words, [&](const auto& in) { return bits(real(in[0]) * real(in[1])); });
            case spv::OpBitwiseAnd: return each(words, 2u, [](const auto& in) { return in[0] & in[1]; });
            case spv::OpBitwiseOr: return each(words, 2u, [](const auto& in) { return in[0] | in[1]; });
            case spv::OpBitwiseXor: return each(words, 2u, [](const auto& in) { return in[0] ^ in[1]; });
            case spv::OpShiftLeftLogical: return each(words, 2u, [](const auto& in) { return in[1] < 32u ? in[0] << in[1] : 0u; });
            case spv::OpShiftRightLogical: return each(words, 2u, [](const auto& in) { return in[1] < 32u ? in[0] >> in[1] : 0u; });
            case spv::OpIEqual: return each(words, 2u, [](const auto& in) { return in[0] == in[1] ? 1u : 0u; });
            case spv::OpINotEqual: return each(words, 2u, [](const auto& in) { return in[0] != in[1] ? 1u : 0u; });
            case spv::OpULessThan: return each(words, 2u, [](const auto& in) { return in[0] < in[1] ? 1u : 0u; });
            case spv::OpSelect: return select(words);
            case spv::OpCompositeConstruct: return compose(words);
            case spv::OpCompositeExtract: return extract(words);
            case spv::OpAccessChain:
            case spv::OpInBoundsAccessChain: return access(words);
            case spv::OpLoad: return load(words);
            case spv::OpStore: return store(words);
            default: return false;
        }
    }

    bool run() {
        pointers.clear();
        auto at = functions.at(entry) + 1u;
        const auto jump = [&](std::uint32_t label) {
            const auto found = labels.find(label);
            if (found == labels.end()) return false;
            at = found->second;
            return true;
        };
        for (std::size_t step = 0; step < MaxInstructions && at < code.size(); ++step) {
            const auto& [op, words] = code[at];
            if (op == spv::OpReturn) return true;
            if (op == spv::OpLabel || op == spv::OpSelectionMerge || op == spv::OpVariable) {
                ++at;
                continue;
            }
            if (op == spv::OpBranch) {
                if (words.size() != 1u || !jump(words[0])) return false;
                continue;
            }
            if (op == spv::OpBranchConditional) {
                const auto* condition = words.size() < 3u ? nullptr : value(words[0]);
                if (condition == nullptr || condition->size() != 1u || !jump(condition->front() != 0u ? words[1] : words[2])) return false;
                continue;
            }
            if (!compute(code[at])) return false;
            ++at;
        }
        return false;
    }

    std::span<const Instruction> code;
    std::uint32_t entry = 0;
    std::unordered_map<std::uint32_t, Type> types;
    std::unordered_map<std::uint32_t, Value> constants;
    std::unordered_map<std::uint32_t, Value> values;
    std::unordered_map<std::uint32_t, std::uint32_t> variables;
    std::unordered_map<std::uint32_t, std::uint32_t> builtIns;
    std::unordered_map<std::uint32_t, std::size_t> functions;
    std::unordered_map<std::uint32_t, std::size_t> labels;
    std::unordered_map<std::uint32_t, Pointer> pointers;
    std::unordered_map<std::uint32_t, std::vector<std::optional<std::uint32_t>>> memory;
    std::unordered_map<std::uint32_t, std::vector<std::optional<std::uint32_t>>> clipDistances;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> positionMembers;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> positions;
};

const CompiledShader* stageOf(std::span<const CompiledShader> shaders, ShaderRecompiler::ShaderStage stage) {
    const auto found = std::ranges::find(shaders, stage, &CompiledShader::stage);
    return found == shaders.end() || found->program == nullptr ? nullptr : &*found;
}

bool replacesEveryTexel(const State& state) {
    const auto passes = [](const VkStencilOpState& face) { return face.compareOp == VK_COMPARE_OP_ALWAYS; };
    if (!state.depth || state.depth->samples != 1u || state.depth->layers != 1u) return false;
    if (!state.depthTest || !state.depthWrite || state.depthCompare != VK_COMPARE_OP_ALWAYS || state.depthBoundsTest) return false;
    if (state.stencilTest && (!passes(state.stencilFront) || !passes(state.stencilBack))) return false;
    if (state.rasterizerDiscard || state.pixelKill || state.alphaToCoverage || state.ditheredAlphaToCoverage) return false;
    return state.samples == 1u && !state.customSampleLocations && state.cullMode == VK_CULL_MODE_NONE && state.polygonMode == VK_POLYGON_MODE_FILL &&
        state.conservativeRasterization == VK_CONSERVATIVE_RASTERIZATION_MODE_DISABLED_EXT && std::ranges::all_of(state.quadSampleMask, [](auto mask) { return (mask & 1u) != 0u; });
}

bool fillsExtent(const State& state) {
    const auto width = state.depth->extent.width;
    const auto height = state.depth->extent.height;
    const auto& view = state.viewport;
    const auto covers = [](float origin, float length, std::uint32_t size) { return std::min(origin, origin + length) <= 0.0f && std::max(origin, origin + length) >= static_cast<float>(size); };
    if (state.renderLayers != 1u || state.layerExports != 0u || state.viewportExports != 0u || state.stereoViewport != 0u || !state.extraViewports.empty() || !state.viewportScissors.empty()) return false;
    if (state.renderExtent.width < width || state.renderExtent.height < height) return false;
    return covers(view.x, view.width, width) && covers(view.y, view.height, height) && state.scissor.offset.x <= 0 && state.scissor.offset.y <= 0 &&
        std::int64_t{state.scissor.offset.x} + state.scissor.extent.width >= width && std::int64_t{state.scissor.offset.y} + state.scissor.extent.height >= height;
}

bool readsNothing(const ShaderRecompiler::RecompileResult& program) {
    return program.bindings.empty() && program.pushConstants.empty() && program.vertexAttributes.empty() && program.specialization.empty() && program.userDataRegisterReads == 0u && !program.readsDepthRemapPush;
}

}

std::optional<ClipTriangle> ConstantClipTriangle(std::span<const std::uint32_t> vertexSpirv, std::uint32_t firstVertex, std::uint32_t firstInstance) {
    const auto code = instructions(vertexSpirv);
    if (!code) return std::nullopt;
    VertexEvaluator evaluator(*code);
    if (!evaluator.Prepare()) return std::nullopt;
    ClipTriangle corners{};
    for (std::uint32_t vertex = 0; vertex < corners.size(); ++vertex) {
        const auto position = evaluator.Position(firstVertex + vertex, firstInstance);
        if (!position) return std::nullopt;
        corners[vertex] = *position;
    }
    return corners;
}

bool KeepsEveryFragment(std::span<const std::uint32_t> fragmentSpirv) {
    const auto code = instructions(fragmentSpirv);
    return code && std::ranges::none_of(*code, [](const Instruction& instruction) {
        const auto& [op, words] = instruction;
        if (op == spv::OpKill || op == spv::OpTerminateInvocation || op == spv::OpDemoteToHelperInvocation) return true;
        return op == spv::OpDecorate && words.size() == 3u && words[1] == spv::DecorationBuiltIn && (words[2] == spv::BuiltInFragDepth || words[2] == spv::BuiltInSampleMask);
    });
}

bool CoversViewport(const ClipTriangle& corners, bool rectangle) {
    if (!std::ranges::all_of(corners, [](const auto& corner) { return corner[3] == 1.0f && corner[2] >= 0.0f && corner[2] <= 1.0f; })) return false;
    const auto side = [](const std::array<float, 4>& from, const std::array<float, 4>& to, double x, double y) {
        return (double{to[0]} - from[0]) * (y - from[1]) - (double{to[1]} - from[1]) * (x - from[0]);
    };
    if (rectangle) {
        if (corners[1][2] != corners[0][2] || corners[2][2] != corners[0][2]) return false;
        const auto aligned = [](const std::array<float, 4>& corner, const std::array<float, 4>& next, const std::array<float, 4>& last) {
            return (next[0] == corner[0] && last[1] == corner[1]) || (next[1] == corner[1] && last[0] == corner[0]);
        };
        if (!aligned(corners[0], corners[1], corners[2]) && !aligned(corners[1], corners[2], corners[0]) && !aligned(corners[2], corners[0], corners[1])) return false;
        const auto [left, right] = std::minmax({corners[0][0], corners[1][0], corners[2][0]});
        const auto [low, high] = std::minmax({corners[0][1], corners[1][1], corners[2][1]});
        return left <= -1.0f && right >= 1.0f && low <= -1.0f && high >= 1.0f;
    }
    const auto area = side(corners[0], corners[1], corners[2][0], corners[2][1]);
    if (area == 0.0) return false;
    for (const double x : {-1.0, 1.0}) {
        for (const double y : {-1.0, 1.0}) {
            for (std::size_t edge = 0; edge < corners.size(); ++edge) {
                if (side(corners[edge], corners[(edge + 1u) % corners.size()], x, y) * area < 0.0) return false;
            }
        }
    }
    return true;
}

bool OverwritesDepthPlane(const State& state, const Pm4::DrawParameters& draw, std::span<const CompiledShader> shaders) {
    using Stage = ShaderRecompiler::ShaderStage;
    if (CurrentRenderOverride().Any() || !replacesEveryTexel(state) || !fillsExtent(state)) return false;
    if (draw.indexed || draw.indirect || draw.indexCount != 3u || draw.instanceCount != 1u) return false;
    if (state.stages.path != ShaderPath::Vertex || state.stages.mesh || state.stages.tessellation || state.quadList || (!state.rectList && state.topology != VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST)) return false;
    const auto* vertex = stageOf(shaders, Stage::Vertex);
    const auto* fragment = stageOf(shaders, Stage::Fragment);
    if (vertex == nullptr || fragment == nullptr || stageOf(shaders, Stage::Geometry) != nullptr || (!state.rectList && shaders.size() != 2u) || !readsNothing(*vertex->program) || !fragment->program->bindings.empty()) return false;
    static std::mutex mutex;
    static std::map<std::tuple<std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t, std::uint32_t, std::uint32_t, bool>, bool> remembered;
    const auto vertexHash = vertex->program->spirv.ContentHash();
    const auto fragmentHash = fragment->program->spirv.ContentHash();
    const std::tuple key{vertexHash.low, vertexHash.high, fragmentHash.low, fragmentHash.high, draw.firstVertex, draw.firstInstance, state.rectList};
    std::lock_guard lock(mutex);
    if (const auto found = remembered.find(key); found != remembered.end()) return found->second;
    const auto corners = ConstantClipTriangle(vertex->program->spirv.Words(), draw.firstVertex, draw.firstInstance);
    const bool covers = corners && CoversViewport(*corners, state.rectList) && KeepsEveryFragment(fragment->program->spirv.Words());
    if (remembered.size() >= MaxRememberedShaders) remembered.clear();
    remembered.emplace(key, covers);
    return covers;
}

}
