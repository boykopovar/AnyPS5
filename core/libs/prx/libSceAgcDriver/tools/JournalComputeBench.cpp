#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineJournal.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <latch>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#endif

namespace {

struct Options {
    std::filesystem::path journal;
    std::vector<ShaderRecompiler::PipelineIdentity> identities;
    std::filesystem::path captures;
    std::filesystem::path spirv;
    std::filesystem::path output;
    std::uint64_t minimumBytes = 0;
    std::uint32_t salt = 0;
    bool list = false;
    bool salted = false;
};

std::uint64_t ParseNumber(std::string_view text, int base, std::string_view what) {
    std::uint64_t value = 0;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value, base);
    if (text.empty() || parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size()) throw std::runtime_error("invalid " + std::string(what) + ": " + std::string(text));
    return value;
}

ShaderRecompiler::PipelineIdentity ParseIdentity(std::string_view text) {
    if (text.size() != 32) throw std::runtime_error("an identity is 32 hex digits, high half first: " + std::string(text));
    return {ParseNumber(text.substr(16), 16, "identity"), ParseNumber(text.substr(0, 16), 16, "identity")};
}

std::string Hex(const ShaderRecompiler::PipelineIdentity& identity) {
    std::array<char, 33> text{};
    std::snprintf(text.data(), text.size(), "%016llx%016llx", static_cast<unsigned long long>(identity.high), static_cast<unsigned long long>(identity.low));
    return text.data();
}

Options Parse(int argc, char** argv) {
    Options result;
    for (int index = 1; index < argc; ++index) {
        const std::string_view argument(argv[index]);
        const auto value = [&] {
            if (++index == argc || *argv[index] == '\0') throw std::runtime_error("missing value for " + std::string(argument));
            return std::string_view(argv[index]);
        };
        if (argument == "--list" && !result.list) result.list = true;
        else if (argument == "--identity") result.identities.push_back(ParseIdentity(value()));
        else if (argument == "--min-bytes") result.minimumBytes = ParseNumber(value(), 10, "byte count");
        else if (argument == "--salt" && !result.salted) {
            const auto salt = ParseNumber(value(), 10, "salt");
            if (salt > std::numeric_limits<std::uint32_t>::max()) throw std::runtime_error("a salt is at most 4294967295");
            result.salt = static_cast<std::uint32_t>(salt);
            result.salted = true;
        } else if (argument == "--write-capture" && result.captures.empty()) result.captures = value();
        else if (argument == "--spirv" && result.spirv.empty()) result.spirv = value();
        else if (argument == "--output" && result.output.empty()) result.output = value();
        else if (argument.starts_with("--") || !result.journal.empty()) throw std::runtime_error("unknown or repeated argument: " + std::string(argument));
        else result.journal = argument;
    }
    if (result.journal.empty()) throw std::runtime_error("name the pipeline journal");
    if (result.list == !result.identities.empty()) throw std::runtime_error("select --list or one or more --identity");
    if (result.list && (result.salted || !result.captures.empty() || !result.spirv.empty())) throw std::runtime_error("--list takes only --min-bytes and --output");
    if (!result.spirv.empty() && result.identities.size() != 1) throw std::runtime_error("--spirv replaces the module of exactly one --identity");
    if (result.salted && result.identities.size() - 1 > std::numeric_limits<std::uint32_t>::max() - result.salt) throw std::runtime_error("the salt leaves no room for one salt per build");
    if (!result.output.empty() && std::filesystem::exists(result.output)) throw std::runtime_error("output already exists: " + result.output.string());
    return result;
}

