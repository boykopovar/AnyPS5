#include "PipelineWarmPolicy.hpp"
#include "PipelineRetranslate.hpp"
#include "prx/libSceAgcDriver/Execution/include/CompileBudget.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineInputs.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineJournal.hpp"
#include "ShaderDiskCache.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#else
#include <sys/resource.h>
#ifdef __APPLE__
#include <mach/mach.h>
#endif
#endif

namespace {

using AgcDriver::PipelineWarm::MiB;
using AgcDriver::PipelineWarm::Options;

enum ExitCode { Done = 0, Failed = 1, NothingToWarm = 2, Memory = 3, InUse = 4, Uncovered = 5, Deferred = 6 };

void SetEnvironment(const char* name, const std::string& value, bool keepExisting) {
    if (keepExisting && std::getenv(name) != nullptr) return;
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    setenv(name, value.c_str(), 1);
#endif
}

std::uint64_t AvailableBytes() {
#ifdef __APPLE__
    const auto host = mach_host_self();
    struct ReleaseHost {
        mach_port_t port;
        ~ReleaseHost() { mach_port_deallocate(mach_task_self(), port); }
    } release{host};
    vm_size_t pageBytes = 0;
    vm_statistics64_data_t memory{};
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    if (host_page_size(host, &pageBytes) != KERN_SUCCESS ||
        host_statistics64(host, HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&memory), &count) != KERN_SUCCESS) {
        throw std::runtime_error("available host memory could not be measured");
    }
    return (static_cast<std::uint64_t>(memory.free_count) + memory.inactive_count) * pageBytes;
#else
    const auto available = AgcDriver::HostCompileHeadroom();
    if (!available) throw std::runtime_error("available host memory could not be measured");
    return *available;
#endif
}

class ProcessBounds {
public:
    ProcessBounds(const Options& options, std::uint64_t capBytes) {
#ifdef _WIN32
        if (SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS) == 0) throw std::runtime_error("SetPriorityClass failed with error " + std::to_string(GetLastError()));
        if (!options.job) return;
        job = CreateJobObjectW(nullptr, nullptr);
        if (job == nullptr) throw std::runtime_error("CreateJobObjectW failed with error " + std::to_string(GetLastError()));
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION | JOB_OBJECT_LIMIT_PRIORITY_CLASS;
        limits.BasicLimitInformation.PriorityClass = BELOW_NORMAL_PRIORITY_CLASS;
        if (capBytes != 0) {
            limits.BasicLimitInformation.LimitFlags |= JOB_OBJECT_LIMIT_JOB_MEMORY;
            limits.JobMemoryLimit = static_cast<SIZE_T>(capBytes);
        }
        if (SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) == 0) throw std::runtime_error("SetInformationJobObject limits failed with error " + std::to_string(GetLastError()));
        JOBOBJECT_CPU_RATE_CONTROL_INFORMATION rate{};
        rate.ControlFlags = JOB_OBJECT_CPU_RATE_CONTROL_ENABLE | JOB_OBJECT_CPU_RATE_CONTROL_HARD_CAP;
        rate.CpuRate = options.cpuPercent * 100u;
        if (SetInformationJobObject(job, JobObjectCpuRateControlInformation, &rate, sizeof(rate)) == 0) throw std::runtime_error("SetInformationJobObject CPU rate failed with error " + std::to_string(GetLastError()));
        if (AssignProcessToJobObject(job, GetCurrentProcess()) == 0) throw std::runtime_error("AssignProcessToJobObject failed with error " + std::to_string(GetLastError()));
#else
        AgcDriver::PipelineWarm::LowerProcessPriority(10);
        static_cast<void>(options);
#ifdef __APPLE__
        memoryCap = capBytes;
        CheckMemoryCap();
