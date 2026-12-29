#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <io.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif
#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <span>
#include <string>
#include <system_error>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Lanes = 32;
constexpr std::uint32_t InputBytes = Lanes * 4u;
constexpr std::uint32_t Fill = 0xdeadbeefu;
constexpr std::uint32_t FormatWord3 = 0x31014fa8u;
constexpr std::uint32_t SelectX = 4u;
constexpr std::uint32_t SelectY = 5u;
constexpr std::uint32_t Format32UInt = 20u;
constexpr std::uint32_t Format32SInt = 21u;
constexpr std::uint32_t Format11_11_10UInt = 34u;
constexpr std::uint32_t Type2D = 9u;
constexpr std::uint32_t TypeNull = 0u;
constexpr std::uint32_t SelectXyzw = 0xfacu;
constexpr std::size_t TexelBytes = 4096;
alignas(256) std::array<std::uint32_t, Lanes> Input{};
alignas(256) std::array<std::uint32_t, Lanes> Output{};
alignas(256) std::array<std::uint8_t, TexelBytes> Texels{};
alignas(256) std::array<std::uint32_t, Lanes * 2u> ImageOutput{};
std::vector<std::string> Modules;
const class ProgramPage* Programs = nullptr;

alignas(256) constexpr std::array<std::uint32_t, 7> Code{
    0x34020082, 0xe0001000, 0x80000201, 0xbf8c3f70, 0xe0701000, 0x80010201, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 14> ImageCode{
    0x7e020280, 0x3a080081, 0x7e0a0280, 0x34060082, 0xf0000108, 0x00010200, 0xf0000108, 0x00010604,
    0xbf8c3f70, 0xe0701000, 0x80000203, 0xe0701080, 0x80000603, 0xbf810000,
};

constexpr std::uintptr_t ProgramPageAddress = 0x3a5000000000ull;
constexpr std::size_t ProgramPageBytes = 0x10000;
constexpr std::size_t ImageCodeWord = 64;

class ProgramPage {
public:
    ProgramPage() {
#ifdef _WIN32
        words = static_cast<std::uint32_t*>(VirtualAlloc(reinterpret_cast<void*>(ProgramPageAddress), ProgramPageBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
#ifdef MAP_FIXED_NOREPLACE
        constexpr int fixed = MAP_FIXED_NOREPLACE;
#else
        constexpr int fixed = 0;
#endif
        void* mapped = mmap(reinterpret_cast<void*>(ProgramPageAddress), ProgramPageBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | fixed, -1, 0);
        words = mapped == MAP_FAILED ? nullptr : static_cast<std::uint32_t*>(mapped);
#endif
        Require(words != nullptr && reinterpret_cast<std::uintptr_t>(words) == ProgramPageAddress, "pipeline variant trace line: cannot map the programs at a fixed address, so their program addresses would differ between runs");
        std::ranges::copy(Code, words);
        std::ranges::copy(ImageCode, words + ImageCodeWord);
    }

    ProgramPage(const ProgramPage&) = delete;
    ProgramPage& operator=(const ProgramPage&) = delete;

    ~ProgramPage() {
#ifdef _WIN32
        VirtualFree(words, 0, MEM_RELEASE);
#else
        munmap(words, ProgramPageBytes);
#endif
    }

    [[nodiscard]] std::span<const std::uint32_t> Buffer() const { return {words, Code.size()}; }
    [[nodiscard]] std::span<const std::uint32_t> Image() const { return {words + ImageCodeWord, ImageCode.size()}; }

private:
    std::uint32_t* words = nullptr;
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

std::array<std::uint32_t, 8> TextureDescriptor(std::uint32_t type, std::uint32_t format, std::uint32_t selectors) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(Texels.data()));
    return {static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (format << 20u) | (((Lanes - 1u) & 3u) << 30u), (Lanes - 1u) >> 2u, selectors | (type << 28u), 0u, 0u, 0u, 0u};
}

std::string Hex(std::uint64_t value) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%llx", static_cast<unsigned long long>(value));
    return text;
}

std::string Value(std::uint32_t value) {
    return value == 0u ? "0" : Hex(value);
}

std::string Raw(std::span<const std::uint32_t> words, bool null) {
    std::string text;
    char word[12];
    for (const auto value : words) {
        std::snprintf(word, sizeof(word), " %08x", value);
        text += word;
    }
    return text + (null ? " (null)" : " (bound)");
}

std::string RawChange(const char* slot, std::span<const std::uint32_t> before, bool beforeNull, std::span<const std::uint32_t> after, bool afterNull) {
    return std::string("; ") + slot + " raw" + Raw(before, beforeNull) + " ->" + Raw(after, afterNull);
}

std::array<std::uint32_t, 4> NullInput(std::uint32_t select) {
    return {0u, 0u, 0u, FormatWord3 | select};
}

void Record(const ShaderRecompiler::RecompileResult& result) {
    const auto hash = result.spirv.ContentHash();
    Modules.push_back(std::to_string(result.spirv.size()) + ":" + Hex(hash.low) + ":" + Hex(hash.high));
}

void Dispatch(AgcDriver::VulkanDevice& device, std::uint32_t select, bool null = false) {
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) Input[lane] = 0x5a000000u + lane * 0x10203u;
    Output.fill(Fill);
    std::vector<std::uint32_t> userData;
    for (const auto& descriptor : {null ? NullInput(select) : BufferDescriptor(Input.data(), InputBytes, FormatWord3 | select), BufferDescriptor(Output.data(), sizeof(Output), 0x31016facu)}) {
        userData.insert(userData.end(), descriptor.begin(), descriptor.end());
    }
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(Programs->Buffer().data()), std::as_bytes(Programs->Buffer())}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Lanes, 1, 1}, 0u, {false, false, false}, false, 1};
    const ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(Programs->Buffer().data()), Programs->Buffer(), 0, {}},
        {Lanes, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.ComputeTarget(Lanes),
        {0, 0, 0, 128}
    };
    const auto result = ShaderRecompiler::Recompile(request);
    Record(result);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(Programs->Buffer().data()));
    device.WaitIdle();
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
        const auto expected = null ? 0u : select == SelectX ? Input[lane] : select;
        Require(Output[lane] == expected, std::string("pipeline variant trace line: ") + (null ? "a null template V# " : "") + "with DST_SEL_X " + std::to_string(select) + " lane " + std::to_string(lane) + " is " + Hex(Output[lane]) + ", expected " + Hex(expected));
    }
}

