#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_TOOLS_PIPELINEWARMPOLICY_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_TOOLS_PIPELINEWARMPOLICY_HPP

#include "prx/libSceAgcDriver/Graphics/include/PipelineInputs.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineJournal.hpp"
#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#ifndef _WIN32
#include <cstring>
#include <sys/resource.h>
#endif

namespace AgcDriver::PipelineWarm {

inline constexpr std::uint64_t MiB = std::uint64_t{1} << 20u;
inline constexpr std::uint64_t MaximumCapMiB = 20480;

struct Options {
    std::filesystem::path cacheRoot;
    std::optional<std::uint64_t> key;
    std::optional<std::uint64_t> retranslateFrom;
    std::optional<std::filesystem::path> inputs;
    unsigned workers = 6;
    unsigned batch = 256;
    bool dryRun = false;
    bool probe = false;
    bool job = true;
    std::uint64_t stopMiB = 9728;
    std::uint64_t killMiB = 8192;
    std::uint64_t reserveMiB = 11776;
    std::optional<std::uint64_t> capMiB;
    unsigned cpuPercent = 60;
    bool help = false;
};

inline std::string Hex(std::uint64_t value) {
    char text[17];
    std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(value));
    return text;
}

inline std::filesystem::path WarmFile(const Options& options, const std::filesystem::path& directory) {
    if (options.inputs) return std::filesystem::absolute(*options.inputs);
    if (options.retranslateFrom) return std::filesystem::absolute(Graphics::PipelineInputsFile(options.cacheRoot / Hex(*options.retranslateFrom)));
    return Graphics::PipelineJournalFile(directory);
}

enum class MemoryAction { Continue, Stop, Kill };

inline std::uint64_t ParseNumber(std::string_view option, std::string_view text, std::uint64_t minimum, std::uint64_t maximum, int base = 10) {
    std::uint64_t value = 0;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value, base);
    if (text.empty() || parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() || value < minimum || value > maximum) {
        throw std::runtime_error(std::string(option) + " needs a number from " + std::to_string(minimum) + " to " + std::to_string(maximum) + (base == 16 ? " in hexadecimal" : "") + ", not '" + std::string(text) + "'");
    }
    return value;
}