std::vector<std::uint32_t> ReadSpirv(const std::filesystem::path& path) {
    const auto bytes = std::filesystem::file_size(path);
    if (bytes == 0 || bytes % sizeof(std::uint32_t) != 0 || bytes > AgcDriver::ComputePipelineCapture::MaxSpirvWords * sizeof(std::uint32_t)) throw std::runtime_error("not a SPIR-V module: " + path.string());
    std::vector<std::uint32_t> words(static_cast<std::size_t>(bytes / sizeof(std::uint32_t)));
    std::ifstream input(path, std::ios::binary);
    input.read(reinterpret_cast<char*>(words.data()), static_cast<std::streamsize>(bytes));
    if (!input) throw std::runtime_error("could not read " + path.string());
    return words;
}

void Salt(std::vector<std::uint32_t>& spirv, std::uint32_t salt) {
    for (std::size_t cursor = 5; cursor + 4u <= spirv.size() && (spirv[cursor] >> 16u) != 0u; cursor += spirv[cursor] >> 16u) {
        if (spirv[cursor] == ((4u << 16u) | 21u) && spirv[cursor + 2u] == 32u && spirv[cursor + 3u] == 0u) {
            const std::array<std::uint32_t, 4> constant{(4u << 16u) | 43u, spirv[cursor + 1u], spirv[3]++, salt};
            spirv.insert(spirv.begin() + static_cast<std::ptrdiff_t>(cursor + 4u), constant.begin(), constant.end());
            return;
        }
    }
    throw std::runtime_error("the module declares no 32-bit unsigned integer type to salt");
}

struct Usage {
    double cpuSeconds = 0;
    double privateMib = -1;
    double peakPrivateMib = -1;
    double workingSetMib = -1;
    double peakWorkingSetMib = -1;
};

Usage ProcessUsage() {
    Usage usage;
#ifdef _WIN32
    FILETIME created{}, exited{}, kernel{}, user{};
    const auto ticks = [](const FILETIME& time) { return static_cast<double>((static_cast<std::uint64_t>(time.dwHighDateTime) << 32u) | time.dwLowDateTime); };
    if (GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) usage.cpuSeconds = (ticks(kernel) + ticks(user)) / 1e7;
    PROCESS_MEMORY_COUNTERS_EX memory{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory))) {
        constexpr double mib = 1024.0 * 1024.0;
        usage.privateMib = static_cast<double>(memory.PrivateUsage) / mib;
        usage.peakPrivateMib = static_cast<double>(memory.PeakPagefileUsage) / mib;
        usage.workingSetMib = static_cast<double>(memory.WorkingSetSize) / mib;
        usage.peakWorkingSetMib = static_cast<double>(memory.PeakWorkingSetSize) / mib;
    }
#else
    usage.cpuSeconds = static_cast<double>(std::clock()) / CLOCKS_PER_SEC;
#endif
    return usage;
}

struct Build {
    AgcDriver::Graphics::JournalComputePipeline entry;
    AgcDriver::ComputePipelineCapture capture;
    std::uint32_t salt = 0;
    AgcDriver::ComputePipelineReplayResult result;
    double startSeconds = 0;
    double endSeconds = 0;
    std::exception_ptr error;
};

AgcDriver::Graphics::JournalComputePipeline Find(std::span<const AgcDriver::Graphics::JournalComputePipeline> entries, const ShaderRecompiler::PipelineIdentity& identity) {
    const auto matches = std::ranges::count(entries, identity, &AgcDriver::Graphics::JournalComputePipeline::identity);
    if (matches != 1) throw std::runtime_error(std::to_string(matches) + " finished compute pipelines in the journal have identity " + Hex(identity) + "; select one with exactly one");
    return *std::ranges::find(entries, identity, &AgcDriver::Graphics::JournalComputePipeline::identity);
}

std::string JsonString(std::string_view value) {
    constexpr std::string_view digits = "0123456789abcdef";
    std::string out(1, '"');
    for (const char character : value) {
        const auto byte = static_cast<unsigned char>(character);
        if (character == '"' || character == '\\') {
            out.push_back('\\');
            out.push_back(character);
        } else if (byte < 0x20u) {
            out += "\\u00";
            out.push_back(digits[byte >> 4u]);
            out.push_back(digits[byte & 0x0fu]);
        } else {
            out.push_back(character);
        }
    }
    out.push_back('"');
    return out;
}

