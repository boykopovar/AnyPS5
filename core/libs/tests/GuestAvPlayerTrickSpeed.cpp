#define main GuestAvPlayerAllTestsMain
#include "GuestAvPlayer.cpp"
#undef main

namespace {

void CheckLoopAudioAtTrickSpeed() {
    WriteShortAudioMovie();
    Events events;
    auto init = InitData(&events);
    auto* player = sceAvPlayerInit(&init);
    Check(player != nullptr, "loop trick initialization failed");
    const auto close = [](AvPlayerInternal* handle) { sceAvPlayerClose(handle); };
    std::unique_ptr<AvPlayerInternal, decltype(close)> cleanup(player, close);
    Check(sceAvPlayerAddSource(player, "/app0/short-audio.mp4") == 0, "loop trick source failed");
    Check(WaitFor([&] { return events.Seen(EventReady); }), "loop trick ready missing");
    Check(sceAvPlayerEnableStream(player, VideoStream) == 0, "loop trick video failed");
    Check(sceAvPlayerEnableStream(player, EnglishAudioStream) == 0, "loop trick audio failed");
    Check(sceAvPlayerSetLooping(player, true) == 0, "loop trick looping failed");
    AvPlayer::SetAvPlayerClockForTest_nid_no_patch(player, 0.0);
    Check(sceAvPlayerStart(player) == 0, "loop trick start failed");
    AvPlayerFrameInfoEx frame{};
    Check(WaitFor([&] { return sceAvPlayerGetVideoDataEx(player, &frame); }), "first picture missing");
    AvPlayerFrameInfo sound{};
    Check(WaitFor([&] {
        std::uint64_t next = 0;
        if (!AvPlayer::NextQueuedAvPlayerAudioTimestampForTest_nid_no_patch(player, &next)) return false;
        if (next < sound.timestamp) return next == 0 && AvPlayer::QueuedAvPlayerAudioForTest_nid_no_patch(player) > 1;
        sceAvPlayerGetAudioData(player, &sound);
        return false;
    }), "next pass did not buffer behind short audio");
    Check(sceAvPlayerSetTrickSpeed(player, 400) == 0, "loop fast forward failed");
    sceAvPlayerGetVideoDataEx(player, &frame);
    std::uint64_t queued = 0;
    Check(AvPlayer::NextQueuedAvPlayerAudioTimestampForTest_nid_no_patch(player, &queued) && queued == 0, "lost loop audio during fast forward");
    Check(events.Count(EventWarning, LoopingBack) == 0, "loop announced during fast forward");
    Check(sceAvPlayerSetTrickSpeed(player, 100) == 0, "loop normal speed failed");
    AvPlayer::SetAvPlayerClockForTest_nid_no_patch(player, 1000.0);
    Check(WaitFor([&] { return sceAvPlayerGetAudioData(player, &sound); }), "loop audio missing");
    Check(events.Count(EventWarning, LoopingBack) == 1, "expected one warning at loop audio delivery");
    Check(sound.timestamp == 0, "lost loop audio, first timestamp " + std::to_string(sound.timestamp));
}

void WriteWebmMovie() {
    std::ofstream file(WebmPath, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(WebmMovie.data()), static_cast<std::streamsize>(WebmMovie.size()));
    Check(static_cast<bool>(file), "cannot write the WebM movie");
}

void CheckPausedVideoPollKeepsAudio() {
    Events events;
    auto init = InitData(&events);
    auto* player = sceAvPlayerInit(&init);
    Check(player != nullptr, "paused player initialization failed");
    const auto close = [](AvPlayerInternal* handle) { sceAvPlayerClose(handle); };
    std::unique_ptr<AvPlayerInternal, decltype(close)> cleanup(player, close);
    Check(sceAvPlayerAddSource(player, "/app0/avplayer.mp4") == 0, "paused source failed");
    Check(WaitFor([&] { return events.Seen(EventReady); }), "paused ready missing");
    Check(sceAvPlayerEnableStream(player, VideoStream) == 0, "paused video stream failed");
    Check(sceAvPlayerEnableStream(player, EnglishAudioStream) == 0, "paused audio stream failed");
    AvPlayer::SetAvPlayerClockForTest_nid_no_patch(player, 0.0);
    Check(sceAvPlayerStart(player) == 0, "paused start failed");
    AvPlayerFrameInfoEx frame{};
    Check(WaitFor([&] { return sceAvPlayerGetVideoDataEx(player, &frame); }), "first picture missing");
    Check(WaitFor([&] { return AvPlayer::QueuedAvPlayerAudioForTest_nid_no_patch(player) > 1; }), "audio did not queue");
    Check(sceAvPlayerPause(player) == 0, "pause failed");
    Check(sceAvPlayerSetTrickSpeed(player, 400) == 0, "fast forward failed");
    Check(!sceAvPlayerGetVideoDataEx(player, &frame), "second picture delivered while paused");
    Check(sceAvPlayerSetTrickSpeed(player, 100) == 0, "normal speed failed");
    Check(sceAvPlayerResume(player) == 0, "resume failed");
    AvPlayerFrameInfo sound{};
    Check(sceAvPlayerGetAudioData(player, &sound) && sound.timestamp == 0, "paused video poll discarded the first audio frame");
}

void CheckAudioOnlyFastForwardEnds() {
    Events events;
    auto init = InitData(&events);
    auto* player = sceAvPlayerInit(&init);
    Check(player != nullptr, "audio-only player initialization failed");
    Check(sceAvPlayerAddSource(player, "/app0/avplayer.mp4") == 0, "audio-only source failed");
    Check(WaitFor([&] { return events.Seen(EventReady); }), "audio-only ready missing");
    Check(sceAvPlayerEnableStream(player, EnglishAudioStream) == 0, "audio-only stream failed");
    Check(sceAvPlayerStart(player) == 0, "audio-only start failed");
    AvPlayerFrameInfo sound{};
    Check(WaitFor([&] { return sceAvPlayerGetAudioData(player, &sound); }), "audio-only sound missing");
    Check(sceAvPlayerSetTrickSpeed(player, 400) == AvPlayer::SCE_OK, "audio-only trick speed rejected");
    bool delivered = false;
    const bool ended = WaitFor([&] {
        delivered = sceAvPlayerGetAudioData(player, &sound) || delivered;
        return !sceAvPlayerIsActive(player);
    }, 3000);
    Check(!delivered, "sound was handed out at trick speed");
    Check(ended && WaitFor([&] { return events.Seen(EventStop); }), "an audio-only source did not end at trick speed");
    Check(sceAvPlayerClose(player) == 0, "audio-only player close failed");
}

void CheckAudioOnlyCancelledLoopFastForwardEnds() {
    WriteShortAudioMovie();
    Events events;
    auto init = InitData(&events);
    auto* player = sceAvPlayerInit(&init);
    Check(player != nullptr, "audio-only loop initialization failed");
    const auto close = [](AvPlayerInternal* handle) { sceAvPlayerClose(handle); };
    std::unique_ptr<AvPlayerInternal, decltype(close)> cleanup(player, close);
    Check(sceAvPlayerAddSource(player, "/app0/short-audio.mp4") == 0, "audio-only loop source failed");
    Check(WaitFor([&] { return events.Seen(EventReady); }), "audio-only loop ready missing");
    Check(sceAvPlayerEnableStream(player, EnglishAudioStream) == 0, "audio-only loop stream failed");
    Check(sceAvPlayerSetLooping(player, true) == 0, "audio-only loop enable failed");
    Check(sceAvPlayerStart(player) == 0, "audio-only loop start failed");
    AvPlayerFrameInfo sound{};
    std::uint64_t queued = 0;
    bool deliveredAtWarning = false;
    Check(WaitFor([&] {
        if (events.Count(EventWarning, LoopingBack) != 0) return true;
        deliveredAtWarning = sceAvPlayerGetAudioData(player, &sound);
        return events.Count(EventWarning, LoopingBack) != 0;
    }), "audio-only loop warning missing");
    Check(deliveredAtWarning ||
              (AvPlayer::NextQueuedAvPlayerAudioTimestampForTest_nid_no_patch(player, &queued) && queued == 0),
          "pass-2 audio not queued at loop warning");
    Check(sceAvPlayerSetLooping(player, false) == 0, "audio-only loop disable failed");
    Check(sceAvPlayerSetTrickSpeed(player, 400) == AvPlayer::SCE_OK, "audio-only loop trick speed rejected");
    bool delivered = false;
    const bool ended = WaitFor([&] {
        delivered = sceAvPlayerGetAudioData(player, &sound) || delivered;
        return !sceAvPlayerIsActive(player);
    }, 3000);
    Check(!delivered, "sound was handed out at trick speed after loop cancel");
    Check(ended && WaitFor([&] { return events.Seen(EventStop); }),
          "an audio-only cancelled loop did not end at trick speed");
}

}

