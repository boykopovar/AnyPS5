#include "prx/libSceAudioOut/include/AudioOut2.hpp"
#include "prx/libSceAudioOut/src/AudioOut2PadMix.hpp"
#include "SceTypes.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <iterator>
#include <limits>
#include <random>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Require(bool value) { if (!value) std::abort(); }

static void SetEnvironment(const char* name, const std::string& value) {
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    setenv(name, value.c_str(), 1);
#endif
}

static void UnsetEnvironment(const char* name) {
#ifdef _WIN32
    _putenv_s(name, "");
#else
    unsetenv(name);
#endif
}

namespace {

constexpr std::uint32_t grain = 256;
constexpr std::uint32_t channels = 2;
constexpr std::uint32_t frequency = 48000;
constexpr std::uint16_t portTypeMain = 0;
constexpr std::uint32_t attributeData = 0;
constexpr std::uint32_t formatStereoFloat = 2u << 8;
constexpr std::uint32_t silentGrains = 32;
constexpr float masterGain = 0.5f;
constexpr float tolerance = 1e-6f;

void SetData(AudioOut2PortHandle port, const void* data) {
    const AudioOut2Attribute attribute{attributeData, 0, &data, sizeof(data)};
    Require(sceAudioOut2PortSetAttributes(port, &attribute, 1) == 0);
}

std::vector<float> Play(const std::function<void(AudioOut2ContextHandle, AudioOut2PortHandle)>& feed, bool advanced = false, std::uint32_t queueDepth = 1,
                        std::uint32_t drainGrains = silentGrains) {
    const auto path = std::filesystem::temp_directory_path() / ("anyps5_audio_out2_port_buffers-" + std::to_string(std::random_device{}()) + ".raw");
    std::filesystem::remove(path);
    SetEnvironment("SDL_DISKAUDIOFILE", path.string());

    AudioOut2ContextParam params{};
    Require(sceAudioOut2ContextResetParam(&params) == 0);
    params.num_grains = grain;
    params.queue_depth = queueDepth;
    AudioOut2ContextHandle context = 0;
    Require(sceAudioOut2ContextCreate(&params, nullptr, 0, &context) == 0);
    AudioOut2PortParam portParams{};
    portParams.port_type = portTypeMain;
    portParams.data_format = formatStereoFloat;
    portParams.sampling_freq = frequency;
    AudioOut2PortHandle port = 0;
    Require(sceAudioOut2PortCreate(context, &portParams, &port) == 0);
    feed(context, port);
    for (std::uint32_t push = 0; push < drainGrains; push++) {
        if (advanced) {
            SetData(port, nullptr);
            Require(sceAudioOut2ContextAdvance(context) == 0);
        }
        Require(sceAudioOut2ContextPush(context, 1) == 0);
    }
    Require(sceAudioOut2PortDestroy(port) == 0);
    Require(sceAudioOut2ContextDestroy(context) == 0);

    std::ifstream file(path, std::ios::binary);
    const std::vector<char> bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    file.close();
    std::filesystem::remove(path);
    Require(bytes.size() % sizeof(float) == 0);
    const auto* samples = reinterpret_cast<const float*>(bytes.data());
    std::size_t first = 0;
    std::size_t last = bytes.size() / sizeof(float);
    while (first < last && samples[first] == 0.0f) first++;
    while (last > first && samples[last - 1] == 0.0f) last--;
    return {samples + first, samples + last};
}

std::vector<float> Grain(float level) {
    std::vector<float> data(static_cast<std::size_t>(grain) * channels);
    for (std::uint32_t frame = 0; frame < grain; frame++) {
        const float sign = frame % 2 == 0 ? 1.0f : -1.0f;
        data[frame * channels] = sign * level * static_cast<float>(1 + frame % 5);
        data[frame * channels + 1] = -sign * level * static_cast<float>(1 + frame % 3);
    }
    return data;
}

void RequirePlayed(const std::vector<float>& played, const std::vector<const std::vector<float>*>& grains) {
    Require(played.size() == grains.size() * grain * channels);
    for (std::size_t index = 0; index < grains.size(); index++) {
        const auto& data = *grains[index];
        for (std::size_t sample = 0; sample < data.size(); sample++) {
            Require(std::fabs(played[index * data.size() + sample] - data[sample] * masterGain) <= tolerance);
        }
    }
}

void TestBuffersSetBeforeOnePushPlayInOrder() {
    const auto first = Grain(0.01f);
    const auto second = Grain(0.02f);
    const auto third = Grain(0.03f);
    const auto played = Play([&](AudioOut2ContextHandle context, AudioOut2PortHandle port) {
        SetData(port, first.data());
        SetData(port, second.data());
        SetData(port, third.data());
        Require(sceAudioOut2ContextPush(context, 1) == 0);
        Require(sceAudioOut2ContextPush(context, 1) == 0);
        Require(sceAudioOut2ContextPush(context, 1) == 0);
    });
    RequirePlayed(played, {&first, &second, &third});
}

void TestBurstThenGapKeepsEveryBuffer() {
    const auto first = Grain(0.01f);
    const auto second = Grain(0.02f);
    const auto third = Grain(0.03f);
    const auto played = Play([&](AudioOut2ContextHandle context, AudioOut2PortHandle port) {
        SetData(port, first.data());
        Require(sceAudioOut2ContextPush(context, 1) == 0);
        SetData(port, second.data());
        SetData(port, third.data());
        Require(sceAudioOut2ContextPush(context, 1) == 0);
        Require(sceAudioOut2ContextPush(context, 1) == 0);
    });
    RequirePlayed(played, {&first, &second, &third});
}

void TestShortPlaybackDrainsWithoutAnotherPush(bool advanced) {
    const auto samples = Grain(0.05f);
    const auto played = Play([&](AudioOut2ContextHandle context, AudioOut2PortHandle port) {
        SetData(port, samples.data());
        if (advanced) Require(sceAudioOut2ContextAdvance(context) == 0);
        Require(sceAudioOut2ContextPush(context, 1) == 0);
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }, advanced, 2, 0);
    RequirePlayed(played, {&samples});
}

void TestAdvancingPortWithoutNewBufferPlaysSilence() {
    const auto first = Grain(0.01f);
    const auto second = Grain(0.02f);
    const auto played = Play([&](AudioOut2ContextHandle context, AudioOut2PortHandle port) {
        SetData(port, first.data());
        Require(sceAudioOut2ContextPush(context, 1) == 0);
        SetData(port, second.data());
        Require(sceAudioOut2ContextPush(context, 1) == 0);
    });
    RequirePlayed(played, {&first, &second});
}

void TestRewrittenBufferRepeats() {
    auto buffer = Grain(0.01f);
    const auto first = buffer;
    const auto second = Grain(0.02f);
    const auto played = Play([&](AudioOut2ContextHandle context, AudioOut2PortHandle port) {
        SetData(port, buffer.data());
        Require(sceAudioOut2ContextPush(context, 1) == 0);
        Require(sceAudioOut2ContextPush(context, 1) == 0);
        buffer = second;
        SetData(port, nullptr);
    });
    RequirePlayed(played, {&first, &second});
}

void TestAdvanceRetainsRewrittenBuffer() {
    auto buffer = Grain(0.01f);
    const auto first = buffer;
    const auto second = Grain(0.02f);
    const auto third = Grain(0.03f);
    const auto played = Play([&](AudioOut2ContextHandle context, AudioOut2PortHandle port) {
        SetData(port, buffer.data());
        Require(sceAudioOut2ContextAdvance(context) == 0);
        buffer = second;
        SetData(port, buffer.data());
        Require(sceAudioOut2ContextAdvance(context) == 0);
        buffer = third;
        Require(sceAudioOut2ContextPush(context, 1) == 0);
        Require(sceAudioOut2ContextPush(context, 1) == 0);
    }, true);
    RequirePlayed(played, {&first, &second});
}

void TestAdvanceKeepsTheGrainSetBeforeTheBufferIsCleared() {
    auto buffer = Grain(0.01f);
    const auto first = buffer;
    const auto second = Grain(0.02f);
    const auto played = Play([&](AudioOut2ContextHandle context, AudioOut2PortHandle port) {
        SetData(port, buffer.data());
        std::fill(buffer.begin(), buffer.end(), 0.0f);
        Require(sceAudioOut2ContextAdvance(context) == 0);
        Require(sceAudioOut2ContextPush(context, 1) == 0);
        std::copy(second.begin(), second.end(), buffer.begin());
        SetData(port, buffer.data());
        std::fill(buffer.begin(), buffer.end(), 0.0f);
        Require(sceAudioOut2ContextAdvance(context) == 0);
        Require(sceAudioOut2ContextPush(context, 1) == 0);
    }, true);
    RequirePlayed(played, {&first, &second});
}

void TestAdvancedRegivenBufferPlaysSilenceWithoutANewSet() {
    auto buffer = Grain(0.01f);
    const auto first = buffer;
    const auto second = Grain(0.02f);
    const auto played = Play([&](AudioOut2ContextHandle context, AudioOut2PortHandle port) {
        SetData(port, buffer.data());
        Require(sceAudioOut2ContextAdvance(context) == 0);
        Require(sceAudioOut2ContextPush(context, 1) == 0);
        buffer = second;
        SetData(port, buffer.data());
        Require(sceAudioOut2ContextAdvance(context) == 0);
        Require(sceAudioOut2ContextPush(context, 1) == 0);
        std::fill(buffer.begin(), buffer.end(), 0.5f);
        Require(sceAudioOut2ContextAdvance(context) == 0);
        Require(sceAudioOut2ContextPush(context, 1) == 0);
    }, true);
    RequirePlayed(played, {&first, &second});
}

void TestAdvanceRetainsVolume() {
    const auto buffer = Grain(0.02f);
    auto reduced = buffer;
    for (auto& sample : reduced) sample *= 0.5f;
    const auto played = Play([&](AudioOut2ContextHandle context, AudioOut2PortHandle port) {
        SetData(port, buffer.data());
        Require(sceAudioOut2ContextAdvance(context) == 0);
        const std::array<float, 2> volume{0.5f, 0.5f};
        const AudioOut2Attribute attribute{1, 0, volume.data(), sizeof(volume)};
        Require(sceAudioOut2PortSetAttributes(port, &attribute, 1) == 0);
        SetData(port, buffer.data());
        Require(sceAudioOut2ContextAdvance(context) == 0);
        Require(sceAudioOut2ContextPush(context, 1) == 0);
        Require(sceAudioOut2ContextPush(context, 1) == 0);
    }, true);
    RequirePlayed(played, {&buffer, &reduced});
}

void TestAdvanceBurstRetainsEveryGrain() {
    std::vector<std::vector<float>> expected;
    for (std::uint32_t index = 0; index < 64; ++index) expected.push_back(Grain(0.001f * static_cast<float>(index + 1)));
    const auto played = Play([&](AudioOut2ContextHandle context, AudioOut2PortHandle port) {
        std::thread producer([&] {
            auto buffer = Grain(0.0f);
            for (const auto& data : expected) {
                buffer = data;
                SetData(port, buffer.data());
                Require(sceAudioOut2ContextAdvance(context) == 0);
            }
        });
        producer.join();
        for (std::size_t index = 0; index < expected.size(); ++index) Require(sceAudioOut2ContextPush(context, 1) == 0);
    }, true);
    std::vector<const std::vector<float>*> grains;
    for (const auto& data : expected) grains.push_back(&data);
    RequirePlayed(played, grains);
}

void TestPushingThreadWaitsForAdvance() {
    const auto first = Grain(0.01f);
    const auto second = Grain(0.02f);
    const auto played = Play([&](AudioOut2ContextHandle context, AudioOut2PortHandle port) {
        SetData(port, first.data());
        Require(sceAudioOut2ContextAdvance(context) == 0);
        Require(sceAudioOut2ContextPush(context, 1) == 0);
        std::promise<void> entered;
        std::promise<int> done;
        auto completed = done.get_future();
        std::thread pusher([&] {
            entered.set_value();
            done.set_value(sceAudioOut2ContextPush(context, 1));
        });
        entered.get_future().wait();
        const bool waited = completed.wait_for(std::chrono::milliseconds(10)) == std::future_status::timeout;
        SetData(port, second.data());
        Require(sceAudioOut2ContextAdvance(context) == 0);
        Require(completed.get() == 0);
        pusher.join();
        Require(waited);
    }, true);
    RequirePlayed(played, {&first, &second});
}

void TestRenderingSizedByLevelStaysWithinQueueDepth() {
    constexpr std::uint32_t queueDepth = 4;
    constexpr std::uint32_t grains = 48;
    std::vector<std::vector<float>> expected;
    for (std::uint32_t index = 0; index < grains; index++) expected.push_back(Grain(0.001f * static_cast<float>(index + 1)));
    std::uint32_t mostAwaiting = 0;
    const auto played = Play([&](AudioOut2ContextHandle context, AudioOut2PortHandle port) {
        std::uint32_t advanced = 0;
        std::uint32_t pushed = 0;
        while (pushed < grains) {
            std::uint32_t available = 0;
            Require(sceAudioOut2ContextGetQueueLevel(context, nullptr, &available) == 0);
            for (std::uint32_t index = 0; index < available && advanced < grains; index++) {
                SetData(port, expected[advanced].data());
                Require(sceAudioOut2ContextAdvance(context) == 0);
                advanced++;
            }
            mostAwaiting = std::max(mostAwaiting, advanced - pushed);
            if (advanced == pushed) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                continue;
            }
            Require(sceAudioOut2ContextPush(context, 1) == 0);
            pushed++;
        }
    }, true, queueDepth);
    Require(mostAwaiting <= queueDepth);
    std::vector<const std::vector<float>*> order;
    for (const auto& data : expected) order.push_back(&data);
    RequirePlayed(played, order);
}

