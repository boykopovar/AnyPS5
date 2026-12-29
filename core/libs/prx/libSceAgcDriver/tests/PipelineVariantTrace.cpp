#include "prx/libSceAgcDriver/Execution/include/PipelineVariantTrace.hpp"
#include "Optimization/ResourceMaterializer.hpp"
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#ifndef _WIN32
#include <sys/stat.h>
#endif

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
    every.byTexelBytes = 2u;
    RequireLine(name(every), "uint 2d_array conversion=43 packed=20 cube depth-bits d16 srgb layer-rows emulated-compare constant-swizzle texel-bytes=2", "a mode with every field set");
    auto compareFlags = plain;
    compareFlags.emulatedCompare = ShaderRecompiler::EmulatedCompare::NativeOffsetUnsupported | ShaderRecompiler::EmulatedCompare::ConvertedSampleRequiresSingleLevel;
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

    const auto distinctNames = [&](const ImageResource& image, const std::string& what) {
        const auto modes = ResourceMaterializer::RuntimeImageModes(image);
        for (std::size_t i = 0; i < modes.size(); ++i) {
            for (std::size_t j = i + 1; j < modes.size(); ++j) {
                Require(modes[i] == modes[j] || name(modes[i]) != name(modes[j]), what + ": modes " + std::to_string(i) + " and " + std::to_string(j) + " differ but are both named \"" + name(modes[i]) + "\"");
            }
        }
        std::vector<std::string> modeNames;
        for (const auto& mode : modes) modeNames.push_back(name(mode));
        return modeNames;
    };
    static_cast<void>(distinctNames(sampled, "a sampled 2D image"));
    ImageResource narrow;
    narrow.resourceClass = ShaderRecompiler::ImageResourceClass::Storage;
    narrow.dimension = RdnaImageDimension::Dim2D;
    narrow.written = true;
    narrow.byElements = 2u;
    narrow.byComponents = 1u;
    const auto pairNames = distinctNames(narrow, "a 2D storage image written two elements at a time");
    for (const char* expected : {"uint 2d texel-bytes=1", "uint 2d texel-bytes=2"}) {
        Require(std::ranges::count(pairNames, std::string(expected)) == 1, std::string("the modes of a 2D storage image written two elements at a time do not name \"") + expected + "\" once");
    }
    auto quad = narrow;
    quad.byElements = 4u;
    const auto quadNames = distinctNames(quad, "a 2D storage image written four elements at a time");
    Require(std::ranges::count(quadNames, std::string("uint 2d texel-bytes=1")) == 1, "the modes of a 2D storage image written four elements at a time do not name \"uint 2d texel-bytes=1\" once");
    Require(std::ranges::none_of(quadNames, [](const std::string& mode) { return mode.find("texel-bytes=2") != std::string::npos; }), "a 2D storage image written four elements at a time has a mode of two-byte texels");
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

