#include "prx/libSceAgcDriver/Execution/include/PipelineVariantTrace.hpp"
#include "Optimization/ResourceMaterializer.hpp"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace S = ShaderRecompiler::PipelineSpecialization;
using Tracker = AgcDriver::PipelineVariantTrace;
using Constants = std::vector<ShaderRecompiler::PipelineSpecializationConstant>;
using Images = std::vector<ShaderRecompiler::SpecializationTraceImage>;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

void RequireLine(const std::string& line, const std::string& expected, const std::string& what) {
    Require(line == expected, what + " printed \"" + line + "\", expected \"" + expected + "\"");
}

std::size_t Count(const std::string& text, const std::string& part) {
    std::size_t count = 0;
    for (auto found = text.find(part); found != std::string::npos; found = text.find(part, found + part.size())) ++count;
    return count;
}

std::uint32_t Mode(std::uint32_t image, std::uint32_t word = 0u) {
    return S::ImageBase + image * S::ImageWords + word;
}

void CheckMinimumWords() {
    Require(Tracker::MinimumWords(nullptr) == Tracker::DefaultMinimumWords && Tracker::DefaultMinimumWords == 100000u, "an unset size is not 100000 words");
    Require(Tracker::MinimumWords("") == Tracker::DefaultMinimumWords, "an empty size is not the default");
    Require(Tracker::MinimumWords("0") == 0u, "0 is not read as 0 words");
    Require(Tracker::MinimumWords("250000") == 250000u, "250000 is not read as 250000 words");
    for (const char* text : {"-1", "+5", " 5", "5 ", "5k", "0x10", "words", "1.5", "99999999999999999999999999"}) Require(!Tracker::MinimumWords(text).has_value(), std::string("the size \"") + text + "\" was accepted");
}

void CheckPipelineLines() {
    Tracker tracker;
    const std::uint64_t program = 0x10726b2800ull;
    const Constants first{
        {S::BufferBase + 4u * S::BufferWords + 1u, 0u},
        {S::BufferBase + 4u * S::BufferWords + 3u, 0u},
        {S::ImageBase + 4u * S::ImageWords, 0u},
        {S::ImageComponentBase + 24u, 0xc0u},
        {S::MeshLayerBase, 0u},
        {S::MeshLayerCount, 0xffffffffu},
        {S::StorePages, 7u},
    };
    const Constants second{
        {S::ImageComponentBase + 24u, 0u},
        {S::MeshLayerCount, 0xffffffffu},
        {S::BufferBase + 4u * S::BufferWords + 3u, 2u},
        {S::MeshLayerBase, 0u},
        {S::ImageBase + 4u * S::ImageWords, 0x2cu},
        {S::BufferBase + 4u * S::BufferWords + 1u, 0x14204u},
        {S::PushDataOffset, 16u},
    };
    RequireLine(tracker.Next(program, {3u, 1213071u, first, 2400017u}), "", "a program's first pipeline");
    RequireLine(tracker.Next(program, {3u, 1214874u, second, 2400017u}),
        "pipeline 2 of program 0x10726b2800: 1214874 SPIR-V words (2400017 unfolded), the previous one 1213071 (2400017 unfolded); compiled variant 0000000000000003, as before; differs from the previous pipeline's module in 6 of 8 values: "
        "buffer[4].word3 0->0x14204 buffer[4].misalignment 0->0x2 image[4].mode 0->0x2c push-data-offset absent->0x10 store-pages 0x7->absent image-component[24] 0xc0->0; "
        "image[4] mode 0 (no mode list) -> 0x2c (no mode list)",
        "a second pipeline with other values");
    RequireLine(tracker.Next(program, {3u, 1214874u, second, 2400017u}),
        "pipeline 3 of program 0x10726b2800: 1214874 SPIR-V words (2400017 unfolded), the previous one 1214874 (2400017 unfolded); compiled variant 0000000000000003, as before; differs from the previous pipeline's module in 0 of 7 values:",
        "a third pipeline with the same values");
    RequireLine(tracker.Next(program, {9u, 1200000u, first, 2300000u}),
        "pipeline 4 of program 0x10726b2800: 1200000 SPIR-V words (2300000 unfolded), the previous one 1214874 (2400017 unfolded); compiled variant 0000000000000003 -> 0000000000000009; differs from the previous pipeline's module in 6 of 8 values: "
        "buffer[4].word3 0x14204->0 buffer[4].misalignment 0x2->0 image[4].mode 0x2c->0 push-data-offset 0x10->absent store-pages absent->0x7 image-component[24] 0->0xc0; "
        "image[4] mode 0x2c (no mode list) -> 0 (no mode list)",
        "a fourth pipeline of another compiled variant");
    RequireLine(tracker.Next(0x2000u, {3u, 1214874u, second, 2400017u}), "", "the first pipeline of another program");
}

