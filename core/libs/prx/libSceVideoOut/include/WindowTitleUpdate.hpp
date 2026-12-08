#ifndef CORE_LIBS_PRX_LIBSCEVIDEOOUT_INCLUDE_WINDOWTITLEUPDATE_HPP
#define CORE_LIBS_PRX_LIBSCEVIDEOOUT_INCLUDE_WINDOWTITLEUPDATE_HPP

#include <chrono>
#include <cstdint>
#include <string>

class WindowTitleUpdate {
public:
    using Clock = std::chrono::steady_clock;

    static constexpr Clock::duration FpsWindow = std::chrono::seconds(2);
    static constexpr Clock::duration RefreshInterval = std::chrono::seconds(1);

    struct Pipelines {
        std::uint64_t building = 0;
        std::uint64_t built = 0;
        std::uint64_t replayDone = 0;
        std::uint64_t replayTotal = 0;
    };

    explicit WindowTitleUpdate(Clock::time_point now) : fpsStart(now), lastFlip(now), lastPush(now) {}

    static bool ShouldPush(std::uint64_t frameNum, bool fpsWindowClosed) {
        return frameNum == 1 || fpsWindowClosed;
    }

    static std::string PipelineSuffix(const Pipelines& pipelines) {
        if (pipelines.replayDone < pipelines.replayTotal) return " | pipelines " + std::to_string(pipelines.replayDone) + "/" + std::to_string(pipelines.replayTotal);
        if (pipelines.building == 0) return {};
        return " | building " + std::to_string(pipelines.building) + (pipelines.building == 1 ? " pipeline (" : " pipelines (") + std::to_string(pipelines.built) + " built)";
    }

    bool Flip(std::uint64_t frameNum, Clock::time_point now) {
        if (frameNum == 1) fpsStart = now;
        lastFlip = now;
        fpsFrames++;
        if (!ShouldPush(frameNum, closeFpsWindow(now))) return false;
        lastPush = now;
        return true;
    }

    bool Refresh(Clock::time_point now) {
        if (now - lastFlip < RefreshInterval || now - lastPush < RefreshInterval) return false;
        closeFpsWindow(now);
        lastPush = now;
        return true;
    }

    double Fps() const {
        return fps;
    }

private:
    bool closeFpsWindow(Clock::time_point now) {
        if (now - fpsStart < FpsWindow) return false;
        fps = static_cast<double>(fpsFrames) / std::chrono::duration<double>(now - fpsStart).count();
        fpsStart = now;
        fpsFrames = 0;
        return true;
    }

    Clock::time_point fpsStart;
    Clock::time_point lastFlip;
    Clock::time_point lastPush;
    std::uint64_t fpsFrames = 0;
    double fps = 0.0;
};

#endif
