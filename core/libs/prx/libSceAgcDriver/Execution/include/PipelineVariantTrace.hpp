#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_PIPELINEVARIANTTRACE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_PIPELINEVARIANTTRACE_HPP

#include "Recompiler.hpp"
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

namespace AgcDriver {

class PipelineVariantTrace {
public:
    static constexpr std::size_t DefaultMinimumWords = 100000;
    static constexpr std::size_t NamedValues = 48;
    static constexpr std::uint32_t LinesPerProgram = 8;
    static constexpr std::uint64_t LinesPerRun = 1500;
    static constexpr std::size_t TrackedPrograms = 65536;

    struct Module {
        std::uint64_t variantId = 0;
        std::size_t words = 0;
        std::span<const ShaderRecompiler::PipelineSpecializationConstant> constants;
    };

    [[nodiscard]] static std::optional<std::size_t> MinimumWords(const char* text) {
        if (text == nullptr || *text == '\0') return DefaultMinimumWords;
        std::size_t words = 0;
        const char* end = text + std::strlen(text);
        const auto parsed = std::from_chars(text, end, words);
        if (parsed.ec != std::errc{} || parsed.ptr != end) return std::nullopt;
        return words;
    }

    [[nodiscard]] std::string Next(std::uint64_t program, const Module& module, std::size_t minimumWords = 0) {
        std::vector<ShaderRecompiler::PipelineSpecializationConstant> constants(module.constants.begin(), module.constants.end());
        std::lock_guard lock(mutex);
        if (programs.size() >= TrackedPrograms && !programs.contains(program)) programs.clear();
        auto& previous = programs[program];
        std::string line;
        if (previous.pipelines++ != 0u && module.words > minimumWords && previous.lines < LinesPerProgram && printed < LinesPerRun) {
            ++previous.lines;
            ++printed;
            line = describe(program, previous, module);
        }
        previous.variantId = module.variantId;
        previous.words = module.words;
        previous.constants = std::move(constants);
        return line;
    }

private:
    struct Program {
        std::uint64_t variantId = 0;
        std::size_t words = 0;
        std::uint32_t pipelines = 0;
        std::uint32_t lines = 0;
        std::vector<ShaderRecompiler::PipelineSpecializationConstant> constants;
    };

    [[nodiscard]] static std::string text(const std::optional<std::uint32_t>& value) {
        if (!value) return "absent";
        char hex[16];
        std::snprintf(hex, sizeof(hex), "%#x", *value);
        return hex;
    }

    [[nodiscard]] static std::string describe(std::uint64_t program, const Program& previous, const Module& module) {
        std::map<std::uint32_t, std::pair<std::optional<std::uint32_t>, std::optional<std::uint32_t>>> values;
        for (const auto& constant : previous.constants) values[constant.id].first = constant.value;
        for (const auto& constant : module.constants) values[constant.id].second = constant.value;
        std::string changes;
        std::size_t count = 0;
        for (const auto& [id, pair] : values) {
            if (pair.first == pair.second) continue;
            if (++count <= NamedValues) changes += " " + ShaderRecompiler::SpecializationConstantName(id) + " " + text(pair.first) + "->" + text(pair.second);
        }
        if (count > NamedValues) changes += " ...";
        char variants[96];
        if (previous.variantId == module.variantId) std::snprintf(variants, sizeof(variants), "compiled variant %016llx, as before", static_cast<unsigned long long>(module.variantId));
        else std::snprintf(variants, sizeof(variants), "compiled variant %016llx -> %016llx", static_cast<unsigned long long>(previous.variantId), static_cast<unsigned long long>(module.variantId));
        char head[160];
        std::snprintf(head, sizeof(head), "pipeline %u of program 0x%llx: %zu SPIR-V words, the previous one %zu; ", previous.pipelines, static_cast<unsigned long long>(program), module.words, previous.words);
        return std::string(head) + variants + "; differs from the previous pipeline's module in " + std::to_string(count) + " of " + std::to_string(values.size()) + " values:" + changes;
    }

    std::mutex mutex;
    std::unordered_map<std::uint64_t, Program> programs;
    std::uint64_t printed = 0;
};

}

#endif
