#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineJournal.hpp"
#include "ShaderDiskCache.hpp"
#include "RuntimeAbi.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stop_token>
#include <syncstream>

namespace {

struct Header {
    std::uint32_t magic, format, abi, reserved;
    std::uint64_t source, device;
};
static_assert(sizeof(Header) == 32);
constexpr std::streamoff MaxJournalBytes = 1024ll * 1024 * 1024;

void StageJournal(std::istream& input, const Header& header, std::streamoff size, const std::filesystem::path& directory) {
    const auto name = ShaderRecompiler::ShaderDiskCache::PipelineJournalName();
    const auto staging = directory / (name + ".tmp");
    try {
        std::ofstream output(staging, std::ios::binary);
        if (!output.write(reinterpret_cast<const char*>(&header), sizeof(header))) throw std::runtime_error("could not write staged journal");
        std::array<char, 64 * 1024> buffer;
        for (auto remaining = size - static_cast<std::streamoff>(sizeof(header)); remaining > 0;) {
            const auto count = std::min(remaining, static_cast<std::streamoff>(buffer.size()));
            if (!input.read(buffer.data(), count)) throw std::runtime_error("journal size changed or read failed");
            if (!output.write(buffer.data(), count)) throw std::runtime_error("could not write staged journal");
            remaining -= count;
        }
        if (input.peek() != std::char_traits<char>::eof() || !input.eof() || input.bad()) throw std::runtime_error("journal size changed or read failed");
        output.close();
        if (!output) throw std::runtime_error("could not write staged journal");
        std::filesystem::rename(staging, directory / name);
    } catch (...) {
        std::error_code error;
        std::filesystem::remove(staging, error);
        throw;
    }
}

unsigned Bound(const char* value) {
    unsigned result{};
    const std::string_view text(value);
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), result);
    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() || result > 4096) throw std::runtime_error("bound must be 0 to 4096");
    return result;
}

std::string Quote(std::string_view text) {
    std::ostringstream result;
    result << '"';
    for (const unsigned char character : text) {
        if (character == '\\' || character == '"') result << '\\' << character;
        else if (character < 0x20u) result << "\\u" << std::hex << std::setw(4) << std::setfill('0') << static_cast<unsigned>(character);
        else result << character;
    }
    result << '"';
    return result.str();
}

const char* ReplayStatusName(AgcDriver::Graphics::ComputePipelineReplayStatus status) {
    switch (status) {
    case AgcDriver::Graphics::ComputePipelineReplayStatus::Built: return "built";
    case AgcDriver::Graphics::ComputePipelineReplayStatus::Present: return "present";
    case AgcDriver::Graphics::ComputePipelineReplayStatus::Building: return "building";
    case AgcDriver::Graphics::ComputePipelineReplayStatus::Empty: return "empty";
    case AgcDriver::Graphics::ComputePipelineReplayStatus::MemoryRefused: return "memory_refused";
    case AgcDriver::Graphics::ComputePipelineReplayStatus::Cancelled: return "cancelled";
    case AgcDriver::Graphics::ComputePipelineReplayStatus::Skipped: return "skipped";
    }
    return "unknown";
}

void Environment(const char* name, const char* value) {
#ifdef _WIN32
    if (_putenv_s(name, value) != 0) throw std::runtime_error("could not set environment");
#else
    if (setenv(name, value, 1) != 0) throw std::runtime_error("could not set environment");
#endif
}

}

template <typename TChar>
std::string Ascii(const TChar* text) {
    std::string result;
    for (; *text != TChar(0); ++text) {
        if (static_cast<unsigned long>(*text) > 0x7fu) throw std::runtime_error("numeric argument is not ASCII");
        result.push_back(static_cast<char>(*text));
    }
    return result;
}