void CheckRawDescriptors() {
    using Descriptors = std::vector<ShaderRecompiler::SpecializationTraceDescriptor>;
    const std::uint64_t program = 0x7f002000u;
    const auto bound = Constants{{Mode(2u), 0x18u}, {S::BufferBase + 4u * S::BufferWords + 1u, 0x14204u}};
    const auto null = Constants{{Mode(2u), 0u}, {S::BufferBase + 4u * S::BufferWords + 1u, 0u}};
    const auto halfNull = Constants{{Mode(2u), 0x18u}, {S::BufferBase + 4u * S::BufferWords + 1u, 0u}};
    const Images converted{{2u, 26u, "uint 2d conversion=43", 3u, 41u, 12345u}};
    const Images plain{{2u, 26u, "float 2d", 3u, 41u, 12345u}};
    const ShaderRecompiler::SpecializationTraceDescriptor output{false, 0u, false, 4u, {0x00ab0000u, 0x00000012u, 0x00000400u, 0x31016facu}};
    const ShaderRecompiler::SpecializationTraceDescriptor boundBuffer{false, 4u, false, 4u, {0x12345600u, 0x00000010u, 0x00000040u, 0x00014204u}};
    const ShaderRecompiler::SpecializationTraceDescriptor templateBuffer{false, 4u, true, 4u, {0x00000000u, 0x00080000u, 0x00000000u, 0x00014204u}};
    const ShaderRecompiler::SpecializationTraceDescriptor zeroBuffer{false, 4u, true, 4u, {}};
    const ShaderRecompiler::SpecializationTraceDescriptor boundImage{true, 2u, false, 8u, {0x00abcd00u, 0x01400012u, 0x00000007u, 0x90000facu, 0u, 0u, 0u, 0u}};
    const ShaderRecompiler::SpecializationTraceDescriptor templateImage{true, 2u, true, 8u, {0x00000000u, 0x01400000u, 0x00000007u, 0x90000facu, 0u, 0u, 0u, 0u}};
    const ShaderRecompiler::SpecializationTraceDescriptor zeroImage{true, 2u, true, 8u, {}};
    const Descriptors boundSlots{output, boundBuffer, boundImage};
    const Descriptors templateSlots{output, templateBuffer, templateImage};
    const Descriptors zeroSlots{output, zeroBuffer, zeroImage};
    const Descriptors zeroBufferSlots{output, zeroBuffer, boundImage};
    const std::string boundBufferWords = " 12345600 00000010 00000040 00014204 (bound)";
    const std::string templateBufferWords = " 00000000 00080000 00000000 00014204 (null)";
    const std::string zeroBufferWords = " 00000000 00000000 00000000 00000000 (null)";
    const std::string boundImageWords = " 00abcd00 01400012 00000007 90000fac 00000000 00000000 00000000 00000000 (bound)";
    const std::string templateImageWords = " 00000000 01400000 00000007 90000fac 00000000 00000000 00000000 00000000 (null)";
    const std::string zeroImageWords = " 00000000 00000000 00000000 00000000 00000000 00000000 00000000 00000000 (null)";
    Tracker tracker;
    RequireLine(tracker.Next(program, {5u, 1100000u, bound, 1900000u, converted, {}, boundSlots}), "", "the first pipeline of a program with descriptors");
    RequireLine(tracker.Next(program, {5u, 1101000u, null, 1900000u, plain, {}, templateSlots}),
        "pipeline 2 of program 0x7f002000: 1101000 SPIR-V words (1900000 unfolded), the previous one 1100000 (1900000 unfolded); compiled variant 0000000000000005, as before; differs from the previous pipeline's module in 2 of 2 values: "
        "buffer[4].word3 0x14204->0 image[2].mode 0x18->0; image[2] mode 0x18 (uint 2d conversion=43) -> 0 (float 2d): 26 modes, 3 access sites, 41 mode bodies in 12345 unfolded words; "
        "buffer[4] raw" + boundBufferWords + " ->" + templateBufferWords + "; image[2] raw" + boundImageWords + " ->" + templateImageWords,
        "a bound V# and T# that became null templates");
    RequireLine(tracker.Next(program, {5u, 1100000u, bound, 1900000u, converted, {}, boundSlots}),
        "pipeline 3 of program 0x7f002000: 1100000 SPIR-V words (1900000 unfolded), the previous one 1101000 (1900000 unfolded); compiled variant 0000000000000005, as before; differs from the previous pipeline's module in 2 of 2 values: "
        "buffer[4].word3 0->0x14204 image[2].mode 0->0x18; image[2] mode 0 (float 2d) -> 0x18 (uint 2d conversion=43): 26 modes, 3 access sites, 41 mode bodies in 12345 unfolded words; "
        "buffer[4] raw" + templateBufferWords + " ->" + boundBufferWords + "; image[2] raw" + templateImageWords + " ->" + boundImageWords,
        "a null template V# and T# that became bound");
    RequireLine(tracker.Next(program, {5u, 1100500u, halfNull, 1900000u, converted, {}, zeroBufferSlots}),
        "pipeline 4 of program 0x7f002000: 1100500 SPIR-V words (1900000 unfolded), the previous one 1100000 (1900000 unfolded); compiled variant 0000000000000005, as before; differs from the previous pipeline's module in 1 of 2 values: "
        "buffer[4].word3 0x14204->0; buffer[4] raw" + boundBufferWords + " ->" + zeroBufferWords,
        "a bound V# that became all zero beside a T# that stayed bound");
    RequireLine(tracker.Next(program, {5u, 1101000u, null, 1900000u, plain, {}, zeroSlots}),
        "pipeline 5 of program 0x7f002000: 1101000 SPIR-V words (1900000 unfolded), the previous one 1100500 (1900000 unfolded); compiled variant 0000000000000005, as before; differs from the previous pipeline's module in 1 of 2 values: "
        "image[2].mode 0x18->0; image[2] mode 0x18 (uint 2d conversion=43) -> 0 (float 2d): 26 modes, 3 access sites, 41 mode bodies in 12345 unfolded words; image[2] raw" + boundImageWords + " ->" + zeroImageWords,
        "a bound T# that became all zero beside a V# that stayed null");
    const auto again = tracker.Next(program, {5u, 1101000u, null, 1900000u, plain, {}, templateSlots});
    Require(again.starts_with("pipeline 6 of program 0x7f002000: ") && again.find(" raw ") == std::string::npos, "null slots that stayed null printed raw words: " + again);
    const auto untraced = tracker.Next(program, {5u, 1100000u, bound, 1900000u, converted});
    Require(untraced.starts_with("pipeline 7 of program 0x7f002000: ") && untraced.find(" raw ") == std::string::npos, "a module without descriptors printed raw words: " + untraced);

    Tracker cap;
    Descriptors present;
    Descriptors absent;
    for (std::uint32_t slot = 0; slot < 20u; ++slot) {
        present.push_back({false, slot, false, 4u, {slot, 0u, 4u, 0x14204u}});
        absent.push_back({false, slot, true, 4u, {0u, 0u, 0u, 0x14204u}});
    }
    static_cast<void>(cap.Next(1u, {1u, 100u, bound, 200u, {}, {}, present}));
    const auto line = cap.Next(1u, {1u, 100u, null, 200u, {}, {}, absent});
    Require(Count(line, " raw ") == Tracker::NamedDescriptors && Tracker::NamedDescriptors == 16u, "20 slots that became null did not print raw words 16 times: " + line);
    Require(line.find("; buffer[15] raw 0000000f 00000000 00000004 00014204 (bound) -> 00000000 00000000 00000000 00014204 (null); ...") != std::string::npos && line.ends_with("; ...") && line.find("buffer[16] raw") == std::string::npos, "20 slots that became null did not print the first 16 and mark the rest: " + line);
}

std::filesystem::path BootFilePath(const std::string& name) {
    return std::filesystem::temp_directory_path() / ("aps5-pipeline-variant-trace-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" + name + ".txt");
}

class TemporaryFile {
public:
    explicit TemporaryFile(std::filesystem::path file) : path(std::move(file)) {}
    TemporaryFile(const TemporaryFile&) = delete;
    TemporaryFile& operator=(const TemporaryFile&) = delete;
    ~TemporaryFile() {
        std::error_code error;
        std::filesystem::remove(path, error);
        std::filesystem::remove(std::filesystem::path(path).concat(".lock"), error);
        std::filesystem::remove_all(std::filesystem::path(path).concat(".tmp"), error);
        for (std::uint32_t attempt = 0; attempt < Tracker::TemporaryAttempts; ++attempt) std::filesystem::remove_all(Tracker::TemporaryPath(path, attempt), error);
    }

    const std::filesystem::path path;
};

void WriteFile(const std::filesystem::path& path, const std::string& content) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output << content;
    Require(output.good(), "cannot write " + path.string());
}

