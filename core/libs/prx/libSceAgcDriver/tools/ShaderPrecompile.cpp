#include "ShaderPrecompileCore.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

struct Options {
    std::vector<std::filesystem::path> inputs;
    std::vector<std::filesystem::path> requestJournals;
    std::filesystem::path cacheDir;
    AgcShaderPrecompile::StageFilter stageFilter = AgcShaderPrecompile::StageFilter::All;
    unsigned threads = 0;
    std::size_t limit = 0;
    bool statsOnly = false;
    bool showHelp = false;
};

void PrintUsage(std::ostream& out) {
    out << "usage: agc_shader_precompile [options] [<file-or-dir>...]\n"
        << "  --help, -h                     show this help and exit\n"
        << "  --requests FILE                load shader requests from a requests.journal file (repeatable)\n"
        << "  --only cs|ps|gs|graphics|all   restrict scanned or journaled shader stages (default: all)\n"
        << "  --threads N                    worker thread count (1..64)\n"
        << "  --limit N                      stop after N unique shaders or journaled requests\n"
        << "  --cache-dir DIR                override ANYPS5_SHADER_CACHE_DIR\n"
        << "  --stats-only                   scan inputs and report shader counts without compiling\n";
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

void SetEnvPath(const char* name, const std::filesystem::path& value) {
#ifdef _WIN32
    std::wstring wideName(name, name + std::strlen(name));
    if (_wputenv_s(wideName.c_str(), value.c_str()) != 0) throw std::runtime_error("could not set environment");
#else
    if (setenv(name, value.c_str(), 1) != 0) throw std::runtime_error("could not set environment");
#endif
}

void SetEnvAscii(const char* name, const char* value) {
#ifdef _WIN32
    if (_putenv_s(name, value) != 0) throw std::runtime_error("could not set environment");
#else
    if (setenv(name, value, 1) != 0) throw std::runtime_error("could not set environment");
#endif
}

template <typename TChar>
std::string Ascii(const TChar* text) {
    std::string result;
    for (; *text != TChar(0); ++text) {
        if (static_cast<unsigned long>(*text) > 0x7fu) throw std::runtime_error("option argument is not ASCII");
        result.push_back(static_cast<char>(*text));
    }
    return result;
}

template <typename TUnsigned>
TUnsigned ParseUnsigned(std::string_view text, TUnsigned minimum, TUnsigned maximum, const char* label) {
    TUnsigned value{};
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() || value < minimum || value > maximum) {
        throw std::runtime_error(std::string("invalid ") + label);
    }
    return value;
}

void ScanFile(
    const std::filesystem::path& path,
    AgcShaderPrecompile::StageFilter filter,
    std::set<std::array<std::uint64_t, 2>>& seen,
    std::vector<AgcShaderPrecompile::DiscoveredShader>& discovered,
    AgcShaderPrecompile::ScanTotals& totals,
    std::size_t maxDiscovered = 0) {
    if (maxDiscovered != 0 && discovered.size() >= maxDiscovered) return;
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    if (error || size < sizeof(Shader)) return;
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("cannot open input file: " + path.string());
    std::vector<std::byte> buffer(static_cast<std::size_t>(size));
    file.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
    if (!file) throw std::runtime_error("cannot read input file: " + path.string());
    ++totals.filesScanned;
    totals.bytesScanned += size;
    AgcShaderPrecompile::ScanBuffer(buffer, filter, seen, discovered, totals, maxDiscovered);
}

void CollectInputFiles(const std::filesystem::path& input, std::vector<std::filesystem::path>& files) {
    std::error_code error;
    if (std::filesystem::is_regular_file(input, error)) {
        files.push_back(input);
        return;
    }
    if (std::filesystem::is_directory(input, error)) {
        for (const auto& entry : std::filesystem::recursive_directory_iterator(input, std::filesystem::directory_options::skip_permission_denied, error)) {
            if (error) break;
            std::error_code entryError;
            if (entry.is_regular_file(entryError) && !entryError) files.push_back(entry.path());
        }
        return;
    }
    throw std::runtime_error("input path does not exist: " + input.string());
}

