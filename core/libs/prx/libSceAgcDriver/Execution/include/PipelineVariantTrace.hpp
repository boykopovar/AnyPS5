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
    static constexpr std::size_t NamedImages = 16;
    static constexpr std::uint32_t LinesPerProgram = 8;
    static constexpr std::uint64_t LinesPerRun = 1500;
    static constexpr std::size_t TrackedPrograms = 65536;

    struct Module {
        std::uint64_t variantId = 0;
        std::size_t words = 0;
        std::span<const ShaderRecompiler::PipelineSpecializationConstant> constants;
        std::size_t unfoldedWords = 0;
        std::span<const ShaderRecompiler::SpecializationTraceImage> images;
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
        std::vector<ShaderRecompiler::SpecializationTraceImage> images(module.images.begin(), module.images.end());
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
        previous.unfoldedWords = module.unfoldedWords;
        previous.constants = std::move(constants);
        previous.images = std::move(images);
        return line;
    }

private:
    using Values = std::map<std::uint32_t, std::pair<std::optional<std::uint32_t>, std::optional<std::uint32_t>>>;

    struct Program {
        std::uint64_t variantId = 0;
        std::size_t words = 0;
        std::size_t unfoldedWords = 0;
        std::uint32_t pipelines = 0;
        std::uint32_t lines = 0;
        std::vector<ShaderRecompiler::PipelineSpecializationConstant> constants;
        std::vector<ShaderRecompiler::SpecializationTraceImage> images;
    };

    [[nodiscard]] static std::string text(const std::optional<std::uint32_t>& value) {
        if (!value) return "absent";
        char hex[16];
        std::snprintf(hex, sizeof(hex), "%#x", *value);
        return hex;
    }

    [[nodiscard]] static const ShaderRecompiler::SpecializationTraceImage* find(std::span<const ShaderRecompiler::SpecializationTraceImage> images, std::uint32_t image) {
        for (const auto& entry : images) {
            if (entry.image == image) return &entry;
        }
        return nullptr;
    }

    template <typename TValue>
    [[nodiscard]] static std::string counted(const ShaderRecompiler::SpecializationTraceImage* before, const ShaderRecompiler::SpecializationTraceImage* after, TValue ShaderRecompiler::SpecializationTraceImage::*field) {
        if (before == nullptr) return std::to_string(after->*field);
        if (after == nullptr || before->*field == after->*field) return std::to_string(before->*field);
        return std::to_string(before->*field) + "->" + std::to_string(after->*field);
    }

    [[nodiscard]] static std::string describeImage(std::uint32_t image, const Values& values, std::span<const ShaderRecompiler::SpecializationTraceImage> previousImages, std::span<const ShaderRecompiler::SpecializationTraceImage> images) {
        const auto* before = find(previousImages, image);
        const auto* after = find(images, image);
        std::optional<std::uint32_t> oldMode;
        std::optional<std::uint32_t> newMode;
        if (const auto found = values.find(ShaderRecompiler::PipelineSpecialization::ImageBase + image * ShaderRecompiler::PipelineSpecialization::ImageWords); found != values.end()) {
            oldMode = found->second.first;
            newMode = found->second.second;
        }
        const auto side = [](const std::optional<std::uint32_t>& value, const ShaderRecompiler::SpecializationTraceImage* entry) {
            return text(value) + " (" + (entry != nullptr ? entry->modeName : std::string("no mode list")) + ")";
        };
        auto line = "image[" + std::to_string(image) + "] mode " + side(oldMode, before) + " -> " + side(newMode, after);
        if (before == nullptr && after == nullptr) return line;
        using Image = ShaderRecompiler::SpecializationTraceImage;
        const auto counts = [&](auto field, const char* one, const char* many) {
            const auto value = counted(before, after, field);
            return value + (value == "1" ? one : many);
        };
        return line + ": " + counts(&Image::modes, " mode", " modes") + ", " + counts(&Image::sites, " access site", " access sites") + ", " + counts(&Image::bodies, " mode body", " mode bodies") + " in " + counts(&Image::switchWords, " unfolded word", " unfolded words");
    }

    [[nodiscard]] static std::string describe(std::uint64_t program, const Program& previous, const Module& module) {
        Values values;
        for (const auto& constant : previous.constants) values[constant.id].first = constant.value;
        for (const auto& constant : module.constants) values[constant.id].second = constant.value;
        std::string changes;
        std::size_t count = 0;
        std::vector<std::uint32_t> images;
        for (const auto& [id, pair] : values) {
            if (pair.first == pair.second) continue;
            if (++count <= NamedValues) changes += " " + ShaderRecompiler::SpecializationConstantName(id) + " " + text(pair.first) + "->" + text(pair.second);
            if (id < ShaderRecompiler::PipelineSpecialization::ImageBase || id >= ShaderRecompiler::PipelineSpecialization::VertexBase) continue;
            const auto image = (id - ShaderRecompiler::PipelineSpecialization::ImageBase) / ShaderRecompiler::PipelineSpecialization::ImageWords;
            if (images.empty() || images.back() != image) images.push_back(image);
        }
        if (count > NamedValues) changes += " ...";
        char variants[96];
        if (previous.variantId == module.variantId) std::snprintf(variants, sizeof(variants), "compiled variant %016llx, as before", static_cast<unsigned long long>(module.variantId));
        else std::snprintf(variants, sizeof(variants), "compiled variant %016llx -> %016llx", static_cast<unsigned long long>(previous.variantId), static_cast<unsigned long long>(module.variantId));
        char head[224];
        std::snprintf(head, sizeof(head), "pipeline %u of program 0x%llx: %zu SPIR-V words (%zu unfolded), the previous one %zu (%zu unfolded); ", previous.pipelines, static_cast<unsigned long long>(program), module.words, module.unfoldedWords, previous.words, previous.unfoldedWords);
        auto line = std::string(head) + variants + "; differs from the previous pipeline's module in " + std::to_string(count) + " of " + std::to_string(values.size()) + " values:" + changes;
        for (std::size_t index = 0; index < images.size() && index < NamedImages; ++index) line += "; " + describeImage(images[index], values, previous.images, module.images);
        if (images.size() > NamedImages) line += "; ...";
        return line;
    }

    std::mutex mutex;
    std::unordered_map<std::uint64_t, Program> programs;
    std::uint64_t printed = 0;
};

}

#endif
