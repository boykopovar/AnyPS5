#ifndef CORE_SHADER_RECOMPILIER_SPIRVBACKEND_INCLUDE_SPIRVBACKEND_SPIRVMODULE_HPP
#define CORE_SHADER_RECOMPILIER_SPIRVBACKEND_INCLUDE_SPIRVBACKEND_SPIRVMODULE_HPP

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <spirv/unified1/spirv.hpp>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ShaderRecompiler {

struct SpirvTypeAnnotation {
    std::uint32_t opcode = 0;
    std::vector<std::uint32_t> operands;
};

struct SpirvDeferredPhi {
    std::size_t wordOffset = 0;
};

class SpirvModule {
private:
    template<typename TOperand>
    static constexpr bool wordSized = (std::is_integral_v<TOperand> || std::is_enum_v<TOperand>) && sizeof(TOperand) <= sizeof(std::uint32_t);

    template<typename TOperand>
    static std::uint32_t narrowWord(TOperand operand) {
        return static_cast<std::uint32_t>(operand);
    }

public:
    explicit SpirvModule(std::uint32_t version = 0x00010300u);
    [[nodiscard]] std::uint32_t AllocateId();
    [[nodiscard]] std::uint32_t SpecializationConstant(std::uint32_t type, std::uint32_t constantId, std::uint32_t defaultValue);
    void EmitCapability(std::uint32_t capability);
    void EmitExtension(const std::string& extensionName);
    void EmitEntryPoint(std::uint32_t executionModel, std::uint32_t entryPointId, const std::string& entryPointName, const std::vector<std::uint32_t>& interfaceIds);
    void EmitTypeDeclaration(std::vector<std::uint32_t> words);
    void EmitGlobalVariable(std::vector<std::uint32_t> words);
    void EmitFunctionInstruction(std::vector<std::uint32_t> words);
    [[nodiscard]] std::vector<std::uint32_t> Finalize() const;
    static void CompactOversizedIds(std::span<std::uint32_t> words);

    void RequireVersion(std::uint32_t version);
    [[nodiscard]] std::uint32_t Import(const std::string& name);
    [[nodiscard]] std::uint32_t DefineGlobalVariable(std::uint32_t pointerType, std::uint32_t storageClass);
    void DefineGlobalVariable(std::uint32_t id, std::uint32_t pointerType, std::uint32_t storageClass);
    [[nodiscard]] std::uint32_t DefineInitializedGlobalVariable(std::uint32_t pointerType, std::uint32_t storageClass, std::uint32_t initializer);
    void AddMemoryModel(std::uint32_t addressingModel, std::uint32_t memoryModel);
    void AddName(std::uint32_t target, const std::string& name);
    void AddFunction(std::span<const std::uint32_t> words);
    void AddSubgroupBallot(std::uint32_t type, std::uint32_t result, std::uint32_t scope, std::uint32_t predicate);
    void BeginHelperFunction();
    void EndHelperFunction();
    [[nodiscard]] bool InHelperFunction() const { return inHelperFunction; }
    void BeginCapture();
    [[nodiscard]] std::vector<std::uint32_t> EndCapture();
    [[nodiscard]] bool Capturing() const { return capturing; }
    [[nodiscard]] std::span<const std::uint32_t> ExtInstImportWords() const { return extInstImports; }
    void AppendCaptured(std::span<const std::uint32_t> words);
    void AbandonCapture() noexcept;
    void AppendHelperFunction(std::span<const std::uint32_t> words);
    [[nodiscard]] const std::unordered_set<std::uint32_t>& ModuleScopeResults() const;
    [[nodiscard]] std::optional<std::uint32_t> FunctionResultType(std::uint32_t id) const;
    [[nodiscard]] bool FunctionLabel(std::uint32_t id) const;
    [[nodiscard]] bool Decorated(std::uint32_t target, std::uint32_t decoration) const;
    [[nodiscard]] std::vector<std::uint32_t> DecorationKey(std::uint32_t target) const;
    [[nodiscard]] bool ValueType(std::uint32_t type) const;
    void RemoveDecorationsAndNames(const std::unordered_set<std::uint32_t>& targets);
    void AllowInliningSingleCalls(std::span<const std::uint32_t> functions);
    [[nodiscard]] std::size_t FunctionSize() const;
    void ReplaceFunctionRange(std::size_t offset, std::size_t words, std::vector<std::uint32_t> replacement, std::unordered_set<std::uint32_t> removed);
    void ApplyFunctionReplacements();
    [[nodiscard]] std::size_t PendingDeferredPhis() const { return pendingDeferredPhis.size() + unpatchedPhiIncomings; }
    void InlineFunctions();
    [[nodiscard]] SpirvDeferredPhi AddDeferredPhi(std::uint32_t type, std::uint32_t result, std::size_t incomingCount);
    void PatchDeferredPhi(SpirvDeferredPhi phi, std::size_t incoming, std::uint32_t value, std::uint32_t parent);

    template<typename... TOperands>
    std::uint32_t Type(std::uint32_t opcode, const TOperands&... operands) {
        return declareType(opcode, makeTypeKey(opcode, operands...));
    }

    std::uint32_t Type(std::uint32_t opcode) {
        const std::uint32_t key[2] = {opcode, 0u};
        return interned(key, 2u, [this, opcode]() { return declareType(opcode, makeTypeKey(opcode)); });
    }

    template<typename TWord>
    requires wordSized<TWord>
    std::uint32_t Type(std::uint32_t opcode, TWord width) {
        const auto narrowed = narrowWord(width);
        const std::uint32_t key[3] = {opcode, 1u, narrowed};
        return interned(key, 3u, [this, opcode, width]() { return declareType(opcode, makeTypeKey(opcode, width)); });
    }

    template<typename TWord, typename TSign>
    requires (wordSized<TWord> && wordSized<TSign>)
    std::uint32_t Type(std::uint32_t opcode, TWord width, TSign signness) {
        const auto narrowedWidth = narrowWord(width);
        const auto narrowedSignness = narrowWord(signness);
        const std::uint32_t key[4] = {opcode, 2u, narrowedWidth, narrowedSignness};
        return interned(key, 4u, [this, opcode, width, signness]() { return declareType(opcode, makeTypeKey(opcode, width, signness)); });
    }

    template<typename... TOperands>
    std::uint32_t DecoratedType(std::uint32_t opcode, std::initializer_list<SpirvTypeAnnotation> annotations, const TOperands&... operands) {
        return declareDecoratedType(opcode, makeTypeKey(opcode, operands...), annotations);
    }

    template<typename... TOperands>
    std::uint32_t Constant(std::uint32_t opcode, std::uint32_t type, const TOperands&... operands) {
        std::vector<std::uint32_t> key;
        key.reserve(2u + (0u + ... + operandWordCount(operands)));
        appendOperands(key, opcode, type, operands...);
        return declareConstant(opcode, std::move(key));
    }

    std::uint32_t Constant(std::uint32_t opcode, std::uint32_t type) {
        const std::uint32_t key[2] = {opcode, type};
        return interned(key, 2u, [this, opcode, type]() {
            std::vector<std::uint32_t> keyWords;
            keyWords.reserve(2u);
            appendOperands(keyWords, opcode, type);
            return declareConstant(opcode, std::move(keyWords));
        });
    }

    template<typename TValue>
    requires wordSized<TValue>
    std::uint32_t Constant(std::uint32_t opcode, std::uint32_t type, TValue value) {
        const auto narrowed = narrowWord(value);
        const std::uint32_t key[3] = {opcode, type, narrowed};
        return interned(key, 3u, [this, opcode, type, value]() {
            std::vector<std::uint32_t> keyWords;
            keyWords.reserve(3u);
            appendOperands(keyWords, opcode, type, value);
            return declareConstant(opcode, std::move(keyWords));
        });
    }

    template<typename... TOperands>
    void AddExecutionMode(std::uint32_t entryPoint, std::uint32_t mode, const TOperands&... operands) {
        appendInstruction(executionModes, spv::OpExecutionMode, entryPoint, mode, operands...);
    }

    template<typename... TOperands>
    void AddAnnotation(std::uint32_t opcode, const TOperands&... operands) {
        appendInstruction(annotations, opcode, operands...);
    }

    template<typename... TOperands>
    void AddFunction(std::uint32_t opcode, const TOperands&... operands) {
        appendInstruction(functionInstructions, opcode, operands...);
    }

private:
    static constexpr std::size_t DeclarationCacheSize = 512;
    static constexpr std::size_t DeclarationCacheProbes = 8;
    static constexpr std::size_t MaxCachedDeclarationWords = 4;

    struct DeclarationSlot {
        std::array<std::uint32_t, MaxCachedDeclarationWords> words = {};
        std::uint32_t length = 0;
        std::uint32_t id = 0;
    };

    static std::size_t declarationCacheSlot(const std::uint32_t* words, std::uint32_t length) {
        std::uint64_t hash = 14695981039346656037ull;
        for (std::uint32_t index = 0; index < length; index++) {
            hash ^= words[index];
            hash *= 1099511628211ull;
        }
        return static_cast<std::size_t>(hash) & (DeclarationCacheSize - 1u);
    }

    template<typename TDeclare>
    std::uint32_t interned(const std::uint32_t* words, std::uint32_t length, TDeclare&& declare) {
        const auto start = declarationCacheSlot(words, length);
        std::size_t target = start;
        for (std::size_t probe = 0; probe < DeclarationCacheProbes; ++probe) {
            const auto index = (start + probe) & (DeclarationCacheSize - 1u);
            auto& slot = declarationCache[index];
            if (slot.id == 0) {
                target = index;
                break;
            }
            if (slot.length == length && std::equal(words, words + length, slot.words.begin())) {
                return slot.id;
            }
        }
        const auto id = declare();
        auto& slot = declarationCache[target];
        std::copy(words, words + length, slot.words.begin());
        slot.length = length;
        slot.id = id;
        return id;
    }

    std::map<std::uint32_t, std::uint32_t> specializationIds;
    static void appendOperand(std::vector<std::uint32_t>& words, std::uint32_t value) {
        words.push_back(value);
    }

    static void appendOperand(std::vector<std::uint32_t>& words, std::int32_t value) {
        words.push_back(static_cast<std::uint32_t>(value));
    }

    template<typename TEnum>
    requires std::is_enum_v<TEnum>
    static void appendOperand(std::vector<std::uint32_t>& words, TEnum value) {
        static_assert(sizeof(TEnum) == sizeof(std::uint32_t));
        words.push_back(static_cast<std::uint32_t>(value));
    }

    static void appendOperand(std::vector<std::uint32_t>& words, std::span<const std::uint32_t> values) {
        words.insert(words.end(), values.begin(), values.end());
    }

    template<typename... TOperands>
    static void appendOperands(std::vector<std::uint32_t>& words, const TOperands&... operands) {
        (appendOperand(words, operands), ...);
    }

    template<typename T>
    static std::size_t operandWordCount(const T& operand) {
        if constexpr (std::is_integral_v<T> || std::is_enum_v<T>) {
            return 1;
        } else {
            return std::size(operand);
        }
    }

    template<typename... TOperands>
    static std::vector<std::uint32_t> makeTypeKey(std::uint32_t opcode, const TOperands&... operands) {
        const auto operandCount = static_cast<std::uint32_t>((0u + ... + operandWordCount(operands)));
        std::vector<std::uint32_t> key;
        key.reserve(2u + operandCount);
        appendOperands(key, opcode, operandCount, operands...);
        return key;
    }

    template<typename... TOperands>
    static void appendInstruction(std::vector<std::uint32_t>& section, std::uint32_t opcode, const TOperands&... operands) {
        const auto offset = section.size();
        appendOperands(section, opcode, operands...);
        const auto wordCount = static_cast<std::uint32_t>(section.size() - offset);
        if (wordCount > 0xffffu) {
            throw std::runtime_error("SpirvModule instruction length exceeds maximum SPIR-V word count");
        }
        section[offset] |= wordCount << spv::WordCountShift;
    }

    std::uint32_t declareType(std::uint32_t opcode, std::vector<std::uint32_t> key);
    std::uint32_t declareDecoratedType(std::uint32_t opcode, std::vector<std::uint32_t> key, std::initializer_list<SpirvTypeAnnotation> annotationList);
    std::uint32_t declareConstant(std::uint32_t opcode, std::vector<std::uint32_t> key);
    static void appendString(std::vector<std::uint32_t>& words, const std::string& text);

    std::uint32_t nextId = 1;
    std::uint32_t version = 0x00010300u;
    std::vector<std::uint32_t> extInstImports;
    std::vector<std::uint32_t> memoryModel;
    std::vector<std::uint32_t> executionModes;
    std::vector<std::uint32_t> debug;
    std::vector<std::uint32_t> annotations;
    std::vector<std::uint32_t> declarations;
    std::set<std::uint32_t> requiredCapabilities;
    std::set<std::string> requiredExtensions;
    std::map<std::string, std::uint32_t> importIds;
    std::map<std::vector<std::uint32_t>, std::uint32_t> declarationIds;
    std::array<DeclarationSlot, DeclarationCacheSize> declarationCache = {};
    std::size_t unpatchedPhiIncomings = 0;
    std::map<std::size_t, std::pair<std::size_t, std::size_t>> pendingDeferredPhis;
    std::vector<std::uint32_t> capabilities;
    std::vector<std::uint32_t> extensions;
    std::vector<std::uint32_t> entryPoints;
    std::vector<std::uint32_t> typeDeclarations;
    std::vector<std::uint32_t> globalVariables;
    std::vector<std::uint32_t> functionInstructions;
    std::vector<std::uint32_t> helperFunctionInstructions;
    struct BlockBallots {
        std::map<std::array<std::uint32_t, 3>, std::uint32_t> results;
        std::size_t scanned = 0;
    };
    BlockBallots ballots;
    BlockBallots helperBallots;
    std::vector<std::uint32_t> capturedInstructions;
    BlockBallots capturedBallots;
    void scanBallots();
    struct ResultIndex {
        std::array<std::size_t, 6> scanned{};
        std::unordered_set<std::uint32_t> moduleScope;
        std::unordered_map<std::uint32_t, std::uint32_t> functionTypes;
        std::unordered_set<std::uint32_t> functionLabels;
        std::size_t annotationsScanned = 0;
        std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> decorations;
        std::unordered_map<std::uint32_t, std::vector<std::vector<std::uint32_t>>> decorationWords;
        std::unordered_map<std::uint32_t, bool> valueTypes;
    };
    mutable ResultIndex resultIndex;
    std::unordered_set<std::uint32_t> droppedTargets;
    struct FunctionReplacement {
        std::size_t offset = 0;
        std::size_t words = 0;
        std::vector<std::uint32_t> replacement;
        std::unordered_set<std::uint32_t> removed;
    };
    std::vector<FunctionReplacement> functionReplacements;
    void indexResults() const;
    void indexAnnotations() const;
    bool computeValueType(std::uint32_t type) const;
    bool capturing = false;
    bool inHelperFunction = false;
    bool inlineFunctions = false;
};

}

#endif