template <typename TChar>
int run(int argc, TChar** argv) {
    std::filesystem::path root;
    bool discardUnstagedCache = false;
    try {
        if (argc != 6) throw std::runtime_error("usage: agc_pipeline_journal_replay JOURNAL NEW_CACHE_ROOT GRAPHICS COMPUTE THREADS\nChoose a cache root under a directory you control.");
        const auto graphicsText = Ascii(argv[3]);
        const auto computeText = Ascii(argv[4]);
        const auto threadsText = Ascii(argv[5]);
        const auto graphics = Bound(graphicsText.c_str());
        const auto compute = Bound(computeText.c_str());
        const auto threads = Bound(threadsText.c_str());
        if (threads == 0 || threads > 32) throw std::runtime_error("threads must be 1 to 32");
        const std::filesystem::path source(argv[1]);
        root = std::filesystem::path(argv[2]);
        if (std::filesystem::exists(root)) throw std::runtime_error("private cache root already exists");
        if (!std::filesystem::is_regular_file(source)) throw std::runtime_error("journal must be a regular file");
        std::ifstream input(source, std::ios::binary | std::ios::ate);
        if (!input) throw std::runtime_error("could not open journal");
        const std::streamoff size = input.tellg();
        if (size > MaxJournalBytes) throw std::runtime_error("journal exceeds 1 GiB input limit");
        Header header{};
        if (size < static_cast<std::streamoff>(sizeof(header))) throw std::runtime_error("journal header/runtime ABI mismatch");
        input.seekg(0);
        input.read(reinterpret_cast<char*>(&header), sizeof(header));
        if (!input || header.magic != 0x4c4a5041u || header.abi != ShaderRecompiler::RuntimeAbi::Version) throw std::runtime_error("journal header/runtime ABI mismatch");
        if (header.format != AgcDriver::Graphics::PipelineJournalFileFormat) throw std::runtime_error("journal format mismatch");
        if (header.source != AgcDriver::Graphics::PipelineJournalSourceVersion()) throw std::runtime_error("journal source version mismatch");
        if (!std::filesystem::create_directories(root)) throw std::runtime_error("private cache root already exists");
        discardUnstagedCache = true;
#ifdef _WIN32
        if (_wputenv_s(L"ANYPS5_SHADER_CACHE_DIR", root.wstring().c_str()) != 0) throw std::runtime_error("could not set private shader cache directory");
#else
        Environment("ANYPS5_SHADER_CACHE_DIR", root.string().c_str());
#endif
        Environment("ANYPS5_NO_SHADER_CACHE", "0");
        Environment("APS5_NO_PIPELINE_JOURNAL", "0");
        Environment("APS5_PIPELINE_JOURNAL_ENTRIES", graphicsText.c_str());
        Environment("APS5_PIPELINE_JOURNAL_COMPUTE_ENTRIES", computeText.c_str());
        Environment("APS5_PIPELINE_JOURNAL_THREADS", threadsText.c_str());
        const auto begin = std::chrono::steady_clock::now();
        auto device = std::make_unique<AgcDriver::VulkanDevice>();
        if (header.device != device->PipelineJournalFingerprint()) throw std::runtime_error("journal device fingerprint mismatch");
        const auto directory = ShaderRecompiler::ShaderDiskCache::EntryDirectory();
        if (directory.empty()) throw std::runtime_error("private cache disabled");
        std::filesystem::create_directories(directory);
        StageJournal(input, header, size, directory);
        discardUnstagedCache = false;
        {
            auto replay = AgcDriver::Graphics::StartPipelineJournalReplay(device->graphicsContext(), header.device,
                {[&](const ShaderRecompiler::RecompileResult& shader, bool push, std::stop_token stop) {
                    const auto hash = shader.spirv.ContentHash();
                    const auto identity = shader.Identity();
                    const auto write = [&](const char* event, double elapsed, const char* status) {
                        std::osyncstream line(std::cerr);
                        line << "{\"event\":" << Quote(event) << ",\"identity_low\":" << identity.low
                             << ",\"identity_high\":" << identity.high << ",\"hash_low\":" << hash.low
                             << ",\"hash_high\":" << hash.high << ",\"words\":" << shader.spirv.size()
                             << ",\"push_constants\":" << (push ? "true" : "false")
                             << ",\"elapsed_ms\":" << elapsed << ",\"status\":" << Quote(status) << "}\n";
                        line.emit();
                        std::cerr.flush();
                    };
                    const auto started = std::chrono::steady_clock::now();
                    write("compute_begin", 0, "started");
                    try {
                        const auto status = device->ReplayComputePipeline(shader, push, stop);
                        write("compute_end", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count(), ReplayStatusName(status));
                        return status;
                    } catch (...) {
                        write("compute_end", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count(), "failed");
                        throw;
                    }
                }});
            if (!replay) throw std::runtime_error("journal replay unavailable");
            replay->Wait();
        }
        const auto totals = AgcDriver::Graphics::PipelineJournalTotals();
        const double wall = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
        const bool useful = totals.replayedGraphics + totals.replayedCompute > 0;
        const bool okay = useful && totals.replayedGraphics <= graphics && totals.replayedCompute <= compute && totals.replayRejected == 0 && totals.replayFailed == 0 && totals.droppedRecords == 0;
        std::cout << "{\"ok\":" << (okay ? "true" : "false") << ",\"device\":" << Quote(device->DeviceName()) << ",\"driver\":" << Quote(device->DriverInfo())
                  << ",\"loaded_recipes\":" << totals.loadedRecipes << ",\"carried_recipes\":" << totals.carriedRecipes << ",\"loaded_modules\":" << totals.loadedModules
                  << ",\"graphics\":" << totals.replayedGraphics << ",\"compute\":" << totals.replayedCompute
                  << ",\"present\":" << totals.replayPresent << ",\"skipped\":" << totals.replaySkipped
                  << ",\"rejected\":" << totals.replayRejected << ",\"failed\":" << totals.replayFailed
                  << ",\"dropped\":" << totals.droppedRecords << ",\"load_ms\":" << totals.loadMs
                  << ",\"replay_ms\":" << totals.replayMs << ",\"device_and_replay_ms\":" << wall << "}\n";
        if (!okay) std::cerr << "replay failed or produced no useful pipelines\n";
        return okay ? 0 : 2;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        if (discardUnstagedCache) {
            ShaderRecompiler::ShaderDiskCache::Shutdown();
            std::error_code cleanupError;
            std::filesystem::remove_all(root, cleanupError);
            if (cleanupError) std::cerr << "could not remove unstaged cache root: " << cleanupError.message() << '\n';
        }
        return 1;
    }
}

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
    return run(argc, argv);
}
#else
int main(int argc, char** argv) {
    return run(argc, argv);
}
#endif
