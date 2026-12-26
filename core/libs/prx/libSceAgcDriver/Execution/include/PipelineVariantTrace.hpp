#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_PIPELINEVARIANTTRACE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_PIPELINEVARIANTTRACE_HPP

#include "Recompiler.hpp"
#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <share.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace AgcDriver {

class PipelineVariantTrace {
public:
    static constexpr std::size_t DefaultMinimumWords = 100000;
    static constexpr std::size_t NamedValues = 48;
    static constexpr std::size_t NamedImages = 16;
    static constexpr std::size_t NamedDescriptors = 16;
    static constexpr std::uint32_t LinesPerProgram = 8;
    static constexpr std::uint64_t LinesPerRun = 1500;
    static constexpr std::size_t TrackedPrograms = 65536;
    static constexpr std::uint64_t BootFileBytes = std::uint64_t{64} << 20u;
    static constexpr std::size_t BootFileModules = std::size_t{1} << 18u;
    static constexpr std::size_t TooManyModules = std::numeric_limits<std::size_t>::max();
    static constexpr std::string_view BootFileHeader = "aps5 specialization variants 1";

    struct Module {
        std::uint64_t variantId = 0;
        std::size_t words = 0;
        std::span<const ShaderRecompiler::PipelineSpecializationConstant> constants;
        std::size_t unfoldedWords = 0;
        std::span<const ShaderRecompiler::SpecializationTraceImage> images;
        ShaderRecompiler::SpirvContentHash hash;
        std::span<const ShaderRecompiler::SpecializationTraceDescriptor> descriptors;
    };

    [[nodiscard]] static std::optional<std::size_t> MinimumWords(const char* text) {
        if (text == nullptr || *text == '\0') return DefaultMinimumWords;
        std::size_t words = 0;
        const char* end = text + std::strlen(text);
        const auto parsed = std::from_chars(text, end, words);
        if (parsed.ec != std::errc{} || parsed.ptr != end) return std::nullopt;
        return words;
    }

    PipelineVariantTrace() = default;
    PipelineVariantTrace(const PipelineVariantTrace&) = delete;
    PipelineVariantTrace& operator=(const PipelineVariantTrace&) = delete;
    ~PipelineVariantTrace() { closeBootFile(); }

    static constexpr std::size_t RecordFields = std::size_t{1} << 17u;
    static constexpr std::uint32_t TemporaryAttempts = 16;

    enum class Input { Opened, Special, Failed };

    [[nodiscard]] static std::FILE* CreateBootFile(const std::filesystem::path& path);
    [[nodiscard]] static bool ReplaceBootFile(const std::filesystem::path& from, const std::filesystem::path& to);
    [[nodiscard]] static Input OpenBootInput(const std::filesystem::path& path, std::FILE*& file);
    [[nodiscard]] static std::filesystem::path TemporaryPath(const std::filesystem::path& path, std::uint32_t attempt);

    [[nodiscard]] static bool ReservedName(const std::filesystem::path& path) {
        auto name = path.filename().string();
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c); });
        return name.ends_with(".lock") || name.ends_with(".tmp");
    }

    [[nodiscard]] std::string Next(std::uint64_t program, const Module& module, std::size_t minimumWords = 0) noexcept {
        try {
            if (throwForTest) throw std::runtime_error("a test failure");
            return nextPipeline(program, module, minimumWords);
        } catch (const std::exception&) {
            return {};
        }
    }

    [[nodiscard]] std::string OpenBootFile(const std::filesystem::path& path, std::uint64_t limit = BootFileBytes) noexcept {
        try {
            return openBootFile(path, limit);
        } catch (const std::exception& error) {
            try {
                return failed(path, error);
            } catch (const std::exception&) {
                return {};
            }
        }
    }

    [[nodiscard]] std::string OpenBootFile(const char* path, std::uint64_t limit = BootFileBytes) noexcept {
        try {
            return OpenBootFile(std::filesystem::path(path), limit);
        } catch (const std::exception& error) {
            try {
                return failed({}, error);
            } catch (const std::exception&) {
                return {};
            }
        }
    }

    [[nodiscard]] std::vector<std::string> NextBoot(std::uint64_t program, const Module& module, std::size_t minimumWords = 0) noexcept {
        try {
            return nextBoot(program, module, minimumWords);
        } catch (const std::exception& error) {
            try {
                auto line = failed({}, error);
                if (line.empty()) return {};
                return {std::move(line)};
            } catch (const std::exception&) {
                return {};
            }
        }
    }

    void SetBootFileFailureForTest() {
        std::lock_guard lock(mutex);
        failWritesForTest = true;
    }

    void SetBootFileInterruptionForTest() {
        std::lock_guard lock(mutex);
        interruptHeaderForTest = true;
    }

    void SetFailureForTest() {
        std::lock_guard lock(mutex);
        throwForTest = true;
    }

    void SetBootModuleLimitForTest(std::size_t modules) {
        std::lock_guard lock(mutex);
        bootModuleLimit = modules;
    }

    [[nodiscard]] std::size_t RememberedModulesForTest() {
        std::lock_guard lock(mutex);
        std::size_t modules = 0;
        for (const auto& [program, keys] : recordedThisBoot) modules += keys.size();
        return modules;
    }

