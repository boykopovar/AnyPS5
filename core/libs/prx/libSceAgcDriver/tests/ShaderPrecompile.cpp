#include "../tools/ShaderPrecompileCore.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>
#ifndef _WIN32
#include <sys/wait.h>
#endif

namespace {

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void SetEnv(const char* name, const std::filesystem::path& value) {
#ifdef _WIN32
    std::wstring wideName(name, name + std::strlen(name));
    Require(_wputenv_s(wideName.c_str(), value.c_str()) == 0, "cannot set environment");
#else
    Require(setenv(name, value.c_str(), 1) == 0, "cannot set environment");
#endif
}

void SetEnvAscii(const char* name, const char* value) {
#ifdef _WIN32
    Require(_putenv_s(name, value) == 0, "cannot set environment");
#else
    Require(setenv(name, value, 1) == 0, "cannot set environment");
#endif
}

struct TempDir {
    std::filesystem::path path;
    explicit TempDir(const char* prefix) {
        const auto base = std::filesystem::temp_directory_path();
        for (unsigned attempt = 0; attempt < 1000; ++attempt) {
            const auto candidate = base / (std::string(prefix) + "_" + std::to_string(attempt) + "_" + std::to_string(std::rand()));
            std::error_code error;
            if (std::filesystem::create_directories(candidate, error) && !error) {
                path = candidate;
                return;
            }
        }
        throw std::runtime_error("cannot create temporary directory");
    }
    ~TempDir() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

std::vector<std::byte> BuildRawComputeHeader(std::uint32_t shaderBytes, bool wave32, bool includeProgramPair = true) {
    std::array<ShaderRegister, 7> shRegs{{
        {includeProgramPair ? 0x20cu : 0x20eu, 0u},
        {includeProgramPair ? 0x20du : 0x20fu, 0u},
        {0x212u, 0u},
        {0x213u, 0u},
        {0x207u, 64u},
        {0x208u, 1u},
        {0x209u, 1u},
    }};
    ShaderSpecialRegs specials{};
    specials.dispatch_modifier = wave32 ? 0x8000u : 0u;
    const auto align8 = [](std::size_t n) { return (n + 7u) & ~std::size_t(7u); };
    const std::size_t specialsOffset = align8(sizeof(Shader));
    const std::size_t shOffset = align8(specialsOffset + sizeof(ShaderSpecialRegs));
    const std::size_t headerSize = align8(shOffset + shRegs.size() * sizeof(ShaderRegister));
    std::vector<std::byte> raw(headerSize);
    Shader header{};
    header.file_header = 0x34333231u;
    header.version = 0x18u;
    header.header_size = static_cast<std::uint32_t>(headerSize);
    header.shader_size = shaderBytes;
    header.special_sizes_bytes = sizeof(ShaderSpecialRegs);
    header.type = 0u;
    header.num_cx_registers = 0u;
    header.num_sh_registers = static_cast<std::uint8_t>(shRegs.size());
    std::memcpy(raw.data(), &header, sizeof(header));
    const auto writeRel = [&](std::size_t fieldOffset, std::size_t targetOffset) {
        const std::uint64_t rel = targetOffset - fieldOffset;
        std::memcpy(raw.data() + fieldOffset, &rel, sizeof(rel));
    };
    writeRel(offsetof(Shader, specials), specialsOffset);
    writeRel(offsetof(Shader, sh_registers), shOffset);
    std::memcpy(raw.data() + specialsOffset, &specials, sizeof(specials));
    std::memcpy(raw.data() + shOffset, shRegs.data(), shRegs.size() * sizeof(ShaderRegister));
    return raw;
}

void WriteBytes(const std::filesystem::path& path, std::span<const std::byte> data) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    Require(out.is_open(), "cannot open output file");
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    out.flush();
    Require(!out.fail(), "cannot write output file");
}

std::string ReadText(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    Require(in.is_open(), "cannot open text file");
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

int DecodeExitCode(int status) {
#ifdef _WIN32
    return status;
#else
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
}

struct CliRunResult {
    int exitCode = -1;
    std::string stdoutText;
    std::string stderrText;
};

CliRunResult RunPrecompileCommand(
    const std::filesystem::path& tool,
    const std::string& args,
    const std::filesystem::path& outFile,
    const std::filesystem::path& errFile) {
    auto command = "\"" + tool.string() + "\" " + args + " > \"" + outFile.string() + "\" 2> \"" + errFile.string() + "\"";
#ifdef _WIN32
    command = "\"" + command + "\"";
#endif
    CliRunResult result;
    result.exitCode = DecodeExitCode(std::system(command.c_str()));
    result.stdoutText = ReadText(outFile);
    result.stderrText = ReadText(errFile);
    if (!result.stderrText.empty()) {
        std::fwrite(result.stderrText.data(), 1, result.stderrText.size(), stderr);
        std::fflush(stderr);
    }
    return result;
}

CliRunResult RunPrecompileTool(
    const std::filesystem::path& tool,
    const std::filesystem::path& cacheDir,
    const std::filesystem::path& inputFile,
    const std::filesystem::path& outFile,
    const std::filesystem::path& errFile) {
    const auto args = "--cache-dir \"" + cacheDir.string() + "\" --threads 1 \"" + inputFile.string() + "\"";
    return RunPrecompileCommand(tool, args, outFile, errFile);
}

}

int main(int argc, char** argv) {
    try {
        TempDir cacheRoot("agc_shader_precompile_test");
        SetEnv("ANYPS5_SHADER_CACHE_DIR", cacheRoot.path);
        SetEnvAscii("ANYPS5_NO_SHADER_CACHE", "0");
        SetEnvAscii("APS5_NO_PIPELINE_JOURNAL", "1");
        SetEnvAscii("APS5_SHADER_REQUEST_JOURNAL", "0");

        const std::array<std::uint32_t, 1> code{0xbf810000u};
        const auto validHeader = BuildRawComputeHeader(static_cast<std::uint32_t>(code.size() * sizeof(std::uint32_t)), true);
        auto corruptHeader = validHeader;
        const std::uint64_t bogusRel = 0x100000ull;
        std::memcpy(corruptHeader.data() + offsetof(Shader, sh_registers), &bogusRel, sizeof(bogusRel));

        std::vector<std::byte> syntheticBlob;
        const auto appendBytes = [&](std::span<const std::byte> data) {
            syntheticBlob.insert(syntheticBlob.end(), data.begin(), data.end());
        };
        const auto codeBytes = std::as_bytes(std::span<const std::uint32_t>(code));
        appendBytes(corruptHeader);
        appendBytes(codeBytes);
        appendBytes(validHeader);
        appendBytes(codeBytes);
        appendBytes(validHeader);
        appendBytes(codeBytes);

        std::set<std::array<std::uint64_t, 2>> seen;
        std::vector<AgcShaderPrecompile::DiscoveredShader> discovered;
        AgcShaderPrecompile::ScanTotals scanTotals;
        AgcShaderPrecompile::ScanBuffer(syntheticBlob, AgcShaderPrecompile::StageFilter::Compute, seen, discovered, scanTotals);
        Require(scanTotals.candidatesSeen == 2u, "scanner did not reject corrupt header and keep both valid copies");
        Require(scanTotals.duplicatesSkipped == 1u, "scanner did not deduplicate identical shader");
        Require(discovered.size() == 1u, "scanner did not return one unique shader");

        const auto validHeaderWave64 = BuildRawComputeHeader(static_cast<std::uint32_t>(code.size() * sizeof(std::uint32_t)), false);
        std::vector<std::byte> twoShaderBlob;
        twoShaderBlob.insert(twoShaderBlob.end(), validHeader.begin(), validHeader.end());
        twoShaderBlob.insert(twoShaderBlob.end(), codeBytes.begin(), codeBytes.end());
        twoShaderBlob.insert(twoShaderBlob.end(), validHeaderWave64.begin(), validHeaderWave64.end());
        twoShaderBlob.insert(twoShaderBlob.end(), codeBytes.begin(), codeBytes.end());
        std::set<std::array<std::uint64_t, 2>> limitSeen;
        std::vector<AgcShaderPrecompile::DiscoveredShader> limitDiscovered;
        AgcShaderPrecompile::ScanTotals limitTotals;
        AgcShaderPrecompile::ScanBuffer(twoShaderBlob, AgcShaderPrecompile::StageFilter::Compute, limitSeen, limitDiscovered, limitTotals, 1u);
        Require(limitDiscovered.size() == 1u, "ScanBuffer did not enforce maxDiscovered limit");
        Require(limitTotals.candidatesSeen == 1u, "ScanBuffer did not stop scanning after reaching maxDiscovered");

        {
            std::vector<std::byte> paddedBlob(29u, std::byte{0x5a});
            paddedBlob.insert(paddedBlob.end(), syntheticBlob.begin(), syntheticBlob.end());
            paddedBlob.insert(paddedBlob.end(), 13u, std::byte{0x3c});
            paddedBlob.insert(paddedBlob.end(), validHeaderWave64.begin(), validHeaderWave64.end());
            paddedBlob.insert(paddedBlob.end(), codeBytes.begin(), codeBytes.end());
            const auto chunkedFile = cacheRoot.path / "chunked_scan.bin";
            WriteBytes(chunkedFile, paddedBlob);

            std::set<std::array<std::uint64_t, 2>> refSeen;
            std::vector<AgcShaderPrecompile::DiscoveredShader> refDiscovered;
            AgcShaderPrecompile::ScanTotals refTotals;
            AgcShaderPrecompile::ScanBuffer(paddedBlob, AgcShaderPrecompile::StageFilter::Compute, refSeen, refDiscovered, refTotals);
            Require(refDiscovered.size() == 2u && refTotals.candidatesSeen == 3u && refTotals.duplicatesSkipped == 1u, "reference chunk scan fixture mismatch");

            const std::array<std::size_t, 6> chunkSizes{16u, 32u, 64u, sizeof(Shader) + 7u, 256u, AgcShaderPrecompile::DefaultScanChunkBytes};
            for (const auto chunkSize : chunkSizes) {
                std::set<std::array<std::uint64_t, 2>> fileSeen;
                std::vector<AgcShaderPrecompile::DiscoveredShader> fileDiscovered;
                AgcShaderPrecompile::ScanTotals fileTotals;
                AgcShaderPrecompile::ScanFile(chunkedFile, AgcShaderPrecompile::StageFilter::Compute, fileSeen, fileDiscovered, fileTotals, 0u, chunkSize);
                Require(fileTotals.filesScanned == 1u, "chunked ScanFile did not count scanned file");
                Require(fileTotals.bytesScanned == paddedBlob.size(), "chunked ScanFile bytesScanned mismatch");
                Require(fileTotals.candidatesSeen == refTotals.candidatesSeen, "chunked ScanFile candidatesSeen mismatch");
                Require(fileTotals.duplicatesSkipped == refTotals.duplicatesSkipped, "chunked ScanFile duplicatesSkipped mismatch");
                Require(fileDiscovered.size() == refDiscovered.size(), "chunked ScanFile discovered count mismatch");
                for (std::size_t idx = 0u; idx < refDiscovered.size(); ++idx) {
                    Require(fileDiscovered[idx].type == refDiscovered[idx].type, "chunked ScanFile shader type mismatch");
                    Require(fileDiscovered[idx].header == refDiscovered[idx].header, "chunked ScanFile shader header mismatch");
                    Require(fileDiscovered[idx].code == refDiscovered[idx].code, "chunked ScanFile shader code mismatch");
                }
            }

            std::set<std::array<std::uint64_t, 2>> limitedFileSeen;
            std::vector<AgcShaderPrecompile::DiscoveredShader> limitedFileDiscovered;
            AgcShaderPrecompile::ScanTotals limitedFileTotals;
            AgcShaderPrecompile::ScanFile(chunkedFile, AgcShaderPrecompile::StageFilter::Compute, limitedFileSeen, limitedFileDiscovered, limitedFileTotals, 1u, 32u);
            Require(limitedFileTotals.filesScanned == 1u, "limited chunked ScanFile did not count scanned file");
            Require(limitedFileDiscovered.size() == 1u && limitedFileTotals.candidatesSeen == 1u, "limited chunked ScanFile did not stop at maxDiscovered");
        }
        Require(!AgcShaderPrecompile::MatchesStageFilter(static_cast<std::uint8_t>(1u), AgcShaderPrecompile::StageFilter::Geometry), "geometry filter accepted raw fragment shader");
        Require(AgcShaderPrecompile::MatchesStageFilter(static_cast<std::uint8_t>(2u), AgcShaderPrecompile::StageFilter::Geometry), "geometry filter rejected raw geometry shader");
        Require(AgcShaderPrecompile::MatchesStageFilter(static_cast<std::uint8_t>(1u), AgcShaderPrecompile::StageFilter::Graphics), "graphics filter rejected raw fragment shader");
        Require(!AgcShaderPrecompile::MatchesStageFilter(ShaderRecompiler::ShaderStage::Fragment, AgcShaderPrecompile::StageFilter::Geometry), "geometry filter accepted journal fragment stage");
        Require(AgcShaderPrecompile::MatchesStageFilter(ShaderRecompiler::ShaderStage::Vertex, AgcShaderPrecompile::StageFilter::Geometry), "geometry filter rejected journal vertex stage");
        Require(AgcShaderPrecompile::MatchesStageFilter(ShaderRecompiler::ShaderStage::Fragment, AgcShaderPrecompile::StageFilter::Graphics), "graphics filter rejected journal fragment stage");

        std::unique_ptr<AgcDriver::VulkanDevice> device;
        try {
            device = std::make_unique<AgcDriver::VulkanDevice>();
        } catch (const std::exception& error) {
            if (std::getenv("ANYPS5_REQUIRE_VULKAN") != nullptr) throw;
            std::fprintf(stderr, "agc_shader_precompile_tests: skipped (%s)\n", error.what());
            return 77;
        }

        const auto corruptOutcome = AgcShaderPrecompile::PrecompileRegisteredShader(corruptHeader, code, *device);
        Require(!corruptOutcome.error.empty(), "corrupt relative header offset was not rejected");
        Require(corruptOutcome.variantsPrepared == 0, "corrupt shader prepared variants");

        const auto first = AgcShaderPrecompile::PrecompileRegisteredShader(discovered[0].header, discovered[0].code, *device);
        Require(first.error.empty(), ("precompile failed: " + first.error).c_str());
        Require(!first.skipped, "compute shader was unexpectedly skipped");
        Require(first.variantsPrepared == 2u, "compute shader did not prepare both regular and partial-group variants");
        ShaderRecompiler::ShaderDiskCache::Flush();
        Require(ShaderRecompiler::ShaderDiskCache::Totals().writes >= 2u, "precompile did not write both variants to the disk cache");

        const auto beforeSecond = ShaderRecompiler::ShaderDiskCache::Totals();
        const auto second = AgcShaderPrecompile::PrecompileRegisteredShader(discovered[0].header, discovered[0].code, *device);
        Require(second.error.empty() && second.variantsPrepared == 2u, "second precompile failed");
        const auto afterSecond = ShaderRecompiler::ShaderDiskCache::Totals();
        Require(afterSecond.writes == beforeSecond.writes, "second precompile unexpectedly rewrote cache entries");

        const auto journalPath = cacheRoot.path / "requests.journal";
        {
            AgcDriver::Graphics::ShaderRequestJournalWriter journalWriter(journalPath, 16ull << 20u);
            ShaderRecompiler::ShaderPixelStageInfo interpPixel{};
            interpPixel.interpolatorCount = 1u;
            interpPixel.interpolatorSettings[0] = 0x400u;
            interpPixel.wave32 = false;
            interpPixel.inputAddr = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PerspectiveCenter);
            interpPixel.hasPerspectiveCenterVgpr = true;
            interpPixel.targetOutputMode[0] = 9u;
            interpPixel.targetExportMapping.fill(0xe4u);

            ShaderRecompiler::RecompileRequest psRequest{};
            psRequest.shader = {ShaderRecompiler::ShaderStage::Fragment, 0x33330000ull, code, 0u, {}};
            psRequest.context.waveSize = 64u;
            psRequest.context.pixel = interpPixel;
            psRequest.layout = {0u, 0u, device->GraphicsPipelineLibraries() ? AgcDriver::Graphics::FixedPushOffset(ShaderRecompiler::ShaderStage::Fragment) : 0u, 128u};
            Require(journalWriter.Record(psRequest), "failed recording interpolator PS request to journal");
        }
        Require(AgcShaderPrecompile::IsShaderRequestJournal(journalPath), "IsShaderRequestJournal did not recognize journal file");
        std::vector<AgcDriver::Graphics::JournaledShaderRequest> journalRequests;
        AgcDriver::Graphics::ShaderRequestJournalLoadStats journalStats{};
        Require(AgcDriver::Graphics::LoadShaderRequestJournal(journalPath, journalRequests, &journalStats), "failed loading shader request journal");
        Require(journalRequests.size() == 1u && journalStats.codeRecords == 1u && journalStats.droppedRecords == 0u, "unexpected journal contents");

        const auto journalFirst = AgcShaderPrecompile::PrecompileJournaledRequest(journalRequests[0], *device);
        Require(journalFirst.error.empty(), ("journal precompile failed: " + journalFirst.error).c_str());
        Require(!journalFirst.skipped, "journal interpolator PS was unexpectedly skipped");
        Require(journalFirst.variantsPrepared == 1u, "journal interpolator PS did not prepare one variant");
        ShaderRecompiler::ShaderDiskCache::Flush();

        const auto beforeJournalHit = ShaderRecompiler::ShaderDiskCache::Totals();
        const auto journalSecond = AgcShaderPrecompile::PrecompileJournaledRequest(journalRequests[0], *device);
        Require(journalSecond.error.empty() && !journalSecond.skipped && journalSecond.variantsPrepared == 1u, "second journal precompile failed");
        const auto afterJournalHit = ShaderRecompiler::ShaderDiskCache::Totals();
        Require(afterJournalHit.writes == beforeJournalHit.writes, "second journal precompile unexpectedly rewrote disk cache");

        auto mismatchedLayoutRequest = journalRequests[0];
        mismatchedLayoutRequest.layout.pushConstantOffsetBytes = device->GraphicsPipelineLibraries() ? 0u : AgcDriver::Graphics::FixedPushOffset(ShaderRecompiler::ShaderStage::Fragment);
        const auto mismatchedOutcome = AgcShaderPrecompile::PrecompileJournaledRequest(mismatchedLayoutRequest, *device);
        Require(mismatchedOutcome.error.empty() && mismatchedOutcome.skipped && mismatchedOutcome.incompatibleLayout && mismatchedOutcome.variantsPrepared == 0u, "cross-device fragment push layout mismatch was not skipped");

        {
            constexpr std::uint64_t UnsuppressedAddr = 0x44440000ull;
            constexpr std::uint64_t SuppressedAddr = 0x55550000ull;
            struct SuppressionGuard {
                std::uint64_t address = 0u;
                bool active = false;
                explicit SuppressionGuard(std::uint64_t target) : address(target), active(ShaderRecompiler::SuppressNanSpeculation(target)) {}
                ~SuppressionGuard() {
                    if (active) ShaderRecompiler::RestoreNanSpeculation(address);
                }
            };
            SuppressionGuard suppressionGuard(SuppressedAddr);
            Require(!ShaderRecompiler::NanSpeculationSuppressed(UnsuppressedAddr), "unsuppressed precompile address was unexpectedly suppressed");
            Require(ShaderRecompiler::NanSpeculationSuppressed(SuppressedAddr), "suppressed precompile address was not suppressed");

            const std::array<std::uint32_t, 2> addrCode{0xbf800000u, 0xbf810000u};
            const auto addrJournalPath = cacheRoot.path / "addr_variants.journal";
            {
                AgcDriver::Graphics::ShaderRequestJournalWriter addrWriter(addrJournalPath, 16ull << 20u);
                ShaderRecompiler::RecompileRequest unsuppressedReq{};
                unsuppressedReq.shader = {ShaderRecompiler::ShaderStage::Compute, UnsuppressedAddr, addrCode, 0u, {}};
                unsuppressedReq.context.waveSize = 64u;
                unsuppressedReq.context.compute = ShaderRecompiler::ShaderComputeStageInfo{{64u, 1u, 1u}, 0u, {}, false, 1u, {}};
                unsuppressedReq.layout = {0u, 0u, 0u, 128u};

                ShaderRecompiler::RecompileRequest suppressedReq = unsuppressedReq;
                suppressedReq.shader.codeAddress = SuppressedAddr;

                Require(addrWriter.Record(unsuppressedReq), "failed recording unsuppressed address variant");
                Require(addrWriter.Record(suppressedReq), "suppressed address variant was unexpectedly deduplicated");
            }

            std::vector<AgcDriver::Graphics::JournaledShaderRequest> addrRequests;
            AgcDriver::Graphics::ShaderRequestJournalLoadStats addrStats{};
            Require(AgcDriver::Graphics::LoadShaderRequestJournal(addrJournalPath, addrRequests, &addrStats), "failed loading address variant journal");
            Require(addrRequests.size() == 2u && addrStats.codeRecords == 1u && addrStats.droppedRecords == 0u, "address variant journal did not preserve both entries");
            Require(addrRequests[0].codeAddress == UnsuppressedAddr && addrRequests[1].codeAddress == SuppressedAddr, "address variant journal addresses mismatch");

            const auto beforeAddrPrecompile = ShaderRecompiler::ShaderDiskCache::Totals();
            const auto unsuppressedOutcome = AgcShaderPrecompile::PrecompileJournaledRequest(addrRequests[0], *device);
            Require(unsuppressedOutcome.error.empty() && !unsuppressedOutcome.skipped && unsuppressedOutcome.variantsPrepared == 1u, ("unsuppressed address variant precompile failed: " + unsuppressedOutcome.error).c_str());
            const auto suppressedOutcome = AgcShaderPrecompile::PrecompileJournaledRequest(addrRequests[1], *device);
            Require(suppressedOutcome.error.empty() && !suppressedOutcome.skipped && suppressedOutcome.variantsPrepared == 1u, ("suppressed address variant precompile failed: " + suppressedOutcome.error).c_str());
            ShaderRecompiler::ShaderDiskCache::Flush();
            const auto afterAddrPrecompile = ShaderRecompiler::ShaderDiskCache::Totals();
            Require(afterAddrPrecompile.writes >= beforeAddrPrecompile.writes + 2u, "address-sensitive suppression variants did not produce distinct disk cache entries");

            const auto suppressedReplay = AgcShaderPrecompile::PrecompileJournaledRequest(addrRequests[1], *device);
            Require(suppressedReplay.error.empty() && !suppressedReplay.skipped && suppressedReplay.variantsPrepared == 1u, "suppressed address variant cache hit replay failed");
            const auto afterSuppressedReplay = ShaderRecompiler::ShaderDiskCache::Totals();
            Require(afterSuppressedReplay.writes == afterAddrPrecompile.writes, "suppressed address variant replay unexpectedly rewrote disk cache");
        }

        device.reset();
        ShaderRecompiler::ShaderDiskCache::Shutdown();
        AgcDriver::StopProfileOutput_nid_no_patch();

        if (argc >= 2) {
            const std::filesystem::path toolPath(argv[1]);
            const auto cliCache = cacheRoot.path / "cli-cache";
            const auto failHeader = BuildRawComputeHeader(static_cast<std::uint32_t>(code.size() * sizeof(std::uint32_t)), true, false);
            std::vector<std::byte> failBlob;
            failBlob.insert(failBlob.end(), failHeader.begin(), failHeader.end());
            failBlob.insert(failBlob.end(), codeBytes.begin(), codeBytes.end());
            const auto failInput = cacheRoot.path / "missing_program_pair.bin";
            WriteBytes(failInput, failBlob);

            const auto failRun = RunPrecompileTool(toolPath, cliCache, failInput, cacheRoot.path / "fail.json", cacheRoot.path / "fail.log");
            Require(failRun.exitCode == 1, ("expected exit code 1 on preparation failure, got " + std::to_string(failRun.exitCode)).c_str());
            Require(failRun.stdoutText.find("\"ok\":false") != std::string::npos, ("expected ok:false in failure JSON: " + failRun.stdoutText).c_str());
            Require(failRun.stdoutText.find("\"failed\":1") != std::string::npos, ("expected failed:1 in failure JSON: " + failRun.stdoutText).c_str());
            Require(failRun.stdoutText.find("\"shaders_prepared\":0") != std::string::npos, ("expected shaders_prepared:0 in failure JSON: " + failRun.stdoutText).c_str());

            std::vector<std::byte> okBlob;
            okBlob.insert(okBlob.end(), validHeader.begin(), validHeader.end());
            okBlob.insert(okBlob.end(), codeBytes.begin(), codeBytes.end());
            const auto okInput = cacheRoot.path / "valid_compute.bin";
            WriteBytes(okInput, okBlob);

            const auto okRun = RunPrecompileTool(toolPath, cliCache, okInput, cacheRoot.path / "ok.json", cacheRoot.path / "ok.log");
            Require(okRun.exitCode == 0, ("expected exit code 0 on valid shader, got " + std::to_string(okRun.exitCode)).c_str());
            Require(okRun.stdoutText.find("\"ok\":true") != std::string::npos, ("expected ok:true in success JSON: " + okRun.stdoutText).c_str());
            Require(okRun.stdoutText.find("\"failed\":0") != std::string::npos, ("expected failed:0 in success JSON: " + okRun.stdoutText).c_str());
            Require(okRun.stdoutText.find("\"shaders_prepared\":1") != std::string::npos, ("expected shaders_prepared:1 in success JSON: " + okRun.stdoutText).c_str());
            Require(okRun.stdoutText.find("\"variants_prepared\":2") != std::string::npos, ("expected variants_prepared:2 in success JSON: " + okRun.stdoutText).c_str());
            Require(okRun.stdoutText.find("\"journal_dropped_records\":0") != std::string::npos, ("expected journal_dropped_records:0 in success JSON: " + okRun.stdoutText).c_str());

            const auto cacheHit = RunPrecompileTool(toolPath, cliCache, okInput, cacheRoot.path / "hit.json", cacheRoot.path / "hit.log");
            Require(cacheHit.exitCode == 0 && cacheHit.stdoutText.find("\"disk_cache_writes\":0") != std::string::npos, "cache hit should succeed without writes");

            const auto blockedCache = cacheRoot.path / "blocked-cache";
            WriteBytes(blockedCache, okBlob);
            const auto writeFailure = RunPrecompileTool(toolPath, blockedCache, okInput, cacheRoot.path / "write-failure.json", cacheRoot.path / "write-failure.log");
            Require(writeFailure.exitCode == 1, "cache persistence failure should return 1");
            Require(writeFailure.stdoutText.find("\"ok\":false") != std::string::npos &&
                    writeFailure.stdoutText.find("\"failed\":0") != std::string::npos &&
                    writeFailure.stdoutText.find("\"disk_cache_write_failures\":") != std::string::npos &&
                    writeFailure.stdoutText.find("\"disk_cache_write_failures\":0") == std::string::npos,
                    ("expected a persistence failure after successful preparation: " + writeFailure.stdoutText).c_str());

            std::vector<std::byte> secondOkBlob;
            secondOkBlob.insert(secondOkBlob.end(), validHeaderWave64.begin(), validHeaderWave64.end());
            secondOkBlob.insert(secondOkBlob.end(), codeBytes.begin(), codeBytes.end());
            const auto secondOkInput = cacheRoot.path / "valid_compute_wave64.bin";
            WriteBytes(secondOkInput, secondOkBlob);
            const auto limitArgs = "--stats-only --limit 1 \"" + okInput.string() + "\" \"" + secondOkInput.string() + "\"";
            const auto limitRun = RunPrecompileCommand(toolPath, limitArgs, cacheRoot.path / "limit.json", cacheRoot.path / "limit.log");
            Require(limitRun.exitCode == 0, ("expected exit code 0 on --stats-only --limit 1, got " + std::to_string(limitRun.exitCode)).c_str());
            Require(limitRun.stdoutText.find("\"files_scanned\":1") != std::string::npos, ("expected early stop after 1 file with --limit 1: " + limitRun.stdoutText).c_str());
            Require(limitRun.stdoutText.find("\"selected_unique\":1") != std::string::npos, ("expected selected_unique:1 with --limit 1: " + limitRun.stdoutText).c_str());

            const auto tornDir = cacheRoot.path / "torn_journal";
            std::filesystem::create_directories(tornDir);
            const auto tornJournal = tornDir / "torn.journal";
            auto tornLock = tornJournal;
            tornLock += ".lock";
            std::filesystem::copy_file(journalPath, tornJournal);
            {
                std::ofstream append(tornJournal, std::ios::binary | std::ios::app);
                const std::array<char, 11> garbage{'b', 'a', 'd', 't', 'a', 'i', 'l', 1, 2, 3, 4};
                append.write(garbage.data(), static_cast<std::streamsize>(garbage.size()));
                Require(!append.fail(), "failed appending torn tail to CLI test journal");
            }
            const auto tornStatsRun = RunPrecompileCommand(toolPath, "--stats-only --requests \"" + tornJournal.string() + "\"", cacheRoot.path / "torn_stats.json", cacheRoot.path / "torn_stats.log");
            Require(tornStatsRun.exitCode == 0, ("expected exit code 0 on torn journal stats, got " + std::to_string(tornStatsRun.exitCode)).c_str());
            Require(tornStatsRun.stdoutText.find("\"ok\":true") != std::string::npos, ("expected ok:true in torn stats JSON: " + tornStatsRun.stdoutText).c_str());
            Require(tornStatsRun.stdoutText.find("\"journal_requests\":1") != std::string::npos, ("expected journal_requests:1 in torn stats JSON: " + tornStatsRun.stdoutText).c_str());
            Require(tornStatsRun.stdoutText.find("\"journal_dropped_records\":1") != std::string::npos, ("expected journal_dropped_records:1 in torn stats JSON: " + tornStatsRun.stdoutText).c_str());
            Require(tornStatsRun.stderrText.find("dropped record") != std::string::npos, ("expected dropped record warning on stderr: " + tornStatsRun.stderrText).c_str());
            Require(!std::filesystem::exists(tornLock), "precompile --stats-only --requests created a .lock file beside the journal");

            const auto tornCompileArgs = "--cache-dir \"" + cliCache.string() + "\" --threads 1 --requests \"" + tornJournal.string() + "\"";
            const auto tornCompileRun = RunPrecompileCommand(toolPath, tornCompileArgs, cacheRoot.path / "torn_compile.json", cacheRoot.path / "torn_compile.log");
            Require(tornCompileRun.exitCode == 0, ("expected exit code 0 on torn journal compile, got " + std::to_string(tornCompileRun.exitCode)).c_str());
            Require(tornCompileRun.stdoutText.find("\"ok\":true") != std::string::npos, ("expected ok:true in torn compile JSON: " + tornCompileRun.stdoutText).c_str());
            Require(tornCompileRun.stdoutText.find("\"journal_dropped_records\":1") != std::string::npos, ("expected journal_dropped_records:1 in torn compile JSON: " + tornCompileRun.stdoutText).c_str());
            Require(tornCompileRun.stdoutText.find("\"failed\":0") != std::string::npos, ("expected failed:0 in torn compile JSON: " + tornCompileRun.stdoutText).c_str());
            Require(tornCompileRun.stderrText.find("dropped record") != std::string::npos, ("expected dropped record warning on stderr: " + tornCompileRun.stderrText).c_str());
            Require(!std::filesystem::exists(tornLock), "precompile --requests created a .lock file beside the journal");
        }

        std::printf("agc_shader_precompile_tests: passed (variants=%u journal_variants=%u)\n", first.variantsPrepared, journalFirst.variantsPrepared);
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "agc_shader_precompile_tests: failed: %s\n", error.what());
        return 1;
    }
}