void CheckModeNames() {
    using ShaderRecompiler::ImageResource;
    using ShaderRecompiler::IrBufferFormat;
    using ShaderRecompiler::IrTextureNumericClass;
    using ShaderRecompiler::RdnaImageDimension;
    using ShaderRecompiler::ResourceMaterializer;
    const auto name = [](const ImageResource& mode) { return ResourceMaterializer::RuntimeImageModeName(mode); };
    ImageResource plain;
    plain.numericClass = IrTextureNumericClass::Float;
    plain.dimension = RdnaImageDimension::Dim2D;
    RequireLine(name(plain), "float 2d", "a plain float 2D mode");
    auto every = plain;
    every.numericClass = IrTextureNumericClass::Uint;
    every.dimension = RdnaImageDimension::Dim2DArray;
    every.cube = true;
    every.conversionFormat = IrBufferFormat::Format10_11_11Float;
    every.packedFormat = IrBufferFormat::Format32UInt;
    every.depthBits = true;
    every.depthUnorm16 = true;
    every.srgbDecode = true;
    every.layerRows = true;
    every.emulatedCompare = ShaderRecompiler::EmulatedCompare::Enabled | ShaderRecompiler::EmulatedCompare::NativeOffsetUnsupported;
    every.constantSwizzle = true;
    RequireLine(name(every), "uint 2d_array conversion=43 packed=20 cube depth-bits d16 srgb layer-rows emulated-compare constant-swizzle", "a mode with every field set");
    auto compareFlags = plain;
    compareFlags.emulatedCompare = ShaderRecompiler::EmulatedCompare::NativeOffsetUnsupported | ShaderRecompiler::EmulatedCompare::RequiresSingleLevel;
    RequireLine(name(compareFlags), "float 2d", "a mode whose compare state has flags but not the emulated compare");
    const std::pair<RdnaImageDimension, const char*> dimensions[] = {
        {RdnaImageDimension::Unknown, "unknown"}, {RdnaImageDimension::Dim1D, "1d"}, {RdnaImageDimension::Dim1DArray, "1d_array"}, {RdnaImageDimension::Dim2D, "2d"},
        {RdnaImageDimension::Dim3D, "3d"}, {RdnaImageDimension::Dim2DArray, "2d_array"}, {RdnaImageDimension::Dim2DMsaa, "2d_msaa"}, {RdnaImageDimension::Dim2DMsaaArray, "2d_msaa_array"},
    };
    const std::pair<IrTextureNumericClass, const char*> classes[] = {
        {IrTextureNumericClass::Unsupported, "unsupported"}, {IrTextureNumericClass::Float, "float"}, {IrTextureNumericClass::Uint, "uint"}, {IrTextureNumericClass::Sint, "sint"},
    };
    for (const auto& [numeric, numericName] : classes) {
        for (const auto& [dimension, dimensionName] : dimensions) {
            auto mode = plain;
            mode.numericClass = numeric;
            mode.dimension = dimension;
            RequireLine(name(mode), std::string(numericName) + " " + dimensionName, std::string("the ") + numericName + " " + dimensionName + " mode");
        }
    }
    auto fmask = plain;
    fmask.numericClass = IrTextureNumericClass::Uint;
    fmask.conversionFormat = IrBufferFormat::Fmask8_S2_F1;
    RequireLine(name(fmask), "uint 2d conversion=156", "an FMASK expansion mode");

    ImageResource sampled;
    sampled.resourceClass = ShaderRecompiler::ImageResourceClass::Sampled;
    sampled.dimension = RdnaImageDimension::Dim2D;
    sampled.read = true;
    std::vector<std::string> names;
    for (const auto& mode : ResourceMaterializer::RuntimeImageModes(sampled)) names.push_back(name(mode));
    Require(!names.empty() && names.front() == "float 2d", "the first mode of a sampled 2D image is not \"float 2d\" but \"" + (names.empty() ? std::string() : names.front()) + "\"");
    for (const char* expected : {"uint 2d", "sint 2d", "uint 2d conversion=34", "uint 2d conversion=41", "uint 2d conversion=48", "float 2d depth-bits", "float 2d depth-bits d16", "float 2d constant-swizzle"}) {
        Require(std::ranges::count(names, std::string(expected)) == 1, std::string("the modes of a sampled 2D image do not name \"") + expected + "\" once");
    }
}

