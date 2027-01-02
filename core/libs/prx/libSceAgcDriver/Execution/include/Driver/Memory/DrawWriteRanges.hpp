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
    using Range = std::pair<std::uint64_t, std::uint64_t>;
    using Ranges = std::vector<Range>;
    using Output = std::pair<std::uint64_t, Range>;

    struct Missing {
        Output output;
        std::uint64_t frame;
        bool building;
    };

    void Note(std::uint64_t program, const Ranges& ranges, std::uint64_t frame, const std::optional<Missing>& missing = std::nullopt);
    void Forget(std::uint64_t program, const Ranges& written);
    bool Empty() const { return !any.load(std::memory_order_acquire); }
    std::optional<Missing> Writer(std::uint64_t reader, const Ranges& reads, const Ranges& written, std::uint64_t frame);

private:
    struct Skipped {
        std::uint64_t order;
        std::uint64_t frame;
        std::optional<Output> awaited;
        bool waited;
    };

    enum class Hold { None, Turn, Building };

    void expire(std::uint64_t frame);
    Hold holds(const Output& output, std::uint64_t reader, const Ranges& written) const;

    std::mutex mutex;
    std::map<Output, Skipped> writes;
    std::uint64_t noted = 0;
    std::atomic<bool> any{false};
};

}

#endif
