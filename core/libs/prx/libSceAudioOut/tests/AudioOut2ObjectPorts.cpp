#include "prx/libSceAudioOut/include/AudioOut2.hpp"
#include "SceTypes.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <numbers>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace {

constexpr std::uint32_t grain = 256;
constexpr std::uint32_t frequency = 48000;
constexpr std::uint32_t drainGrains = 32;
constexpr std::uint16_t portTypeVoice = 2;
constexpr std::uint16_t portTypeObject = 0x100;
constexpr std::uint32_t formatMonoFloat = 1u << 8;
constexpr std::uint32_t formatMonoInt16 = formatMonoFloat | 1u;
constexpr std::uint32_t attributeData = 0;
constexpr std::uint32_t attributeVolume = 1;
constexpr std::uint32_t attributePosition = 3;
constexpr std::uint32_t attributePassthrough = 5;
constexpr std::uint32_t attributeAmbisonics = 8;
constexpr std::uint32_t ambisonicsNone = 0xFFFFFFFF;
constexpr std::uint32_t ambisonicsAcn = 0x40;
constexpr float masterGain = 0.5f;
constexpr float level = 0.25f;
constexpr double tolerance = 1e-4;
constexpr double speakerAngle = std::numbers::pi / 6;

struct Gains {
    double left;
    double right;
};

struct Placement {
    std::optional<AudioOut2Position> position;
    std::optional<std::uint32_t> passthrough;
    std::optional<std::uint32_t> ambisonics;
    float volume = 1.0f;
    std::uint16_t type = portTypeObject;
    std::uint32_t format = formatMonoFloat;
};

void Require(bool value, const std::string& message) {
    if (value) return;
    std::fprintf(stderr, "failed: %s\n", message.c_str());
    std::exit(1);
}

void SetEnvironment(const char* name, const std::string& value) {
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    setenv(name, value.c_str(), 1);
#endif
}

template <typename Value>
void SetAttribute(AudioOut2PortHandle port, std::uint32_t id, const Value& value) {
    const AudioOut2Attribute attribute{id, 0, &value, sizeof(value)};
    Require(sceAudioOut2PortSetAttributes(port, &attribute, 1) == 0, "attribute " + std::to_string(id));
}

void Place(AudioOut2PortHandle port, const Placement& placement) {
    if (placement.position) SetAttribute(port, attributePosition, *placement.position);
    if (placement.passthrough) SetAttribute(port, attributePassthrough, *placement.passthrough);
    if (placement.ambisonics) SetAttribute(port, attributeAmbisonics, *placement.ambisonics);
    SetAttribute(port, attributeVolume, placement.volume);
}

std::vector<Gains> Play(const std::vector<std::vector<Placement>>& grains, bool advance = true) {
    const auto path = std::filesystem::temp_directory_path() / ("anyps5_audio_out2_object_ports-" + std::to_string(std::random_device{}()) + ".raw");
    std::filesystem::remove(path);
    SetEnvironment("SDL_DISKAUDIOFILE", path.string());
    AudioOut2ContextParam params{};
    Require(sceAudioOut2ContextResetParam(&params) == 0, "reset the context parameters");
    params.num_grains = grain;
    params.queue_depth = static_cast<std::uint32_t>(grains.size());
    AudioOut2ContextHandle context = 0;
    Require(sceAudioOut2ContextCreate(&params, nullptr, 0, &context) == 0, "create a context");
    std::vector<AudioOut2PortHandle> ports;
    for (const auto& placement : grains.front()) {
        AudioOut2PortParam param{};
        param.port_type = placement.type;
        param.data_format = placement.format;
        param.sampling_freq = frequency;
        AudioOut2PortHandle port = 0;
        Require(sceAudioOut2PortCreate(context, &param, &port) == 0, "create a port");
        ports.push_back(port);
    }
    std::vector<float> floats(grain, level);
    std::vector<std::int16_t> integers(grain, static_cast<std::int16_t>(level * 32768.0f));
    for (const auto& placements : grains) {
        for (std::size_t index = 0; index < ports.size(); ++index) {
            const void* data = placements[index].format == formatMonoInt16 ? static_cast<const void*>(integers.data()) : floats.data();
            SetAttribute(ports[index], attributeData, data);
            Place(ports[index], placements[index]);
        }
        if (advance) Require(sceAudioOut2ContextAdvance(context) == 0, "advance");
        else Require(sceAudioOut2ContextPush(context, 1) == 0, "push a grain without an advance");
    }
    const void* silence = nullptr;
    for (std::size_t push = advance ? 0 : grains.size(); push < grains.size() + drainGrains; ++push) {
        if (push >= grains.size()) {
            for (const auto port : ports) SetAttribute(port, attributeData, silence);
            if (advance) Require(sceAudioOut2ContextAdvance(context) == 0, "advance silence");
        }
        Require(sceAudioOut2ContextPush(context, 1) == 0, "push");
    }
    for (const auto port : ports) Require(sceAudioOut2PortDestroy(port) == 0, "destroy a port");
    Require(sceAudioOut2ContextDestroy(context) == 0, "destroy the context");

    std::ifstream file(path, std::ios::binary);
    const std::vector<char> bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    file.close();
    std::filesystem::remove(path);
    const auto* samples = reinterpret_cast<const float*>(bytes.data());
    const std::size_t frames = bytes.size() / (2 * sizeof(float));
    std::size_t first = 0;
    while (first < frames && samples[first * 2] == 0.0f && samples[first * 2 + 1] == 0.0f) ++first;
    Require(first + grains.size() * grain <= frames, "every grain reaches the device");
    std::vector<Gains> played;
    for (std::size_t index = 0; index < grains.size(); ++index) {
        const float* start = samples + (first + index * grain) * 2;
        for (std::uint32_t frame = 1; frame < grain; ++frame) {
            Require(std::fabs(start[frame * 2] - start[0]) < tolerance && std::fabs(start[frame * 2 + 1] - start[1]) < tolerance, "a grain keeps one level");
        }
        played.push_back({start[0] / (level * masterGain), start[1] / (level * masterGain)});
    }
    return played;
}

