#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_COMPUTEPREBUILDBUDGET_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_COMPUTEPREBUILDBUDGET_HPP

#include "prx/libSceAgcDriver/Execution/include/CompileBudget.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineCache.hpp"
#include <optional>

namespace AgcDriver {

class ComputePrebuildBudget {
public:
    ComputePrebuildBudget(CompileBudget& budget, std::uint64_t bytes, Graphics::PipelineCache* cache) {
        for (;;) {
            if (cache) cache->WaitForBackgroundCheckpoint();
            hold.emplace(budget, bytes);
            if (!cache || !cache->BackgroundCheckpointActive()) return;
            hold.reset();
        }
    }

private:
    std::optional<CompileBudget::Hold> hold;
};

}

#endif