void TestBufferReusedAcrossPortsKeepsEachPortsGrain(bool advanced) {
    const auto voice = Grain(0.01f);
    const std::vector<float> silence(voice.size(), 0.0f);
    auto shared = voice;
    const auto played = Play([&](AudioOut2ContextHandle context, AudioOut2PortHandle port) {
        AudioOut2PortParam portParams{};
        portParams.port_type = portTypeMain;
        portParams.data_format = formatStereoFloat;
        portParams.sampling_freq = frequency;
        AudioOut2PortHandle other = 0;
        Require(sceAudioOut2PortCreate(context, &portParams, &other) == 0);
        SetData(port, shared.data());
        shared = silence;
        SetData(other, shared.data());
        if (advanced) Require(sceAudioOut2ContextAdvance(context) == 0);
        Require(sceAudioOut2ContextPush(context, 1) == 0);
        SetData(port, nullptr);
        SetData(other, nullptr);
    }, advanced);
    RequirePlayed(played, {&voice});
}

void TestNonFiniteContributionsDoNotPoisonStereoMix() {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float infinity = std::numeric_limits<float>::infinity();
    const auto voice = Grain(0.01f);
    auto effects = Grain(0.02f);
    effects[0] = nan;
    effects[3] = infinity;
    effects[4] = -infinity;
    auto expected = voice;
    for (std::size_t sample = 0; sample < effects.size(); ++sample) {
        if (std::isfinite(effects[sample])) expected[sample] += effects[sample];
    }

    for (const bool invalidGain : {false, true}) {
        if (invalidGain) expected = voice;
        const auto played = Play([&](AudioOut2ContextHandle context, AudioOut2PortHandle port) {
            AudioOut2PortParam params{};
            params.port_type = portTypeMain;
            params.data_format = formatStereoFloat;
            params.sampling_freq = frequency;
            AudioOut2PortHandle other = 0;
            Require(sceAudioOut2PortCreate(context, &params, &other) == 0);
            if (invalidGain) {
                const std::array<float, 2> volume{nan, infinity};
                const AudioOut2Attribute attribute{1, 0, volume.data(), sizeof(volume)};
                Require(sceAudioOut2PortSetAttributes(other, &attribute, 1) == 0);
            }
            SetData(port, voice.data());
            SetData(other, effects.data());
            Require(sceAudioOut2ContextAdvance(context) == 0);
            Require(sceAudioOut2ContextPush(context, 1) == 0);
            Require(sceAudioOut2PortDestroy(other) == 0);
        }, true);
        RequirePlayed(played, {&expected});
    }
}

