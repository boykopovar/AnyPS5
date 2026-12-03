#include "execution/VulkanTestDevice.hpp"
#include "RuntimeAbi.hpp"
#include "ShaderDiskCache.hpp"
#include <iostream>

int main() {
    const auto device = OpenVulkanTestDevice();
    if (!device) return VulkanTestSkipped;
    std::cout << "journal fixture "
              << ShaderRecompiler::RuntimeAbi::Version << ' '
              << ShaderRecompiler::ShaderDiskCache::SourceVersion() << ' '
              << device->PipelineJournalFingerprint() << '\n';
}
