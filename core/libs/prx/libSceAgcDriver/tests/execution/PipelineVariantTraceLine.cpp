#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Lanes = 32;
constexpr std::uint32_t InputBytes = Lanes * 4u;
constexpr std::uint32_t Fill = 0xdeadbeefu;
constexpr std::uint32_t FormatWord3 = 0x31014fa8u;
constexpr std::uint32_t SelectX = 4u;
alignas(256) std::array<std::uint32_t, Lanes> Input{};
alignas(256) std::array<std::uint32_t, Lanes> Output{};

alignas(256) constexpr std::array<std::uint32_t, 7> Code{
    0x34020082, 0xe0001000, 0x80000201, 0xbf8c3f70, 0xe0701000, 0x80010201, 0xbf810000,
};

class StderrCapture {
public:
    StderrCapture() {
        std::fflush(stderr);
        file = std::tmpfile();
        Require(file != nullptr, "cannot open a temporary file for stderr");
#ifdef _WIN32
        saved = _dup(_fileno(stderr));
        _dup2(_fileno(file), _fileno(stderr));
#else
        saved = dup(fileno(stderr));
        dup2(fileno(file), fileno(stderr));
#endif
    }

    std::string Finish() {
        std::fflush(stderr);
#ifdef _WIN32
        _dup2(saved, _fileno(stderr));
        _close(saved);
#else
        dup2(saved, fileno(stderr));
        close(saved);
#endif
        std::rewind(file);
        std::string text;
        char buffer[4096];
        for (std::size_t read = 0; (read = std::fread(buffer, 1, sizeof(buffer), file)) != 0;) text.append(buffer, read);
        std::fclose(file);
        std::fwrite(text.data(), 1, text.size(), stderr);
        return text;
    }

private:
    std::FILE* file = nullptr;
    int saved = -1;
};

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes, std::uint32_t word3) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, word3};
}

std::string Hex(std::uint64_t value) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%llx", static_cast<unsigned long long>(value));
    return text;
}

void Dispatch(AgcDriver::VulkanDevice& device, std::uint32_t select) {
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) Input[lane] = 0x5a000000u + lane * 0x10203u;
    Output.fill(Fill);
    std::vector<std::uint32_t> userData;
    for (const auto& descriptor : {BufferDescriptor(Input.data(), InputBytes, FormatWord3 | select), BufferDescriptor(Output.data(), sizeof(Output), 0x31016facu)}) {
        userData.insert(userData.end(), descriptor.begin(), descriptor.end());
    }
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(Code.data()), std::as_bytes(std::span(Code))}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Lanes, 1, 1}, 0u, {false, false, false}, false, 1};
    const ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(Code.data()), Code, 0, {}},
        {Lanes, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.ComputeTarget(Lanes),
        {0, 0, 0, 128}
    };
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(Code.data()));
    device.WaitIdle();
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
        const auto expected = select == SelectX ? Input[lane] : select;
        Require(Output[lane] == expected, "pipeline variant trace line: with DST_SEL_X " + std::to_string(select) + " lane " + std::to_string(lane) + " is " + Hex(Output[lane]) + ", expected " + Hex(expected));
    }
}

std::vector<std::string> Lines(const std::string& log, const std::string& prefix) {
    std::vector<std::string> lines;
    std::size_t start = 0;
    while (start < log.size()) {
        auto end = log.find('\n', start);
        if (end == std::string::npos) end = log.size();
        auto line = log.substr(start, end - start);
        if (line.ends_with('\r')) line.pop_back();
        if (line.starts_with(prefix)) lines.push_back(line);
        start = end + 1u;
    }
    return lines;
}

std::string Word3Change(std::uint32_t before, std::uint32_t after) {
    return " buffer[0].word3 " + Hex(FormatWord3 | before) + "->" + Hex(FormatWord3 | after);
}

void RequirePipelineLine(const std::string& line, std::uint32_t pipeline, std::uint32_t before, std::uint32_t after) {
    const auto start = "[specialization-variant] pipeline " + std::to_string(pipeline) + " of program " + Hex(reinterpret_cast<std::uintptr_t>(Code.data())) + ": ";
    Require(line.starts_with(start), "pipeline variant trace line: pipeline " + std::to_string(pipeline) + " printed \"" + line + "\", expected it to start with \"" + start + "\"");
    Require(line.find(" SPIR-V words, the previous one ") != std::string::npos && line.find(", as before; differs from the previous pipeline's module in 1 of ") != std::string::npos, "pipeline variant trace line: pipeline " + std::to_string(pipeline) + " printed \"" + line + "\", expected one differing value of the same compiled variant");
    const auto named = " values:" + Word3Change(before, after);
    Require(line.ends_with(named), "pipeline variant trace line: pipeline " + std::to_string(pipeline) + " printed \"" + line + "\", expected it to end with \"" + named + "\"");
}

}

int main(int argc, char** argv) {
    try {
        const std::string mode = argc > 1 ? argv[1] : "named";
        Require(mode == "named" || mode == "untraced" || mode == "default-size", "pipeline variant trace line: unknown mode " + mode);
        if (mode == "untraced") unsetenv("APS5_TRACE_SPECIALIZATION_VARIANTS");
        else setenv("APS5_TRACE_SPECIALIZATION_VARIANTS", "1", 1);
        if (mode == "default-size") unsetenv("APS5_TRACE_SPECIALIZATION_VARIANTS_WORDS");
        else setenv("APS5_TRACE_SPECIALIZATION_VARIANTS_WORDS", "0", 1);
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        StderrCapture capture;
        std::string log;
        try {
            for (const auto select : {SelectX, 0u, 0u, 1u}) Dispatch(*device, select);
        } catch (...) {
            capture.Finish();
            throw;
        }
        log = capture.Finish();
        const auto pipelines = Lines(log, "[specialization-variant] pipeline ");
        const auto variants = Lines(log, "[specialization-variant] compiled variant ");
        if (mode == "untraced") {
            Require(pipelines.empty() && variants.empty(), "pipeline variant trace line: the untraced run printed " + std::to_string(pipelines.size() + variants.size()) + " trace lines");
            std::puts("pipeline variant trace line: nothing printed without the switch");
            return 0;
        }
        const auto named = [&](const std::string& ending) { return std::ranges::count_if(variants, [&](const std::string& line) { return line.ends_with(ending); }); };
        Require(named(Word3Change(SelectX, 0u)) == 1 && named("->" + Hex(FormatWord3 | 1u)) == 1, "pipeline variant trace line: the variant lines did not name the V# dword 3 of the second and third module once each (" + std::to_string(variants.size()) + " variant lines)");
        if (mode == "default-size") {
            Require(pipelines.empty(), "pipeline variant trace line: " + std::to_string(pipelines.size()) + " pipeline lines were printed for modules under the default size, the first \"" + (pipelines.empty() ? std::string() : pipelines.front()) + "\"");
            std::puts("pipeline variant trace line: no pipeline line for modules under the default size");
            return 0;
        }
        Require(pipelines.size() == 2u, "pipeline variant trace line: three modules of one program printed " + std::to_string(pipelines.size()) + " pipeline lines, expected 2");
        RequirePipelineLine(pipelines[0], 2u, SelectX, 0u);
        RequirePipelineLine(pipelines[1], 3u, 0u, 1u);
        std::puts("pipeline variant trace line: the second and third pipeline of a program named the V# dword 3 that changed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