std::string ReadFile(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

std::string Only(const std::vector<std::string>& lines, const std::string& what) {
    Require(lines.size() == 1u, what + " printed " + std::to_string(lines.size()) + " lines, expected 1");
    return lines.front();
}

void CheckBootFile() {
    const TemporaryFile file(BootFilePath("boots"));
    const auto& path = file.path;
    const auto name = "the boot file " + path.string();
    const std::uint64_t sampled = 0x5000a000u;
    const std::uint64_t same = 0x2000u;
    const auto sampledConstants = [](std::uint32_t w, std::uint32_t mode = 0x18u) { return Constants{{Mode(2u, 4u), w}, {Mode(2u), mode}, {Mode(2u, 1u), 4u}, {Mode(2u, 2u), 5u}, {Mode(2u, 3u), 6u}, {S::BufferBase + 1u, 0x14204u}}; };
    const Images images{{2u, 26u, "uint 2d conversion=43", 3u, 41u, 12345u}};
    const Constants other{{S::BufferBase + 4u * S::BufferWords + 1u, 0x5204u}, {S::StorePages, 7u}};
    const ShaderRecompiler::SpirvContentHash seven{0x7au, 0x7bu};
    const ShaderRecompiler::SpirvContentHash one{0x1au, 0x1bu};
    const ShaderRecompiler::SpirvContentHash otherSpirv{0x2au, 0x2bu};
    {
        Tracker first;
        RequireLine(first.OpenBootFile(path), name + " does not exist: nothing to compare this boot with; this boot's modules are recorded in it", "a missing boot file");
#ifndef _WIN32
        Require(std::filesystem::status(path).permissions() == (std::filesystem::perms::owner_read | std::filesystem::perms::owner_write), "another user can open the boot file");
#endif
        Require(first.NextBoot(sampled, {1u, 1500000u, sampledConstants(7u), 1900000u, images, seven}).empty(), "the first boot printed a line for a program");
        Require(first.NextBoot(same, {2u, 120000u, other, 130000u, {}, otherSpirv}).empty() && first.NextBoot(same, {2u, 120000u, other, 130000u, {}, otherSpirv}).empty(), "the first boot printed a line for a repeated module");
        Require(first.NextBoot(0x3000u, {3u, 50u, other, 60u, {}, otherSpirv}, 100u).empty(), "a module under the size printed a line");
    }
    {
        Tracker second;
        RequireLine(second.OpenBootFile(path), name + " holds 2 modules of 2 programs from the previous boot; this boot's modules are recorded in it", "a boot file of two modules");
        RequireLine(Only(second.NextBoot(sampled, {1u, 1500144u, sampledConstants(1u), 1900000u, images, one}), "a module whose image W selector differs from the previous boot's"),
            "program 0x5000a000 against the previous boot: 1500144 SPIR-V words (1900000 unfolded), the nearest module of 1 in the previous boot 1500000 (1900000 unfolded, other SPIR-V); differs from the previous boot's module in 1 of 6 values: "
            "image[2].w 0x7->0x1; image[2] mode 0x18 (uint 2d conversion=43) -> 0x18 (uint 2d conversion=43): 26 modes, 3 access sites, 41 mode bodies in 12345 unfolded words",
            "a module whose image W selector differs from the previous boot's");
        Require(second.NextBoot(same, {2u, 120000u, other, 130000u, {}, otherSpirv}).empty(), "a module the previous boot also built printed a line");
        RequireLine(Only(second.NextBoot(same, {2u, 120000u, other, 130000u, {}, one}), "a module with the previous boot's values and other SPIR-V"),
            "program 0x2000 against the previous boot: 120000 SPIR-V words (130000 unfolded), the nearest module of 1 in the previous boot 120000 (130000 unfolded, other SPIR-V); differs from the previous boot's module in 0 of 2 values:",
            "a module with the previous boot's values and other SPIR-V");
        Require(second.NextBoot(sampled, {1u, 1500144u, sampledConstants(1u), 1900000u, images, one}).empty(), "the same module twice in one boot printed a second line");
        Require(second.NextBoot(0x4000u, {4u, 150000u, other, 160000u, {}, otherSpirv}).empty(), "a program the previous boot did not build printed a line");
        Require(second.NextBoot(sampled, {1u, 1500000u, sampledConstants(7u), 1900000u, images, seven}).empty(), "the previous boot's module printed a line");
    }
    {
        Tracker third;
        RequireLine(third.OpenBootFile(path), name + " holds 5 modules of 3 programs from the previous boot; this boot's modules are recorded in it", "the second boot's file");
        const auto line = Only(third.NextBoot(sampled, {1u, 1500000u, sampledConstants(7u, 0x2cu), 1900000u, images, seven}), "a module nearer to the second of two modules");
        Require(line.find(", the nearest module of 2 in the previous boot 1500000 (1900000 unfolded, the same SPIR-V); differs from the previous boot's module in 1 of 6 values: image[2].mode 0x18->0x2c; image[2] mode 0x18 (uint 2d conversion=43) -> 0x2c (uint 2d conversion=43): ") != std::string::npos, "the nearest of two modules was not the one with fewer differing values: " + line);
    }
    const std::string header = std::string(Tracker::BootFileHeader) + "\n";
    const std::string record = "5000a000 1500000 1900000 7a,7b 2 40a=18 40e=7 1 2,26,3,41,12345,uint+2d\n";
    const auto openUntouched = [&](const std::string& content, const std::string& expected, const std::string& what) {
        WriteFile(path, content);
        Tracker tracker;
        RequireLine(tracker.OpenBootFile(path), name + expected, what);
        Require(tracker.NextBoot(sampled, {1u, 1500144u, sampledConstants(1u), 1900000u, images, one}).empty(), what + ": a module printed a line");
        Require(ReadFile(path) == content, what + ": the file was changed");
    };
    openUntouched("not a list\n", " is not a list of specialization variants: it is left as it is, nothing is compared and this boot's modules are not recorded", "a file of another kind");
    openUntouched(std::string(Tracker::BootFileHeader) + "\r\n" + record, " is not a list of specialization variants: it is left as it is, nothing is compared and this boot's modules are not recorded", "a list with Windows line ends");
    WriteFile(path, header + record + "5000a000 1500000 x 7a,7b 0 0\n" + record);
    {
        Tracker corrupt;
        RequireLine(corrupt.OpenBootFile(path), name + " has a record it cannot read (line 3): nothing to compare this boot with; this boot's modules are recorded in it", "a file with a bad record");
        Require(corrupt.NextBoot(sampled, {1u, 1500144u, sampledConstants(1u), 1900000u, images, one}).empty(), "a module was compared with a file that has a bad record");
        Require(ReadFile(path) == header + "5000a000 1500144 1900000 1a,1b 6 1=14204 40a=18 40b=4 40c=5 40d=6 40e=1 1 2,26,3,41,12345,uint+2d+conversion=43\n", "the boot after a bad record did not start the file again with its module: " + ReadFile(path));
    }
    WriteFile(path, "");
    {
        Tracker empty;
        RequireLine(empty.OpenBootFile(path), name + " is empty: nothing to compare this boot with; this boot's modules are recorded in it", "an empty file");
    }
    for (const auto& [cut, what] : {std::pair{std::string("5000a000 17"), "a file whose last record was cut off"}, std::pair{record.substr(0, record.size() - 1u), "a file whose last record lost its line end"}}) {
        WriteFile(path, header + record + cut);
        Tracker unfinished;
        RequireLine(unfinished.OpenBootFile(path), name + " holds 1 module of 1 program from the previous boot and an unfinished last record, which is left out; this boot's modules are recorded in it", what);
        const auto line = Only(unfinished.NextBoot(sampled, {1u, 1500144u, Constants{{Mode(2u), 0x18u}, {Mode(2u, 4u), 1u}}, 1900000u, images, seven}), what);
        Require(line.ends_with("(1900000 unfolded, the same SPIR-V); differs from the previous boot's module in 1 of 2 values: image[2].w 0x7->0x1; image[2] mode 0x18 (uint 2d) -> 0x18 (uint 2d conversion=43): 26 modes, 3 access sites, 41 mode bodies in 12345 unfolded words"), std::string(what) + ": a module against the written record printed: " + line);
    }
    const auto unwritable = std::filesystem::temp_directory_path() / ("aps5-pipeline-variant-trace-missing-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())) / "boots.txt";
    {
        Tracker readOnly;
        RequireLine(readOnly.OpenBootFile(unwritable), "the boot file " + unwritable.string() + " does not exist: nothing to compare this boot with; it cannot be written, so this boot's modules are not recorded", "a boot file in a missing folder");
        Require(readOnly.NextBoot(sampled, {1u, 1500144u, sampledConstants(1u), 1900000u, images, one}).empty(), "a module printed a line without a file");
    }
    std::filesystem::remove(path);
    const auto limit = header.size() + record.size() + 10u;
    {
        Tracker limited;
        static_cast<void>(limited.OpenBootFile(path, limit));
        Require(limited.NextBoot(sampled, {1u, 1500000u, Constants{{Mode(2u), 0x18u}, {Mode(2u, 4u), 7u}}, 1900000u, Images{{2u, 26u, "uint 2d", 3u, 41u, 12345u}}, seven}).empty(), "a record under the limit printed a line");
        Require(ReadFile(path) == header + record, "the record under the limit was not written as expected: " + ReadFile(path));
        RequireLine(Only(limited.NextBoot(sampled, {1u, 1500144u, sampledConstants(1u), 1900000u, images, one}), "a record over the limit"), "the boot file reached its limit of " + std::to_string(limit) + " bytes: this boot's later modules are not recorded", "a record over the limit");
        Require(limited.NextBoot(same, {2u, 120000u, other, 130000u, {}, otherSpirv}).empty(), "a record after the limit printed a line");
    }
    {
        Tracker reread;
        RequireLine(reread.OpenBootFile(path), name + " holds 1 module of 1 program from the previous boot; this boot's modules are recorded in it", "a file that reached its limit");
        std::uint32_t lines = 0;
        for (std::uint32_t w = 10; w < 30u; ++w) lines += static_cast<std::uint32_t>(reread.NextBoot(sampled, {1u, 1500144u, sampledConstants(w), 1900000u, images, one}).size());
        Require(lines == Tracker::LinesPerProgram, std::to_string(lines) + " lines were printed for one program against the previous boot, expected 8");
    }
    const auto content = ReadFile(path);
    Require(content.starts_with(header) && Count(content, "\n") == 21u, "the last boot did not write its header and its 20 records, one per line");
    std::string oversized = header;
    while (oversized.size() < (std::size_t{3} << 16u)) oversized += record;
    const auto bound = std::size_t{1} << 16u;
    WriteFile(path, oversized);
    {
        Tracker big;
        RequireLine(big.OpenBootFile(path, bound), name + " holds more than " + std::to_string(bound) + " bytes, more than a boot writes: it is left as it is, nothing is compared and this boot's modules are not recorded", "a file over the limit");
        Require(big.NextBoot(sampled, {1u, 1500144u, sampledConstants(1u), 1900000u, images, one}).empty(), "a module printed a line against a file over the limit");
        Require(ReadFile(path) == oversized, "a file over the limit was changed");
    }
    const std::string special = " is not a regular file: it is left as it is, nothing is compared and this boot's modules are not recorded";
#ifndef _WIN32
    {
        Tracker endless;
        RequireLine(endless.OpenBootFile("/dev/zero"), "the boot file /dev/zero" + special, "an endless device");
    }
    {
        const TemporaryFile fifo(BootFilePath("fifo"));
        Require(::mkfifo(fifo.path.c_str(), 0600) == 0, "cannot make a FIFO");
        Tracker pipe;
        RequireLine(pipe.OpenBootFile(fifo.path), "the boot file " + fifo.path.string() + special, "a FIFO with no writer");
        Require(std::filesystem::is_fifo(fifo.path), "a FIFO was replaced");
    }
#endif
    {
        const TemporaryFile folder(BootFilePath("folder"));
        std::error_code error;
        Require(std::filesystem::create_directory(folder.path, error) && !error, "cannot make a folder in the boot file's place");
        Tracker directory;
        RequireLine(directory.OpenBootFile(folder.path), "the boot file " + folder.path.string() + special, "a folder");
        Require(std::filesystem::is_directory(folder.path), "a folder in the boot file's place was replaced");
    }
    WriteFile(path, header + record);
    {
        Tracker failing;
        RequireLine(failing.OpenBootFile(path), name + " holds 1 module of 1 program from the previous boot; this boot's modules are recorded in it", "the file before a failed write");
        Require(failing.NextBoot(sampled, {1u, 1500000u, Constants{{Mode(2u), 0x18u}, {Mode(2u, 4u), 7u}}, 1900000u, Images{{2u, 26u, "uint 2d", 3u, 41u, 12345u}}, seven}).empty(), "the previous boot's module printed a line");
        failing.SetBootFileFailureForTest();
        const auto lines = failing.NextBoot(sampled, {1u, 1500144u, Constants{{Mode(2u), 0x18u}, {Mode(2u, 4u), 1u}}, 1900000u, images, seven});
        Require(lines.size() == 2u, std::to_string(lines.size()) + " lines for a module whose record could not be written, expected the failure and the comparison");
        RequireLine(lines[0], "the boot file could not be written: this boot's later modules are not recorded", "a record the file could not take");
        Require(lines[1].find("differs from the previous boot's module in 1 of 2 values: image[2].w 0x7->0x1;") != std::string::npos, "the comparison after a failed write did not name image[2].w: " + lines[1]);
        const auto next = Only(failing.NextBoot(sampled, {1u, 1500144u, Constants{{Mode(2u), 0x18u}, {Mode(2u, 4u), 3u}}, 1900000u, images, seven}), "a module after a failed write");
        Require(next.find("image[2].w 0x7->0x3;") != std::string::npos, "the module after a failed write was not compared: " + next);
        Require(ReadFile(path) == header + record, "the file after a failed write does not hold the records written before it: " + ReadFile(path));
    }
}

void CheckBootLock() {
    const TemporaryFile file(BootFilePath("lock"));
    const auto& path = file.path;
    const auto name = "the boot file " + path.string();
    const std::uint64_t program = 0x5000a000u;
    const Images images{{2u, 26u, "uint 2d", 3u, 41u, 12345u}};
    const auto constants = [](std::uint32_t w) { return Constants{{Mode(2u), 0x18u}, {Mode(2u, 4u), w}}; };
    const ShaderRecompiler::SpirvContentHash seven{0x7au, 0x7bu};
    const ShaderRecompiler::SpirvContentHash one{0x1au, 0x1bu};
    const std::string recorded = "; this boot's modules are recorded in it";
    const std::string busy = "; another boot is recording in it, so this boot's modules are not recorded";
    const std::string unwritable = "; it cannot be written, so this boot's modules are not recorded";
    const std::string header = std::string(Tracker::BootFileHeader) + "\n";
    const std::string differs = "differs from the previous boot's module in 1 of 2 values: image[2].w 0x7->0x1;";
    const std::map<std::uint32_t, Constants> values{{1u, constants(1u)}, {2u, constants(2u)}, {3u, constants(3u)}, {5u, constants(5u)}, {7u, constants(7u)}};
    const auto variant = [&](std::uint32_t w) { return Tracker::Module{1u, 1500000u + w, values.at(w), 1900000u, images, w == 7u ? seven : one}; };
    {
        Tracker holder;
        RequireLine(holder.OpenBootFile(path), name + " does not exist: nothing to compare this boot with" + recorded, "the first writer");
        Require(holder.NextBoot(program, variant(7u)).empty(), "the first writer printed a line for its first module");
        const auto written = ReadFile(path);
        Require(written.starts_with(header) && Count(written, "\n") == 2u, "the first writer did not write its header and one record: " + written);
        Tracker rival;
        RequireLine(rival.OpenBootFile(path), name + " holds 1 module of 1 program from the previous boot" + busy, "a second writer while the first holds the file");
        Require(ReadFile(path) == written, "a second writer changed the file while the first holds it");
        const auto line = Only(rival.NextBoot(program, variant(1u)), "a module of a second writer while the first holds the file");
        Require(line.find(differs) != std::string::npos, "a second writer did not compare against the first writer's module: " + line);
        Require(ReadFile(path) == written, "a module of a second writer reached the file while the first holds it");
        Require(rival.NextBoot(program, variant(1u)).empty(), "a second writer printed the same module twice");
        Require(holder.NextBoot(program, variant(3u)).empty(), "the first writer printed a line for its second module");
        const auto grown = ReadFile(path);
        Require(grown.starts_with(written) && Count(grown, "\n") == 3u, "the first writer could not add a record after a second writer opened the file: " + grown);
        static_cast<void>(rival.NextBoot(program, variant(2u)));
        Require(ReadFile(path) == grown, "a later module of a second writer reached the file");
        Tracker again;
        Require(again.OpenBootFile(path).ends_with(busy), "a third writer was not refused while the first holds the file");
        RequireLine(holder.OpenBootFile(path), name + " holds 2 modules of 1 program from the previous boot" + recorded, "the first writer opening the file again");
        Require(Only(holder.NextBoot(program, variant(5u)), "the first writer after opening the file again").find("against the previous boot") != std::string::npos, "the first writer did not compare after opening the file again");
        Require(ReadFile(path).starts_with(header) && Count(ReadFile(path), "\n") == 2u, "the first writer did not start the file again after opening it again: " + ReadFile(path));
        Require(rival.OpenBootFile(path).ends_with(busy), "a second writer was not refused after the first opened the file again");
    }
    {
        Tracker next;
        RequireLine(next.OpenBootFile(path), name + " holds 1 module of 1 program from the previous boot" + recorded, "a writer after the first one ended");
    }
    std::filesystem::remove(path);
    const auto limit = header.size() + 20u;
    {
        Tracker limited;
        static_cast<void>(limited.OpenBootFile(path, limit));
        RequireLine(Only(limited.NextBoot(program, variant(7u)), "a record over the limit"), "the boot file reached its limit of " + std::to_string(limit) + " bytes: this boot's later modules are not recorded", "a record over the limit");
        Tracker next;
        Require(next.OpenBootFile(path).ends_with(recorded), "a writer was refused after the first reached the limit of the file");
    }
    {
        Tracker failing;
        static_cast<void>(failing.OpenBootFile(path));
        failing.SetBootFileFailureForTest();
        RequireLine(Only(failing.NextBoot(program, variant(7u)), "a record the file could not take"), "the boot file could not be written: this boot's later modules are not recorded", "a record the file could not take");
        Tracker next;
        Require(next.OpenBootFile(path).ends_with(recorded), "a writer was refused after the first could not write the file");
    }
    WriteFile(path, header + "5000a000 1500007 1900000 7a,7b 2 40a=18 40e=7 1 2,26,3,41,12345,uint+2d\n");
    const auto content = ReadFile(path);
    std::error_code error;
    std::filesystem::remove(std::filesystem::path(path).concat(".lock"), error);
    Require(std::filesystem::create_directory(std::filesystem::path(path).concat(".lock"), error) && !error, "cannot make a folder in the lock file's place");
    {
        Tracker blocked;
        RequireLine(blocked.OpenBootFile(path), name + " holds 1 module of 1 program from the previous boot" + unwritable, "a boot file whose lock file cannot be created");
        const auto line = Only(blocked.NextBoot(program, variant(1u)), "a module with no lock file");
        Require(line.find(differs) != std::string::npos, "a module with no lock file was not compared: " + line);
        Require(ReadFile(path) == content, "a boot file whose lock file cannot be created was changed");
    }
}

void CheckBootFileReplace() {
    const TemporaryFile file(BootFilePath("replace"));
    const auto& path = file.path;
    const auto temporary = std::filesystem::path(path).concat(".tmp");
    const auto name = "the boot file " + path.string();
    const std::uint64_t program = 0x5000a000u;
    const Images images{{2u, 26u, "uint 2d", 3u, 41u, 12345u}};
    const Constants seven{{Mode(2u), 0x18u}, {Mode(2u, 4u), 7u}};
    const Constants one{{Mode(2u), 0x18u}, {Mode(2u, 4u), 1u}};
    const ShaderRecompiler::SpirvContentHash hash{0x7au, 0x7bu};
    const std::string header = std::string(Tracker::BootFileHeader) + "\n";
    const std::string record = "5000a000 1500000 1900000 7a,7b 2 40a=18 40e=7 1 2,26,3,41,12345,uint+2d\n";
    const std::string previous = name + " holds 1 module of 1 program from the previous boot";
    const std::string recorded = "; this boot's modules are recorded in it";
    const std::string unwritable = "; it cannot be written, so this boot's modules are not recorded";
    const std::string differs = "differs from the previous boot's module in 1 of 2 values: image[2].w 0x7->0x1;";
    const auto compares = [&](Tracker& tracker, const std::string& what) {
        const auto line = Only(tracker.NextBoot(program, {1u, 1500000u, one, 1900000u, images, hash}), what);
        Require(line.find(differs) != std::string::npos, what + ": the module was not compared with the previous boot's: " + line);
    };
    WriteFile(path, header + record);
    {
        Tracker interrupted;
        interrupted.SetBootFileInterruptionForTest();
        RequireLine(interrupted.OpenBootFile(path), previous + unwritable, "a start interrupted while it writes the header");
        Require(ReadFile(path) == header + record, "an interrupted start changed the previous boot's file: " + ReadFile(path));
        for (std::uint32_t attempt = 0; attempt < Tracker::TemporaryAttempts; ++attempt) Require(!std::filesystem::exists(Tracker::TemporaryPath(path, attempt)), "an interrupted start left its unfinished file behind");
        compares(interrupted, "a module after an interrupted start");
        Require(ReadFile(path) == header + record, "a module after an interrupted start reached the file");
        Tracker next;
        RequireLine(next.OpenBootFile(path), previous + recorded, "a boot after an interrupted start");
        Require(ReadFile(path) == header, "a boot after an interrupted start did not start the file again: " + ReadFile(path));
    }
    WriteFile(path, header + record);
    WriteFile(temporary, header.substr(0, 9u));
    {
        Tracker beside;
        RequireLine(beside.OpenBootFile(path), previous + recorded, "a boot next to another file named like the boot file with .tmp added");
        Require(ReadFile(path) == header, "a boot next to a .tmp file did not start its file again: " + ReadFile(path));
        Require(ReadFile(temporary) == header.substr(0, 9u), "a boot removed or changed another file named like its boot file with .tmp added");
        Require(beside.NextBoot(program, {1u, 1500000u, seven, 1900000u, images, hash}).empty(), "the previous boot's module printed a line");
        Require(ReadFile(path) == header + record, "the record after a replaced file did not reach the file: " + ReadFile(path));
    }
    std::error_code error;
    std::filesystem::remove(temporary, error);
    const auto occupied = Tracker::TemporaryPath(path, 0u);
    WriteFile(occupied, "another start's file");
    {
        Tracker second;
        RequireLine(second.OpenBootFile(path), name + " holds 1 module of 1 program from the previous boot" + recorded, "a boot whose first new file name is taken");
        Require(ReadFile(occupied) == "another start's file", "a boot changed a new file it did not create");
    }
    std::filesystem::remove(occupied, error);
    WriteFile(path, header + record);
    for (std::uint32_t attempt = 0; attempt < Tracker::TemporaryAttempts; ++attempt) Require(std::filesystem::create_directories(Tracker::TemporaryPath(path, attempt) / "busy", error) && !error, "cannot make a folder in a new file's place");
    {
        Tracker blocked;
        RequireLine(blocked.OpenBootFile(path), previous + unwritable, "a boot whose new file cannot be created");
        Require(ReadFile(path) == header + record, "a boot whose new file cannot be created changed the previous boot's file");
        compares(blocked, "a module when the new file cannot be created");
    }
    for (std::uint32_t attempt = 0; attempt < Tracker::TemporaryAttempts; ++attempt) {
        Require(std::filesystem::exists(Tracker::TemporaryPath(path, attempt) / "busy"), "a boot removed a folder in a new file's place");
        std::filesystem::remove_all(Tracker::TemporaryPath(path, attempt), error);
    }
    WriteFile(path, header + record);
    for (const auto* suffix : {".lock", ".tmp", ".LOCK", ".Tmp"}) {
        const auto reserved = std::filesystem::path(path).concat(suffix);
        WriteFile(reserved, "");
        Tracker holder;
        RequireLine(holder.OpenBootFile(path), previous + recorded, std::string("the boot that records before a trace of its ") + suffix + " file");
        Tracker named;
        RequireLine(named.OpenBootFile(reserved), "the boot file " + reserved.string() + " ends in .lock or .tmp, as the files a recording boot keeps next to its boot file do: it is left as it is, nothing is compared and this boot's modules are not recorded", std::string("a trace whose path ends in ") + suffix);
        Require(ReadFile(reserved).empty() && !std::filesystem::exists(std::filesystem::path(reserved).concat(".lock")), std::string("a trace whose path ends in ") + suffix + " changed that file or took a lock next to it");
        Require(holder.NextBoot(program, {1u, 1500000u, seven, 1900000u, images, hash}).empty(), "the recording boot printed a line for the previous boot's module");
        Require(ReadFile(path) == header + record, std::string("the recording boot's record did not reach its file after a trace of its ") + suffix + " file: " + ReadFile(path));
        std::filesystem::remove(reserved, error);
    }
    WriteFile(path, "");
    std::filesystem::resize_file(path, std::uintmax_t{1} << 20u, error);
    Require(!error, "cannot grow the boot file");
    {
        Tracker big;
        const std::uint64_t bound = std::uint64_t{1} << 16u;
        RequireLine(big.OpenBootFile(path, bound), name + " holds more than " + std::to_string(bound) + " bytes, more than a boot writes: it is left as it is, nothing is compared and this boot's modules are not recorded", "a file larger than the limit, checked before it is read");
        Require(std::filesystem::file_size(path) == (std::uintmax_t{1} << 20u), "a file larger than the limit was changed");
    }
    std::string huge = header + "5000a000 1500000 1900000 7a,7b 2";
    while (huge.size() < (std::size_t{1} << 20u)) huge += " 1=2";
    const std::pair<std::string, const char*> malformed[] = {
        {header + std::string("5000a000 \0\xff\xfe 1900000 7a,7b 0 0\n", 31u), "a record with control bytes"},
        {header + "5000a000 99999999999999999999999 1900000 7a,7b 0 0\n", "a word count past 64 bits"},
        {header + "5000a000 1500000 1900000 7a,7b 18446744073709551615 0\n", "a value count of 2^64 - 1"},
        {header + "5000a000 1500000 1900000 7a,7b 0 4294967295 1,2,3,4,5,x\n", "an image count that does not match its images"},
        {header + "5000a000 1500000 1900000 7a 0 0\n", "a hash of one half"},
        {header + "5000a000 1500000 1900000 7a,7b 1 40a 0\n", "a value without its id"},
        {header + "\n\n", "an empty record"},
        {huge + " 0\n", "a record of a megabyte"},
    };
    for (const auto& [content, what] : malformed) {
        WriteFile(path, content);
        Tracker tracker;
        RequireLine(tracker.OpenBootFile(path), name + " has a record it cannot read (line 2): nothing to compare this boot with" + recorded, what);
        Require(tracker.NextBoot(program, {1u, 1500000u, one, 1900000u, images, hash}).empty(), std::string(what) + ": a module was compared with a file that has a bad record");
    }
    const auto wide = [&](std::size_t values) {
        std::string line = header + "5000a000 1500000 1900000 7a,7b " + std::to_string(values);
        for (std::size_t index = 0; index < values; ++index) line += " 1=2";
        return line + " 0\n";
    };
    WriteFile(path, wide(Tracker::RecordFields - 6u));
    {
        Tracker most;
        RequireLine(most.OpenBootFile(path), previous + recorded, "a record of as many fields as a record may have");
    }
    WriteFile(path, wide(Tracker::RecordFields - 5u));
    {
        Tracker over;
        RequireLine(over.OpenBootFile(path), name + " has a record it cannot read (line 2): nothing to compare this boot with" + recorded, "a record of one field more than a record may have");
    }
    std::string separators = header + "5000a000";
    separators.append((std::size_t{1} << 24u), ' ');
    WriteFile(path, separators + "\n" + std::string(std::size_t{1} << 22u, '\n'));
    {
        Tracker spaces;
        RequireLine(spaces.OpenBootFile(path), name + " has a record it cannot read (line 2): nothing to compare this boot with" + recorded, "a record of 16 MiB of spaces");
    }
    Require(noexcept(std::declval<Tracker&>().OpenBootFile(std::declval<const char*>())), "opening the boot file from the environment's text can throw");
    WriteFile(path, header + record);
    {
        Tracker failing;
        failing.SetFailureForTest();
        RequireLine(failing.OpenBootFile(path), name + " could not be handled (a test failure): nothing more is compared and this boot's modules are not recorded", "a failure while the file is opened");
        Require(failing.NextBoot(program, {1u, 1500000u, one, 1900000u, images, hash}).empty(), "a failure while a module is compared printed a line after the opening failed");
        Require(ReadFile(path) == header + record, "a failure while the file is opened changed the previous boot's file");
        Tracker next;
        RequireLine(next.OpenBootFile(path), previous + recorded, "a boot after another boot failed to open the file");
    }
    WriteFile(path, header + record);
    {
        Tracker failing;
        RequireLine(failing.OpenBootFile(path), previous + recorded, "the file before a failure");
        failing.SetFailureForTest();
        Require(failing.Next(program, {1u, 1500000u, one}).empty(), "a failure while a pipeline is traced printed a line");
        RequireLine(Only(failing.NextBoot(program, {1u, 1500000u, one, 1900000u, images, hash}), "the first failure while a module is compared"), "the boot file could not be handled (a test failure): nothing more is compared and this boot's modules are not recorded", "the first failure while a module is compared");
        Require(failing.NextBoot(program, {1u, 1500000u, seven, 1900000u, images, hash}).empty(), "a second failure while a module is compared printed a line again");
        Require(ReadFile(path) == header, "a failure while a module is compared wrote to the file: " + ReadFile(path));
        Tracker next;
        RequireLine(next.OpenBootFile(path), name + " holds 0 modules of 0 programs from the previous boot" + recorded, "a boot after another boot failed while it compared");
    }
}

void CheckBootLineCap() {
    const TemporaryFile file(BootFilePath("cap"));
    const Constants before{{S::BufferBase, 1u}};
    const Constants after{{S::BufferBase, 2u}};
    {
        Tracker first;
        static_cast<void>(first.OpenBootFile(file.path));
        for (std::uint64_t program = 1; program <= 1600u; ++program) Require(first.NextBoot(program, {1u, 100u, before, 200u, {}, {program, 0u}}).empty(), "the first boot printed a line");
    }
    Tracker second;
    Require(second.OpenBootFile(file.path).find(" holds 1600 modules of 1600 programs ") != std::string::npos, "the first boot did not record its 1600 modules");
    std::uint64_t printed = 0;
    for (std::uint64_t program = 1; program <= 1600u; ++program) printed += second.NextBoot(program, {1u, 100u, after, 200u, {}, {program, 0u}}).size();
    Require(printed == Tracker::LinesPerRun, std::to_string(printed) + " lines were printed against the previous boot in one run, expected 1500");
}

void CheckBootMemory() {
    const TemporaryFile file(BootFilePath("memory"));
    const std::uint64_t compared = 0x6000a000u;
    const std::uint64_t unknown = 0x6000b000u;
    std::vector<Constants> values;
    for (std::uint32_t value = 0u; value < 1002u; ++value) values.push_back(Constants{{S::BufferBase, value}});
    const auto module = [&](std::uint32_t value) { return Tracker::Module{1u, 100u, values.at(value), 200u, {}, {value, 0u}}; };
    {
        Tracker first;
        static_cast<void>(first.OpenBootFile(file.path));
        Require(first.NextBoot(compared, module(0u)).empty(), "the first boot printed a line");
    }
    Tracker second;
    Require(second.OpenBootFile(file.path).find(" holds 1 module of 1 program ") != std::string::npos, "the first boot did not record its module");
    second.SetBootFileFailureForTest();
    RequireLine(Only(second.NextBoot(unknown, module(1u)), "a record whose write fails"), "the boot file could not be written: this boot's later modules are not recorded", "a record whose write fails");
    const auto remembered = second.RememberedModulesForTest();
    for (std::uint32_t value = 2u; value < 1002u; ++value) Require(second.NextBoot(unknown, module(value)).empty(), "a module of a program the previous boot does not have printed a line");
    Require(second.RememberedModulesForTest() == remembered, "after recording ended, " + std::to_string(second.RememberedModulesForTest() - remembered) + " modules of a program the previous boot does not have were kept");
    std::size_t printed = 0;
    for (std::uint32_t value = 2u; value < 1002u; ++value) {
        printed += second.NextBoot(compared, module(value)).size();
        if (value == 2u) Require(second.NextBoot(compared, module(value)).empty(), "after recording ended, the same module was compared twice");
    }
    Require(printed == Tracker::LinesPerProgram, std::to_string(printed) + " lines were printed for one program against the previous boot, expected 8");
    Require(second.RememberedModulesForTest() == remembered + Tracker::LinesPerProgram, "after recording ended, " + std::to_string(second.RememberedModulesForTest() - remembered) + " modules of a program past its line limit were kept, expected 8");
}

void CheckBootModuleCap() {
    Require(Tracker::BootFileModules == 262144u, "the boot file's module limit is not 2^18");
    const TemporaryFile file(BootFilePath("module-cap"));
    const auto module = [](std::uint64_t value) { return Tracker::Module{1u, 100u, {}, 200u, {}, {value, 0u}}; };
    {
        Tracker first;
        first.SetBootModuleLimitForTest(4u);
        static_cast<void>(first.OpenBootFile(file.path));
        for (std::uint64_t value = 1; value <= 4u; ++value) Require(first.NextBoot(1u, module(value)).empty(), "a module under the module limit printed a line");
        RequireLine(Only(first.NextBoot(1u, module(5u)), "the fifth module over a limit of 4"), "the boot file reached its limit of 4 modules: this boot's later modules are not recorded", "the fifth module over a limit of 4");
        Require(first.NextBoot(1u, module(6u)).empty(), "a module after the module limit printed a line");
    }
    const auto name = "the boot file " + file.path.string();
    {
        Tracker second;
        second.SetBootModuleLimitForTest(4u);
        Require(second.OpenBootFile(file.path).find(" holds 4 modules of 1 program ") != std::string::npos, "a boot did not read the 4 modules a boot with that limit wrote");
    }
    const auto content = std::string(Tracker::BootFileHeader) + "\n1 100 200 1,0 0 0\n1 100 200 2,0 0 0\n1 100 200 3,0 0 0\n1 100 200 4,0 0 0\n1 100 200 5,0 0 0\n";
    WriteFile(file.path, content);
    {
        Tracker third;
        third.SetBootModuleLimitForTest(4u);
        RequireLine(third.OpenBootFile(file.path), name + " holds more than 4 modules, more than a boot writes: it is left as it is, nothing is compared and this boot's modules are not recorded", "a file of 5 modules over a limit of 4");
        Require(third.NextBoot(1u, module(9u)).empty(), "a boot that refused the file compared a module");
    }
    Require(ReadFile(file.path) == content, "a file over the module limit was changed");
    Tracker fourth;
    Require(fourth.OpenBootFile(file.path).find(" holds 5 modules of 1 program ") != std::string::npos, "a file of 5 modules was not read under the default limit");
}

void CheckRangeNames() {
    Tracker tracker;
    const std::uint64_t program = 0x30u;
    const Constants first{{S::PackedStoreSwizzleModeBase, 0u}, {S::HalfBorderUnnormalizedBase + 1u, 0u}, {S::CompareReferenceFormatBase + 2u, 0u}};
    const Constants second{{S::PackedStoreSwizzleModeBase, 1u}, {S::HalfBorderUnnormalizedBase + 1u, 1u}, {S::CompareReferenceFormatBase + 2u, 3u}};
    RequireLine(tracker.Next(program, {1u, 100u, first}), "", "the first pipeline of the range-name program");
    const auto line = tracker.Next(program, {1u, 100u, second});
    Require(line.find("in 3 of 3 values:") != std::string::npos, "three differing range values were counted as: " + line);
    for (const char* part : {" half-border-unnormalized[1] 0->0x1", " packed-store-swizzle-mode[0] 0->0x1", " compare-reference-format[2] 0->0x3"}) {
        Require(line.find(part) != std::string::npos, std::string("the trace line did not name \"") + part + "\": " + line);
    }
    Require(line.find("mip-count") == std::string::npos, "a range value was traced as a mip count: " + line);
}

void CheckTraceBytes() {
    ShaderRecompiler::RecompileResult result;
    const auto untraced = ShaderRecompiler::MetadataBytes(result);
    const std::string name(100u, 'm');
    auto trace = std::make_shared<ShaderRecompiler::SpecializationTrace>();
    trace->constants.resize(64u);
    trace->images.push_back({0u, 1u, name, 1u, 1u, 1u});
    trace->descriptors.resize(16u);
    result.specializationTrace = trace;
    const auto held = sizeof(*trace) + 64u * sizeof(trace->constants[0]) + sizeof(trace->images[0]) + name.size() + 16u * sizeof(trace->descriptors[0]);
    const auto counted = ShaderRecompiler::MetadataBytes(result) - untraced;
    Require(counted >= held, "a result's trace of at least " + std::to_string(held) + " bytes was counted as " + std::to_string(counted));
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
        CheckRawDescriptors();
        CheckBootFile();
        CheckBootLock();
        CheckBootFileReplace();
        CheckBootLineCap();
        CheckBootMemory();
        CheckBootModuleCap();
        CheckRangeNames();
        CheckTraceBytes();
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
