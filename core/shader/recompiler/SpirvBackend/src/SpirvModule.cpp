#define SPV_ENABLE_UTILITY_CODE
#include "SpirvInstructionOperands.hpp"
#include "SpirvBackend/SpirvModule.hpp"

#include <algorithm>
#include <spirv/unified1/spirv.hpp>
#include <stdexcept>

namespace ShaderRecompiler {
namespace {

constexpr std::size_t InitialSpirvSectionReserve = 4096;
constexpr std::size_t InitialSpirvFunctionSectionReserve = 32768;

void AppendInstructionWords(std::vector<std::uint32_t>& section, std::span<const std::uint32_t> words) {
    if (words.empty()) {
        return;
    }
    if (words.size() > 0xffffu) {
        throw std::runtime_error("SpirvModule instruction length exceeds maximum SPIR-V word count");
    }
    const auto opcode = words[0];
    const auto wordCount = static_cast<std::uint32_t>(words.size());
    section.push_back((wordCount << spv::WordCountShift) | opcode);
    section.insert(section.end(), words.begin() + 1, words.end());
}

}

SpirvModule::SpirvModule(std::uint32_t version) : version(version) {
    debug.reserve(InitialSpirvSectionReserve);
    annotations.reserve(InitialSpirvSectionReserve);
    declarations.reserve(InitialSpirvSectionReserve);
    functionInstructions.reserve(InitialSpirvFunctionSectionReserve);
}

std::uint32_t SpirvModule::AllocateId() {
    return nextId++;
}

void SpirvModule::EmitCapability(std::uint32_t capability) {
    if (requiredCapabilities.insert(capability).second) {
        appendInstruction(capabilities, spv::OpCapability, capability);
    }
}

void SpirvModule::EmitExtension(const std::string& extensionName) {
    if (requiredExtensions.insert(extensionName).second) {
        std::vector<std::uint32_t> operands;
        appendString(operands, extensionName);
        appendInstruction(extensions, spv::OpExtension, operands);
    }
}

void SpirvModule::EmitEntryPoint(std::uint32_t executionModel, std::uint32_t entryPointId, const std::string& entryPointName, const std::vector<std::uint32_t>& interfaceIds) {
    std::vector<std::uint32_t> operands;
    appendOperands(operands, executionModel, entryPointId);
    appendString(operands, entryPointName);
    operands.insert(operands.end(), interfaceIds.begin(), interfaceIds.end());
    if (version >= 0x00010400u) {
        const auto scanForVariables = [&](const std::vector<std::uint32_t>& section) {
            for (std::size_t offset = 0; offset < section.size();) {
                const auto count = section[offset] >> spv::WordCountShift;
                if ((section[offset] & spv::OpCodeMask) == spv::OpVariable) {
                    const auto id = section[offset + 2u];
                    if (std::find(interfaceIds.begin(), interfaceIds.end(), id) == interfaceIds.end()) {
                        operands.push_back(id);
                    }
                }
                offset += count;
            }
        };
        scanForVariables(declarations);
        scanForVariables(globalVariables);
    }
    appendInstruction(entryPoints, spv::OpEntryPoint, operands);
}

void SpirvModule::EmitTypeDeclaration(std::vector<std::uint32_t> words) {
    AppendInstructionWords(typeDeclarations, words);
}

void SpirvModule::EmitGlobalVariable(std::vector<std::uint32_t> words) {
    AppendInstructionWords(globalVariables, words);
}

void SpirvModule::EmitFunctionInstruction(std::vector<std::uint32_t> words) {
    AppendInstructionWords(functionInstructions, words);
}

std::vector<std::uint32_t> SpirvModule::Finalize() const {
    if (unpatchedPhiIncomings != 0) {
        throw std::runtime_error("SpirvModule::Finalize called with unpatched OpPhi incoming pairs");
    }
    if (inHelperFunction) throw std::runtime_error("SpirvModule::Finalize called inside a helper function");
    if (capturing) throw std::runtime_error("SpirvModule::Finalize called inside a capture");
    std::vector<std::uint32_t> module;
    module.reserve(5u + capabilities.size() + extensions.size() + extInstImports.size() + memoryModel.size() + entryPoints.size() + executionModes.size() + debug.size() + annotations.size() + typeDeclarations.size() + declarations.size() + globalVariables.size() + functionInstructions.size() + helperFunctionInstructions.size());
    module.push_back(spv::MagicNumber);
    module.push_back(version);
    module.push_back(0u);
    module.push_back(nextId);
    module.push_back(0u);
    module.insert(module.end(), capabilities.begin(), capabilities.end());
    module.insert(module.end(), extensions.begin(), extensions.end());
    module.insert(module.end(), extInstImports.begin(), extInstImports.end());
    module.insert(module.end(), memoryModel.begin(), memoryModel.end());
    module.insert(module.end(), entryPoints.begin(), entryPoints.end());
    module.insert(module.end(), executionModes.begin(), executionModes.end());
    const auto appendKept = [&](const std::vector<std::uint32_t>& section, std::initializer_list<std::uint32_t> opcodes) {
        if (droppedTargets.Empty()) {
            module.insert(module.end(), section.begin(), section.end());
            return;
        }
        for (std::size_t offset = 0; offset < section.size();) {
            const auto count = section[offset] >> spv::WordCountShift;
            if (count == 0u || count > section.size() - offset) throw std::runtime_error("SpirvModule malformed debug or annotation instruction");
            const auto opcode = section[offset] & spv::OpCodeMask;
            const bool dropped = count >= 2u && std::ranges::find(opcodes, opcode) != opcodes.end() && droppedTargets.Contains(section[offset + 1u]);
            if (!dropped) module.insert(module.end(), section.begin() + static_cast<std::ptrdiff_t>(offset), section.begin() + static_cast<std::ptrdiff_t>(offset + count));
            offset += count;
        }
    };
    appendKept(debug, {spv::OpName, spv::OpMemberName});
    appendKept(annotations, {spv::OpDecorate, spv::OpDecorateId, spv::OpDecorateString, spv::OpMemberDecorate});
    module.insert(module.end(), typeDeclarations.begin(), typeDeclarations.end());
    module.insert(module.end(), declarations.begin(), declarations.end());
    module.insert(module.end(), globalVariables.begin(), globalVariables.end());
    const auto functionsStart = module.size();
    module.insert(module.end(), functionInstructions.begin(), functionInstructions.end());
    module.insert(module.end(), helperFunctionInstructions.begin(), helperFunctionInstructions.end());
    if (inlineFunctions) {
        std::vector<std::uint32_t> entryIds;
        for (std::size_t offset = 0; offset < entryPoints.size(); offset += entryPoints[offset] >> spv::WordCountShift) entryIds.push_back(entryPoints[offset + 2u]);
        for (std::size_t offset = functionsStart; offset < module.size(); offset += module[offset] >> spv::WordCountShift) {
            if ((module[offset] & spv::OpCodeMask) != spv::OpFunction || std::ranges::find(entryIds, module[offset + 2u]) != entryIds.end()) continue;
            module[offset + 3u] = (module[offset + 3u] & ~static_cast<std::uint32_t>(spv::FunctionControlDontInlineMask)) | static_cast<std::uint32_t>(spv::FunctionControlInlineMask);
        }
    }
    return module;
}

void SpirvModule::CompactOversizedIds(std::span<std::uint32_t> words) {
    constexpr std::uint32_t MaxIdBound = 0x3fffffu;
    if (words.size() < 5u || words[3] <= MaxIdBound) return;

    const auto imports = SpirvInstructions::ExtInstImportsOf(words.subspan(5u));
    std::unordered_map<std::uint32_t, std::uint32_t> ids;
    std::unordered_set<std::uint32_t> wideIntegers;
    for (std::size_t offset = 5u; offset < words.size();) {
        const auto count = SpirvInstructions::InstructionWordCount(words, offset);
        const auto instruction = words.subspan(offset, count);
        const auto op = SpirvInstructions::Opcode(instruction);
        bool hasResult = false;
        bool hasType = false;
        spv::HasResultAndType(op, &hasResult, &hasType);
        if (op == spv::OpTypeInt && count == 4u && instruction[2] == 64u) wideIntegers.insert(instruction[1]);
        if (hasType && count >= 3u && wideIntegers.contains(instruction[1])) wideIntegers.insert(instruction[2]);
        const auto literalWords = op == spv::OpSwitch && count > 1u && wideIntegers.contains(instruction[1]) ? 2u : 1u;

        const auto rename = [&](std::size_t index) {
            if (index >= count || instruction[index] == 0u || instruction[index] >= words[3]) throw std::runtime_error("SPIR-V ID outside its declared bound");
            const auto mapped = ids.try_emplace(instruction[index], static_cast<std::uint32_t>(ids.size()) + 1u).first->second;
            if (mapped >= MaxIdBound) throw std::runtime_error("SPIR-V ID bound exceeds the limit after compaction");
            instruction[index] = mapped;
        };
        const std::size_t firstOperand = 1u + hasType + hasResult;
        for (std::size_t index = 1u; index < firstOperand; ++index) rename(index);
        if (op == spv::OpName || op == spv::OpMemberName) rename(1u);
        const bool known = SpirvInstructions::VisitIdOperands(instruction, literalWords, imports, [&](std::size_t index) {
            if (index >= firstOperand) rename(index);
        });
        if (!known) throw std::runtime_error("cannot compact SPIR-V opcode " + std::to_string(op));
        offset += count;
    }
    words[3] = static_cast<std::uint32_t>(ids.size()) + 1u;
}

void SpirvModule::BeginCapture() {
    if (capturing) throw std::runtime_error("SpirvModule captures cannot nest");
    if (inHelperFunction) throw std::runtime_error("SpirvModule captures cannot start inside a helper function");
    scanBallots();
    capturedInstructions.clear();
    std::swap(functionInstructions, capturedInstructions);
    capturedBallots = ballots;
    ballots.scanned = 0;
    capturing = true;
}

void SpirvModule::EndCapture(std::vector<std::uint32_t>& words) {
    if (!capturing) throw std::runtime_error("SpirvModule::EndCapture without a capture");
    std::swap(functionInstructions, capturedInstructions);
    std::swap(ballots, capturedBallots);
    capturing = false;
    words.clear();
    std::swap(words, capturedInstructions);
}

void SpirvModule::AppendCaptured(std::span<const std::uint32_t> words) {
    if (capturing || inHelperFunction) throw std::runtime_error("SpirvModule captured words are appended only to the entry function");
    const auto base = functionInstructions.size();
    functionInstructions.insert(functionInstructions.end(), words.begin(), words.end());
    ballots.results = std::move(capturedBallots.results);
    ballots.scanned = base + std::min(capturedBallots.scanned, words.size());
    capturedBallots = {};
}

void SpirvModule::AbandonCapture() noexcept {
    if (!capturing) return;
    std::swap(functionInstructions, capturedInstructions);
    std::swap(ballots, capturedBallots);
    capturing = false;
    capturedInstructions.clear();
    capturedBallots.results.clear();
    capturedBallots.scanned = 0;
}

void SpirvModule::AppendHelperFunction(std::span<const std::uint32_t> words) {
    if (inHelperFunction || capturing) throw std::runtime_error("SpirvModule helper functions are appended only from the entry function");
    helperFunctionInstructions.insert(helperFunctionInstructions.end(), words.begin(), words.end());
}

void SpirvModule::indexResults() const {
    if (capturing || inHelperFunction) throw std::runtime_error("SpirvModule results are indexed only from the entry function");
    const std::array<const std::vector<std::uint32_t>*, 6> sections{&extInstImports, &typeDeclarations, &declarations, &globalVariables, &helperFunctionInstructions, &functionInstructions};
    for (std::size_t index = 0; index < sections.size(); ++index) {
        if (resultIndex.scanned[index] > sections[index]->size()) {
            resultIndex = {};
            break;
        }
    }
    resultIndex.moduleScope.resize(nextId);
    resultIndex.functionTypes.resize(nextId);
    for (std::size_t index = 0; index < sections.size(); ++index) {
        const auto& section = *sections[index];
        const bool function = index >= 4u;
        const bool entry = index == 5u;
        auto& offset = resultIndex.scanned[index];
        while (offset < section.size()) {
            const auto count = section[offset] >> spv::WordCountShift;
            if (count == 0u || count > section.size() - offset) throw std::runtime_error("SpirvModule malformed instruction while indexing results");
            const auto opcode = static_cast<spv::Op>(section[offset] & spv::OpCodeMask);
            if (function) {
                if (opcode == spv::OpFunction && count >= 3u) resultIndex.moduleScope.at(section[offset + 2u]) = true;
                bool hasResult = false;
                bool hasType = false;
                spv::HasResultAndType(opcode, &hasResult, &hasType);
                if (entry && hasResult && hasType && count >= 3u) resultIndex.functionTypes.at(section[offset + 2u]) = section[offset + 1u];
            } else {
                bool hasResult = false;
                bool hasType = false;
                spv::HasResultAndType(opcode, &hasResult, &hasType);
                if (hasResult && count > (hasType ? 2u : 1u)) resultIndex.moduleScope.at(section[offset + (hasType ? 2u : 1u)]) = true;
            }
            offset += count;
        }
    }
}

const std::vector<bool>& SpirvModule::ModuleScopeResults() const {
    indexResults();
    return resultIndex.moduleScope;
}

std::optional<std::uint32_t> SpirvModule::FunctionResultType(std::uint32_t id) const {
    indexResults();
    const auto type = resultIndex.functionTypes.at(id);
    return type != 0u ? std::optional(type) : std::nullopt;
}

bool SpirvModule::computeValueType(std::uint32_t type) const {
    for (const auto* section : {&typeDeclarations, &declarations}) {
        for (std::size_t offset = 0; offset < section->size();) {
            const auto count = (*section)[offset] >> spv::WordCountShift;
            if (count == 0u) break;
            const auto opcode = (*section)[offset] & spv::OpCodeMask;
            if (count >= 2u && (*section)[offset + 1u] == type && opcode >= spv::OpTypeVoid && opcode <= spv::OpTypeForwardPointer) {
                switch (opcode) {
                case spv::OpTypeBool:
                case spv::OpTypeInt:
                case spv::OpTypeFloat:
                case spv::OpTypeVector:
                    return true;
                case spv::OpTypeStruct:
                case spv::OpTypeArray: {
                    for (std::size_t member = 2u; member < count; ++member) {
                        if (opcode == spv::OpTypeArray && member == 3u) break;
                        if (!ValueType((*section)[offset + member])) return false;
                    }
                    return true;
                }
                default:
                    return false;
                }
            }
            offset += count;
        }
    }
    return false;
}

bool SpirvModule::ValueType(std::uint32_t type) const {
    if (const auto* found = resultIndex.valueTypes.Find(type)) return *found;
    const bool value = computeValueType(type);
    resultIndex.valueTypes.Emplace(type, value);
    return value;
}

void SpirvModule::indexAnnotations() const {
    if (resultIndex.annotationsScanned > annotations.size()) {
        resultIndex.annotationsScanned = 0;
        resultIndex.decorations.clear();
        resultIndex.lastDecoration.Clear();
    }
    while (resultIndex.annotationsScanned < annotations.size()) {
        const auto offset = resultIndex.annotationsScanned;
        const auto count = annotations[offset] >> spv::WordCountShift;
        if (count == 0u || count > annotations.size() - offset) throw std::runtime_error("SpirvModule malformed annotation");
        const auto opcode = annotations[offset] & spv::OpCodeMask;
        if ((opcode == spv::OpDecorate || opcode == spv::OpDecorateId || opcode == spv::OpDecorateString) && count >= 3u) {
            const auto target = annotations[offset + 1u];
            const auto* previous = resultIndex.lastDecoration.Find(target);
            resultIndex.decorations.push_back({offset, previous != nullptr ? *previous : 0u});
            resultIndex.lastDecoration.Set(target, resultIndex.decorations.size());
        }
        resultIndex.annotationsScanned += count;
    }
}

template<typename TVisitor>
void SpirvModule::visitDecorations(std::uint32_t target, const TVisitor& visit) const {
    indexAnnotations();
    if (droppedTargets.Contains(target)) return;
    const auto* last = resultIndex.lastDecoration.Find(target);
    for (auto next = last != nullptr ? *last : std::size_t{0}; next != 0u; next = resultIndex.decorations[next - 1u].previous) visit(resultIndex.decorations[next - 1u].offset);
}

void SpirvModule::AppendDecorationKey(std::uint32_t target, std::vector<std::uint32_t>& key) const {
    auto& offsets = resultIndex.keyOffsets;
    offsets.clear();
    visitDecorations(target, [&](std::size_t offset) { offsets.push_back(offset); });
    const auto opcode = [&](std::size_t offset) { return annotations[offset] & spv::OpCodeMask; };
    const auto operands = [&](std::size_t offset) { return std::span<const std::uint32_t>(annotations).subspan(offset + 2u, (annotations[offset] >> spv::WordCountShift) - 2u); };
    const auto less = [&](std::size_t left, std::size_t right) {
        if (opcode(left) != opcode(right)) return opcode(left) < opcode(right);
        return std::ranges::lexicographical_compare(operands(left), operands(right));
    };
    const auto equal = [&](std::size_t left, std::size_t right) { return opcode(left) == opcode(right) && std::ranges::equal(operands(left), operands(right)); };
    std::ranges::sort(offsets, less);
    offsets.erase(std::unique(offsets.begin(), offsets.end(), equal), offsets.end());
    const auto start = key.size();
    key.push_back(0u);
    for (const auto offset : offsets) {
        const auto words = operands(offset);
        key.push_back(static_cast<std::uint32_t>(words.size() + 1u));
        key.push_back(opcode(offset));
        key.insert(key.end(), words.begin(), words.end());
    }
    key[start] = static_cast<std::uint32_t>(key.size() - start - 1u);
}

bool SpirvModule::Decorated(std::uint32_t target, std::uint32_t decoration) const {
    bool found = false;
    visitDecorations(target, [&](std::size_t offset) {
        found = found || ((annotations[offset] & spv::OpCodeMask) == spv::OpDecorate && annotations[offset + 2u] == decoration);
    });
    return found;
}

void SpirvModule::RemoveDecorationsAndNames(std::span<const std::uint32_t> targets) {
    for (const auto target : targets) droppedTargets.Emplace(target, true);
}

std::size_t SpirvModule::FunctionSize() const {
    if (capturing || inHelperFunction) throw std::runtime_error("SpirvModule entry function size is read only from the entry function");
    return functionInstructions.size();
}

void SpirvModule::ReplaceFunctionRange(std::size_t offset, std::size_t words, std::vector<std::uint32_t> replacement, std::vector<std::uint32_t> removed) {
    if (offset > functionInstructions.size() || words > functionInstructions.size() - offset) throw std::runtime_error("SpirvModule replaced range lies outside the entry function");
    functionReplacements.push_back({offset, words, std::move(replacement), std::move(removed)});
}

void SpirvModule::ApplyFunctionReplacements() {
    if (functionReplacements.empty()) return;
    if (capturing || inHelperFunction) throw std::runtime_error("SpirvModule replacements are applied only from the entry function");
    if (!pendingDeferredPhis.empty() || unpatchedPhiIncomings != 0) throw std::runtime_error("SpirvModule replacements are applied only after every deferred phi is patched");
    std::ranges::sort(functionReplacements, {}, &FunctionReplacement::offset);
    for (std::size_t index = 1; index < functionReplacements.size(); ++index) {
        const auto& previous = functionReplacements[index - 1u];
        if (previous.offset + previous.words > functionReplacements[index].offset) throw std::runtime_error("SpirvModule replaced ranges overlap");
    }
    SpirvIdTable<std::size_t> owners;
    for (std::size_t index = 0; index < functionReplacements.size(); ++index) {
        for (const auto id : functionReplacements[index].removed) owners.Emplace(id, index);
    }
    std::vector<bool> kept(functionReplacements.size(), true);
    const auto imports = SpirvInstructions::ExtInstImportsOf(extInstImports);
    bool changed = false;
    const auto scanRange = [&](std::span<const std::uint32_t> stream, std::optional<std::size_t> self) {
        for (std::size_t offset = 0; offset < stream.size();) {
            const auto count = stream[offset] >> spv::WordCountShift;
            if (count == 0u || count > stream.size() - offset) throw std::runtime_error("SpirvModule malformed instruction while checking replacements");
            const auto instruction = stream.subspan(offset, count);
            const auto use = [&](std::size_t operand) {
                if (operand >= instruction.size()) return;
                const auto* owner = owners.Find(instruction[operand]);
                if (owner == nullptr || *owner == self || !kept[*owner]) return;
                kept[*owner] = false;
                changed = true;
            };
            if (!SpirvInstructions::VisitIdOperands(instruction, 1u, imports, use)) {
                for (std::size_t operand = 1u; operand < instruction.size(); ++operand) use(operand);
            }
            offset += count;
        }
    };
    const std::span<const std::uint32_t> entryStream(functionInstructions);
    do {
        changed = false;
        std::size_t copied = 0;
        for (std::size_t index = 0; index < functionReplacements.size(); ++index) {
            const auto& replacement = functionReplacements[index];
            scanRange(entryStream.subspan(copied, replacement.offset - copied), std::nullopt);
            if (kept[index]) scanRange(replacement.replacement, index);
            else scanRange(entryStream.subspan(replacement.offset, replacement.words), std::nullopt);
            copied = replacement.offset + replacement.words;
        }
        scanRange(entryStream.subspan(copied), std::nullopt);
        scanRange(helperFunctionInstructions, std::nullopt);
    } while (changed);
    std::vector<std::uint32_t> rebuilt;
    rebuilt.reserve(functionInstructions.size());
    std::size_t copied = 0;
    for (std::size_t index = 0; index < functionReplacements.size(); ++index) {
        auto& replacement = functionReplacements[index];
        if (!kept[index]) continue;
        rebuilt.insert(rebuilt.end(), functionInstructions.begin() + static_cast<std::ptrdiff_t>(copied), functionInstructions.begin() + static_cast<std::ptrdiff_t>(replacement.offset));
        rebuilt.insert(rebuilt.end(), replacement.replacement.begin(), replacement.replacement.end());
        copied = replacement.offset + replacement.words;
        RemoveDecorationsAndNames(replacement.removed);
    }
    rebuilt.insert(rebuilt.end(), functionInstructions.begin() + static_cast<std::ptrdiff_t>(copied), functionInstructions.end());
    functionInstructions = std::move(rebuilt);
    functionReplacements.clear();
    resultIndex = {};
    ballots = {};
}

void SpirvModule::AllowInliningSingleCalls(std::span<const std::uint32_t> functions) {
    if (capturing || inHelperFunction) throw std::runtime_error("SpirvModule function controls are changed only from the entry function");
    if (functions.empty()) return;
    std::unordered_map<std::uint32_t, std::size_t> calls;
    for (const auto function : functions) calls.emplace(function, 0u);
    for (const auto* stream : {&functionInstructions, &helperFunctionInstructions}) {
        for (std::size_t offset = 0; offset < stream->size();) {
            const auto count = (*stream)[offset] >> spv::WordCountShift;
            if (count == 0u || count > stream->size() - offset) throw std::runtime_error("SpirvModule malformed instruction while counting calls");
            if (((*stream)[offset] & spv::OpCodeMask) == spv::OpFunctionCall && count >= 4u) {
                if (const auto found = calls.find((*stream)[offset + 3u]); found != calls.end()) ++found->second;
            }
            offset += count;
        }
    }
    for (std::size_t offset = 0; offset < helperFunctionInstructions.size();) {
        const auto count = helperFunctionInstructions[offset] >> spv::WordCountShift;
        if ((helperFunctionInstructions[offset] & spv::OpCodeMask) == spv::OpFunction && count >= 5u) {
            const auto found = calls.find(helperFunctionInstructions[offset + 2u]);
            if (found != calls.end() && found->second == 1u) helperFunctionInstructions[offset + 3u] &= ~static_cast<std::uint32_t>(spv::FunctionControlDontInlineMask);
        }
        offset += count;
    }
}

void SpirvModule::BeginHelperFunction() {
    if (inHelperFunction) throw std::runtime_error("SpirvModule helper functions cannot nest");
    std::swap(functionInstructions, helperFunctionInstructions);
    std::swap(ballots, helperBallots);
    inHelperFunction = true;
}

void SpirvModule::EndHelperFunction() {
    if (!inHelperFunction) throw std::runtime_error("SpirvModule::EndHelperFunction without a helper function");
    std::swap(functionInstructions, helperFunctionInstructions);
    std::swap(ballots, helperBallots);
    inHelperFunction = false;
}

void SpirvModule::InlineFunctions() {
    inlineFunctions = true;
}

void SpirvModule::RequireVersion(std::uint32_t version) {
    this->version = std::max(this->version, version);
}

std::uint32_t SpirvModule::Import(const std::string& name) {
    if (const auto it = importIds.find(name); it != importIds.end()) {
        return it->second;
    }
    const auto id = AllocateId();
    importIds.emplace(name, id);
    std::vector<std::uint32_t> operands = {id};
    appendString(operands, name);
    appendInstruction(extInstImports, spv::OpExtInstImport, operands);
    return id;
}

std::uint32_t SpirvModule::declareType(std::uint32_t opcode, std::vector<std::uint32_t> key) {
    if (const auto it = declarationIds.find(key); it != declarationIds.end()) {
        return it->second;
    }
    const auto id = AllocateId();
    appendInstruction(declarations, opcode, id, std::span<const std::uint32_t>(key).subspan(2));
    declarationIds.emplace(std::move(key), id);
    return id;
}

std::uint32_t SpirvModule::declareDecoratedType(std::uint32_t opcode, std::vector<std::uint32_t> key, std::initializer_list<SpirvTypeAnnotation> annotationList) {
    if (annotationList.size() == 0) {
        return declareType(opcode, std::move(key));
    }
    const auto operandCount = key[1];
    key.push_back(static_cast<std::uint32_t>(annotationList.size()));
    for (const auto& annotation : annotationList) {
        appendOperand(key, annotation.opcode);
        key.push_back(static_cast<std::uint32_t>(annotation.operands.size()));
        key.insert(key.end(), annotation.operands.begin(), annotation.operands.end());
    }
    if (const auto it = declarationIds.find(key); it != declarationIds.end()) {
        return it->second;
    }
    const auto id = AllocateId();
    appendInstruction(declarations, opcode, id, std::span<const std::uint32_t>(key).subspan(2, operandCount));
    declarationIds.emplace(std::move(key), id);
    for (const auto& annotation : annotationList) {
        appendInstruction(annotations, annotation.opcode, id, annotation.operands);
    }
    return id;
}

std::uint32_t SpirvModule::SpecializationConstant(std::uint32_t type, std::uint32_t constantId, std::uint32_t defaultValue) {
    if (const auto found = specializationIds.find(constantId); found != specializationIds.end()) return found->second;
    const auto id = AllocateId();
    appendInstruction(declarations, spv::OpSpecConstant, type, id, defaultValue);
    AddAnnotation(spv::OpDecorate, id, spv::DecorationSpecId, constantId);
    specializationIds.emplace(constantId, id);
    return id;
}

std::uint32_t SpirvModule::declareConstant(std::uint32_t opcode, std::vector<std::uint32_t> key) {
    if (const auto it = declarationIds.find(key); it != declarationIds.end()) {
        return it->second;
    }
    const auto id = AllocateId();
    appendInstruction(declarations, opcode, key[1], id, std::span<const std::uint32_t>(key).subspan(2));
    declarationIds.emplace(std::move(key), id);
    return id;
}

std::uint32_t SpirvModule::DefineGlobalVariable(std::uint32_t pointerType, std::uint32_t storageClass) {
    const auto id = AllocateId();
    DefineGlobalVariable(id, pointerType, storageClass);
    return id;
}

void SpirvModule::DefineGlobalVariable(std::uint32_t id, std::uint32_t pointerType, std::uint32_t storageClass) {
    appendInstruction(declarations, spv::OpVariable, pointerType, id, storageClass);
}

std::uint32_t SpirvModule::DefineInitializedGlobalVariable(std::uint32_t pointerType, std::uint32_t storageClass, std::uint32_t initializer) {
    const auto id = AllocateId();
    appendInstruction(declarations, spv::OpVariable, pointerType, id, storageClass, initializer);
    return id;
}

void SpirvModule::AddMemoryModel(std::uint32_t addressingModel, std::uint32_t memoryModel) {
    appendInstruction(this->memoryModel, spv::OpMemoryModel, addressingModel, memoryModel);
}

void SpirvModule::AddName(std::uint32_t target, const std::string& name) {
    std::vector<std::uint32_t> operands = {target};
    appendString(operands, name);
    appendInstruction(debug, spv::OpName, operands);
}

void SpirvModule::AddFunction(std::span<const std::uint32_t> words) {
    AppendInstructionWords(functionInstructions, words);
}

void SpirvModule::scanBallots() {
    if (ballots.scanned > functionInstructions.size()) throw std::runtime_error("SpirvModule function instructions shrank under a subgroup ballot");
    for (auto offset = ballots.scanned; offset < functionInstructions.size();) {
        const auto wordCount = functionInstructions[offset] >> spv::WordCountShift;
        if (wordCount == 0u || wordCount > functionInstructions.size() - offset) throw std::runtime_error("SpirvModule malformed function instruction before a subgroup ballot");
        switch (functionInstructions[offset] & spv::OpCodeMask) {
        case spv::OpLabel:
        case spv::OpFunction:
        case spv::OpFunctionEnd:
        case spv::OpFunctionCall:
        case spv::OpDemoteToHelperInvocation:
            ballots.results.clear();
            break;
        default:
            break;
        }
        offset += wordCount;
    }
    ballots.scanned = functionInstructions.size();
}

void SpirvModule::AddSubgroupBallot(std::uint32_t type, std::uint32_t result, std::uint32_t scope, std::uint32_t predicate) {
    scanBallots();
    const auto [found, inserted] = ballots.results.try_emplace({type, scope, predicate}, result);
    if (inserted) {
        appendInstruction(functionInstructions, spv::OpGroupNonUniformBallot, type, result, scope, predicate);
    } else {
        appendInstruction(functionInstructions, spv::OpCopyObject, type, result, found->second);
    }
    ballots.scanned = functionInstructions.size();
}

void SpirvModule::appendString(std::vector<std::uint32_t>& words, const std::string& text) {
    const auto length = text.size();
    const auto wordCount = (length + 1u + 3u) / 4u;
    for (std::size_t i = 0; i < wordCount; i++) {
        std::uint32_t word = 0;
        for (std::size_t byte = 0; byte < 4; byte++) {
            const auto index = i * 4u + byte;
            if (index < length) {
                word |= static_cast<std::uint32_t>(static_cast<unsigned char>(text[index])) << (byte * 8u);
            }
        }
        words.push_back(word);
    }
}

SpirvDeferredPhi SpirvModule::AddDeferredPhi(std::uint32_t type, std::uint32_t result, std::size_t incomingCount) {
    if (capturing) throw std::runtime_error("SpirvModule deferred phis cannot be added inside a capture");
    std::vector<std::uint32_t> words = {spv::OpPhi, type, result};
    words.resize(words.size() + incomingCount * 2u);
    const SpirvDeferredPhi phi {functionInstructions.size()};
    AddFunction(std::span<const std::uint32_t>(words));
    unpatchedPhiIncomings += incomingCount;
    pendingDeferredPhis[phi.wordOffset] = {incomingCount, incomingCount};
    return phi;
}

void SpirvModule::PatchDeferredPhi(SpirvDeferredPhi phi, std::size_t incoming, std::uint32_t value, std::uint32_t parent) {
    if (capturing) throw std::runtime_error("SpirvModule deferred phis cannot be patched inside a capture");
    const auto it = pendingDeferredPhis.find(phi.wordOffset);
    if (it == pendingDeferredPhis.end()) {
        throw std::runtime_error("SpirvModule::PatchDeferredPhi target offset is not a pending deferred phi");
    }
    const auto [totalIncomings, remainingIncomings] = it->second;
    if (incoming >= totalIncomings || value == 0u || parent == 0u) {
        throw std::runtime_error("SpirvModule::PatchDeferredPhi received an invalid incoming index or a zero id");
    }
    const auto valueWord = phi.wordOffset + 3u + incoming * 2u;
    const auto parentWord = valueWord + 1u;
    if (functionInstructions.at(valueWord) != 0u || functionInstructions.at(parentWord) != 0u) {
        throw std::runtime_error("SpirvModule::PatchDeferredPhi target incoming pair is already patched");
    }
    functionInstructions[valueWord] = value;
    functionInstructions[parentWord] = parent;
    unpatchedPhiIncomings--;
    if (--it->second.second == 0) {
        pendingDeferredPhis.erase(it);
    }
}

}