void TestSetAttributesRejectsUnreadablePointers() {
    constexpr int errorInvalidArgument = static_cast<int>(0x80260502);
    AudioOut2ContextParam params{};
    Require(sceAudioOut2ContextResetParam(&params) == 0);
    params.num_grains = grain;
    params.queue_depth = 1;
    AudioOut2ContextHandle context = 0;
    Require(sceAudioOut2ContextCreate(&params, nullptr, 0, &context) == 0);
    AudioOut2PortParam portParams{};
    portParams.port_type = portTypeMain;
    portParams.data_format = formatStereoFloat;
    portParams.sampling_freq = frequency;
    AudioOut2PortHandle port = 0;
    Require(sceAudioOut2PortCreate(context, &portParams, &port) == 0);

    errno = 71;
    Require(sceAudioOut2PortSetAttributes(port, reinterpret_cast<const AudioOut2Attribute*>(std::uintptr_t{0x10}), 1) == errorInvalidArgument);
    Require(errno == 71);
    const AudioOut2Attribute badData{attributeData, 0, reinterpret_cast<const void*>(std::uintptr_t{0x10}), sizeof(void*)};
    errno = 71;
    Require(sceAudioOut2PortSetAttributes(port, &badData, 1) == errorInvalidArgument);
    Require(errno == 71);
    const AudioOut2Attribute badVolume{1, 0, reinterpret_cast<const void*>(std::uintptr_t{0x10}), channels * sizeof(float)};
    errno = 71;
    Require(sceAudioOut2PortSetAttributes(port, &badVolume, 1) == errorInvalidArgument);
    Require(errno == 71);

    Require(sceAudioOut2PortDestroy(port) == 0);
    Require(sceAudioOut2ContextDestroy(context) == 0);
}