void RequireGains(const std::string& name, const Gains& played, const Gains& expected) {
    if (std::fabs(played.left - expected.left) <= tolerance && std::fabs(played.right - expected.right) <= tolerance) return;
    std::fprintf(stderr, "%s: played %.6f %.6f, expected %.6f %.6f\n", name.c_str(), played.left, played.right, expected.left, expected.right);
    std::exit(1);
}

void RequirePlayed(const std::string& name, const Placement& placement, const Gains& expected) {
    RequireGains(name, Play({{placement}}).front(), expected);
}

Gains SpeakerPair(double lateral) {
    const double left = std::sin(speakerAngle) * std::sqrt(1 - lateral * lateral) - std::cos(speakerAngle) * lateral;
    const double right = std::sin(speakerAngle) * std::sqrt(1 - lateral * lateral) + std::cos(speakerAngle) * lateral;
    if (lateral <= -std::sin(speakerAngle)) return {1, 0};
    if (lateral >= std::sin(speakerAngle)) return {0, 1};
    return {left / std::hypot(left, right), right / std::hypot(left, right)};
}

double Legendre(unsigned order, double u) {
    if (order == 0) return 1;
    if (order == 1) return u;
    return ((2.0 * order - 1) * u * Legendre(order - 1, u) - (order - 1.0) * Legendre(order - 2, u)) / order;
}

Gains TruncatedPair(unsigned order, double lateral) {
    constexpr int steps = 20000;
    Gains result{0, 0};
    for (unsigned n = 0; n <= order; ++n) {
        double weight = 0;
        for (int step = 0; step < steps; ++step) {
            const double u = -1.0 + (step + 0.5) * 2.0 / steps;
            weight += SpeakerPair(u).right * Legendre(n, u) * (2.0 * n + 1) / steps;
        }
        result.left += weight * Legendre(n, -lateral);
        result.right += weight * Legendre(n, lateral);
    }
    return result;
}