#else
        if (capBytes == 0) return;
        rlimit limit{};
        if (getrlimit(RLIMIT_DATA, &limit) != 0) throw std::runtime_error("getrlimit RLIMIT_DATA failed");
        limit.rlim_cur = std::min({limit.rlim_cur, limit.rlim_max, static_cast<rlim_t>(capBytes)});
        if (setrlimit(RLIMIT_DATA, &limit) != 0) throw std::runtime_error("setrlimit RLIMIT_DATA failed");
#endif
#endif
    }

    ~ProcessBounds() {
#ifdef _WIN32
        if (job != nullptr) CloseHandle(job);
#endif
    }

    ProcessBounds(const ProcessBounds&) = delete;
    ProcessBounds& operator=(const ProcessBounds&) = delete;

    void CheckMemoryCap() const {
#ifdef __APPLE__
        if (memoryCap == 0) return;
        task_vm_info_data_t memory{};
        mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
        if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&memory), &count) != KERN_SUCCESS ||
                count < TASK_VM_INFO_REV1_COUNT) {
            throw std::runtime_error("process memory footprint could not be measured");
        }
        if (memory.phys_footprint > memoryCap) {
            std::fprintf(stderr, "pipeline warm: process footprint %llu bytes exceeds the %llu-byte memory cap\n",
                static_cast<unsigned long long>(memory.phys_footprint), static_cast<unsigned long long>(memoryCap));
            Kill();
        }
#endif
    }

    [[noreturn]] void Kill() const {
        std::fflush(stdout);
#ifdef _WIN32
        if (job != nullptr) TerminateJobObject(job, Memory);
        TerminateProcess(GetCurrentProcess(), Memory);
#endif
        std::_Exit(Memory);
    }

    std::uint64_t PeakBytes() const {
#ifdef _WIN32
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        if (job != nullptr && QueryInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits), nullptr) != 0) return limits.PeakJobMemoryUsed;
        PROCESS_MEMORY_COUNTERS counters{};
        counters.cb = sizeof(counters);
        if (K32GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)) != 0) return counters.PeakPagefileUsage;
        return 0;
#else
        rusage usage{};
        if (getrusage(RUSAGE_SELF, &usage) != 0) return 0;
#ifdef __APPLE__
        return static_cast<std::uint64_t>(usage.ru_maxrss);
#else
        return static_cast<std::uint64_t>(usage.ru_maxrss) * 1024u;
#endif
#endif
    }

private:
#ifdef _WIN32
    HANDLE job = nullptr;
#elif defined(__APPLE__)
    std::uint64_t memoryCap = 0;
#endif
};

std::uint64_t BlobBytes(const std::filesystem::path& directory) {
    std::uint64_t total = 0;
    std::error_code error;
    for (std::filesystem::directory_iterator it(directory, error), end; !error && it != end; it.increment(error)) {
        const auto name = it->path().filename().string();
        if (!name.starts_with("vk-pipelines-") || !name.ends_with(".bin")) continue;
        std::error_code sizeError;
        const auto bytes = std::filesystem::file_size(it->path(), sizeError);
        if (!sizeError) total += bytes;
    }
    return total;
}

class Watchdog {
public:
    Watchdog(const Options& options, const ProcessBounds& bounds) : options(options), bounds(bounds), thread([this] { run(); }) {}

    class DeviceUse {
    public:
        DeviceUse(Watchdog& watchdog, AgcDriver::VulkanDevice& device) : watchdog(watchdog) {
            std::lock_guard lock(watchdog.mutex);
            if (watchdog.Stopped()) device.CancelPipelineWarm();
            watchdog.device = &device;
        }
        ~DeviceUse() {
            std::lock_guard lock(watchdog.mutex);
            watchdog.device = nullptr;
        }
        DeviceUse(const DeviceUse&) = delete;
        DeviceUse& operator=(const DeviceUse&) = delete;

    private:
        Watchdog& watchdog;
    };

    ~Watchdog() { Finish(); }

    Watchdog(const Watchdog&) = delete;
    Watchdog& operator=(const Watchdog&) = delete;