void CheckImageModes() {
    const std::uint64_t program = 0x7f001000u;
    const auto bound = [](std::uint32_t mode, std::uint32_t w) { return Constants{{Mode(2u), mode}, {Mode(2u, 1u), 4u}, {Mode(2u, 2u), 5u}, {Mode(2u, 3u), 6u}, {Mode(2u, 4u), w}, {S::BufferBase + 4u * S::BufferWords + 1u, 0u}}; };
    const Constants null{{Mode(2u), 0u}, {Mode(2u, 1u), 0u}, {Mode(2u, 2u), 0u}, {Mode(2u, 3u), 0u}, {Mode(2u, 4u), 0u}, {S::BufferBase + 4u * S::BufferWords + 1u, 0x14204u}};
    const Images converted{{2u, 26u, "uint 2d conversion=43", 3u, 41u, 12345u}};
    const Images plain{{2u, 26u, "float 2d", 3u, 41u, 12345u}};
    const Images signedMode{{2u, 26u, "sint 2d", 3u, 41u, 12345u}};
    Tracker tracker;
    RequireLine(tracker.Next(program, {5u, 1100000u, bound(0x18u, 1u), 1900000u, converted}), "", "the first pipeline of an image program");
    RequireLine(tracker.Next(program, {5u, 1101000u, null, 1900000u, plain}),
        "pipeline 2 of program 0x7f001000: 1101000 SPIR-V words (1900000 unfolded), the previous one 1100000 (1900000 unfolded); compiled variant 0000000000000005, as before; differs from the previous pipeline's module in 6 of 6 values: "
        "buffer[4].word3 0->0x14204 image[2].mode 0x18->0 image[2].x 0x4->0 image[2].y 0x5->0 image[2].z 0x6->0 image[2].w 0x1->0; "
        "image[2] mode 0x18 (uint 2d conversion=43) -> 0 (float 2d): 26 modes, 3 access sites, 41 mode bodies in 12345 unfolded words",
        "a bound image that became null");
    RequireLine(tracker.Next(program, {5u, 1100000u, bound(0x18u, 1u), 1900000u, converted}),
        "pipeline 3 of program 0x7f001000: 1100000 SPIR-V words (1900000 unfolded), the previous one 1101000 (1900000 unfolded); compiled variant 0000000000000005, as before; differs from the previous pipeline's module in 6 of 6 values: "
        "buffer[4].word3 0x14204->0 image[2].mode 0->0x18 image[2].x 0->0x4 image[2].y 0->0x5 image[2].z 0->0x6 image[2].w 0->0x1; "
        "image[2] mode 0 (float 2d) -> 0x18 (uint 2d conversion=43): 26 modes, 3 access sites, 41 mode bodies in 12345 unfolded words",
        "a null image that became bound");
    RequireLine(tracker.Next(program, {5u, 1100500u, bound(0x2cu, 1u), 1900000u, signedMode}),
        "pipeline 4 of program 0x7f001000: 1100500 SPIR-V words (1900000 unfolded), the previous one 1100000 (1900000 unfolded); compiled variant 0000000000000005, as before; differs from the previous pipeline's module in 1 of 6 values: "
        "image[2].mode 0x18->0x2c; image[2] mode 0x18 (uint 2d conversion=43) -> 0x2c (sint 2d): 26 modes, 3 access sites, 41 mode bodies in 12345 unfolded words",
        "a bound image in another mode");
    RequireLine(tracker.Next(program, {5u, 1100600u, bound(0x2cu, 7u), 1900000u, signedMode}),
        "pipeline 5 of program 0x7f001000: 1100600 SPIR-V words (1900000 unfolded), the previous one 1100500 (1900000 unfolded); compiled variant 0000000000000005, as before; differs from the previous pipeline's module in 1 of 6 values: "
        "image[2].w 0x1->0x7; image[2] mode 0x2c (sint 2d) -> 0x2c (sint 2d): 26 modes, 3 access sites, 41 mode bodies in 12345 unfolded words",
        "a bound image whose selectors changed in the same mode");
    const Images otherVariant{{2u, 24u, "float 2d", 2u, 30u, 9000u}};
    RequireLine(tracker.Next(program, {6u, 1000000u, null, 1500000u, otherVariant}),
        "pipeline 6 of program 0x7f001000: 1000000 SPIR-V words (1500000 unfolded), the previous one 1100600 (1900000 unfolded); compiled variant 0000000000000005 -> 0000000000000006; differs from the previous pipeline's module in 6 of 6 values: "
        "buffer[4].word3 0->0x14204 image[2].mode 0x2c->0 image[2].x 0x4->0 image[2].y 0x5->0 image[2].z 0x6->0 image[2].w 0x7->0; "
        "image[2] mode 0x2c (sint 2d) -> 0 (float 2d): 26->24 modes, 3->2 access sites, 41->30 mode bodies in 12345->9000 unfolded words",
        "an image of another compiled variant");
    const Constants lost{{Mode(3u), 1u}, {S::BufferBase + 4u * S::BufferWords + 1u, 0x14204u}};
    const Images single{{3u, 1u, "uint 2d", 0u, 0u, 0u}};
    RequireLine(tracker.Next(program, {7u, 1000100u, lost, 1500100u, single}),
        "pipeline 7 of program 0x7f001000: 1000100 SPIR-V words (1500100 unfolded), the previous one 1000000 (1500000 unfolded); compiled variant 0000000000000006 -> 0000000000000007; differs from the previous pipeline's module in 6 of 7 values: "
        "image[2].mode 0->absent image[2].x 0->absent image[2].y 0->absent image[2].z 0->absent image[2].w 0->absent image[3].mode absent->0x1; "
        "image[2] mode 0 (float 2d) -> absent (no mode list): 24 modes, 2 access sites, 30 mode bodies in 9000 unfolded words; "
        "image[3] mode absent (no mode list) -> 0x1 (uint 2d): 1 mode, 0 access sites, 0 mode bodies in 0 unfolded words",
        "images that only one module has");
    const Constants defaulted{{Mode(3u, 1u), 4u}, {S::BufferBase + 4u * S::BufferWords + 1u, 0x14204u}};
    const Images defaultedImages{{3u, 1u, "float 2d", 0u, 0u, 0u}};
    RequireLine(tracker.Next(program, {7u, 1000200u, defaulted, 1500100u, defaultedImages}),
        "pipeline 8 of program 0x7f001000: 1000200 SPIR-V words (1500100 unfolded), the previous one 1000100 (1500100 unfolded); compiled variant 0000000000000007, as before; differs from the previous pipeline's module in 2 of 3 values: "
        "image[3].mode 0x1->absent image[3].x absent->0x4; image[3] mode 0x1 (uint 2d) -> absent (float 2d): 1 mode, 0 access sites, 0 mode bodies in 0 unfolded words",
        "an image whose mode is left at its default");
}