void TestPositions() {
    const double center = std::numbers::sqrt2 / 2;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    RequirePlayed("left", {.position = AudioOut2Position{-1, 0, 0}}, {1, 0});
    RequirePlayed("right", {.position = AudioOut2Position{1, 0, 0}}, {0, 1});
    RequirePlayed("front", {.position = AudioOut2Position{0, 0, 1}}, {center, center});
    RequirePlayed("behind", {.position = AudioOut2Position{0, 0, -1}}, {center, center});
    RequirePlayed("above", {.position = AudioOut2Position{0, 1, 0}}, {center, center});
    RequirePlayed("listener", {.position = AudioOut2Position{0, 0, 0}}, {center, center});
    RequirePlayed("not a number", {.position = AudioOut2Position{nan, 0, 1}}, {center, center});
    RequirePlayed("left behind", {.position = AudioOut2Position{-1, 0, -1}}, {1, 0});
    for (const double degrees : {-20.0, -10.0, 5.0, 15.0, 29.0}) {
        const double azimuth = degrees * std::numbers::pi / 180;
        const AudioOut2Position position{static_cast<float>(5 * std::sin(azimuth)), 0, static_cast<float>(5 * std::cos(azimuth))};
        RequirePlayed("azimuth " + std::to_string(degrees), {.position = position}, SpeakerPair(std::sin(azimuth)));
    }
    RequirePlayed("integer samples", {.position = AudioOut2Position{1, 0, 0}, .format = formatMonoInt16}, {0, 1});
    RequirePlayed("volume", {.position = AudioOut2Position{1, 0, 0}, .volume = 0.5f}, {0, 0.5});
    RequirePlayed("no placement", {}, {1, 1});
    RequirePlayed("voice port", {.position = AudioOut2Position{1, 0, 0}, .passthrough = 1, .ambisonics = ambisonicsAcn + 1, .type = portTypeVoice}, {1, 1});
}

void TestPassthrough() {
    const AudioOut2Position front{0, 0, 1};
    RequirePlayed("passthrough left", {.position = front, .passthrough = 1, .ambisonics = ambisonicsNone}, {1, 0});
    RequirePlayed("passthrough right", {.position = front, .passthrough = 2, .ambisonics = ambisonicsNone}, {0, 1});
    RequirePlayed("no passthrough", {.position = AudioOut2Position{1, 0, 0}, .passthrough = 0, .ambisonics = ambisonicsNone}, {0, 1});
}

void TestAmbisonics(std::uint32_t kind, unsigned order) {
    struct EncodeParam { std::uint32_t kind; std::int32_t order; } param{kind, static_cast<std::int32_t>(order)};
    for (const AudioOut2Position direction : {AudioOut2Position{-1, 0, 0}, {1, 0, 0}, {0, 0, 1}, {0, 1, 0}, {0.3f, 0.4f, -0.5f}, {-0.2f, -0.1f, 0.9f}}) {
        std::array<float, 36> coefficients{};
        Require(sceAudioOut2GetAmbisonicsEncodeCoefficients(&param, coefficients.data(), direction) == 0, "encode");
        std::vector<Placement> channels;
        for (std::uint32_t channel = 0; channel < (order + 1) * (order + 1); ++channel) {
            channels.push_back({.ambisonics = (kind == 0 ? ambisonicsAcn : 0) + channel, .volume = coefficients[channel]});
        }
        const double length = std::hypot(direction.x, direction.y, direction.z);
        RequireGains("ambisonics kind " + std::to_string(kind) + " order " + std::to_string(order) + " x " + std::to_string(direction.x),
            Play({channels}).front(), TruncatedPair(order, direction.x / length));
    }
}

void TestPlacementBelongsToItsGrain() {
    for (const bool advance : {true, false}) {
        const std::string mode = advance ? "" : " pushed without an advance";
        const auto played = Play({{{.position = AudioOut2Position{-1, 0, 0}}}, {{.position = AudioOut2Position{1, 0, 0}}}}, advance);
        RequireGains("first grain" + mode, played[0], {1, 0});
        RequireGains("second grain" + mode, played[1], {0, 1});
    }
}

void TestVolumeBelongsToItsGrain() {
    for (const bool advance : {true, false}) {
        for (const auto format : {formatMonoFloat, formatMonoInt16}) {
            const std::string mode = advance ? " at advance" : " at push";
            const std::string buffers = format == formatMonoFloat ? " with a shared buffer" : " with separate buffers";
            Placement left{.position = AudioOut2Position{-1, 0, 0}};
            Placement right{.position = AudioOut2Position{1, 0, 0}, .volume = 0.25f, .format = format};
            std::vector<std::vector<Placement>> grains{{left, right}};
            left.volume = 0.25f;
            right.volume = 1.0f;
            grains.push_back({left, right});
            const auto played = Play(grains, advance);
            RequireGains("first grain volume" + mode + buffers, played[0], {1, 0.25});
            RequireGains("second grain volume" + mode + buffers, played[1], {0.25, 1});
        }
    }
}

}

int main() {
    SetEnvironment("SDL_AUDIODRIVER", "disk");
    TestPositions();
    TestPassthrough();
    TestAmbisonics(0, 1);
    TestAmbisonics(0, 3);
    TestAmbisonics(0, 5);
    TestAmbisonics(1, 3);
    TestPlacementBelongsToItsGrain();
    TestVolumeBelongsToItsGrain();
    return 0;
}
