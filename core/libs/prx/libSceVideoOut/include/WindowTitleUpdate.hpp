#ifndef CORE_LIBS_PRX_LIBSCEVIDEOOUT_INCLUDE_WINDOWTITLEUPDATE_HPP
#define CORE_LIBS_PRX_LIBSCEVIDEOOUT_INCLUDE_WINDOWTITLEUPDATE_HPP

#include <cstdint>
#include <string>

struct WindowTitleUpdate {
    struct Pipelines {
        std::uint64_t building = 0;
        std::uint64_t built = 0;
        std::uint64_t replayDone = 0;
        std::uint64_t replayTotal = 0;
    };

    static bool ShouldPush(std::uint64_t frameNum, bool fpsWindowClosed) {
        return frameNum == 1 || fpsWindowClosed;
    }

    static std::string PipelineSuffix(const Pipelines& pipelines) {
        if (pipelines.replayDone < pipelines.replayTotal) return " | pipelines " + std::to_string(pipelines.replayDone) + "/" + std::to_string(pipelines.replayTotal);
        if (pipelines.building == 0) return {};
        return " | building " + std::to_string(pipelines.building) + (pipelines.building == 1 ? " pipeline (" : " pipelines (") + std::to_string(pipelines.built) + " built)";
    }
};

#endif