void CheckImageCap() {
    Tracker tracker;
    Constants first;
    Constants second;
    Images images;
    for (std::uint32_t image = 0; image < 20u; ++image) {
        first.push_back({Mode(image), 0u});
        second.push_back({Mode(image), 1u});
        images.push_back({image, 2u, "float 2d", 1u, 2u, 10u});
    }
    static_cast<void>(tracker.Next(1u, {1u, 100u, first, 200u, images}));
    const auto line = tracker.Next(1u, {1u, 100u, second, 200u, images});
    Require(Count(line, "; image[") == Tracker::NamedImages && Tracker::NamedImages == 16u, "20 changed images were not described 16 times: " + line);
    Require(line.find("; image[15] mode 0 (float 2d) -> 0x1 (float 2d): ") != std::string::npos && line.find("; image[16] mode") == std::string::npos && line.ends_with(" unfolded words; ..."), "20 changed images did not describe the first 16 and mark the rest: " + line);
    Constants sixteen(second.begin(), second.begin() + 16);
    Constants sixteenBack(first.begin(), first.begin() + 16);
    static_cast<void>(tracker.Next(2u, {1u, 100u, sixteenBack, 200u, images}));
    const auto exact = tracker.Next(2u, {1u, 100u, sixteen, 200u, images});
    Require(Count(exact, "; image[") == 16u && !exact.ends_with("; ..."), "16 changed images were not all described: " + exact);
}