template <typename TChar>
Options ParseOptions(int argc, TChar** argv) {
    Options options;
    for (int i = 1; i < argc; ++i) {
        if (argv[i][0] == TChar('-') && argv[i][1] == TChar('h') && argv[i][2] == TChar('\0')) {
            options.showHelp = true;
            return options;
        }
        std::filesystem::path raw(argv[i]);
        const auto isOption = argv[i][0] == TChar('-') && argv[i][1] == TChar('-');
        if (!isOption) {
            options.inputs.push_back(std::move(raw));
            continue;
        }
        const auto flag = Ascii(argv[i]);
        if (flag == "--help") {
            options.showHelp = true;
            return options;
        }
        const auto needArg = [&]() -> const TChar* {
            if (++i >= argc) throw std::runtime_error("missing value for " + flag);
            return argv[i];
        };
        if (flag == "--only") {
            const auto stage = Ascii(needArg());
            if (stage == "cs") options.stageFilter = AgcShaderPrecompile::StageFilter::Compute;
            else if (stage == "ps") options.stageFilter = AgcShaderPrecompile::StageFilter::Fragment;
            else if (stage == "gs" || stage == "vs") options.stageFilter = AgcShaderPrecompile::StageFilter::Geometry;
            else if (stage == "graphics") options.stageFilter = AgcShaderPrecompile::StageFilter::Graphics;
            else if (stage == "all") options.stageFilter = AgcShaderPrecompile::StageFilter::All;
            else throw std::runtime_error("unknown --only stage: " + stage);
        } else if (flag == "--threads") {
            options.threads = ParseUnsigned<unsigned>(Ascii(needArg()), 1u, 64u, "threads");
        } else if (flag == "--limit") {
            options.limit = ParseUnsigned<std::size_t>(Ascii(needArg()), 1u, 1000000u, "limit");
        } else if (flag == "--requests") {
            options.requestJournals.push_back(std::filesystem::path(needArg()));
        } else if (flag == "--cache-dir") {
            options.cacheDir = std::filesystem::path(needArg());
        } else if (flag == "--stats-only") {
            options.statsOnly = true;
        } else {
            throw std::runtime_error("unknown option: " + flag);
        }
    }
    if (options.inputs.empty() && options.requestJournals.empty()) {
        throw std::runtime_error("usage: agc_shader_precompile [--help] [--requests FILE] [--only cs|ps|gs|graphics|all] [--threads N] [--limit N] [--cache-dir DIR] [--stats-only] [<file-or-dir>...]");
    }
    if (options.threads == 0) {
        const auto hw = std::thread::hardware_concurrency();
        options.threads = std::clamp(hw > 1u ? hw / 2u : 1u, 1u, 8u);
    }
    return options;
}

