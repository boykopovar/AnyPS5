#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_DISPATCH_SKIPPEDPREBUILDBUDGET_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_DISPATCH_SKIPPEDPREBUILDBUDGET_HPP

#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "Recompiler.hpp"
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <set>

namespace AgcDriver::DriverDetail {

class SkippedPrebuildBudget {
public:
    enum class Admission { Admitted, Known, Full };

    SkippedPrebuildBudget(std::size_t itemLimit, std::uint64_t byteLimit) : itemLimit(itemLimit), byteLimit(byteLimit) {}

    Admission Admit(const ShaderRecompiler::PipelineIdentity& pipeline, std::uint64_t size) {
        std::lock_guard lock(mutex);
        if (pipelines.contains(pipeline)) return Admission::Known;
        if (pipelines.size() >= itemLimit || size > byteLimit - bytes) {
            ++overBudget;
            return Admission::Full;
        }
        pipelines.insert(pipeline);
        bytes += size;
        return Admission::Admitted;
    }

    SkippedDispatchPrebuilds Counts() const {
        std::lock_guard lock(mutex);
        return {pipelines.size(), bytes, overBudget, itemLimit, byteLimit};
    }

private:
    mutable std::mutex mutex;
    std::set<ShaderRecompiler::PipelineIdentity> pipelines;
    std::uint64_t bytes = 0;
    std::uint64_t overBudget = 0;
    const std::size_t itemLimit;
    const std::uint64_t byteLimit;
};

SkippedPrebuildBudget& SessionSkippedPrebuilds();

}

#endif