std::uint32_t Texel(std::uint32_t x) {
    return 0x7e000000u + x * 0x10101u;
}

void FillTexels() {
    Texels.fill(0xeeu);
    const auto surface = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(TextureDescriptor(Type2D, Format32UInt, SelectXyzw)));
    Require(!surface.mips.empty(), "pipeline variant trace line: the texture has no mip");
    for (std::uint32_t x = 0; x < Lanes; ++x) {
        const auto offset = surface.mips[0].tiledOffset + x * 4u;
        Require(offset + 4u <= Texels.size(), "pipeline variant trace line: the texture does not fit its texels");
        const auto value = Texel(x);
        std::memcpy(Texels.data() + offset, &value, 4u);
    }
}

void DispatchImage(AgcDriver::VulkanDevice& device, std::uint32_t type, std::uint32_t format, std::uint32_t selectors) {
    ImageOutput.fill(Fill);
    std::vector<std::uint32_t> userData;
    const auto output = BufferDescriptor(ImageOutput.data(), sizeof(ImageOutput), 0x31016facu);
    const auto texture = TextureDescriptor(type, format, selectors);
    userData.insert(userData.end(), output.begin(), output.end());
    userData.insert(userData.end(), texture.begin(), texture.end());
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(Programs->Image().data()), std::as_bytes(Programs->Image())}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Lanes, 1, 1}, 0u, {false, false, false}, false, 1};
    const ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(Programs->Image().data()), Programs->Image(), 0, {}},
        {Lanes, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.ComputeTarget(Lanes),
        {0, 0, 0, 128}
    };
    const auto result = ShaderRecompiler::Recompile(request);
    Record(result);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(Programs->Image().data()));
    device.WaitIdle();
    const auto run = std::string(type == TypeNull ? "null" : "bound") + " T# of format " + std::to_string(format) + " and selectors " + Hex(selectors);
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
        for (std::uint32_t load = 0; load < 2u; ++load) {
            const auto texel = Texel(load == 0u ? lane : lane ^ 1u);
            const auto expected = type == TypeNull ? 0u : format == Format11_11_10UInt ? texel & 0x7ffu : texel;
            const auto actual = ImageOutput[load * Lanes + lane];
            Require(actual == expected, "pipeline variant trace line: image_load " + std::to_string(load) + " of a " + run + " read " + Hex(actual) + " in lane " + std::to_string(lane) + ", expected " + Hex(expected));
        }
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