void CheckNamedValuesCap() {
    Tracker tracker;
    Constants first;
    Constants exact;
    Constants over;
    for (std::uint32_t buffer = 0; buffer < 60u; ++buffer) {
        first.push_back({buffer * S::BufferWords, 0u});
        exact.push_back({buffer * S::BufferWords, buffer < Tracker::NamedValues ? 1u : 0u});
        over.push_back({buffer * S::BufferWords, 2u});
    }
    static_cast<void>(tracker.Next(1u, {1u, 100u, first}));
    const auto atCap = tracker.Next(1u, {1u, 100u, exact});
    Require(atCap.find("in 48 of 60 values:") != std::string::npos, "48 differing values were counted as: " + atCap);
    Require(Count(atCap, "->") == Tracker::NamedValues && atCap.find("...") == std::string::npos && atCap.ends_with(" buffer[47].word1 0->0x1"), "48 differing values were not all named: " + atCap);
    const auto overCap = tracker.Next(1u, {1u, 100u, over});
    Require(overCap.find("in 60 of 60 values:") != std::string::npos, "60 differing values were counted as: " + overCap);
    Require(Count(overCap, "->") == Tracker::NamedValues && overCap.ends_with(" buffer[47].word1 0x1->0x2 ..."), "60 differing values did not name the first 48 and mark the rest: " + overCap);
}

void CheckLineCaps() {
    Tracker tracker;
    const Constants constants{{S::BufferBase, 1u}};
    std::uint32_t lines = 0;
    for (std::uint32_t pipeline = 0; pipeline < 20u; ++pipeline) lines += tracker.Next(7u, {1u, 100u, constants}).empty() ? 0u : 1u;
    Require(lines == Tracker::LinesPerProgram && Tracker::LinesPerProgram == 8u, std::to_string(lines) + " lines were printed for one program, expected 8");
    Require(tracker.Next(8u, {1u, 100u, constants}).empty(), "the first pipeline of a second program printed a line");
    Require(tracker.Next(8u, {1u, 100u, constants}).starts_with("pipeline 2 of program 0x8:"), "a program at its line cap silenced another program");

    Tracker run;
    std::uint64_t printed = 0;
    for (std::uint64_t program = 1; program <= 400u; ++program) {
        for (std::uint32_t pipeline = 0; pipeline < 6u; ++pipeline) printed += run.Next(program, {1u, 100u, constants}).empty() ? 0u : 1u;
    }
    Require(printed == Tracker::LinesPerRun && Tracker::LinesPerRun == 1500u, std::to_string(printed) + " lines were printed in one run, expected 1500");
}

