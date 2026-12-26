#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_TOOLS_PIPELINERETRANSLATE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_TOOLS_PIPELINERETRANSLATE_HPP

#include <cstddef>
#include <filesystem>
#include <functional>

namespace AgcDriver {
class VulkanDevice;
namespace Graphics { struct PipelineInputsContents; }
}

namespace AgcDriver::Tools {

struct RetranslateReport {
    std::size_t builds = 0;
    std::size_t graphicsBuilds = 0;
    std::size_t distinctPipelineIds = 0;
    std::size_t graphicsFirstDraw = 0;
    std::size_t graphicsVerified = 0;
    std::size_t graphicsSubstituted = 0;
    std::size_t graphicsDeferred = 0;
    std::size_t graphicsUncovered = 0;
    bool memoryRefused = false;
    std::size_t batches = 0;
    std::size_t heldTranslations = 0;
    std::size_t verified = 0;
    std::size_t deferred = 0;
    std::size_t uncovered = 0;
    std::size_t portableCarried = 0;
    std::size_t portableLost = 0;
};

[[nodiscard]] RetranslateReport RetranslatePipelineInputs(const Graphics::PipelineInputsContents& source,
    const std::filesystem::path& sourcePath, VulkanDevice& device, unsigned workers, unsigned batch, const std::function<bool()>& cancelled);

}

#endif
