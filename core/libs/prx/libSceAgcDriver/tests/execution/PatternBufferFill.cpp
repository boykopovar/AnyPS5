#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Memory/BufferFill.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "VulkanTestDevice.hpp"
#include <chrono>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using namespace AgcDriver::DriverDetail;
alignas(256) constexpr auto Code = PatternFillKernel;
alignas(256) std::array<std::uint32_t, 4> Pattern{0, 0x12345678u, 0xdeadbeefu, 0x7fc12345u};
alignas(256) std::array<std::uint32_t, 4> Control{};
alignas(256) std::array<std::uint32_t, 260> Output{};
std::array<std::uint32_t, 3> IndirectArguments{};

std::array<std::uint32_t, 12> UserData(void* output, std::uint32_t records) {
    std::array<std::uint32_t, 12> data{};
    const auto descriptor = [&](std::size_t first, const void* pointer, std::uint32_t stride, std::uint32_t count, std::uint32_t format) {
        const auto address = reinterpret_cast<std::uintptr_t>(pointer);
        data[first] = static_cast<std::uint32_t>(address);
        data[first + 1] = static_cast<std::uint32_t>(address >> 32u) | (stride << 16u);
        data[first + 2] = count;
        data[first + 3] = format;
    };
    descriptor(0, Pattern.data(), 4, Pattern.size(), 0x14004u);
    descriptor(4, output, 4, records, 0x14004u);
    descriptor(8, Control.data(), 16, 1, 0x4dfacu);
    return data;
}

void RangeTests() {
    const ShaderRecompiler::ShaderComputeStageInfo compute{{64, 1, 1}, 0, {true, false, false}, false, 1};
    const auto data = UserData(Output.data(), 256);
    Require(MatchesPatternFillKernel(Code, data, compute), "pattern fill kernel was not recognized");
    for (std::size_t word = 0; word < Code.size(); ++word) {
        auto altered = Code;
        altered[word] ^= 1;
        Require(!MatchesPatternFillKernel(altered, data, compute), "a different shader matched the fill kernel");
    }
    Require(!MatchesPatternFillKernel(std::span(Code).first(17), data, compute), "truncated fill shader matched");
    for (const auto word : {1u, 3u, 5u, 7u, 9u, 11u}) {
        auto altered = data;
        altered[word] ^= word % 4 == 1 ? 0x80000000u : 0x1000u;
        Require(!MatchesPatternFillKernel(Code, altered, compute), "unsupported fill descriptor matched");
    }
    auto disabled = compute;
    disabled.groupIdEnable[0] = false;
    Require(!MatchesPatternFillKernel(Code, data, disabled), "fill with no group id matched");
    disabled = compute;
    disabled.numThreads[0] = 32;
    Require(!MatchesPatternFillKernel(Code, data, disabled), "different fill group size matched");
    std::array<std::uint32_t, 5> packet{0xc0031500u, 2, 1, 1, 0x41};
    auto range = DecodePatternFillRange(data, packet);
    Require(range && range->UniformBytes(256, 0) == 512, "fill exceeded launched threads");
    Require(range->UniformBytes(80, 0) == 320, "fill exceeded its control count");
    Require(!range->UniformBytes(80, 1), "nonuniform pattern matched a uniform fill");
    Require(!range->UniformBytes(79, 0), "partial 16-byte fill matched");
    Require(range->UniformBytes(0, 0) == 0, "empty control count was not empty");
    packet[1] = 68;
    packet[4] |= 0x20;
    range = DecodePatternFillRange(data, packet);
    Require(range && range->UniformBytes(256, 0) == 272, "partial workgroup was rounded up");
    range->records = 64;
    Require(range->UniformBytes(256, 0) == 256, "fill exceeded output descriptor");
    range->source = range->destination + 16;
    Require(!range->UniformBytes(256, 0), "aliased pattern was accepted");
    range->source = 0x1000;
    range->control = range->destination - 4;
    Require(!range->UniformBytes(256, 0), "aliased control was accepted");
    packet[1] = 0;
    Require(DecodePatternFillRange(data, packet)->invocations == 0, "empty dispatch gained invocations");
    packet[1] = 0x4000001u;
    packet[4] = 0x41;
    Require(!DecodePatternFillRange(data, packet), "wrapped thread indices were accepted");
    packet[1] = 1;
    packet[2] = 2;
    Require(!DecodePatternFillRange(data, packet), "multidimensional fill was accepted");
}