std::string Word3Values(std::uint32_t before, std::uint32_t after) {
    return " buffer[0].word3 " + Value(before) + "->" + Value(after);
}

std::string ProgramPrefix(std::uint32_t pipeline, const void* code) {
    return "[specialization-variant] pipeline " + std::to_string(pipeline) + " of program " + Hex(reinterpret_cast<std::uintptr_t>(code)) + ": ";
}

void RequirePipelineLine(const std::string& line, std::uint32_t pipeline, std::uint32_t before, std::uint32_t after, const std::string& raw = {}) {
    const auto start = ProgramPrefix(pipeline, Programs->Buffer().data());
    Require(line.starts_with(start), "pipeline variant trace line: pipeline " + std::to_string(pipeline) + " printed \"" + line + "\", expected it to start with \"" + start + "\"");
    Require(line.find(" unfolded), the previous one ") != std::string::npos && line.find(" unfolded); compiled variant ") != std::string::npos && line.find(", as before; differs from the previous pipeline's module in 1 of ") != std::string::npos, "pipeline variant trace line: pipeline " + std::to_string(pipeline) + " printed \"" + line + "\", expected one differing value of the same compiled variant");
    const auto named = " values:" + Word3Values(before, after) + raw;
    Require(line.ends_with(named), "pipeline variant trace line: pipeline " + std::to_string(pipeline) + " printed \"" + line + "\", expected it to end with \"" + named + "\"");
}

std::size_t Number(const std::string& line, std::size_t& at, const std::string& what) {
    std::size_t value = 0;
    const auto parsed = std::from_chars(line.data() + at, line.data() + line.size(), value);
    Require(parsed.ec == std::errc{}, "pipeline variant trace line: no " + what + " at offset " + std::to_string(at) + " of \"" + line + "\"");
    at = static_cast<std::size_t>(parsed.ptr - line.data());
    return value;
}

void Expect(const std::string& line, std::size_t& at, const std::string& text) {
    Require(line.compare(at, text.size(), text) == 0, "pipeline variant trace line: expected \"" + text + "\" at offset " + std::to_string(at) + " of \"" + line + "\"");
    at += text.size();
}

std::string ModeText(const std::string& line, std::size_t& at) {
    const auto end = line.find_first_of(" ;", at);
    Require(end != std::string::npos && end > at, "pipeline variant trace line: no image mode value at offset " + std::to_string(at) + " of \"" + line + "\"");
    const auto value = line.substr(at, end - at);
    at = end;
    return value;
}