    void Finish() {
        if (!thread.joinable()) return;
        {
            std::lock_guard lock(mutex);
            finished = true;
        }
        wake.notify_all();
        thread.join();
    }

    bool Stopped() const { return stopped.load(std::memory_order_acquire); }
    std::uint64_t LowestBytes() const { return lowest.load(std::memory_order_acquire); }
    bool SamplingFailed() const { return samplingFailed.load(std::memory_order_acquire); }

private:
    void cancelDevice() {
        std::lock_guard lock(mutex);
        if (device != nullptr) device->CancelPipelineWarm();
    }

    void run() {
        std::unique_lock lock(mutex);
        while (!finished) {
            lock.unlock();
            std::uint64_t available;
            try {
                bounds.CheckMemoryCap();
                available = AvailableBytes();
            } catch (const std::exception& error) {
                std::fprintf(stderr, "pipeline warm: memory sampling failed: %s\n", error.what());
                samplingFailed.store(true, std::memory_order_release);
                stopped.store(true, std::memory_order_release);
                cancelDevice();
                return;
            }
            if (available < lowest.load(std::memory_order_relaxed)) lowest.store(available, std::memory_order_release);
            switch (AgcDriver::PipelineWarm::Judge(available, options)) {
                case AgcDriver::PipelineWarm::MemoryAction::Kill:
                    std::fprintf(stdout, "[pipeline-warm] %llu MiB free is under --kill-free-mib %llu: terminating\n", static_cast<unsigned long long>(available / MiB), static_cast<unsigned long long>(options.killMiB));
                    bounds.Kill();
                case AgcDriver::PipelineWarm::MemoryAction::Stop:
                    if (!stopped.exchange(true, std::memory_order_acq_rel)) {
                        std::fprintf(stdout, "[pipeline-warm] %llu MiB free is under --stop-free-mib %llu: no new pipelines start; the ones being built finish and the cache is published\n", static_cast<unsigned long long>(available / MiB), static_cast<unsigned long long>(options.stopMiB));
                        std::fflush(stdout);
                        cancelDevice();
                    }
                    break;
                case AgcDriver::PipelineWarm::MemoryAction::Continue: break;
            }
            lock.lock();
            wake.wait_for(lock, std::chrono::milliseconds(200), [&] { return finished; });
        }
    }

    const Options& options;
    const ProcessBounds& bounds;
    AgcDriver::VulkanDevice* device = nullptr;
    std::mutex mutex;
    std::condition_variable wake;
    bool finished = false;
    std::atomic<bool> samplingFailed{false};
    std::atomic<bool> stopped{false};
    std::atomic<std::uint64_t> lowest{UINT64_MAX};
    std::thread thread;
};

std::string Hex(std::uint64_t value) {
    char text[17];
    std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(value));
    return text;
}

std::string Quote(const std::string& text) {
    constexpr char hex[] = "0123456789abcdef";
    std::string result = "\"";
    for (const unsigned char character : text) {
        if (character < 0x20u) {
            result += "\\u00";
            result += hex[character >> 4u];
            result += hex[character & 0x0fu];
        } else {
            if (character == '\\' || character == '"') result += '\\';
            result += static_cast<char>(character);
        }
    }
    return result + "\"";
}

bool SameCacheDirectory(const std::filesystem::path& left, const std::filesystem::path& right) {
    std::error_code error;
    if (std::filesystem::equivalent(left, right, error)) return true;
    const auto resolvedLeft = std::filesystem::weakly_canonical(left, error);
    if (error) return false;
    const auto resolvedRight = std::filesystem::weakly_canonical(right, error);
    return !error && resolvedLeft == resolvedRight;
}

bool LaunchDisables(const char* name, bool emptyDisables) {
    const auto* value = std::getenv(name);
    return value != nullptr && std::string_view(value) != "0" && (emptyDisables || *value != '\0');
}

