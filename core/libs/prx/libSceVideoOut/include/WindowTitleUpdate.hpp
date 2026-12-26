#ifndef CORE_LIBS_PRX_LIBSCEVIDEOOUT_INCLUDE_WINDOWTITLEUPDATE_HPP
#define CORE_LIBS_PRX_LIBSCEVIDEOOUT_INCLUDE_WINDOWTITLEUPDATE_HPP

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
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

    static void FormatPipelineSuffix(const Pipelines& pipelines, char* out, std::size_t size) noexcept {
        if (size == 0) return;
        out[0] = '\0';
        if (pipelines.replayDone < pipelines.replayTotal) {
            std::snprintf(out, size, " | pipelines %llu/%llu", static_cast<unsigned long long>(pipelines.replayDone), static_cast<unsigned long long>(pipelines.replayTotal));
        } else if (pipelines.building != 0) {
            std::snprintf(out, size, " | building %llu %s (%llu built)", static_cast<unsigned long long>(pipelines.building), pipelines.building == 1 ? "pipeline" : "pipelines", static_cast<unsigned long long>(pipelines.built));
        }
    }

    static std::string PipelineSuffix(const Pipelines& pipelines) {
        char text[96];
        FormatPipelineSuffix(pipelines, text, sizeof(text));
        return text;
    }

    bool Flip(std::uint64_t frameNum, Clock::time_point now) {
        if (frameNum == 1) fpsStart = now;
        lastFlip = now;
        fpsFrames++;
        fpsUpdated = ShouldPush(frameNum, closeFpsWindow(now));
        if (!fpsUpdated) return false;
        lastPush = now;
        return true;
    }

    bool Refresh(Clock::time_point now) {
        fpsUpdated = false;
        if (now - lastFlip < RefreshInterval || now - lastPush < RefreshInterval) return false;
        fpsUpdated = closeFpsWindow(now);
        lastPush = now;
        return true;
    }

    bool FpsUpdated() const { return fpsUpdated; }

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
    bool fpsUpdated = false;
};

#endif