void RequireImageLine(const std::string& line, std::uint32_t pipeline, const std::string& oldName, const std::string& newName, const std::string& raw = {}) {
    const auto what = "pipeline variant trace line: image pipeline " + std::to_string(pipeline) + " printed \"" + line + "\"";
    std::size_t at = 0;
    Expect(line, at, ProgramPrefix(pipeline, Programs->Image().data()));
    const auto words = Number(line, at, "SPIR-V word count");
    Expect(line, at, " SPIR-V words (");
    const auto unfolded = Number(line, at, "unfolded word count");
    Expect(line, at, " unfolded), the previous one ");
    static_cast<void>(Number(line, at, "previous word count"));
    Expect(line, at, " (");
    const auto previousUnfolded = Number(line, at, "previous unfolded word count");
    Expect(line, at, " unfolded); compiled variant ");
    Require(unfolded > words && previousUnfolded == unfolded, what + ": the unfolded module is not larger than the folded one, or its size changed within one compiled variant");
    Require(line.find(", as before; ") != std::string::npos, what + ": expected the same compiled variant");
    const auto valueAt = line.find(" image[0].mode ");
    Require(valueAt != std::string::npos, what + ": image[0].mode is not among the values");
    at = valueAt + std::string(" image[0].mode ").size();
    const auto oldValue = ModeText(line, at);
    const auto arrow = oldValue.find("->");
    Require(arrow != std::string::npos, what + ": image[0].mode has no old and new value");
    const auto newValue = oldValue.substr(arrow + 2u);
    const auto previousValue = oldValue.substr(0, arrow);
    Require((oldName == "float 2d") == (previousValue == "0") && (newName == "float 2d") == (newValue == "0"), what + ": a null image is not in mode 0 or a bound one is");
    Require(std::ranges::none_of(std::array{" image[0].x ", " image[0].y ", " image[0].z ", " image[0].w "}, [&](const char* name) { return line.find(name) != std::string::npos; }), what + ": a selector of image[0] is named as changed, though every T# has the same selectors");
    const auto clause = "; image[0] mode " + previousValue + " (" + oldName + ") -> " + newValue + " (" + newName + "): ";
    at = line.find(clause);
    Require(at != std::string::npos && line.find("] mode ", at + clause.size()) == std::string::npos, what + ": expected one image description starting \"" + clause + "\"");
    at += clause.size();
    const auto modes = Number(line, at, "mode count");
    Expect(line, at, " modes, ");
    const auto sites = Number(line, at, "access site count");
    Expect(line, at, sites == 1u ? " access site, " : " access sites, ");
    const auto bodies = Number(line, at, "mode body count");
    Expect(line, at, " mode bodies in ");
    const auto switchWords = Number(line, at, "mode switch word count");
    Expect(line, at, " unfolded words");
    Expect(line, at, raw);
    Require(at == line.size(), what + ": text follows the image description" + (raw.empty() ? std::string() : " and its raw descriptor words"));
    Require(modes >= 3u && sites >= 1u && sites <= 2u && bodies >= sites && bodies <= modes * sites && switchWords > 0u && switchWords < unfolded, what + ": expected at least 3 modes, 1 or 2 access sites for the two loads, between sites and modes * sites bodies and a part of the unfolded words");
    std::cout << "pipeline variant trace line: image pipeline " << pipeline << ": " << words << " words, " << unfolded << " unfolded; image[0] " << modes << " modes, " << sites << " access sites, " << bodies << " mode bodies in " << switchWords << " words\n";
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
        const ProgramPage page;
        Programs = &page;
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        FillTexels();
        GuestAllocations::Mutation().Add(Texels.data(), Texels.size(), true, true, true);
        StderrCapture capture;
        std::string log;
        try {
            for (const auto select : {SelectX, 0u, 0u}) Dispatch(*device, select);
            Dispatch(*device, SelectY, true);
            Dispatch(*device, 1u);
            DispatchImage(*device, Type2D, Format32UInt, SelectXyzw);
            DispatchImage(*device, Type2D, Format32SInt, SelectXyzw);
            DispatchImage(*device, TypeNull, Format32UInt, SelectXyzw);
            DispatchImage(*device, Type2D, Format11_11_10UInt, SelectXyzw);
        } catch (...) {
            capture.Finish();
            GuestAllocations::Mutation().Remove(Texels.data());
            throw;
        }
        log = capture.Finish();
        GuestAllocations::Mutation().Remove(Texels.data());
        std::string modules = "pipeline variant trace line: modules";
        for (const auto& module : Modules) modules += " " + module;
        std::puts(modules.c_str());
        const auto allPipelines = Lines(log, "[specialization-variant] pipeline ");
        const auto variants = Lines(log, "[specialization-variant] compiled variant ");
        if (mode == "untraced") {
            Require(allPipelines.empty() && variants.empty(), "pipeline variant trace line: the untraced run printed " + std::to_string(allPipelines.size() + variants.size()) + " trace lines");
            std::puts("pipeline variant trace line: nothing printed without the switch");
            return 0;
        }
        const auto named = [&](const std::string& ending) { return std::ranges::count_if(variants, [&](const std::string& line) { return line.ends_with(ending); }); };
        Require(named(Word3Change(SelectX, 0u)) == 1 && named("->" + Hex(FormatWord3 | 1u)) == 1, "pipeline variant trace line: the variant lines did not name the V# dword 3 of the second and third module once each (" + std::to_string(variants.size()) + " variant lines)");
        if (mode == "default-size") {
            Require(allPipelines.empty(), "pipeline variant trace line: " + std::to_string(allPipelines.size()) + " pipeline lines were printed for modules under the default size, the first \"" + (allPipelines.empty() ? std::string() : allPipelines.front()) + "\"");
            std::puts("pipeline variant trace line: no pipeline line for modules under the default size");
            return 0;
        }
        const auto ofProgram = [&](const void* code) {
            std::vector<std::string> lines;
            for (const auto& line : allPipelines) {
                if (line.find(" of program " + Hex(reinterpret_cast<std::uintptr_t>(code)) + ": ") != std::string::npos) lines.push_back(line);
            }
            return lines;
        };
        const auto pipelines = ofProgram(Programs->Buffer().data());
        const auto images = ofProgram(Programs->Image().data());
        Require(pipelines.size() == 3u, "pipeline variant trace line: four modules of one program printed " + std::to_string(pipelines.size()) + " pipeline lines, expected 3");
        Require(images.size() == 3u && allPipelines.size() == 6u, "pipeline variant trace line: four modules of the image program printed " + std::to_string(images.size()) + " pipeline lines, expected 3");
        const auto boundInput = [](std::uint32_t select) { return BufferDescriptor(Input.data(), InputBytes, FormatWord3 | select); };
        RequirePipelineLine(pipelines[0], 2u, FormatWord3 | SelectX, FormatWord3);
        RequirePipelineLine(pipelines[1], 3u, FormatWord3, FormatWord3 | SelectY, RawChange("buffer[0]", boundInput(0u), false, NullInput(SelectY), true));
        RequirePipelineLine(pipelines[2], 4u, FormatWord3 | SelectY, FormatWord3 | 1u, RawChange("buffer[0]", NullInput(SelectY), true, boundInput(1u), false));
        RequireImageLine(images[0], 2u, "uint 2d", "sint 2d");
        RequireImageLine(images[1], 3u, "sint 2d", "float 2d", RawChange("image[0]", TextureDescriptor(Type2D, Format32SInt, SelectXyzw), false, TextureDescriptor(TypeNull, Format32UInt, SelectXyzw), true));
        RequireImageLine(images[2], 4u, "float 2d", "uint 2d conversion=34", RawChange("image[0]", TextureDescriptor(TypeNull, Format32UInt, SelectXyzw), true, TextureDescriptor(Type2D, Format11_11_10UInt, SelectXyzw), false));
        std::puts("pipeline variant trace line: the pipelines of a program named the V# dword 3 that changed with the raw words of a null template V# and the bound ones around it, and the image program named the modes of a bound, a null and a rebound image with the raw words of the null T# and the bound ones around it");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