void GcnRangeTests() {
    const ShaderRecompiler::ShaderComputeStageInfo compute{{64, 1, 1}, 0, {true, false, false}, false, 1};
    constexpr std::array<std::uint32_t, 16> data{0, 0, 0, 0, 0x80600830u, 0x00040002u, 1, 0x20024004u, 0x40a00000u, 0x00047002u, 0x001fe000u, 0x18024004u, 0x806008acu, 0x00100002u, 1, 0x20077facu};
    const auto& code = GcnPatternFillKernel;
    Require(MatchesGcnPatternFillKernel(code, data, compute), "PS4 pattern fill kernel was not recognized");
    Require(!MatchesPatternFillKernel(code, data, compute), "the PS4 fill matched the PS5 kernel");
    for (std::size_t word = 0; word < code.size(); ++word) {
        auto altered = code;
        altered[word] ^= 1;
        Require(!MatchesGcnPatternFillKernel(altered, data, compute), "a different shader matched the PS4 fill kernel");
    }
    for (const auto& [word, bits] : std::array<std::pair<std::size_t, std::uint32_t>, 4>{{{5, 0x000c0000u}, {11, 0x00003000u}, {7, 0x00800000u}, {7, 0x00000001u}}}) {
        auto altered = data;
        altered[word] ^= bits;
        Require(!MatchesGcnPatternFillKernel(code, altered, compute), "unsupported PS4 fill descriptor matched");
    }
    constexpr std::array<std::uint32_t, 5> packet{0xc0031500u, 0x7f80u, 1, 1, 1};
    const auto range = DecodeGcnPatternFillRange(data, packet);
    Require(range && range->source == 0x280600830ull && range->destination == 0x240a00000ull && range->control == 0x2806008acull, "PS4 fill addresses kept bits above 44");
    Require(range->invocations == 0x7f80u * 64u && range->records == 0x1fe000u, "PS4 fill range changed");
    Require(range->UniformBytes(0x1fe000u, 0) == 8355840u, "PS4 render target clear does not cover the target");
}

std::vector<std::uint32_t> Commands(std::span<const std::uint32_t> data, std::uint32_t threads, std::uint32_t wave, bool partial, bool indirect) {
    std::vector<std::uint32_t> words;
    const auto registers = [&](std::uint32_t first, std::span<const std::uint32_t> values) {
        words.push_back(0xc0007600u | (static_cast<std::uint32_t>(values.size()) << 16u));
        words.push_back(first);
        words.insert(words.end(), values.begin(), values.end());
    };
    const std::array<std::uint32_t, 3> shape{64, 1, 1};
    registers(0x207, shape);
    const auto address = reinterpret_cast<std::uintptr_t>(Code.data());
    const std::array<std::uint32_t, 2> program{static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>(address >> 40u)};
    registers(0x20c, program);
    const std::array<std::uint32_t, 1> resource{(12u << 1u) | (1u << 7u)};
    registers(0x213, resource);
    registers(0x240, data);
    const auto initiator = 0x41u | (wave == 32 ? 0x8000u : 0u) | (partial ? 0x20u : 0u);
    if (indirect) {
        IndirectArguments = {threads / 64, 1, 1};
        const auto pointer = reinterpret_cast<std::uintptr_t>(IndirectArguments.data());
        words.insert(words.end(), {0xc0021600u, static_cast<std::uint32_t>(pointer), static_cast<std::uint32_t>(pointer >> 32u), initiator});
    } else {
        words.insert(words.end(), {0xc0031500u, partial ? threads : threads / 64, 1, 1, initiator});
    }
    return words;
}

void Submit(const std::vector<std::uint32_t>& words, void* output = Output.data(), std::size_t bytes = sizeof(Output)) {
    Packet packet{const_cast<std::uint32_t*>(words.data()), static_cast<std::uint32_t>(words.size()), 0, {}};
    AgcDriver::Submit(&packet, 0);
    AgcDriverWaitIdle_nid_postfix();
    AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(output), bytes);
}

