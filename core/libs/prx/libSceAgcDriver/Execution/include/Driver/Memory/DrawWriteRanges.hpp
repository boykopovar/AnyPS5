#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_DRAWWRITERANGES_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_DRAWWRITERANGES_HPP

#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Shaders.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include <atomic>
#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace AgcDriver::DriverDetail {

std::vector<std::pair<std::uint64_t, std::uint64_t>> DrawWriteRanges(const Graphics::State& graphics, std::span<const Graphics::CompiledShader> stages, bool exact);
std::vector<std::pair<std::uint64_t, std::uint64_t>> DispatchWriteRanges(const ShaderRecompiler::RecompileResult& compiled, bool& bounded);
std::vector<std::pair<std::uint64_t, std::uint64_t>> LocatedDispatchWriteRanges(const ShaderRecompiler::RecompileResult& compiled);
std::vector<std::pair<std::uint64_t, std::uint64_t>> DispatchReadRanges(const ShaderRecompiler::RecompileResult& compiled);
bool ExactDrawWrites();
std::vector<std::pair<std::uint64_t, std::uint64_t>> QueuedDrawReadRanges(const Pm4::DrawParameters& draw, std::span<const Graphics::CompiledShader> stages);

class SkippedWrites {
public:
    using Ranges = std::vector<std::pair<std::uint64_t, std::uint64_t>>;

    struct Missing {
        std::uint64_t writer;
        std::uint64_t cause;
        std::uint64_t frame;
    };

    void Note(std::uint64_t program, const Ranges& ranges, std::uint64_t frame, std::optional<std::uint64_t> cause = std::nullopt);
    void Forget(std::uint64_t program, const Ranges& written);
    bool Empty() const { return !any.load(std::memory_order_acquire); }
    std::optional<Missing> Writer(std::uint64_t reader, const Ranges& reads, std::uint64_t frame);

private:
    struct Skipped {
        std::uint64_t order;
        std::uint64_t cause;
        std::map<std::pair<std::uint64_t, std::uint64_t>, std::uint64_t> ranges;
    };

    bool holds(std::uint64_t program, const Skipped& skipped, std::uint64_t reader) const;

    std::mutex mutex;
    std::map<std::uint64_t, Skipped> writes;
    std::uint64_t noted = 0;
    std::atomic<bool> any{false};
};

}

#endif