template <typename TChar>
int Run(int argc, TChar** argv) {
    try {
        const auto totalStart = std::chrono::steady_clock::now();
        const auto options = ParseOptions(argc, argv);
        if (options.showHelp) {
            PrintUsage(std::cout);
            return 0;
        }
        std::vector<std::filesystem::path> files;
        for (const auto& input : options.inputs) CollectInputFiles(input, files);
        std::sort(files.begin(), files.end());
        files.erase(std::unique(files.begin(), files.end()), files.end());

        std::vector<std::filesystem::path> rawFiles;
        std::vector<std::filesystem::path> journalFiles;
        for (const auto& file : files) {
            if (AgcShaderPrecompile::IsShaderRequestJournal(file)) journalFiles.push_back(file);
            else rawFiles.push_back(file);
        }
        for (const auto& journal : options.requestJournals) {
            std::error_code error;
            if (!std::filesystem::is_regular_file(journal, error) || error) {
                throw std::runtime_error("request journal does not exist: " + journal.string());
            }
            journalFiles.push_back(journal);
        }
        std::sort(journalFiles.begin(), journalFiles.end());
        journalFiles.erase(std::unique(journalFiles.begin(), journalFiles.end()), journalFiles.end());

        std::set<std::array<std::uint64_t, 2>> seen;
        std::vector<AgcShaderPrecompile::DiscoveredShader> discovered;
        AgcShaderPrecompile::ScanTotals scanTotals;
        std::set<std::array<std::uint64_t, 2>> seenJournalRequests;
        std::set<std::array<std::uint64_t, 2>> seenJournalCodes;
        std::vector<AgcDriver::Graphics::JournaledShaderRequest> journaledRequests;
        std::uint64_t journalDroppedRecords = 0u;
        const auto scanStart = std::chrono::steady_clock::now();
        for (const auto& file : rawFiles) {
            if (options.limit != 0 && discovered.size() >= options.limit) break;
            ScanFile(file, options.stageFilter, seen, discovered, scanTotals, options.limit);
        }
        for (const auto& journal : journalFiles) {
            if (options.limit != 0 && discovered.size() + journaledRequests.size() >= options.limit) break;
            std::vector<AgcDriver::Graphics::JournaledShaderRequest> loaded;
            AgcDriver::Graphics::ShaderRequestJournalLoadStats loadStats{};
            if (!AgcDriver::Graphics::LoadShaderRequestJournal(journal, loaded, &loadStats)) {
                throw std::runtime_error("invalid shader request journal: " + journal.string());
            }
            ++scanTotals.filesScanned;
            scanTotals.bytesScanned += loadStats.fileBytes;
            if (loadStats.droppedRecords != 0u) {
                journalDroppedRecords += loadStats.droppedRecords;
                std::fprintf(stderr, "[shader-precompile] warning: %llu dropped record(s) while loading %s\n",
                    static_cast<unsigned long long>(loadStats.droppedRecords), journal.string().c_str());
                std::fflush(stderr);
            }
            for (auto& entry : loaded) {
                if (options.limit != 0 && discovered.size() + journaledRequests.size() >= options.limit) break;
                seenJournalCodes.insert(entry.codeId);
                if (!AgcShaderPrecompile::MatchesStageFilter(entry.stage, options.stageFilter)) continue;
                if (seenJournalRequests.insert(entry.requestId).second) {
                    journaledRequests.push_back(std::move(entry));
                } else {
                    ++scanTotals.duplicatesSkipped;
                }
            }
        }
        const double scanMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - scanStart).count();

        if (options.statsOnly) {
            std::cout << "{\"ok\":true,\"mode\":\"stats\""
                      << ",\"files_scanned\":" << scanTotals.filesScanned
                      << ",\"bytes_scanned\":" << scanTotals.bytesScanned
                      << ",\"candidates\":" << scanTotals.candidatesSeen
                      << ",\"selected_unique\":" << discovered.size()
                      << ",\"journal_requests\":" << journaledRequests.size()
                      << ",\"journal_codes\":" << seenJournalCodes.size()
                      << ",\"journal_dropped_records\":" << journalDroppedRecords
                      << ",\"duplicates_skipped\":" << scanTotals.duplicatesSkipped
                      << ",\"by_type\":{\"cs\":" << scanTotals.byType[0]
                      << ",\"ps\":" << scanTotals.byType[1]
                      << ",\"gs\":" << scanTotals.byType[2]
                      << ",\"hs\":" << scanTotals.byType[3]
                      << ",\"gs_front\":" << scanTotals.byType[4]
                      << ",\"hs_front\":" << scanTotals.byType[5]
                      << ",\"gs_back\":" << scanTotals.byType[6]
                      << ",\"hs_back\":" << scanTotals.byType[7]
                      << ",\"fs\":" << scanTotals.byType[8] << "}"
                      << ",\"scan_ms\":" << std::fixed << std::setprecision(2) << scanMs << "}\n";
            return 0;
        }

        if (!options.cacheDir.empty()) SetEnvPath("ANYPS5_SHADER_CACHE_DIR", options.cacheDir);
        SetEnvAscii("ANYPS5_NO_SHADER_CACHE", "0");
        SetEnvAscii("APS5_SHADER_REQUEST_JOURNAL", "0");
        SetEnvAscii("APS5_NO_PIPELINE_JOURNAL", "1");

        auto device = std::make_unique<AgcDriver::VulkanDevice>();
        const auto compileStart = std::chrono::steady_clock::now();

        std::atomic<std::uint64_t> completed{0};
        std::atomic<std::uint64_t> shadersPrepared{0};
        std::atomic<std::uint64_t> variantsPrepared{0};
        std::atomic<std::uint64_t> skipped{0};
        std::atomic<std::uint64_t> deferred{0};
        std::atomic<std::uint64_t> incompatibleLayout{0};
        std::atomic<std::uint64_t> failed{0};
        std::atomic<bool> abortWorkers{false};
        std::mutex errorMutex;
        std::exception_ptr fatalError;
        std::vector<std::string> sampleErrors;

        const std::size_t totalItems = discovered.size() + journaledRequests.size();
        const auto workerCount = std::min<std::size_t>(options.threads, std::max<std::size_t>(1u, totalItems));

        const auto recordOutcome = [&](AgcShaderPrecompile::PrecompileOutcome&& outcome) -> bool {
            if (outcome.variantsPrepared != 0) {
                variantsPrepared.fetch_add(outcome.variantsPrepared, std::memory_order_relaxed);
            }
            if (!outcome.error.empty()) {
                failed.fetch_add(1, std::memory_order_relaxed);
                std::lock_guard lock(errorMutex);
                if (sampleErrors.size() < 8) sampleErrors.push_back(outcome.error);
            } else if (outcome.skipped) {
                skipped.fetch_add(1, std::memory_order_relaxed);
                if (outcome.deferred) deferred.fetch_add(1, std::memory_order_relaxed);
                if (outcome.incompatibleLayout) incompatibleLayout.fetch_add(1, std::memory_order_relaxed);
            } else {
                shadersPrepared.fetch_add(1, std::memory_order_relaxed);
            }
            const auto done = completed.fetch_add(1, std::memory_order_relaxed) + 1;
            if (done % 250 == 0 || done == totalItems) {
                const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - compileStart).count();
                std::fprintf(stderr, "[shader-precompile] %llu/%zu shaders (prepared=%llu variants=%llu skipped=%llu failed=%llu) in %.1fs\n",
                    static_cast<unsigned long long>(done), totalItems,
                    static_cast<unsigned long long>(shadersPrepared.load(std::memory_order_relaxed)),
                    static_cast<unsigned long long>(variantsPrepared.load(std::memory_order_relaxed)),
                    static_cast<unsigned long long>(skipped.load(std::memory_order_relaxed)),
                    static_cast<unsigned long long>(failed.load(std::memory_order_relaxed)),
                    elapsed);
                std::fflush(stderr);
            }
            return true;
        };

        struct WorkerGroup {
            std::atomic<bool>& abortFlag;
            std::vector<std::thread> workers;
            bool joined = false;
            WorkerGroup(std::atomic<bool>& flag, std::size_t reserveCount) : abortFlag(flag) {
                workers.reserve(reserveCount);
            }
            void join() {
                for (auto& worker : workers) {
                    if (worker.joinable()) worker.join();
                }
                joined = true;
            }
            ~WorkerGroup() {
                if (!joined) abortFlag.store(true, std::memory_order_release);
                for (auto& worker : workers) {
                    if (worker.joinable()) worker.join();
                }
            }
        };

        if (!discovered.empty()) {
            std::atomic<std::size_t> nextIndex{0};
            const auto batchWorkers = std::min<std::size_t>(workerCount, discovered.size());
            WorkerGroup group(abortWorkers, batchWorkers);
            for (std::size_t worker = 0; worker < batchWorkers; ++worker) {
                group.workers.emplace_back([&] {
                    try {
                        for (;;) {
                            if (abortWorkers.load(std::memory_order_acquire)) break;
                            const auto index = nextIndex.fetch_add(1, std::memory_order_relaxed);
                            if (index >= discovered.size()) break;
                            const auto& shader = discovered[index];
                            if (!recordOutcome(AgcShaderPrecompile::PrecompileRegisteredShader(shader.header, shader.code, *device))) break;
                        }
                    } catch (...) {
                        std::lock_guard lock(errorMutex);
                        if (!fatalError) fatalError = std::current_exception();
                        abortWorkers.store(true, std::memory_order_release);
                    }
                });
            }
            group.join();
        }

        if (!journaledRequests.empty() && !abortWorkers.load(std::memory_order_acquire)) {
            std::vector<std::size_t> rdnaIndices;
            std::vector<std::size_t> gcnIndices;
            for (std::size_t index = 0; index < journaledRequests.size(); ++index) {
                if (journaledRequests[index].gcnGuestShaders) gcnIndices.push_back(index);
                else rdnaIndices.push_back(index);
            }
            const auto runJournalBatch = [&](const std::vector<std::size_t>& indices, bool gcn) {
                if (indices.empty() || abortWorkers.load(std::memory_order_acquire)) return;
                ShaderRecompiler::SetGcnGuestShaders(gcn);
                std::atomic<std::size_t> nextIndex{0};
                const auto batchWorkers = std::min<std::size_t>(workerCount, indices.size());
                WorkerGroup group(abortWorkers, batchWorkers);
                for (std::size_t worker = 0; worker < batchWorkers; ++worker) {
                    group.workers.emplace_back([&] {
                        try {
                            for (;;) {
                                if (abortWorkers.load(std::memory_order_acquire)) break;
                                const auto slot = nextIndex.fetch_add(1, std::memory_order_relaxed);
                                if (slot >= indices.size()) break;
                                const auto& entry = journaledRequests[indices[slot]];
                                if (!recordOutcome(AgcShaderPrecompile::PrecompileJournaledRequest(entry, *device))) break;
                            }
                        } catch (...) {
                            std::lock_guard lock(errorMutex);
                            if (!fatalError) fatalError = std::current_exception();
                            abortWorkers.store(true, std::memory_order_release);
                        }
                    });
                }
                group.join();
            };
            runJournalBatch(rdnaIndices, false);
            runJournalBatch(gcnIndices, true);
            ShaderRecompiler::SetGcnGuestShaders(false);
        }
        if (fatalError) std::rethrow_exception(fatalError);

        const double compileMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - compileStart).count();
        ShaderRecompiler::ShaderDiskCache::Flush();

        const auto deviceName = device->DeviceName();
        const auto driverInfo = device->DriverInfo();
        const auto cacheTotals = ShaderRecompiler::ShaderDiskCache::Totals();
        const auto cacheDirectory = ShaderRecompiler::ShaderDiskCache::EntryDirectory();
        device.reset();
        ShaderRecompiler::ShaderDiskCache::Shutdown();
        AgcDriver::StopProfileOutput_nid_no_patch();
        const double totalMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - totalStart).count();
        const auto failedCount = failed.load();

        std::cout << "{\"ok\":" << (failedCount == 0 ? "true" : "false")
                  << ",\"device\":" << Quote(deviceName)
                  << ",\"driver\":" << Quote(driverInfo)
                  << ",\"cache_dir\":" << Quote(cacheDirectory.string())
                  << ",\"files_scanned\":" << scanTotals.filesScanned
                  << ",\"candidates\":" << scanTotals.candidatesSeen
                  << ",\"selected_unique\":" << discovered.size()
                  << ",\"journal_requests\":" << journaledRequests.size()
                  << ",\"journal_codes\":" << seenJournalCodes.size()
                  << ",\"journal_dropped_records\":" << journalDroppedRecords
                  << ",\"duplicates_skipped\":" << scanTotals.duplicatesSkipped
                  << ",\"threads\":" << workerCount
                  << ",\"shaders_prepared\":" << shadersPrepared.load()
                  << ",\"variants_prepared\":" << variantsPrepared.load()
                  << ",\"skipped\":" << skipped.load()
                  << ",\"deferred\":" << deferred.load()
                  << ",\"incompatible_layout\":" << incompatibleLayout.load()
                  << ",\"failed\":" << failedCount
                  << ",\"disk_cache_hits\":" << cacheTotals.hits
                  << ",\"disk_cache_misses\":" << cacheTotals.misses
                  << ",\"disk_cache_writes\":" << cacheTotals.writes
                  << ",\"disk_cache_bytes_written\":" << cacheTotals.bytesWritten
                  << ",\"scan_ms\":" << std::fixed << std::setprecision(2) << scanMs
                  << ",\"compile_ms\":" << compileMs
                  << ",\"total_ms\":" << totalMs << "}\n";
        for (const auto& message : sampleErrors) {
            std::fprintf(stderr, "[shader-precompile] sample error: %s\n", message.c_str());
        }
        return failedCount == 0 ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

}

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
    return Run(argc, argv);
}
#else
int main(int argc, char** argv) {
    return Run(argc, argv);
}
#endif