void CheckSmallModules() {
    const std::uint64_t program = 0x4000u;
    const Constants one{{S::BufferBase, 1u}};
    const Constants two{{S::BufferBase, 2u}};
    const Constants three{{S::BufferBase, 3u}};
    Tracker grow;
    RequireLine(grow.Next(program, {1u, 90000u, one, 150000u}, 100000u), "", "a first pipeline under the size");
    RequireLine(grow.Next(program, {1u, 100000u, two, 150000u}, 100000u), "", "a second pipeline at the size");
    RequireLine(grow.Next(program, {1u, 110000u, three, 150000u}, 100000u),
        "pipeline 3 of program 0x4000: 110000 SPIR-V words (150000 unfolded), the previous one 100000 (150000 unfolded); compiled variant 0000000000000001, as before; differs from the previous pipeline's module in 1 of 1 values: buffer[0].word1 0x2->0x3",
        "a pipeline over the size after two under it");
    Tracker dip;
    RequireLine(dip.Next(program, {1u, 110000u, one, 150000u}, 100000u), "", "a first pipeline over the size");
    RequireLine(dip.Next(program, {1u, 90000u, two, 150000u}, 100000u), "", "a second pipeline under the size");
    RequireLine(dip.Next(program, {1u, 110000u, three, 150000u}, 100000u),
        "pipeline 3 of program 0x4000: 110000 SPIR-V words (150000 unfolded), the previous one 90000 (150000 unfolded); compiled variant 0000000000000001, as before; differs from the previous pipeline's module in 1 of 1 values: buffer[0].word1 0x2->0x3",
        "a pipeline over the size after one under it");

    Tracker program7;
    std::uint32_t lines = 0;
    for (std::uint32_t pipeline = 0; pipeline < 20u; ++pipeline) lines += program7.Next(7u, {1u, 50u, one}, 100u).empty() ? 0u : 1u;
    Require(lines == 0u, std::to_string(lines) + " lines were printed for pipelines under the size");
    for (std::uint32_t pipeline = 0; pipeline < 20u; ++pipeline) lines += program7.Next(7u, {1u, 200u, one}, 100u).empty() ? 0u : 1u;
    Require(lines == Tracker::LinesPerProgram, std::to_string(lines) + " lines were printed for one program after 20 pipelines under the size, expected 8");

    Tracker run;
    std::uint64_t printed = 0;
    for (std::uint64_t id = 1; id <= 400u; ++id) {
        for (std::uint32_t pipeline = 0; pipeline < 6u; ++pipeline) printed += run.Next(id, {1u, 50u, one}, 100u).empty() ? 0u : 1u;
    }
    Require(printed == 0u, std::to_string(printed) + " lines were printed in one run for pipelines under the size");
    for (std::uint64_t id = 1; id <= 400u; ++id) {
        for (std::uint32_t pipeline = 0; pipeline < 6u; ++pipeline) printed += run.Next(id, {1u, 200u, one}, 100u).empty() ? 0u : 1u;
    }
    Require(printed == Tracker::LinesPerRun, std::to_string(printed) + " lines were printed in one run after 2400 pipelines under the size, expected 1500");
}

void CheckTrackedPrograms() {
    Tracker tracker;
    const Constants constants{{S::BufferBase, 1u}};
    for (std::uint64_t program = 1; program <= Tracker::TrackedPrograms; ++program) static_cast<void>(tracker.Next(program, {1u, 100u, constants}));
    Require(tracker.Next(5u, {1u, 100u, constants}).starts_with("pipeline 2 of program 0x5:"), "a tracked program was forgotten before the table was full");
    Require(tracker.Next(Tracker::TrackedPrograms + 1u, {1u, 100u, constants}).empty(), "a new program printed a line");
    Require(tracker.Next(6u, {1u, 100u, constants}).empty(), "a program kept its previous pipeline after the full table was cleared");
    Require(tracker.Next(6u, {1u, 100u, constants}).starts_with("pipeline 2 of program 0x6:"), "a program was not tracked again after the table was cleared");
}

}

int main() {
    try {
        CheckMinimumWords();
        CheckPipelineLines();
        CheckModeNames();
        CheckImageModes();
        CheckImageCap();
        CheckNamedValuesCap();
        CheckLineCaps();
        CheckSmallModules();
        CheckTrackedPrograms();
        std::puts("pipeline variant trace tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
