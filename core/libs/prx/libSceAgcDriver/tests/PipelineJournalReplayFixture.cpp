#include "execution/VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineJournal.hpp"
#include "RuntimeAbi.hpp"
#include "ShaderCacheDirectory.hpp"
#include "ShaderDiskCache.hpp"
#include <array>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <vector>

namespace {

struct RecordHeader {
    std::uint32_t kind;
    std::uint32_t reserved;
    std::uint64_t payloadBytes;
    std::uint64_t payloadHash;
};

constexpr std::size_t FileHeaderBytes = 32;
constexpr std::uint32_t ModuleRecord = 1;
constexpr std::size_t ModuleFrontOffset = 24;

std::filesystem::path WriteOtherFrontEnd(const std::filesystem::path& journal) {
    std::ifstream input(journal, std::ios::binary);
    std::vector<char> bytes((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    if (bytes.size() < FileHeaderBytes) throw std::runtime_error("the fixture journal has no header");
    const auto front = ShaderRecompiler::ShaderDiskCache::FrontVersion() ^ 0x5a5a5a5a00000001ull;
    std::size_t cursor = FileHeaderBytes;
    while (cursor + sizeof(RecordHeader) <= bytes.size()) {
        RecordHeader header{};
        std::memcpy(&header, bytes.data() + cursor, sizeof(header));
        const auto payload = cursor + sizeof(header);
        if (header.payloadBytes < sizeof(front) || header.payloadBytes > bytes.size() - payload) throw std::runtime_error("the fixture journal has a torn record");
        const auto tag = header.kind == ModuleRecord ? payload + ModuleFrontOffset : payload + header.payloadBytes - sizeof(front);
        std::memcpy(bytes.data() + tag, &front, sizeof(front));
        header.payloadHash = ShaderRecompiler::HashBytes(std::as_bytes(std::span(bytes.data() + payload, static_cast<std::size_t>(header.payloadBytes))));
        std::memcpy(bytes.data() + cursor, &header, sizeof(header));
        cursor = (payload + static_cast<std::size_t>(header.payloadBytes) + 7u) / 8u * 8u;
    }
    const auto other = journal.parent_path().parent_path() / "other-front.journal";
    std::ofstream output(other, std::ios::binary | std::ios::trunc);
    output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    output.close();
    if (!output) throw std::runtime_error("could not write the other front end's journal");
    return other;
}

}

int main() {
    const auto device = OpenVulkanTestDevice();
    if (!device) return VulkanTestSkipped;

    constexpr std::uint32_t EndProgram = 0xbf810000u;
    const std::array code{EndProgram};
    ShaderRecompiler::RecompileRequest request{};
    request.shader = {ShaderRecompiler::ShaderStage::Compute, 0x20000u, code, 0, {}};
    request.context.waveSize = 32;
    request.context.compute = ShaderRecompiler::ShaderComputeStageInfo{{32, 1, 1}, 0, {false, false, false}, false, 1, {}};
    request.target = device->ComputeTarget(request.context.waveSize);
    request.layout.pushConstantSizeBytes = 128;
    request.useCache = false;
    const auto shader = ShaderRecompiler::Recompile(request);
    device->WaitForPipelineJournalReplay();
    AgcDriver::Graphics::RecordComputePipeline(shader, false);
    AgcDriver::Graphics::FlushPipelineJournal();
    const auto totals = AgcDriver::Graphics::PipelineJournalTotals();
    if (totals.recordedCompute != 1 || totals.writeFailures != 0) throw std::runtime_error("could not record one compute pipeline");

    std::cout << "journal fixture "
              << ShaderRecompiler::RuntimeAbi::Version << ' '
              << AgcDriver::Graphics::PipelineJournalSourceVersion() << ' '
              << device->PipelineJournalFingerprint() << ' '
              << AgcDriver::Graphics::PipelineJournalFileFormat() << '\n';
    std::cout << "journal other front end " << WriteOtherFrontEnd(AgcDriver::Graphics::PipelineJournalPath()).string() << '\n';
}