private:
    [[nodiscard]] std::string nextPipeline(std::uint64_t program, const Module& module, std::size_t minimumWords) {
        std::vector<ShaderRecompiler::PipelineSpecializationConstant> constants(module.constants.begin(), module.constants.end());
        std::vector<ShaderRecompiler::SpecializationTraceImage> images(module.images.begin(), module.images.end());
        std::vector<ShaderRecompiler::SpecializationTraceDescriptor> descriptors(module.descriptors.begin(), module.descriptors.end());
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
        previous.descriptors = std::move(descriptors);
        return line;
    }

    [[nodiscard]] std::string failed(const std::filesystem::path& path, const std::exception& error) {
        std::lock_guard lock(mutex);
        bootOpen = false;
        bootModules.clear();
        closeBootFile();
        bootLock.Release();
        if (std::exchange(failureReported, true) && path.empty()) return {};
        return (path.empty() ? std::string("the boot file") : "the boot file " + path.string()) + " could not be handled (" + error.what() + "): nothing more is compared and this boot's modules are not recorded";
    }

    void closeBootFile() {
        if (bootFile != nullptr) std::fclose(bootFile);
        bootFile = nullptr;
    }

    [[nodiscard]] bool writeBootFile(std::string_view text) {
        if (failWritesForTest) return false;
        return std::fwrite(text.data(), 1u, text.size(), bootFile) == text.size() && std::fflush(bootFile) == 0;
    }

    [[nodiscard]] std::string openBootFile(const std::filesystem::path& path, std::uint64_t limit) {
        std::lock_guard lock(mutex);
        if (throwForTest) throw std::runtime_error("a test failure");
        failWritesForTest = false;
        failureReported = false;
        bootModules.clear();
        recordedThisBoot.clear();
        bootLines.clear();
        bootPrinted = 0;
        bootLimit = limit;
        bootOpen = true;
        closeBootFile();
        bootLock.Release();
        const auto name = "the boot file " + path.string();
        const std::string untouched = ": it is left as it is, nothing is compared and this boot's modules are not recorded";
        if (ReservedName(path)) return name + " ends in .lock or .tmp, as the files a recording boot keeps next to its boot file do" + untouched;
        BootLock fileLock;
        const auto lockResult = fileLock.Take(std::filesystem::path(path).concat(".lock"));
        std::error_code error;
        const bool exists = std::filesystem::exists(path, error);
        if (error) return name + " cannot be read" + untouched;
        std::string message;
        if (!exists) {
            message = name + " does not exist: nothing to compare this boot with";
        } else {
            const auto tooBig = name + " holds more than " + std::to_string(limit) + " bytes, more than a boot writes" + untouched;
            if (std::filesystem::is_regular_file(path, error) && std::filesystem::file_size(path, error) > limit && !error) return tooBig;
            std::FILE* opened = nullptr;
            const auto kind = OpenBootInput(path, opened);
            if (kind == Input::Special) return name + " is not a regular file" + untouched;
            if (kind != Input::Opened) return name + " cannot be read" + untouched;
            const std::unique_ptr<std::FILE, int (*)(std::FILE*)> input(opened, &std::fclose);
            const auto header = std::string(BootFileHeader) + '\n';
            std::string content(header.size(), '\0');
            content.resize(std::fread(content.data(), 1u, content.size(), input.get()));
            if (!content.empty() && content != header) return name + " is not a list of specialization variants" + untouched;
            std::string chunk(std::size_t{1} << 16u, '\0');
            for (std::size_t read = 0; !content.empty() && (read = std::fread(chunk.data(), 1u, chunk.size(), input.get())) > 0u;) {
                content.append(chunk.data(), read);
                if (content.size() > limit) return tooBig;
            }
            if (std::ferror(input.get()) != 0) return name + " cannot be read" + untouched;
            bool unfinished = false;
            if (content.empty()) {
                message = name + " is empty: nothing to compare this boot with";
            } else if (const auto bad = loadBootFile(content, unfinished); bad == 1u) {
                bootModules.clear();
                return name + " is not a list of specialization variants" + untouched;
            } else if (bad == TooManyModules) {
                bootModules.clear();
                return name + " holds more than " + counted(bootModuleLimit, "module") + ", more than a boot writes" + untouched;
            } else if (bad != 0u) {
                bootModules.clear();
                message = name + " has a record it cannot read (line " + std::to_string(bad) + "): nothing to compare this boot with";
            } else {
                std::size_t modules = 0;
                for (const auto& [program, list] : bootModules) modules += list.size();
                message = name + " holds " + counted(modules, "module") + " of " + counted(bootModules.size(), "program") + " from the previous boot";
                if (unfinished) message += " and an unfinished last record, which is left out";
            }
        }
        if (lockResult == BootLock::Result::Busy) return message + "; another boot is recording in it, so this boot's modules are not recorded";
        if (lockResult == BootLock::Result::Failed) return message + "; it cannot be written, so this boot's modules are not recorded";
        const auto unwritten = message + "; it cannot be written, so this boot's modules are not recorded";
        std::filesystem::path temporary;
        for (std::uint32_t attempt = 0; attempt < TemporaryAttempts && bootFile == nullptr; ++attempt) {
            temporary = TemporaryPath(path, attempt);
            bootFile = CreateBootFile(temporary);
        }
        if (bootFile == nullptr) return unwritten;
        const auto header = std::string(BootFileHeader) + '\n';
        const bool interrupted = std::exchange(interruptHeaderForTest, false);
        if (!writeBootFile(interrupted ? std::string_view(header).substr(0, header.size() / 2u) : std::string_view(header)) || interrupted || !ReplaceBootFile(temporary, path)) {
            closeBootFile();
            std::filesystem::remove(temporary, error);
            return unwritten;
        }
        bootBytes = header.size();
        bootRecords = 0;
        bootLock = std::move(fileLock);
        return message + "; this boot's modules are recorded in it";
    }

    [[nodiscard]] std::vector<std::string> nextBoot(std::uint64_t program, const Module& module, std::size_t minimumWords) {
        if (throwForTest) throw std::runtime_error("a test failure");
        if (module.words <= minimumWords) return {};
        std::vector<ShaderRecompiler::PipelineSpecializationConstant> sorted(module.constants.begin(), module.constants.end());
        std::ranges::sort(sorted, byIdAndValue);
        std::uint64_t key = 0xcbf29ce484222325ull;
        const auto mix = [&](std::uint64_t word) { key = (key ^ word) * 0x100000001b3ull; };
        mix(module.hash.low);
        mix(module.hash.high);
        for (const auto& constant : sorted) {
            mix(constant.id);
            mix(constant.value);
        }
        std::lock_guard lock(mutex);
        std::vector<std::string> lines;
        if (!bootOpen) return lines;
        if (bootFile == nullptr) {
            const auto programLines = bootLines.find(program);
            if (!bootModules.contains(program) || bootPrinted >= LinesPerRun || (programLines != bootLines.end() && programLines->second >= LinesPerProgram)) return lines;
        }
        if (recordedThisBoot.size() >= TrackedPrograms && !recordedThisBoot.contains(program)) recordedThisBoot.clear();
        if (!recordedThisBoot[program].insert(key).second) return lines;
        if (bootFile != nullptr) {
            const auto record = bootRecord(program, module, sorted);
            if (bootBytes + record.size() > bootLimit) {
                closeBootFile();
                bootLock.Release();
                lines.push_back("the boot file reached its limit of " + std::to_string(bootLimit) + " bytes: this boot's later modules are not recorded");
            } else if (bootRecords >= bootModuleLimit) {
                closeBootFile();
                bootLock.Release();
                lines.push_back("the boot file reached its limit of " + counted(bootModuleLimit, "module") + ": this boot's later modules are not recorded");
            } else {
                if (writeBootFile(record)) {
                    bootBytes += record.size();
                    ++bootRecords;
                } else {
                    closeBootFile();
                    bootLock.Release();
                    lines.push_back("the boot file could not be written: this boot's later modules are not recorded");
                }
            }
        }
        const auto found = bootModules.find(program);
        if (found == bootModules.end()) return lines;
        auto& programLines = bootLines[program];
        if (programLines >= LinesPerProgram || bootPrinted >= LinesPerRun) return lines;
        const BootModule* nearest = nullptr;
        auto fewest = std::numeric_limits<std::size_t>::max();
        for (const auto& candidate : found->second) {
            const auto count = differenceCount(candidate.constants, sorted);
            if (count == 0u && candidate.hash == module.hash) return lines;
            if (count < fewest) {
                fewest = count;
                nearest = &candidate;
            }
        }
        ++programLines;
        ++bootPrinted;
        lines.push_back("program " + hexText(program) + " against the previous boot: " + std::to_string(module.words) + " SPIR-V words (" + std::to_string(module.unfoldedWords) + " unfolded), the nearest module of " + std::to_string(found->second.size()) + " in the previous boot " + std::to_string(nearest->words) + " (" + std::to_string(nearest->unfoldedWords) + " unfolded, " + (nearest->hash == module.hash ? "the same SPIR-V" : "other SPIR-V") + "); " + differences(nearest->constants, nearest->images, sorted, module.images, "the previous boot's module"));
        return lines;
    }

    using Values = std::map<std::uint32_t, std::pair<std::optional<std::uint32_t>, std::optional<std::uint32_t>>>;
    using Constant = ShaderRecompiler::PipelineSpecializationConstant;
    using Image = ShaderRecompiler::SpecializationTraceImage;
    using Descriptor = ShaderRecompiler::SpecializationTraceDescriptor;

    struct Program {
        std::uint64_t variantId = 0;
        std::size_t words = 0;
        std::size_t unfoldedWords = 0;
        std::uint32_t pipelines = 0;
        std::uint32_t lines = 0;
        std::vector<Constant> constants;
        std::vector<Image> images;
        std::vector<Descriptor> descriptors;
    };

    struct BootModule {
        std::size_t words = 0;
        std::size_t unfoldedWords = 0;
        ShaderRecompiler::SpirvContentHash hash;
        std::vector<Constant> constants;
        std::vector<Image> images;
    };

    static bool byIdAndValue(const Constant& left, const Constant& right) {
        return std::pair{left.id, left.value} < std::pair{right.id, right.value};
    }

    [[nodiscard]] static std::string text(const std::optional<std::uint32_t>& value) {
        if (!value) return "absent";
        char hex[16];
        std::snprintf(hex, sizeof(hex), "%#x", *value);
        return hex;
    }

    [[nodiscard]] static std::string hexText(std::uint64_t value) {
        char hex[24];
        std::snprintf(hex, sizeof(hex), "0x%llx", static_cast<unsigned long long>(value));
        return hex;
    }

    [[nodiscard]] static std::string counted(std::size_t count, const char* noun) {
        return std::to_string(count) + " " + noun + (count == 1u ? "" : "s");
    }

    [[nodiscard]] static const Image* find(std::span<const Image> images, std::uint32_t image) {
        for (const auto& entry : images) {
            if (entry.image == image) return &entry;
        }
        return nullptr;
    }

    template <typename TValue>
    [[nodiscard]] static std::string counted(const Image* before, const Image* after, TValue Image::*field) {
        if (before == nullptr) return std::to_string(after->*field);
        if (after == nullptr || before->*field == after->*field) return std::to_string(before->*field);
        return std::to_string(before->*field) + "->" + std::to_string(after->*field);
    }

    [[nodiscard]] static std::string describeImage(std::uint32_t image, const Values& values, std::span<const Image> previousImages, std::span<const Image> images) {
        const auto* before = find(previousImages, image);
        const auto* after = find(images, image);
        std::optional<std::uint32_t> oldMode;
        std::optional<std::uint32_t> newMode;
        if (const auto found = values.find(ShaderRecompiler::PipelineSpecialization::ImageBase + image * ShaderRecompiler::PipelineSpecialization::ImageWords); found != values.end()) {
            oldMode = found->second.first;
            newMode = found->second.second;
        }
        const auto side = [](const std::optional<std::uint32_t>& value, const Image* entry) {
            return text(value) + " (" + (entry != nullptr ? entry->modeName : std::string("no mode list")) + ")";
        };
        auto line = "image[" + std::to_string(image) + "] mode " + side(oldMode, before) + " -> " + side(newMode, after);
        if (before == nullptr && after == nullptr) return line;
        const auto counts = [&](auto field, const char* one, const char* many) {
            const auto value = counted(before, after, field);
            return value + (value == "1" ? one : many);
        };
        return line + ": " + counts(&Image::modes, " mode", " modes") + ", " + counts(&Image::sites, " access site", " access sites") + ", " + counts(&Image::bodies, " mode body", " mode bodies") + " in " + counts(&Image::switchWords, " unfolded word", " unfolded words");
    }

    [[nodiscard]] static std::string differences(std::span<const Constant> before, std::span<const Image> beforeImages, std::span<const Constant> after, std::span<const Image> afterImages, const char* whose) {
        Values values;
        for (const auto& constant : before) values[constant.id].first = constant.value;
        for (const auto& constant : after) values[constant.id].second = constant.value;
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
        auto line = std::string("differs from ") + whose + " in " + std::to_string(count) + " of " + std::to_string(values.size()) + " values:" + changes;
        for (std::size_t index = 0; index < images.size() && index < NamedImages; ++index) line += "; " + describeImage(images[index], values, beforeImages, afterImages);
        if (images.size() > NamedImages) line += "; ...";
        return line;
    }

    [[nodiscard]] static std::string describe(std::uint64_t program, const Program& previous, const Module& module) {
        char variants[96];
        if (previous.variantId == module.variantId) std::snprintf(variants, sizeof(variants), "compiled variant %016llx, as before", static_cast<unsigned long long>(module.variantId));
        else std::snprintf(variants, sizeof(variants), "compiled variant %016llx -> %016llx", static_cast<unsigned long long>(previous.variantId), static_cast<unsigned long long>(module.variantId));
        char head[224];
        std::snprintf(head, sizeof(head), "pipeline %u of program 0x%llx: %zu SPIR-V words (%zu unfolded), the previous one %zu (%zu unfolded); ", previous.pipelines, static_cast<unsigned long long>(program), module.words, module.unfoldedWords, previous.words, previous.unfoldedWords);
        return std::string(head) + variants + "; " + differences(previous.constants, previous.images, module.constants, module.images, "the previous pipeline's module") + rawDescriptors(previous.descriptors, module.descriptors);
    }

    [[nodiscard]] static std::string rawDescriptor(const Descriptor& descriptor) {
        std::string words;
        char word[12];
        for (std::uint32_t index = 0; index < descriptor.dwordCount && index < descriptor.dwords.size(); ++index) {
            std::snprintf(word, sizeof(word), " %08x", descriptor.dwords[index]);
            words += word;
        }
        return words + (descriptor.null ? " (null)" : " (bound)");
    }

    [[nodiscard]] static std::string rawDescriptors(std::span<const Descriptor> before, std::span<const Descriptor> after) {
        std::string text;
        std::size_t count = 0;
        for (const auto& entry : after) {
            const auto old = std::ranges::find_if(before, [&](const Descriptor& candidate) { return candidate.image == entry.image && candidate.slot == entry.slot; });
            if (old == before.end() || old->null == entry.null) continue;
            if (++count > NamedDescriptors) return text + "; ...";
            text += std::string("; ") + (entry.image ? "image[" : "buffer[") + std::to_string(entry.slot) + "] raw" + rawDescriptor(*old) + " ->" + rawDescriptor(entry);
        }
        return text;
    }

    [[nodiscard]] static std::size_t differenceCount(std::span<const Constant> before, std::span<const Constant> after) {
        std::size_t count = 0;
        std::size_t left = 0;
        std::size_t right = 0;
        while (left < before.size() || right < after.size()) {
            if (right == after.size() || (left < before.size() && before[left].id < after[right].id)) {
                ++count;
                ++left;
            } else if (left == before.size() || after[right].id < before[left].id) {
                ++count;
                ++right;
            } else {
                count += before[left].value != after[right].value ? 1u : 0u;
                ++left;
                ++right;
            }
        }
        return count;
    }

    [[nodiscard]] static bool fields(std::string_view line, char separator, std::size_t most, std::vector<std::string_view>& parts) {
        parts.clear();
        for (std::size_t start = 0;;) {
            if (parts.size() == most) return false;
            const auto end = line.find(separator, start);
            parts.push_back(line.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start));
            if (end == std::string_view::npos) return true;
            start = end + 1u;
        }
    }

    template <typename TValue>
    [[nodiscard]] static bool number(std::string_view text, TValue& value, int base) {
        const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value, base);
        return !text.empty() && parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size();
    }

    [[nodiscard]] static bool parseRecord(std::string_view line, std::uint64_t& program, BootModule& module) {
        std::vector<std::string_view> tokens;
        std::size_t count = 0;
        if (!fields(line, ' ', RecordFields, tokens) || tokens.size() < 6u || !number(tokens[0], program, 16) || !number(tokens[1], module.words, 10) || !number(tokens[2], module.unfoldedWords, 10) || !number(tokens[4], count, 10) || count > tokens.size() - 6u) return false;
        std::vector<std::string_view> hash;
        if (!fields(tokens[3], ',', 2u, hash) || hash.size() != 2u || !number(hash[0], module.hash.low, 16) || !number(hash[1], module.hash.high, 16)) return false;
        std::vector<std::string_view> pair;
        for (std::size_t index = 0; index < count; ++index) {
            Constant constant{};
            if (!fields(tokens[5u + index], '=', 2u, pair) || pair.size() != 2u || !number(pair[0], constant.id, 16) || !number(pair[1], constant.value, 16)) return false;
            module.constants.push_back(constant);
        }
        std::size_t images = 0;
        if (!number(tokens[5u + count], images, 10) || images != tokens.size() - 6u - count) return false;
        std::vector<std::string_view> parts;
        for (std::size_t index = 0; index < images; ++index) {
            Image image;
            if (!fields(tokens[6u + count + index], ',', 6u, parts) || parts.size() != 6u || !number(parts[0], image.image, 10) || !number(parts[1], image.modes, 10) || !number(parts[2], image.sites, 10) || !number(parts[3], image.bodies, 10) || !number(parts[4], image.switchWords, 10)) return false;
            image.modeName = std::string(parts[5]);
            std::ranges::replace(image.modeName, '+', ' ');
            module.images.push_back(std::move(image));
        }
        std::ranges::sort(module.constants, byIdAndValue);
        return true;
    }

    [[nodiscard]] std::size_t loadBootFile(std::string_view content, bool& unfinished) {
        auto end = content.find('\n');
        if (end == std::string_view::npos || content.substr(0, end) != BootFileHeader) return 1u;
        std::size_t modules = 0;
        for (std::size_t start = end + 1u, number = 2;; ++number) {
            end = content.find('\n', start);
            if (end == std::string_view::npos) {
                unfinished = start < content.size();
                return 0u;
            }
            std::uint64_t program = 0;
            BootModule module;
            if (!parseRecord(content.substr(start, end - start), program, module)) return number;
            if (++modules > bootModuleLimit) return TooManyModules;
            bootModules[program].push_back(std::move(module));
            start = end + 1u;
        }
    }

    [[nodiscard]] static std::string bootRecord(std::uint64_t program, const Module& module, std::span<const Constant> sorted) {
        char text[128];
        std::snprintf(text, sizeof(text), "%llx %zu %zu %llx,%llx %zu", static_cast<unsigned long long>(program), module.words, module.unfoldedWords, static_cast<unsigned long long>(module.hash.low), static_cast<unsigned long long>(module.hash.high), sorted.size());
        std::string record = text;
        for (const auto& constant : sorted) {
            std::snprintf(text, sizeof(text), " %x=%x", constant.id, constant.value);
            record += text;
        }
        record += " " + std::to_string(module.images.size());
        for (const auto& image : module.images) {
            auto modeName = image.modeName;
            std::ranges::replace(modeName, ' ', '+');
            record += " " + std::to_string(image.image) + "," + std::to_string(image.modes) + "," + std::to_string(image.sites) + "," + std::to_string(image.bodies) + "," + std::to_string(image.switchWords) + "," + modeName;
        }
        return record + "\n";
    }

    class BootLock {
    public:
        enum class Result { Held, Busy, Failed };

        BootLock() = default;
        BootLock(const BootLock&) = delete;
        BootLock& operator=(const BootLock&) = delete;
        BootLock(BootLock&& other) noexcept : handle(std::exchange(other.handle, Closed)) {}
        BootLock& operator=(BootLock&& other) noexcept {
            if (this != &other) {
                Release();
                handle = std::exchange(other.handle, Closed);
            }
            return *this;
        }
        ~BootLock() { Release(); }

        [[nodiscard]] Result Take(const std::filesystem::path& path) {
            Release();
#ifdef _WIN32
            handle = _wfsopen(path.c_str(), L"abN", _SH_DENYRW);
            if (handle != Closed) return Result::Held;
            unsigned long code = 0;
            _get_doserrno(&code);
            return code == 32u || code == 33u ? Result::Busy : Result::Failed;
#else
            const int descriptor = ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
            if (descriptor < 0) return Result::Failed;
            if (::flock(descriptor, LOCK_EX | LOCK_NB) != 0) {
                const bool busy = errno == EWOULDBLOCK;
                ::close(descriptor);
                return busy ? Result::Busy : Result::Failed;
            }
            handle = descriptor;
            return Result::Held;
#endif
        }

        void Release() {
#ifdef _WIN32
            if (handle != Closed) std::fclose(handle);
#else
            if (handle != Closed) ::close(handle);
#endif
            handle = Closed;
        }

    private:
#ifdef _WIN32
        static constexpr std::FILE* Closed = nullptr;
        std::FILE* handle = Closed;
#else
        static constexpr int Closed = -1;
        int handle = Closed;
#endif
    };

    std::mutex mutex;
    std::unordered_map<std::uint64_t, Program> programs;
    std::uint64_t printed = 0;
    bool bootOpen = false;
    BootLock bootLock;
    std::FILE* bootFile = nullptr;
    bool failWritesForTest = false;
    bool interruptHeaderForTest = false;
    bool throwForTest = false;
    bool failureReported = false;
    std::uint64_t bootBytes = 0;
    std::uint64_t bootLimit = BootFileBytes;
    std::size_t bootModuleLimit = BootFileModules;
    std::size_t bootRecords = 0;
    std::unordered_map<std::uint64_t, std::vector<BootModule>> bootModules;
    std::unordered_map<std::uint64_t, std::unordered_set<std::uint64_t>> recordedThisBoot;
    std::unordered_map<std::uint64_t, std::uint32_t> bootLines;
    std::uint64_t bootPrinted = 0;
};

}

#endif