int Run(const Options& options) {
    const auto key = ShaderRecompiler::ShaderDiskCache::SourceVersion();
    if (options.key && *options.key != key) {
        std::fprintf(stderr, "pipeline warm: this build's shader cache key is %s, not %s; run the tool built with the title's libraries\n", Hex(key).c_str(), Hex(*options.key).c_str());
        return Failed;
    }
    const auto directory = AgcDriver::Graphics::PipelineJournalDirectory();
    std::filesystem::path sourcePath;
    if (options.inputs) {
        sourcePath = std::filesystem::absolute(*options.inputs);
    } else if (options.retranslateFrom) {
        if (*options.retranslateFrom == key) throw std::runtime_error("--retranslate needs an older cache key");
        sourcePath = std::filesystem::absolute(options.cacheRoot / Hex(*options.retranslateFrom) /
                                                "pipelines.inputs");
    }
    std::error_code error;
    const auto sourceFile = sourcePath.empty() ? directory / "pipelines.journal" : sourcePath;
    if (!std::filesystem::is_regular_file(sourceFile, error)) {
        if (sourcePath.empty()) std::fprintf(stderr, "pipeline warm: %s has no pipeline journal; nothing to warm\n", directory.string().c_str());
        else std::fprintf(stderr, "pipeline warm: %s has no pipeline input store; nothing to warm\n", sourcePath.string().c_str());
        return NothingToWarm;
    }
    if (!sourcePath.empty()) sourcePath = std::filesystem::canonical(sourcePath);
    const auto available = AvailableBytes();
    if (!AgcDriver::PipelineWarm::MayStart(available, options)) {
        std::fprintf(stderr, "pipeline warm: %llu MiB free is not above --reserve-mib %llu; not starting\n", static_cast<unsigned long long>(available / MiB), static_cast<unsigned long long>(options.reserveMiB));
        return Memory;
    }
    const auto cap = options.dryRun ? 0 : AgcDriver::PipelineWarm::MemoryCapBytes(available, options);
    const ProcessBounds bounds(options, cap);
    if (!sourcePath.empty()) std::filesystem::create_directories(directory);
    auto useFailure = AgcDriver::Graphics::PipelineJournalUse::Failure::Io;
    const auto use = AgcDriver::Graphics::PipelineJournalUse::TryAcquire(directory, AgcDriver::Graphics::PipelineJournalUse::Mode::Exclusive, &useFailure);
    if (use == nullptr) {
        if (useFailure == AgcDriver::Graphics::PipelineJournalUse::Failure::Contended) {
            std::fprintf(stderr, "pipeline warm: another process (a title or a warm) uses %s; not starting\n", directory.string().c_str());
            return InUse;
        }
        std::fprintf(stderr, "pipeline warm: cannot open the cache-use lock in %s; every mode, --dry-run and --probe included, needs a writable cache directory to hold its claim\n", directory.string().c_str());
        return Failed;
    }
    Watchdog watchdog(options, bounds);
    std::unique_ptr<AgcDriver::Graphics::PipelineJournalUse> sourceUse;
    std::optional<AgcDriver::Graphics::PipelineInputsContents> captured;
    if (!sourcePath.empty()) {
        if (std::filesystem::equivalent(sourcePath.parent_path(), directory, error)) throw std::runtime_error("source and target share a cache directory");
        sourceUse = AgcDriver::Graphics::PipelineJournalUse::TryAcquire(sourcePath.parent_path(), AgcDriver::Graphics::PipelineJournalUse::Mode::Exclusive);
        if (sourceUse == nullptr) {
            std::fprintf(stderr, "pipeline warm: another process uses the source pipeline input store\n");
            return InUse;
        }
        if (std::filesystem::equivalent(sourcePath, directory / "pipelines.inputs", error)) throw std::runtime_error("the source pipeline input store is the target's own store");
        captured = AgcDriver::Graphics::ReadPipelineInputs(sourcePath, {}, {}, AgcDriver::Graphics::PipelineInputReadMode::Metadata);
        if (!captured->headerValid) throw std::runtime_error("the source pipeline input store is unreadable or incomplete");
    }
    if (watchdog.Stopped()) {
        watchdog.Finish();
        return watchdog.SamplingFailed() ? Failed : Memory;
    }
    const auto runMode = captured ? "retranslate" : options.probe ? "probe" : options.dryRun ? "dry-run" : "build";
    std::fprintf(stdout, "[pipeline-warm] key %s root %s mode %s workers %u free %llu MiB memory cap %llu MiB\n", Hex(key).c_str(), options.cacheRoot.string().c_str(), runMode, options.workers, static_cast<unsigned long long>(available / MiB), static_cast<unsigned long long>(cap / MiB));
    std::fflush(stdout);
    const auto blobBefore = BlobBytes(directory);
    const auto started = std::chrono::steady_clock::now();
    AgcDriver::VulkanDevice::PipelineWarmTotals totals;
    using AgcDriver::Graphics::PipelineCacheSaveOutcome;
    AgcDriver::Tools::RetranslateReport retranslated;
    std::optional<PipelineCacheSaveOutcome> publication;
    bool probing = false;
    {
        AgcDriver::VulkanDevice::CompileOnly mode;
        mode.warm = options.dryRun ? AgcDriver::VulkanDevice::CompileOnly::Warm::DryRun : AgcDriver::VulkanDevice::CompileOnly::Warm::Build;
        mode.probe = options.probe;
        AgcDriver::VulkanDevice device(mode);
        const struct SealCache {
            AgcDriver::VulkanDevice& device;
            ~SealCache() { device.SealPipelineCache(); }
        } sealCache{device};
        const Watchdog::DeviceUse watchDevice(watchdog, device);
        probing = device.ProbesPipelineCompiles();
        if (options.probe && !probing) std::fprintf(stdout, "[pipeline-warm] the device lacks pipelineCreationCacheControl; residency is reported as unknown\n");
        if (!watchdog.Stopped()) {
            if (captured) retranslated = AgcDriver::Tools::RetranslatePipelineInputs(*captured, sourcePath, device, options.workers, options.batch, [&] { return watchdog.Stopped(); });
            else totals = device.WarmPipelineJournal();
        }
        if (!options.dryRun && !watchdog.SamplingFailed() && (captured || AgcDriver::Graphics::PipelineJournalTotals().loadedHeaderValid)) {
            publication = device.PublishPipelineCache();
        }
    }
    watchdog.Finish();
    const bool stopped = watchdog.Stopped();
    const bool samplingFailed = watchdog.SamplingFailed();
    const auto lowest = std::min(available, watchdog.LowestBytes());
    AgcDriver::StopProfileOutput_nid_no_patch();
    const bool published = !publication || *publication == PipelineCacheSaveOutcome::Saved || *publication == PipelineCacheSaveOutcome::Unchanged;
    if (publication) {
        const char* outcome = *publication == PipelineCacheSaveOutcome::Saved ? "saved" : published ? "unchanged" : "failed";
        std::fprintf(stdout, "[pipeline-warm] cache publication %s\n", outcome);
    }
    if (captured) {
        std::fprintf(stdout, "[pipeline-retranslate] compute records: %zu verified, %zu deferred, %zu uncovered; %zu build jobs\n",
                     retranslated.verified, retranslated.deferred, retranslated.uncovered, retranslated.builds);
        std::fprintf(stdout, "[pipeline-retranslate] graphics records: %zu verified, %zu substituted, %zu deferred, %zu uncovered\n",
                     retranslated.graphicsVerified, retranslated.graphicsSubstituted, retranslated.graphicsDeferred, retranslated.graphicsUncovered);
        std::fprintf(stdout, "[pipeline-retranslate] %zu batches; at most %zu translated requests held\n", retranslated.batches, retranslated.heldTranslations);
        if (retranslated.portableCarried != 0 || retranslated.portableLost != 0) {
            std::fprintf(stdout, "[pipeline-retranslate] portable records: %zu carried without building, %zu lost to the target store's size limit\n",
                         retranslated.portableCarried, retranslated.portableLost);
        }
        if (samplingFailed) return Failed;
        if (stopped || retranslated.memoryRefused) return Memory;
        if (retranslated.priorLosses != 0) {
            std::fprintf(stderr, "[pipeline-retranslate] preserved %zu prior input losses\n", retranslated.priorLosses);
        }
        if (!published || retranslated.priorLosses != 0 || retranslated.uncovered != 0 || retranslated.graphicsUncovered != 0 || retranslated.portableLost != 0) return Uncovered;
        return retranslated.deferred == 0 && retranslated.graphicsDeferred == 0 && retranslated.graphicsSubstituted == 0 ? Done : Deferred;
    }
    const auto journal = AgcDriver::Graphics::PipelineJournalTotals();
    const auto seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    std::fprintf(stdout,
                 "{\"key\":%s,\"root\":%s,\"mode\":%s,\"workers\":%u,\"probe\":%s,"
                 "\"journal\":{\"records\":%llu,\"modules\":%llu,\"rejected\":%llu,\"failed\":%llu,\"skipped\":%llu},"
                 "\"compute\":{\"needed\":%llu,\"created\":%llu,\"resident\":%llu,\"would_compile\":%llu,\"unprobed\":%llu,\"skipped\":%llu,\"refused\":%llu,\"cancelled\":%llu,\"longest_ms\":%.1f},"
                 "\"blob_bytes\":{\"before\":%llu,\"after\":%llu},\"seconds\":%.1f,\"peak_mib\":%llu,\"lowest_free_mib\":%llu,\"memory_cap_mib\":%llu,\"stopped_for_memory\":%s}\n",
                 Quote(Hex(key)).c_str(), Quote(options.cacheRoot.string()).c_str(), Quote(options.probe ? "probe" : options.dryRun ? "dry-run" : "build").c_str(), options.workers, probing ? "true" : "false",
                 static_cast<unsigned long long>(journal.loadedRecipes), static_cast<unsigned long long>(journal.loadedModules), static_cast<unsigned long long>(journal.replayRejected), static_cast<unsigned long long>(journal.replayFailed), static_cast<unsigned long long>(journal.replaySkipped),
                 static_cast<unsigned long long>(totals.needed), static_cast<unsigned long long>(totals.created), static_cast<unsigned long long>(totals.resident), static_cast<unsigned long long>(totals.wouldCompile), static_cast<unsigned long long>(totals.unprobed), static_cast<unsigned long long>(totals.skipped), static_cast<unsigned long long>(totals.refused), static_cast<unsigned long long>(totals.cancelled), totals.longestMilliseconds,
                 static_cast<unsigned long long>(blobBefore), static_cast<unsigned long long>(BlobBytes(directory)), seconds, static_cast<unsigned long long>(bounds.PeakBytes() / MiB), static_cast<unsigned long long>(lowest / MiB), static_cast<unsigned long long>(cap / MiB), stopped ? "true" : "false");
    std::fflush(stdout);
    if (samplingFailed) return Failed;
    if (stopped || journal.replayMemoryRefused != 0) return Memory;
    if (!published) return Failed;
    switch (AgcDriver::PipelineWarm::JudgeJournal(journal.loadedHeaderValid, journal.replayFailed, journal.replayRejected)) {
        case AgcDriver::PipelineWarm::JournalOutcome::Done: return Done;
        case AgcDriver::PipelineWarm::JournalOutcome::Uncovered:
            std::fprintf(stderr, "pipeline warm: %llu journal records were rejected (a missing or unreadable module, or a record this device cannot build); their pipelines stay unbuilt\n", static_cast<unsigned long long>(journal.replayRejected));
            return Uncovered;
        case AgcDriver::PipelineWarm::JournalOutcome::Failed: break;
    }
    if (!journal.loadedHeaderValid) std::fputs("pipeline warm: the pipeline journal is unreadable or incompatible with this device\n", stderr);
    return Failed;
}

}

