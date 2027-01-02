#include "../tools/PipelineWarmPolicy.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineJournal.hpp"
#include "PipelineSpecialization.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <spirv/unified1/spirv.hpp>
#include <stdexcept>
#include <string>
#include <vector>
#ifndef _WIN32
#include <sys/resource.h>
#endif

namespace {

using AgcDriver::PipelineWarm::MemoryAction;
using AgcDriver::PipelineWarm::MiB;
using AgcDriver::PipelineWarm::Options;
using Use = AgcDriver::Graphics::PipelineJournalUse;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

Options Parse(std::vector<std::string_view> arguments) {
    return AgcDriver::PipelineWarm::Parse(arguments);
}

bool Throws(std::vector<std::string_view> arguments) {
    try {
        static_cast<void>(Parse(std::move(arguments)));
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

void ParseTests() {
    const auto defaults = Parse({"--cache-root", "cache"});
    Require(defaults.cacheRoot == "cache" && !defaults.key && defaults.workers == 6 && !defaults.dryRun && !defaults.probe && defaults.job, "the defaults are not a six-worker build of the named root");
    Require(defaults.stopMiB == 9728 && defaults.killMiB == 8192 && defaults.reserveMiB == 11776 && !defaults.capMiB && defaults.cpuPercent == 60, "the default memory and CPU bounds are not 9.5 GiB, 8 GiB, 11.5 GiB, an automatic cap and 60 %");
    const auto probe = Parse({"--cache-root", "cache", "--probe", "--key", "C3B5d8a2fed3afe2", "--workers", "1", "--memory-cap-mib", "0"});
    Require(probe.probe && probe.dryRun, "--probe does not imply --dry-run");
    Require(probe.key && *probe.key == 0xc3b5d8a2fed3afe2ull, "--key is not read as hexadecimal");
    Require(probe.workers == 1 && probe.capMiB && *probe.capMiB == 0, "--workers or --memory-cap-mib was not read");
    const auto oldKey = Parse({"--cache-root", "cache", "--retranslate", "C3B5d8a2fed3afe2"});
    Require(oldKey.retranslateFrom == 0xc3b5d8a2fed3afe2ull && !oldKey.inputs, "--retranslate did not select the old key");
    const auto inputFile = Parse({"--cache-root", "cache", "--inputs", "seed/pipelines.inputs"});
    Require(inputFile.inputs == std::filesystem::path("seed/pipelines.inputs") && !inputFile.retranslateFrom, "--inputs did not select the named store");
    Require(Throws({"--cache-root", "cache", "--inputs", "seed", "--retranslate", "1"}), "two retranslation sources are accepted");
    Require(Throws({"--cache-root", "cache", "--inputs", "seed", "--probe"}), "retranslation accepted a read-only mode");
    Require(inputFile.batch == 256 && Parse({"--cache-root", "cache", "--inputs", "seed", "--batch", "1"}).batch == 1, "--batch did not set the retranslation batch");
    Require(Throws({"--cache-root", "cache", "--inputs", "seed", "--batch", "0"}) && Throws({"--cache-root", "cache", "--inputs", "seed", "--batch", "1", "--batch", "2"}), "a zero or repeated --batch is accepted");
    Require(Throws({"--cache-root", "cache", "--batch", "4"}), "--batch without a retranslation source is accepted");
    Require(Parse({"--help"}).help, "--help without a root is refused");
    Require(Throws({}), "a missing --cache-root is accepted");
    Require(Throws({"--cache-root"}), "--cache-root without a value is accepted");
    Require(Throws({"--cache-root", "a", "--cache-root", "b"}), "a repeated --cache-root is accepted");
    Require(Throws({"--cache-root", "a", "--workers", "0"}) && Throws({"--cache-root", "a", "--workers", "65"}) && Throws({"--cache-root", "a", "--workers", "2x"}), "a worker count outside 1 to 64 is accepted");
    Require(Throws({"--cache-root", "a", "--key", "xyz"}), "a key that is not hexadecimal is accepted");
    Require(Throws({"--cache-root", "a", "--kill-free-mib", "9728"}), "a kill threshold at the stop threshold is accepted");
    Require(Throws({"--cache-root", "a", "--reserve-mib", "9000"}), "a reserve below the stop threshold is accepted");
    Require(Throws({"--cache-root", "a", "--cpu-percent", "0"}) && Throws({"--cache-root", "a", "--cpu-percent", "101"}), "a CPU rate outside 1 to 100 % is accepted");
    Require(Throws({"--cache-root", "a", "--cpu-percent", "50", "--no-job"}), "a CPU rate without the job object is accepted");
#ifdef _WIN32
    Require(Parse({"--cache-root", "a", "--cpu-percent", "50"}).cpuPercent == 50, "--cpu-percent was not read");
    Require(Throws({"--cache-root", "a", "--memory-cap-mib", "4096", "--no-job"}), "a memory cap without the job object that enforces it is accepted");
#else
    Require(Parse({"--cache-root", "a", "--memory-cap-mib", "4096", "--no-job"}).capMiB == 4096u, "--no-job refuses a memory cap on a host that enforces it without a job object");
    Require(Throws({"--cache-root", "a", "--cpu-percent", "50"}), "a CPU rate is accepted on a host that cannot cap it");
#endif
    Require(Throws({"--cache-root", "a", "--fast"}), "an unknown option is accepted");
}

void MemoryTests() {
    const auto options = Parse({"--cache-root", "cache"});
    using AgcDriver::PipelineWarm::Judge;
    Require(Judge(9728 * MiB, options) == MemoryAction::Continue, "9.5 GiB free stops the warm");
    Require(Judge(9728 * MiB - 1, options) == MemoryAction::Stop, "under 9.5 GiB free does not stop the warm");
    Require(Judge(8192 * MiB, options) == MemoryAction::Stop, "8 GiB free kills the warm instead of stopping it");
    Require(Judge(8192 * MiB - 1, options) == MemoryAction::Kill, "under 8 GiB free does not kill the warm");
    using AgcDriver::PipelineWarm::MemoryCapBytes;
    Require(MemoryCapBytes(37ull << 30u, options) == 20480 * MiB, "the cap with 37 GiB free is not 20 GiB");
    Require(MemoryCapBytes(25ull << 30u, options) == (25ull << 30u) - 11776 * MiB, "the cap with 25 GiB free is not what stays above the 11.5 GiB reserve");
    Require(MemoryCapBytes(11776 * MiB, options) == 0, "a cap is given when nothing is free above the reserve");
    Require(MemoryCapBytes(37ull << 30u, Parse({"--cache-root", "cache", "--memory-cap-mib", "4096"})) == 4096 * MiB, "--memory-cap-mib does not set the cap");
#ifdef _WIN32
    Require(MemoryCapBytes(37ull << 30u, Parse({"--cache-root", "cache", "--no-job"})) == 0, "a memory cap is reported without the job object that enforces it");
#endif
    using AgcDriver::PipelineWarm::MayStart;
    Require(!MayStart(11776 * MiB, options) && MayStart(11776 * MiB + 1, options), "the start does not need more than the 11.5 GiB reserve free");
}

void JournalOutcomeTests() {
    using AgcDriver::PipelineWarm::JournalOutcome;
    using AgcDriver::PipelineWarm::JudgeJournal;
    Require(JudgeJournal(true, 0, 0) == JournalOutcome::Done, "a complete warm was not done");
    Require(JudgeJournal(true, 0, 2) == JournalOutcome::Uncovered, "a warm that rejected journal records was reported done");
    Require(JudgeJournal(true, 1, 2) == JournalOutcome::Failed && JudgeJournal(false, 0, 0) == JournalOutcome::Failed, "a failed build or an unreadable journal was not a failure");
}

void UseLockTests() {
    const auto directory = std::filesystem::temp_directory_path() / ("aps5-pipeline-warm-test-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(directory);
    struct Cleanup {
        std::filesystem::path directory;
        ~Cleanup() {
            std::error_code error;
            std::filesystem::remove_all(directory, error);
        }
    } cleanup{directory};
    {
        auto title = Use::TryAcquire(directory, Use::Mode::Shared);
        auto second = Use::TryAcquire(directory, Use::Mode::Shared);
        Require(title != nullptr && second != nullptr, "two titles cannot share a cache");
        Require(Use::TryAcquire(directory, Use::Mode::Exclusive) == nullptr, "a warm starts while a title uses the cache");
        title.reset();
        Require(Use::TryAcquire(directory, Use::Mode::Exclusive) == nullptr, "a warm starts while a second title still uses the cache");
    }
    auto warm = Use::TryAcquire(directory, Use::Mode::Exclusive);
    Require(warm != nullptr, "a warm cannot take an unused cache");
    Require(Use::TryAcquire(directory, Use::Mode::Shared) == nullptr, "a title takes the cache a warm holds");
    Require(Use::TryAcquire(directory, Use::Mode::Exclusive) == nullptr, "two warms hold one cache");
    warm.reset();
    Require(Use::TryAcquire(directory, Use::Mode::Shared) != nullptr, "the cache stays held after the warm released it");
}

}

#ifndef _WIN32
int Niceness() {
    errno = 0;
    const int niceness = getpriority(PRIO_PROCESS, 0);
    Require(niceness != -1 || errno == 0, "the process niceness could not be read");
    return niceness;
}

void PriorityTests() {
    const int start = std::max(Niceness(), 15);
    Require(setpriority(PRIO_PROCESS, 0, start) == 0, "the test could not lower its own priority");
    AgcDriver::PipelineWarm::LowerProcessPriority(10);
    Require(Niceness() == start, "lowering the priority of a process already below it changed its niceness");
    AgcDriver::PipelineWarm::LowerProcessPriority(19);
    Require(Niceness() == 19, "the process priority was not lowered to the requested niceness");
}
#endif

void SetEnvironment(const char* name, const std::string& value) {
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    setenv(name, value.c_str(), 1);
#endif
}

struct CacheFixture {
    std::filesystem::path root = std::filesystem::temp_directory_path() / ("anyps5-warm-cache-" + std::to_string(std::random_device{}()));
    CacheFixture() {
        std::filesystem::create_directories(root);
        SetEnvironment("ANYPS5_SHADER_CACHE_DIR", root.string());
        SetEnvironment("ANYPS5_NO_SHADER_CACHE", "0");
        SetEnvironment("APS5_NO_PIPELINE_JOURNAL", "0");
    }
    ~CacheFixture() {
        std::error_code error;
        std::filesystem::remove_all(root, error);
    }
};

void Touch(const std::filesystem::path& path) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary);
    file.put('x');
    file.close();
    Require(static_cast<bool>(file), "could not write " + path.string());
}

void JournalChoiceTests() {
    const bool runtimeFields = ShaderRecompiler::PipelineSpecialization::RuntimeDescriptorFields(true);
    const Options options;
    const auto directory = AgcDriver::Graphics::PipelineJournalDirectory();
    const auto written = AgcDriver::Graphics::PipelineJournalPath();
    Require(written.parent_path() == directory && (written.filename() == "pipelines.journal") == !runtimeFields,
            "the driver's journal name does not follow APS5_RUNTIME_DESCRIPTOR_FIELDS: " + written.string());
    Touch(directory / (runtimeFields ? "pipelines.journal" : "pipelines-0000000000000001.journal"));
    Require(!std::filesystem::exists(AgcDriver::PipelineWarm::WarmFile(options, directory)), "a warm takes the journal of the other descriptor field setting");
    Touch(written);
    Require(std::filesystem::equivalent(AgcDriver::PipelineWarm::WarmFile(options, directory), written), "a warm does not find the journal the driver writes");
}

void StoreChoiceTests(const std::filesystem::path& root) {
    const bool runtimeFields = ShaderRecompiler::PipelineSpecialization::RuntimeDescriptorFields(true);
    const auto directory = AgcDriver::Graphics::PipelineJournalDirectory();
    const auto written = AgcDriver::Graphics::PipelineInputsPath();
    Require(written == AgcDriver::Graphics::PipelineInputsFile(directory) && written.stem() == AgcDriver::Graphics::PipelineJournalPath().stem(),
            "the driver's input store is not named after its journal: " + written.string());
    Options options;
    options.cacheRoot = root;
    options.retranslateFrom = 0x1cu;
    const auto older = root / "000000000000001c";
    Touch(older / (runtimeFields ? "pipelines.inputs" : "pipelines-0000000000000001.inputs"));
    Require(!std::filesystem::exists(AgcDriver::PipelineWarm::WarmFile(options, directory)), "retranslation takes the older key's input store of the other descriptor field setting");
    Touch(older / written.filename());
    Require(std::filesystem::equivalent(AgcDriver::PipelineWarm::WarmFile(options, directory), older / written.filename()), "retranslation does not find the older key's input store");
    options.retranslateFrom.reset();
    options.inputs = older / "named.inputs";
    Require(AgcDriver::PipelineWarm::WarmFile(options, directory) == older / "named.inputs", "--inputs did not keep the named store");
}

std::vector<std::uint32_t> Int64AtomicModule(std::uint32_t storageClass) {
    std::vector<std::uint32_t> words{spv::MagicNumber, 0x00010400u, 0u, 7u, 0u};
    const auto emit = [&](spv::Op op, std::initializer_list<std::uint32_t> operands) {
        words.push_back(static_cast<std::uint32_t>(operands.size() + 1u) << 16u | static_cast<std::uint32_t>(op));
        words.insert(words.end(), operands);
    };
    emit(spv::OpCapability, {spv::CapabilityShader});
    emit(spv::OpCapability, {spv::CapabilityInt64Atomics});
    emit(spv::OpTypeInt, {1u, 64u, 0u});
    emit(spv::OpTypePointer, {2u, storageClass, 1u});
    emit(spv::OpVariable, {2u, 3u, storageClass});
    emit(spv::OpAtomicIAdd, {1u, 4u, 3u, 5u, 6u, 5u});
    return words;
}

void TargetRefusalTests() {
    const auto shared = Int64AtomicModule(spv::StorageClassWorkgroup);
    const auto buffer = Int64AtomicModule(spv::StorageClassStorageBuffer);
    ShaderRecompiler::SpirvTarget target{};
    target.spirvVersion = 0x00010400u;
    const auto accepts = [&](const std::vector<std::uint32_t>& module) { return AgcDriver::SpirvTargetRefusal(module, target).empty(); };
    Require(!accepts(shared) && !accepts(buffer), "a target without 64-bit atomics accepts them");
    target.sharedInt64Atomics = true;
    Require(accepts(shared), "a target with shared 64-bit atomics refuses them on shared memory");
    Require(!accepts(buffer), "a target with only shared 64-bit atomics accepts them on a buffer");
    const std::array capabilities{static_cast<std::uint32_t>(spv::CapabilityInt64Atomics)};
    target.supportedCapabilities = capabilities;
    Require(accepts(shared) && accepts(buffer), "a target with buffer and shared 64-bit atomics refuses them");
    target.sharedInt64Atomics = false;
    Require(accepts(buffer), "a target with buffer 64-bit atomics refuses them on a buffer");
    target.sharedInt64Atomics = true;
    target.spirvVersion = 0x00010300u;
    Require(!accepts(shared), "a target accepts a newer SPIR-V version");
    target.spirvVersion = 0x00010400u;
    auto truncated = shared;
    truncated.pop_back();
    Require(!accepts(truncated), "a truncated module is accepted");
}

int main() {
    try {
        const CacheFixture cache;
        ParseTests();
        JournalChoiceTests();
        StoreChoiceTests(cache.root);
        TargetRefusalTests();
        MemoryTests();
        UseLockTests();
        JournalOutcomeTests();
#ifndef _WIN32
        PriorityTests();
#endif
        std::puts("pipeline warm policy passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