void TestPortRejectsPcmCrossingUnreadablePage() {
    constexpr int invalidArgument = static_cast<int>(0x80260502);
#ifdef _WIN32
    SYSTEM_INFO system{};
    GetSystemInfo(&system);
    const std::size_t page = system.dwPageSize;
    auto* memory = static_cast<std::byte*>(VirtualAlloc(nullptr, page * 2, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    Require(memory != nullptr);
    DWORD previous = 0;
    Require(VirtualProtect(memory + page, page, PAGE_NOACCESS, &previous) != 0);
#else
    const long pageSize = sysconf(_SC_PAGESIZE);
    Require(pageSize > 0);
    const auto page = static_cast<std::size_t>(pageSize);
    void* mapping = mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapping != MAP_FAILED);
    auto* memory = static_cast<std::byte*>(mapping);
    Require(mprotect(memory + page, page, PROT_NONE) == 0);
#endif
    const std::vector<float> samples(grain * channels, 0.25f);
    const auto played = Play([&](AudioOut2ContextHandle context, AudioOut2PortHandle port) {
        SetData(port, samples.data());
        const void* crossing = memory + page - sizeof(float);
        const AudioOut2Attribute attribute{attributeData, 0, &crossing, sizeof(crossing)};
        errno = 71;
        Require(sceAudioOut2PortSetAttributes(port, &attribute, 1) == invalidArgument && errno == 71);
        Require(sceAudioOut2ContextAdvance(context) == 0);
        Require(sceAudioOut2ContextPush(context, 1) == 0);
    }, true);
    RequirePlayed(played, {&samples});
#ifdef _WIN32
    Require(VirtualFree(memory, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(memory, page * 2) == 0);
#endif
}

void TestContextRejectsAnOversizedGrain() {
    constexpr int invalidArgument = static_cast<int>(0x80260502);
    AudioOut2ContextParam params{};
    Require(sceAudioOut2ContextResetParam(&params) == 0);
    params.num_grains = std::numeric_limits<std::uint32_t>::max();
    AudioOut2ContextHandle context = 0;
    Require(sceAudioOut2ContextCreate(&params, nullptr, 0, &context) == invalidArgument && context == 0);
}

void TestPcmTraceFile(const std::string& mode) {
    constexpr std::uintmax_t limit = 1u << 20;
    const auto root = std::filesystem::temp_directory_path() / ("anyps5_audio_out2_pcm-" + std::to_string(std::random_device{}()));
    Require(std::filesystem::create_directory(root));
    const auto path = mode == "--pcm-error" ? root / "missing" / "trace.txt" : root / "trace.txt";
    if (mode == "--pcm-limit") {
        std::ofstream file(path, std::ios::binary);
        Require(static_cast<bool>(file));
        file.close();
        std::filesystem::resize_file(path, limit - 1);
    }
    SetEnvironment("APS5_TRACE_AUDIOOUT2_PCM_FILE", path.string());
    const bool trace = mode == "--pcm-trace";
    const std::vector<float> f32(grain * channels, 0.25f);
    const std::vector<std::int16_t> s16(grain * channels, 8192);
    const auto played = Play([&](AudioOut2ContextHandle context, AudioOut2PortHandle port) {
        SetData(port, f32.data());
        AudioOut2PortHandle signedPort = 0;
        if (trace) {
            AudioOut2PortParam params{};
            params.port_type = portTypeMain;
            params.data_format = formatStereoFloat | 1;
            params.sampling_freq = frequency;
            Require(sceAudioOut2PortCreate(context, &params, &signedPort) == 0);
            SetData(signedPort, s16.data());
        }
        Require(sceAudioOut2ContextAdvance(context) == 0);
        Require(sceAudioOut2ContextPush(context, 1) == 0);
        if (trace) Require(sceAudioOut2PortDestroy(signedPort) == 0);
    }, true);
    const std::vector<float> expected(grain * channels, trace ? 0.5f : 0.25f);
    RequirePlayed(played, {&expected});
    if (trace) {
        const std::vector<float> single(grain * channels, 0.25f);
        RequirePlayed(Play([&](AudioOut2ContextHandle context, AudioOut2PortHandle port) {
            SetData(port, f32.data());
            Require(sceAudioOut2ContextAdvance(context) == 0);
            Require(sceAudioOut2ContextPush(context, 1) == 0);
        }, true), {&single});
        const auto generations = [](const std::string& text) {
            std::vector<std::string> found;
            const std::string key = "stage=set port=1 generation=";
            for (auto at = text.find(key); at != std::string::npos; at = text.find(key, at + 1)) {
                const auto begin = at + key.size();
                const auto value = text.substr(begin, text.find(' ', begin) - begin);
                if (std::find(found.begin(), found.end(), value) == found.end()) found.push_back(value);
            }
            return found.size();
        };
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        bool complete = false;
        do {
            std::ifstream file(path, std::ios::binary);
            const std::string text{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
            complete = text.find("stage=set") != std::string::npos && text.find("stage=mix") != std::string::npos &&
                       text.find("channels=2 format=f32 frames=256 peak=0.25 rms=0.25 nonfinite=0") != std::string::npos &&
                       text.find("channels=2 format=s16 frames=256 peak=0.25 rms=0.25 nonfinite=0") != std::string::npos &&
                       generations(text) == 2;
            if (!complete) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        } while (!complete && std::chrono::steady_clock::now() < until);
        Require(complete);
    } else if (mode == "--pcm-limit") {
        Require(std::filesystem::file_size(path) == limit - 1);
    } else {
        Require(!std::filesystem::exists(path));
    }
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
    std::filesystem::remove(root, ignored);
}

}

int main(int argc, char** argv) {
    UnsetEnvironment(AUDIO_PAD_SPEAKER_FALLBACK_ENV);
    SetEnvironment("SDL_AUDIODRIVER", "disk");
    if (argc == 2) {
        const std::string mode(argv[1]);
        if (mode != "--pcm-trace" && mode != "--pcm-error" && mode != "--pcm-limit") return 2;
        TestPcmTraceFile(mode);
        return 0;
    }
    if (argc != 1) return 2;
    UnsetEnvironment("APS5_TRACE_AUDIOOUT2_PCM_FILE");
    TestAdvanceRetainsRewrittenBuffer();
    TestAdvanceRetainsVolume();
    TestAdvanceKeepsTheGrainSetBeforeTheBufferIsCleared();
    TestAdvanceBurstRetainsEveryGrain();
    TestPushingThreadWaitsForAdvance();
    TestBuffersSetBeforeOnePushPlayInOrder();
    TestBurstThenGapKeepsEveryBuffer();
    TestShortPlaybackDrainsWithoutAnotherPush(false);
    TestShortPlaybackDrainsWithoutAnotherPush(true);
    TestAdvancingPortWithoutNewBufferPlaysSilence();
    TestRewrittenBufferRepeats();
    TestAdvancedRegivenBufferPlaysSilenceWithoutANewSet();
    TestRenderingSizedByLevelStaysWithinQueueDepth();
    TestBufferReusedAcrossPortsKeepsEachPortsGrain(false);
    TestBufferReusedAcrossPortsKeepsEachPortsGrain(true);
    TestNonFiniteContributionsDoNotPoisonStereoMix();
    TestSetAttributesRejectsUnreadablePointers();
    TestPortRejectsPcmCrossingUnreadablePage();
    TestContextRejectsAnOversizedGrain();
    return 0;
}