int main() {
    try {
        CheckLoopAudioAtTrickSpeed();
        CheckAudioOnlyCancelledLoopFastForwardEnds();
        WriteMovie();
        WriteWebmMovie();
        std::filesystem::create_directories("app0/archive.mp4");
        std::filesystem::copy_file(MoviePath, "app0/archive.mp4/movie", std::filesystem::copy_options::overwrite_existing);
        std::filesystem::copy_file(MoviePath, "app0/avplayer.unknown", std::filesystem::copy_options::overwrite_existing);
        std::filesystem::copy_file(MoviePath, "app0/avplayer.m3d", std::filesystem::copy_options::overwrite_existing);
        CheckAudioOnlyFastForwardEnds();
        CheckPausedVideoPollKeepsAudio();
        auto init = InitData(nullptr);
        auto* player = sceAvPlayerInit(&init);
        Check(player != nullptr, "AVPlayer initialization failed");
        Check(sceAvPlayerSetTrickSpeed(player, 0) == OperationFailed,
              "missing source did not take precedence over zero speed");
        Check(sceAvPlayerSetTrickSpeed(player, 1) == OperationFailed,
              "missing source did not take precedence over unsupported speed");
        Check(sceAvPlayerAddSource(player, "/app0/avplayer.mp4") == 0,
              "MP4 source initialization failed");
        for (const auto rejected : {-399, -1, 0, 1, 99, 101, 399}) {
            Check(sceAvPlayerSetTrickSpeed(player, rejected) == AvPlayer::SCE_AVPLAYER_ERROR_NOT_SUPPORTED,
                  "unsupported trick speed was accepted: " + std::to_string(rejected));
        }
        for (const auto accepted : {-400, 100, 400}) {
            Check(sceAvPlayerSetTrickSpeed(player, accepted) == AvPlayer::SCE_OK,
                  "supported MP4 trick speed was rejected: " + std::to_string(accepted));
            Check(AvPlayer::GetAvPlayerTrickSpeedForTest_nid_no_patch(player) == accepted,
                  "supported trick speed was not preserved: " + std::to_string(accepted));
        }
        Check(sceAvPlayerSetTrickSpeed(player, std::numeric_limits<std::int32_t>::max()) == AvPlayer::SCE_OK,
              "large positive trick speed was rejected");
        Check(AvPlayer::GetAvPlayerTrickSpeedForTest_nid_no_patch(player) == 3200,
              "positive trick speed was not clamped to 3200");
        Check(sceAvPlayerSetTrickSpeed(player, std::numeric_limits<std::int32_t>::min()) == AvPlayer::SCE_OK,
              "large negative trick speed was rejected");
        Check(AvPlayer::GetAvPlayerTrickSpeedForTest_nid_no_patch(player) == -3200,
              "negative trick speed was not clamped to -3200");
        Check(sceAvPlayerClose(player) == 0, "MP4 player close failed");

        for (const auto* path : {"/app0/avplayer.unknown", "/app0/archive.mp4/movie"}) {
            init = InitData(nullptr);
            player = sceAvPlayerInit(&init);
            Check(player != nullptr, "unknown-source player initialization failed");
            Check(sceAvPlayerAddSource(player, path) == 0, std::string("could not open movie: ") + path);
            Check(sceAvPlayerSetTrickSpeed(player, 400) == AvPlayer::SCE_AVPLAYER_ERROR_NOT_SUPPORTED,
                  std::string("trick speed was accepted for an unknown source type: ") + path);
            Check(sceAvPlayerClose(player) == 0, "unknown-source player close failed");
        }

        init = InitData(nullptr);
        player = sceAvPlayerInit(&init);
        Check(player != nullptr, "M3D player initialization failed");
        Check(sceAvPlayerAddSource(player, "/app0/avplayer.m3d") == 0,
              "M3D media source could not be opened");
        Check(sceAvPlayerSetTrickSpeed(player, 400) == AvPlayer::SCE_AVPLAYER_ERROR_NOT_SUPPORTED,
              "trick speed was accepted for the unsupported M3D extension");
        Check(sceAvPlayerClose(player) == 0, "M3D player close failed");

        init = InitData(nullptr);
        player = sceAvPlayerInit(&init);
        Check(player != nullptr, "WebM player initialization failed");
        Check(sceAvPlayerAddSource(player, "/app0/avplayer.webm") == 0,
              "WebM source initialization failed");
        Check(sceAvPlayerSetTrickSpeed(player, 400) == AvPlayer::SCE_OK,
              "trick speed was rejected for WebM source type 2");
        Check(sceAvPlayerClose(player) == 0, "WebM player close failed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