std::string List(const Options& options, std::span<const AgcDriver::Graphics::JournalComputePipeline> entries) {
    std::ostringstream output;
    output << "{\"journal\":" << JsonString(options.journal.string()) << ",\"compute_pipelines\":" << entries.size() << ",\"min_module_bytes\":" << options.minimumBytes << ",\"listed\":[\n";
    bool first = true;
    for (const auto& entry : entries) {
        if (entry.moduleBytes < options.minimumBytes) continue;
        const auto module = AgcDriver::Graphics::ReadJournalComputeModule(options.journal, entry);
        output << (first ? "" : ",\n") << "{\"identity\":\"" << Hex(entry.identity) << "\",\"push_constants\":" << (entry.pushConstants ? "true" : "false") << ",\"module_bytes\":" << entry.moduleBytes << ",\"spirv_words\":" << module->spirv.size() << ",\"journal_offset\":" << entry.moduleOffset << '}';
        first = false;
    }
    output << "\n]}\n";
    return output.str();
}

std::string Bench(const Options& options, std::span<const AgcDriver::Graphics::JournalComputePipeline> entries) {
    const auto* statistics = std::getenv("APS5_PIPELINE_STATS");
    if (statistics != nullptr && *statistics != '\0' && std::string_view(statistics) != "0") throw std::runtime_error("unset APS5_PIPELINE_STATS before benchmarking");
    AgcDriver::VulkanDevice device(AgcDriver::VulkanDevice::CompileOnly{});
    for (const auto& identity : options.identities) {
        if (Find(entries, identity).device != device.JournalDeviceFingerprint()) throw std::runtime_error("the journal was written for another GPU or driver; its modules were recompiled for that device");
    }
    std::vector<Build> builds(options.identities.size());
    for (std::size_t index = 0; index < builds.size(); ++index) {
        auto& build = builds[index];
        build.entry = Find(entries, options.identities[index]);
        build.capture = device.DescribeComputePipeline(*AgcDriver::Graphics::ReadJournalComputeModule(options.journal, build.entry), build.entry.pushConstants);
        if (!options.spirv.empty()) build.capture.spirv = ReadSpirv(options.spirv);
        build.salt = options.salt + static_cast<std::uint32_t>(index);
        if (options.salted) Salt(build.capture.spirv, build.salt);
        if (!options.captures.empty()) std::cerr << "capture " << Hex(build.entry.identity) << ": " << build.capture.Write(options.captures).string() << '\n';
    }
    const auto before = ProcessUsage();
    const auto start = std::chrono::steady_clock::now();
    const auto seconds = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(); };
    {
        std::latch ready(static_cast<std::ptrdiff_t>(builds.size()));
        std::atomic<bool> cancelled{false};
        std::vector<std::jthread> threads;
        try {
            for (auto& build : builds) {
                threads.emplace_back([&] {
                    ready.arrive_and_wait();
                    if (cancelled.load(std::memory_order_acquire)) return;
                    try {
                        build.startSeconds = seconds();
                        build.result = device.ReplayComputePipeline(build.capture, {}, !options.spirv.empty(), false);
                        build.endSeconds = seconds();
                    } catch (...) {
                        build.error = std::current_exception();
                    }
                });
            }
        } catch (...) {
            cancelled.store(true, std::memory_order_release);
            ready.count_down(static_cast<std::ptrdiff_t>(builds.size() - threads.size()));
            throw;
        }
    }
    const auto wall = seconds();
    const auto after = ProcessUsage();
    for (const auto& build : builds) {
        if (build.error != nullptr) std::rethrow_exception(build.error);
    }
    std::ostringstream output;
    output.precision(12);
    output << "{\"schema_version\":1,\"journal\":" << JsonString(options.journal.string()) << ",\"device\":" << JsonString(builds.front().result.deviceName)
           << ",\"driver_version_raw\":" << builds.front().result.driverVersion << ",\"application_cache_policy\":\"fresh\",\"driver_cache_policy\":" << (options.salted ? "\"salted\"" : "\"uncontrolled\"")
           << ",\"spirv_source\":" << JsonString(options.spirv.empty() ? std::string("journal") : options.spirv.string()) << ",\"in_flight\":" << builds.size() << ",\"wall_seconds\":" << wall << ",\"cpu_seconds\":" << after.cpuSeconds - before.cpuSeconds << ",\"cpu_threads_mean\":" << (after.cpuSeconds - before.cpuSeconds) / wall
           << ",\"private_mib_before\":" << before.privateMib << ",\"process_peak_private_mib_before\":" << before.peakPrivateMib << ",\"process_peak_private_mib\":" << after.peakPrivateMib << ",\"working_set_mib_before\":" << before.workingSetMib << ",\"process_peak_working_set_mib_before\":" << before.peakWorkingSetMib << ",\"process_peak_working_set_mib\":" << after.peakWorkingSetMib << ",\"builds\":[\n";
    for (std::size_t index = 0; index < builds.size(); ++index) {
        const auto& build = builds[index];
        output << (index == 0 ? "" : ",\n") << "{\"identity\":\"" << Hex(build.entry.identity) << "\",\"spirv_words\":" << build.capture.spirv.size() << ",\"salt\":" << (options.salted ? std::to_string(build.salt) : "null")
               << ",\"descriptor_sets\":" << build.capture.sets.size() << ",\"bindings\":" << build.capture.sets.front().bindings.size() << ",\"specialization_constants\":" << build.capture.specialization.size()
               << ",\"push_constants\":" << (build.entry.pushConstants ? "true" : "false") << ",\"required_subgroup_size\":" << build.capture.requiredSubgroupSize
               << ",\"start_seconds\":" << build.startSeconds << ",\"end_seconds\":" << build.endSeconds << ",\"pipeline_create_ms\":" << build.result.pipelineMilliseconds << ",\"replay_total_ms\":" << build.result.totalMilliseconds << '}';
    }
    output << "\n]}\n";
    return output.str();
}

}

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--help") {
        std::cout << "agc_journal_compute_bench JOURNAL --list [--min-bytes N] [--output FILE]\n"
                     "agc_journal_compute_bench JOURNAL --identity HEX [--identity HEX]... [--salt N] [--spirv FILE] [--write-capture DIR] [--output FILE]\n"
                     "Reads finished compute pipelines from a copy of a pipeline journal written by this build. --list decodes the modules of at least N bytes and prints their SPIR-V size.\n"
                     "With --identity, describes each module's pipeline the way the title builds it and compiles all of them at once, one thread each, on a compile-only device with a fresh application cache and no dispatch.\n"
                     "Journal modules bypass SPIRV-Tools validation. --spirv FILE validates and compiles a replacement over the selected module's layout and specialization; it needs a build with ANYPS5_ENABLE_SPIRV_TOOLS=ON, which journal modules do not.\n"
                     "--salt N adds the unused constant N+i to build i, so each build compiles different module bytes; whether a driver cache keys on those bytes is the driver's choice, so check it by repeating a salt.\n"
                     "All selected builds start together and run unthrottled, unlike the title, which admits background builds by memory. Peak memory figures are the process's lifetime peaks, read before and after the builds.\n";
        return 0;
    }
    try {
        const auto options = Parse(argc, argv);
        const auto entries = AgcDriver::Graphics::ReadJournalComputePipelines(options.journal);
        const auto report = options.list ? List(options, entries) : Bench(options, entries);
        if (!options.output.empty()) {
            std::ofstream output(options.output, std::ios::binary);
            output << report;
            output.close();
            if (!output) throw std::runtime_error("could not write " + options.output.string());
        }
        std::cout << report;
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "journal compute bench: " << error.what() << '\n';
        return 1;
    }
}