int main(int argc, char** argv) {
    try {
        std::vector<std::string_view> arguments(argv + 1, argv + argc);
        const auto options = AgcDriver::PipelineWarm::Parse(arguments);
        if (options.help) {
            std::cout << "agc_pipeline_warm --cache-root DIRECTORY [--key HEX] [--workers N] [--dry-run] [--probe] [--stop-free-mib M] [--kill-free-mib M] [--reserve-mib M] [--memory-cap-mib M] [--cpu-percent P] [--no-job]\n"
                         "Creates the compute pipelines recorded in DIRECTORY/<key>/pipelines.journal on a compile-only device and merges them into the pipeline cache the title loads.\n"
                         "Use --retranslate OLDKEY or --inputs FILE to translate recorded compute and graphics requests into the current key; --batch N (default 256) translates, builds and carries N recipes at a time.\n"
                         "Run it with the title's environment switches and never while the title runs. --dry-run lists the records; --probe also asks the driver whether each would compile.\n"
                         "--cpu-percent caps the CPU rate of the job object the tool runs in on Windows; --no-job runs it without one, and other hosts refuse --cpu-percent.\n"
                         "On Windows that job object also enforces the memory cap, so --no-job runs without a cap and refuses --memory-cap-mib.\n"
                         "At the end the tool publishes the pipeline cache once and prints whether it was saved, unchanged or failed; teardown does not save it again. A run stopped for memory still publishes what it built, one whose memory sampling failed publishes nothing, and the periodic saves made while warming stay on disk.\n"
                         "Exit codes: 0 done, 1 failed, 2 no input, 3 stopped or refused for memory, 4 the cache is in use, 5 uncovered inputs or journal records rejected and left unbuilt, 6 deferred inputs.\n";
            return Done;
        }
        const auto* launchRoot = std::getenv("ANYPS5_SHADER_CACHE_DIR");
        if (launchRoot != nullptr && *launchRoot != '\0' && !SameCacheDirectory(launchRoot, options.cacheRoot)) {
            std::fputs("pipeline warm: ANYPS5_SHADER_CACHE_DIR and --cache-root resolve to different directories\n", stderr);
            return Failed;
        }
        if (LaunchDisables("ANYPS5_NO_SHADER_CACHE", false) || LaunchDisables("APS5_NO_PIPELINE_JOURNAL", true) ||
            std::getenv("APS5_NO_PIPELINE_CACHE") != nullptr || AgcDriver::Graphics::PipelineSwitch("APS5_PIPELINE_JOURNAL_THREADS", 1u) == 0) {
            std::fputs("pipeline warm: the launch settings disable the shader cache, the pipeline cache, or journal replay\n", stderr);
            return Uncovered;
        }
        SetEnvironment("ANYPS5_SHADER_CACHE_DIR", options.cacheRoot.string(), false);
        SetEnvironment("ANYPS5_NO_SHADER_CACHE", "0", false);
        SetEnvironment("APS5_NO_PIPELINE_JOURNAL", "0", false);
        SetEnvironment("APS5_PIPELINE_JOURNAL_THREADS", std::to_string(options.workers), false);
        SetEnvironment("APS5_PIPELINE_JOURNAL_COMPUTE_ENTRIES", std::to_string(UINT32_MAX), false);
        SetEnvironment("APS5_COMPILE_RESERVE_MB", std::to_string(options.reserveMiB), false);
        SetEnvironment("APS5_PROFILE_DRAW", "1", true);
        return Run(options);
    } catch (const std::exception& error) {
        AgcDriver::StopProfileOutput_nid_no_patch();
        std::cerr << "pipeline warm: " << error.what() << '\n';
        return Failed;
    }
}
