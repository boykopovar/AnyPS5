#include "prx/libSceAgcDriver/Execution/include/PipelineVariantTrace.hpp"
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
    RequireLine(tracker.Next(program, {3u, 1213071u, first}), "", "a program's first pipeline");
    RequireLine(tracker.Next(program, {3u, 1214874u, second}),
        "pipeline 2 of program 0x10726b2800: 1214874 SPIR-V words, the previous one 1213071; compiled variant 0000000000000003, as before; differs from the previous pipeline's module in 6 of 8 values: "
        "buffer[4].word3 0->0x14204 buffer[4].misalignment 0->0x2 image[4].mode 0->0x2c push-data-offset absent->0x10 store-pages 0x7->absent image-component[24] 0xc0->0",
        "a second pipeline with other values");
    RequireLine(tracker.Next(program, {3u, 1214874u, second}),
        "pipeline 3 of program 0x10726b2800: 1214874 SPIR-V words, the previous one 1214874; compiled variant 0000000000000003, as before; differs from the previous pipeline's module in 0 of 7 values:",
        "a third pipeline with the same values");
    RequireLine(tracker.Next(program, {9u, 1200000u, first}),
        "pipeline 4 of program 0x10726b2800: 1200000 SPIR-V words, the previous one 1214874; compiled variant 0000000000000003 -> 0000000000000009; differs from the previous pipeline's module in 6 of 8 values: "
        "buffer[4].word3 0x14204->0 buffer[4].misalignment 0x2->0 image[4].mode 0x2c->0 push-data-offset 0x10->absent store-pages absent->0x7 image-component[24] 0->0xc0",
        "a fourth pipeline of another compiled variant");
    RequireLine(tracker.Next(0x2000u, {3u, 1214874u, second}), "", "the first pipeline of another program");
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
    RequireLine(grow.Next(program, {1u, 90000u, one}, 100000u), "", "a first pipeline under the size");
    RequireLine(grow.Next(program, {1u, 100000u, two}, 100000u), "", "a second pipeline at the size");
    RequireLine(grow.Next(program, {1u, 110000u, three}, 100000u),
        "pipeline 3 of program 0x4000: 110000 SPIR-V words, the previous one 100000; compiled variant 0000000000000001, as before; differs from the previous pipeline's module in 1 of 1 values: buffer[0].word1 0x2->0x3",
        "a pipeline over the size after two under it");
    Tracker dip;
    RequireLine(dip.Next(program, {1u, 110000u, one}, 100000u), "", "a first pipeline over the size");
    RequireLine(dip.Next(program, {1u, 90000u, two}, 100000u), "", "a second pipeline under the size");
    RequireLine(dip.Next(program, {1u, 110000u, three}, 100000u),
        "pipeline 3 of program 0x4000: 110000 SPIR-V words, the previous one 90000; compiled variant 0000000000000001, as before; differs from the previous pipeline's module in 1 of 1 values: buffer[0].word1 0x2->0x3",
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