void ExecuteTests() {
    struct Case { std::uint32_t pattern, count, records, threads, mask; bool partial, indirect; };
    constexpr std::array<Case, 11> cases{{
        {0, 256, 256, 256, 0, false, false},
        {0xffffffffu, 256, 256, 128, 0, false, false},
        {0x7fc12345u, 80, 256, 256, 0, false, false},
        {0x80000000u, 256, 64, 256, 0, false, false},
        {0xdeadbeefu, 256, 256, 68, 0, true, false},
        {0x3f800000u, 0, 256, 64, 0, false, false},
        {0x80808080u, 256, 256, 0, 0, false, false},
        {0xffffffffu, 1, 256, 64, 0, false, false},
        {0, 256, 7, 64, 0, false, false},
        {0x01010101u, 128, 256, 128, 0, false, true},
        {0, 128, 256, 128, 3, false, false}
    }};
    for (const auto wave : {32u, 64u}) {
        for (const auto& item : cases) {
            Output.fill(0xcafebabeu);
            Pattern[0] = item.pattern;
            Control = {item.count, item.mask, 0, 0};
            const auto words = Commands(UserData(Output.data(), item.records), item.threads, wave, item.partial, item.indirect);
            Submit(words);
            const auto count = std::min({item.count, item.records, item.threads});
            for (std::size_t i = 0; i < Output.size(); ++i) {
                const auto expected = i < count ? Pattern[i & item.mask] : 0xcafebabeu;
                Require(Output[i] == expected, "pattern fill mismatch at " + std::to_string(i) + " wave " + std::to_string(wave) + " count " + std::to_string(item.count) + " got " + std::to_string(Output[i]) + " expected " + std::to_string(expected));
            }
        }
    }

    Output.fill(0xcafebabeu);
    Pattern[0] = 0x40404040u;
    const auto firstPattern = Pattern;
    Control = {256, 3, 0, 0};
    auto words = Commands(UserData(Output.data(), 256), 256, 32, false, false);
    const auto label = [&](std::uint32_t* target, std::uint32_t value) {
        const auto address = reinterpret_cast<std::uintptr_t>(target);
        words.insert(words.end(), {0xc0064900u, 0x514u, (1u << 29u) | (2u << 24u), static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), value, 0, 0});
    };
    label(&Control[0], 128);
    label(&Control[1], 0);
    label(&Pattern[0], 0xababababu);
    const auto next = Commands(UserData(Output.data(), 256), 256, 32, false, false);
    words.insert(words.end(), next.begin(), next.end());
    Submit(words);
    for (std::size_t i = 0; i < Output.size(); ++i) {
        const auto expected = i < 128 ? 0xababababu : i < 256 ? firstPattern[i & 3u] : 0xcafebabeu;
        Require(Output[i] == expected, "fill did not observe preceding GPU results and labels at " + std::to_string(i));
    }
}

void PartialGroupTests() {
    for (const auto wave : {32u, 64u}) {
        Output.fill(0xcafebabeu);
        Pattern[0] = 0x5a5a5a5au;
        Control = {256, 0, 0, 0};
        auto words = Commands(UserData(Output.data(), 256), 128, wave, false, false);
        words[2] = 0x00100040u;
        words[3] = 0x00010001u;
        words[4] = 0x00010001u;
        words.back() |= 0x2u;
        Submit(words);
        for (std::size_t i = 0; i < Output.size(); ++i) {
            const auto expected = i < 80 ? 0x5a5a5a5au : 0xcafebabeu;
            Require(Output[i] == expected, "partial last thread group fill mismatch at " + std::to_string(i) + " wave " + std::to_string(wave));
        }
    }
}

int OverLimit(std::uint32_t limitX) {
    Output.fill(0xcafebabeu);
    Pattern[0] = 0x01010101u;
    Control = {128, 0, 0, 0};
    const auto words = Commands(UserData(Output.data(), 256), 128, 64, false, true);
    IndirectArguments = {limitX + 1u, 1, 1};
    try {
        Submit(words);
    } catch (const std::exception& error) {
        std::cout << "over-limit indirect fill threw: " << error.what() << '\n';
        return 0;
    }
    std::cout << "over-limit indirect fill ran\n";
    return 1;
}

void Benchmark() {
    constexpr std::size_t bytes = 64u << 20u;
    std::vector<std::uint32_t> storage(bytes / 4 + 4);
    auto* output = reinterpret_cast<std::uint32_t*>((reinterpret_cast<std::uintptr_t>(storage.data()) + 15u) & ~std::uintptr_t{15});
    Pattern[0] = 0xffffffffu;
    Control = {bytes / 4, 0, 0, 0};
    const auto words = Commands(UserData(output, bytes / 4), bytes / 4, 32, false, false);
    Submit(words, output, bytes);
    std::array<double, 9> times;
    for (auto& ms : times) {
        const auto start = std::chrono::steady_clock::now();
        Submit(words, output, bytes);
        ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        Require(std::all_of(output, output + bytes / 4, [](auto value) { return value == 0xffffffffu; }), "benchmark fill was incomplete");
    }
    std::sort(times.begin(), times.end());
    std::printf("64 MiB fill median %.3f ms, min %.3f, max %.3f\n", times[4], times.front(), times.back());
}

}

int main(int argc, char** argv) {
    try {
        RangeTests();
        GcnRangeTests();
        std::uint32_t limitX = 0;
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            limitX = device->WorkGroupCountLimit()[0];
        }
        if (argc == 2 && std::string_view(argv[1]) == "--over-limit") {
            if (limitX == 0xffffffffu) {
                std::puts("skipped, the device does not cap the X group count, so none is over the limit");
                AgcDriverShutdown_nid_postfix();
                return VulkanTestSkipped;
            }
            const int result = OverLimit(limitX);
            try {
                AgcDriverShutdown_nid_postfix();
            } catch (const std::exception& error) {
                std::cout << "shutdown after the over-limit fill: " << error.what() << '\n';
            }
            return result;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--benchmark") Benchmark();
        else {
            ExecuteTests();
            PartialGroupTests();
        }
        AgcDriverShutdown_nid_postfix();
        std::puts("pattern buffer fill tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        AgcDriverShutdown_nid_postfix();
        return 1;
    }
}