inline Options Parse(std::span<const std::string_view> arguments) {
    Options options;
    bool seenCap = false;
    bool seenCpu = false;
    bool seenBatch = false;
    for (std::size_t index = 0; index < arguments.size(); ++index) {
        const auto argument = arguments[index];
        const auto value = [&]() -> std::string_view {
            if (++index == arguments.size()) throw std::runtime_error(std::string(argument) + " needs a value");
            return arguments[index];
        };
        if (argument == "--help") options.help = true;
        else if (argument == "--cache-root" && options.cacheRoot.empty()) {
            const auto root = value();
            if (root.empty()) throw std::runtime_error("--cache-root needs a directory");
            options.cacheRoot = std::filesystem::path(std::string(root));
        }
        else if (argument == "--key" && !options.key) options.key = ParseNumber(argument, value(), 0, UINT64_MAX, 16);
        else if (argument == "--retranslate" && !options.retranslateFrom) options.retranslateFrom = ParseNumber(argument, value(), 0, UINT64_MAX, 16);
        else if (argument == "--inputs" && !options.inputs) {
            const auto file = value();
            if (file.empty()) throw std::runtime_error("--inputs needs a file");
            options.inputs = std::filesystem::path(file);
        }
        else if (argument == "--workers") options.workers = static_cast<unsigned>(ParseNumber(argument, value(), 1, 64));
        else if (argument == "--batch" && !seenBatch) {
            seenBatch = true;
            options.batch = static_cast<unsigned>(ParseNumber(argument, value(), 1, 1u << 20u));
        }
        else if (argument == "--dry-run") options.dryRun = true;
        else if (argument == "--probe") options.probe = true;
        else if (argument == "--no-job") options.job = false;
        else if (argument == "--stop-free-mib") options.stopMiB = ParseNumber(argument, value(), 1, 1u << 24u);
        else if (argument == "--kill-free-mib") options.killMiB = ParseNumber(argument, value(), 1, 1u << 24u);
        else if (argument == "--reserve-mib") options.reserveMiB = ParseNumber(argument, value(), 1, 1u << 24u);
        else if (argument == "--memory-cap-mib" && !seenCap) {
            seenCap = true;
            options.capMiB = ParseNumber(argument, value(), 0, 1u << 24u);
        }
        else if (argument == "--cpu-percent" && !seenCpu) {
            seenCpu = true;
            options.cpuPercent = static_cast<unsigned>(ParseNumber(argument, value(), 1, 100));
        }
        else throw std::runtime_error("unknown or repeated argument: " + std::string(argument));
    }
    if (options.help) return options;
#ifndef _WIN32
    if (seenCpu) throw std::runtime_error("--cpu-percent caps the CPU rate of the Windows job object; other hosts have no such cap");
#endif
    if (seenCpu && !options.job) throw std::runtime_error("--cpu-percent needs the job object that --no-job turns off");
#ifdef _WIN32
    if (seenCap && !options.job) throw std::runtime_error("--memory-cap-mib is enforced by the job object that --no-job turns off");
#endif
    if (options.cacheRoot.empty()) throw std::runtime_error("--cache-root DIRECTORY is required: the root the title's shader cache uses");
    if (options.probe) options.dryRun = true;
    if (options.inputs && options.retranslateFrom) throw std::runtime_error("use either --inputs or --retranslate");
    if ((options.inputs || options.retranslateFrom) && options.dryRun) throw std::runtime_error("retranslation needs build mode");
    if (seenBatch && !options.inputs && !options.retranslateFrom) throw std::runtime_error("--batch sizes the recipe batches of --retranslate or --inputs");
    if (options.killMiB >= options.stopMiB) throw std::runtime_error("--kill-free-mib must be below --stop-free-mib");
    if (options.stopMiB > options.reserveMiB) throw std::runtime_error("--reserve-mib must be at least --stop-free-mib");
    return options;
}

inline MemoryAction Judge(std::uint64_t availableBytes, const Options& options) {
    if (availableBytes < options.killMiB * MiB) return MemoryAction::Kill;
    if (availableBytes < options.stopMiB * MiB) return MemoryAction::Stop;
    return MemoryAction::Continue;
}

inline std::uint64_t MemoryCapBytes(std::uint64_t availableBytes, const Options& options) {
#ifdef _WIN32
    if (!options.job) return 0;
#endif
    if (options.capMiB) return *options.capMiB * MiB;
    const auto reserve = options.reserveMiB * MiB;
    if (availableBytes <= reserve) return 0;
    return std::min(MaximumCapMiB * MiB, availableBytes - reserve);
}

inline bool MayStart(std::uint64_t availableBytes, const Options& options) {
    return availableBytes > options.reserveMiB * MiB;
}

enum class JournalOutcome { Done, Failed, Uncovered };

inline JournalOutcome JudgeJournal(bool headerValid, std::uint64_t failed, std::uint64_t rejected) {
    if (!headerValid || failed != 0) return JournalOutcome::Failed;
    return rejected != 0 ? JournalOutcome::Uncovered : JournalOutcome::Done;
}

#ifndef _WIN32
inline void LowerProcessPriority(int niceness) {
    errno = 0;
    const int current = getpriority(PRIO_PROCESS, 0);
    if (current == -1 && errno != 0) throw std::runtime_error(std::string("getpriority failed: ") + std::strerror(errno));
    if (current >= niceness) return;
    if (setpriority(PRIO_PROCESS, 0, niceness) != 0) throw std::runtime_error(std::string("setpriority failed: ") + std::strerror(errno));
}
#endif

}

#endif
