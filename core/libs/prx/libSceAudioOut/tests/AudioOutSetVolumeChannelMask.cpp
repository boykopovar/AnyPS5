#include "prx/libSceAudioOut/include/AudioOut.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <vector>

namespace {

constexpr int user = 0x10000000;
constexpr int portTypeMain = 0;
constexpr std::uint32_t formatS16Surround = 2;
constexpr std::uint32_t formatFloatSurround = 5;
constexpr std::uint32_t formatS16SurroundStd = 6;
constexpr std::uint32_t formatFloatSurroundStd = 7;
constexpr std::uint32_t channels = 8;
constexpr std::uint32_t frames = 256;
constexpr std::uint32_t frequency = 48000;
constexpr int unity = 32768;
constexpr std::array<std::uint32_t, channels> plainOrder{0, 1, 2, 3, 4, 5, 6, 7};
constexpr std::array<std::uint32_t, channels> stdOrder{0, 1, 2, 3, 6, 7, 4, 5};

void Require(bool value, const char* message) {
    if (value) return;
    std::fprintf(stderr, "%s\n", message);
    std::abort();
}

void SetEnvironment(const char* name, const std::string& value) {
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    setenv(name, value.c_str(), 1);
#endif
}

template<typename TSample>
std::vector<TSample> Play(std::uint32_t format, const std::vector<TSample>& block, std::uint32_t flag, const std::array<int, channels>& volume) {
    const auto path = std::filesystem::temp_directory_path() / ("anyps5_audio_out_set_volume_channel_mask-" + std::to_string(std::random_device{}()) + ".raw");
    std::filesystem::remove(path);
    SetEnvironment("SDL_DISKAUDIOFILE", path.string());

    const int handle = sceAudioOutOpen(user, portTypeMain, 0, frames, frequency, format);
    Require(handle > 0, "open an eight channel port");
    std::array<int, channels> levels = volume;
    Require(sceAudioOutSetVolume(handle, flag, levels.data()) == 0, "set the flagged channel volumes");
    Require(sceAudioOutOutput(handle, block.data()) == static_cast<int>(frames), "submit one block");
    Require(sceAudioOutOutput(handle, nullptr) == static_cast<int>(frames), "drain the block");
    Require(sceAudioOutClose(handle) == 0, "close the port");

    std::ifstream file(path, std::ios::binary);
    const std::vector<char> bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    file.close();
    std::filesystem::remove(path);
    Require(bytes.size() % sizeof(TSample) == 0, "the recording holds whole samples");

    const auto* samples = reinterpret_cast<const TSample*>(bytes.data());
    const std::size_t count = bytes.size() / sizeof(TSample);
    std::size_t first = 0;
    while (first < count && samples[first] == TSample{}) first++;
    Require(count - first >= block.size(), "the recording holds the whole block");
    return {samples + first, samples + first + block.size()};
}

template<typename TSample>
std::vector<TSample> Block(TSample step) {
    std::vector<TSample> block(frames * channels);
    for (std::uint32_t frame = 0; frame < frames; frame++) {
        for (std::uint32_t channel = 0; channel < channels; channel++) {
            const auto level = static_cast<TSample>(step * static_cast<TSample>(channel + 1));
            block[frame * channels + channel] = frame % 2 == 0 ? level : static_cast<TSample>(-level);
        }
    }
    return block;
}

template<typename TSample>
void TestSingleChannels(std::uint32_t format, const std::array<std::uint32_t, channels>& order, TSample step) {
    const auto block = Block<TSample>(step);
    for (std::uint32_t flagged = 0; flagged < channels; flagged++) {
        std::array<int, channels> volume{};
        volume[flagged] = unity / 2;
        const auto played = Play<TSample>(format, block, 1u << flagged, volume);
        for (std::uint32_t frame = 0; frame < frames; frame++) {
            for (std::uint32_t channel = 0; channel < channels; channel++) {
                const std::uint32_t source = order[channel];
                const TSample sample = block[frame * channels + source];
                const TSample expected = source == flagged ? static_cast<TSample>(sample / 2) : sample;
                Require(played[frame * channels + channel] == expected, "only the flagged channel takes its own volume");
            }
        }
    }
}

template<typename TSample>
void TestChannelPairs(std::uint32_t format, const std::array<std::uint32_t, channels>& order, TSample step) {
    const auto block = Block<TSample>(step);
    const std::array<int, channels> volume{0, 0, 0, 0, unity / 2, 0, 0, unity / 4};
    const auto played = Play<TSample>(format, block, (1u << 4) | (1u << 7), volume);
    for (std::uint32_t frame = 0; frame < frames; frame++) {
        for (std::uint32_t channel = 0; channel < channels; channel++) {
            const std::uint32_t source = order[channel];
            const TSample sample = block[frame * channels + source];
            const TSample expected = source == 4 ? static_cast<TSample>(sample / 2) : source == 7 ? static_cast<TSample>(sample / 4) : sample;
            Require(played[frame * channels + channel] == expected, "two flagged channels take their own volumes");
        }
    }
}

}

int main() {
    SetEnvironment("SDL_AUDIODRIVER", "disk");
    TestSingleChannels<std::int16_t>(formatS16Surround, plainOrder, 512);
    TestSingleChannels<std::int16_t>(formatS16SurroundStd, stdOrder, 512);
    TestSingleChannels<float>(formatFloatSurround, plainOrder, 0.0625f);
    TestSingleChannels<float>(formatFloatSurroundStd, stdOrder, 0.0625f);
    TestChannelPairs<std::int16_t>(formatS16SurroundStd, stdOrder, 512);
    TestChannelPairs<float>(formatFloatSurroundStd, stdOrder, 0.0625f);
    std::puts("audio out set volume channel mask: PASS");
    return 0;
}
