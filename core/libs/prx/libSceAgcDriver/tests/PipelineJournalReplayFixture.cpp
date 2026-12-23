#include "execution/VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineJournal.hpp"
#include "RuntimeAbi.hpp"
#include "ShaderDiskCache.hpp"
#include <array>
#include <iostream>
#include <stdexcept>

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
              << device->PipelineJournalFingerprint() << '\n';
}
