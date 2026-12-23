#ifndef CORE_LIBS_PRX_LIBSCEVIDEOOUT_INCLUDE_TELEMETRY_HPP
#define CORE_LIBS_PRX_LIBSCEVIDEOOUT_INCLUDE_TELEMETRY_HPP

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include "prx/libScePad/include/PadState.hpp"

namespace VideoOutTelemetry {

struct FlipTimingWindow {
    std::uint64_t first;
    std::uint64_t count;
};

struct PresentExtent {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

inline constexpr bool SamplePresent(std::uint64_t frame) {
    return frame == 1 || frame % 30 == 0;
}

std::optional<FlipTimingWindow> ParseFlipTimingWindow(const char* setting);

class BoundedLineQueue {
public:
    explicit BoundedLineQueue(std::size_t capacity);
    bool TryPush(std::string line);
    bool Push(std::string line);
    std::deque<std::string> Drain();
    std::uint64_t Dropped() const;

private:
    bool pushLocked(std::string line);

    std::mutex mutex;
    std::deque<std::string> lines;
    std::size_t capacity;
    std::atomic<std::uint64_t> dropped{0};
};

class Writer {
public:
    Writer(const std::string& directory, std::size_t capacity, const std::string& commit,
           std::optional<FlipTimingWindow> flipTiming = std::nullopt);
    ~Writer();
    Writer(const Writer&) = delete;
    Writer& operator=(const Writer&) = delete;

    bool EmitPad(std::uint64_t frame, const PadInputState& state);
    void EmitPresent(std::uint64_t frame, double fps);
    void EmitDisplayExtents(std::uint64_t frame, PresentExtent scanout, PresentExtent output);
    void EmitCompletedFlip(std::uint64_t generation, std::uint64_t sequence, std::uint64_t processTimeUs);
    std::uint64_t Dropped() const;

private:
    bool emit(std::string line, bool mustKeep);
    void run(std::stop_token token);
    void writeAll(const std::string& text);
    void writeDrops(bool force);

    std::ofstream output;
    BoundedLineQueue queue;
    const std::optional<FlipTimingWindow> flipTiming;
    std::atomic<std::uint64_t> flipGeneration{0};
    std::uint64_t reportedDrops = 0;
    std::jthread thread;
};

class PadChangeFilter {
public:
    bool Changed(const PadInputState& state) const;
    void Commit(const PadInputState& state);

private:
    PadInputState last{};
};

bool EmitPadIfChanged(Writer& writer, PadChangeFilter& filter, std::uint64_t frame, const PadInputState& state);

std::unique_ptr<Writer> OpenFromEnvironment(const char* directory, const std::string& commit, const char* flipTiming = nullptr);
Writer* Instance();

}

#endif
