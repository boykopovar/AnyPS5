#include "prx/libSceAgcDriver/tools/PassStream.hpp"
#include "prx/libSceAgcDriver/tools/WordCloseness.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using AgcDriver::CompareWords;
using AgcDriver::PassStream;
using AgcDriver::StreamedPass;
using AgcDriver::WordCloseness;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error("pass comparison: " + message);
}

template <class Reference, class Tested>
WordCloseness Compare(const Reference& reference, const Tested& tested) {
    return CompareWords(std::as_bytes(std::span(reference)), std::as_bytes(std::span(tested)));
}

std::string Text(const WordCloseness& result) {
    return std::string(result.format) + " same " + std::to_string(result.same) + " rounding " + std::to_string(result.rounding) + " minor " + std::to_string(result.minor) + " major " + std::to_string(result.major);
}

constexpr std::size_t PageWords = 1024;

class Values {
public:
    std::uint32_t Next() {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<std::uint32_t>(state >> 32u);
    }

    float Between(float first, float last) { return first + (last - first) * static_cast<float>(Next()) / 4294967296.0f; }

private:
    std::uint64_t state = 1;
};

std::uint32_t Bits(float value) {
    return std::bit_cast<std::uint32_t>(value);
}

std::uint32_t Half(float value) {
    const auto bits = Bits(value);
    return ((bits >> 16u) & 0x8000u) | (((bits & 0x7fffffffu) - 0x38000000u) >> 13u);
}

float Moved(Values& values, float distance) {
    return 1.0f + ((values.Next() & 1u) != 0 ? distance : -distance);
}

std::uint32_t FloatWord(Values& values, float distance, std::uint32_t& tested) {
    const auto value = values.Between(-1000.0f, 1000.0f);
    tested = Bits(value * Moved(values, distance));
    return Bits(value);
}

std::uint32_t HalfWord(Values& values, float distance, std::uint32_t& tested) {
    std::uint32_t reference = 0;
    tested = 0;
    for (const unsigned shift : {0u, 16u}) {
        const auto value = values.Between(1.0f, 60.0f) * ((values.Next() & 1u) != 0 ? 1.0f : -1.0f);
        reference |= Half(value) << shift;
        tested |= Half(value * Moved(values, distance)) << shift;
    }
    return reference;
}

std::uint32_t ByteWord(Values& values, float distance, std::uint32_t& tested) {
    std::uint32_t reference = 0;
    tested = 0;
    const auto steps = static_cast<int>(distance * 256.0f + 0.5f);
    for (const unsigned shift : {0u, 8u, 16u, 24u}) {
        const auto value = 100 + static_cast<int>(values.Next() % 56u);
        reference |= static_cast<std::uint32_t>(value) << shift;
        tested |= static_cast<std::uint32_t>(value + ((values.Next() & 1u) != 0 ? steps : -steps)) << shift;
    }
    return reference;
}

struct Case {
    std::string_view format;
    std::uint32_t (*word)(Values&, float, std::uint32_t&);
};

constexpr std::array Cases{Case{"32_float", FloatWord}, Case{"16_16_float", HalfWord}, Case{"8_8_8_8_unorm", ByteWord}};

void CheckBands() {
    constexpr float Rounding = 1.0f / 256;
    constexpr float Minor = 1.0f / 32;
    constexpr float Major = 1.0f / 4;
    for (const auto& entry : Cases) {
        for (const auto distance : {0.0f, Rounding * 0.5f, Minor, Major}) {
            Values values;
            std::vector<std::uint32_t> reference(PageWords);
            std::vector<std::uint32_t> tested(PageWords);
            for (std::size_t index = 0; index < PageWords; ++index) reference[index] = entry.word(values, distance, tested[index]);
            const auto result = Compare(reference, tested);
            const auto text = "a page of " + std::string(entry.format) + " words moved by " + std::to_string(distance) + ": " + Text(result);
            Require(result.Words() == PageWords, text);
            if (distance == 0.0f) Require(result.same == PageWords, text);
            else if (distance == Major) Require(result.major > PageWords * 9 / 10 && result.same + result.rounding == 0, text);
            else Require(result.format == entry.format && (distance == Minor ? result.minor : result.rounding) == PageWords, text);
        }
    }
}

void CheckDirection() {
    const std::vector<std::uint32_t> reference(PageWords, Bits(2.0f));
    const std::vector<std::uint32_t> brighter(PageWords, Bits(4.0f));
    Require(Compare(reference, brighter).higher > 0 && Compare(brighter, reference).higher < 0, "the sign does not say which side is brighter");
}

void CheckSpecialValues() {
    constexpr auto Nan = std::numeric_limits<float>::quiet_NaN();
    constexpr auto Infinite = std::numeric_limits<float>::infinity();
    const std::array<std::uint32_t, 2> nan{Bits(Nan), Bits(Nan) | 1u};
    const std::array<std::uint32_t, 2> value{Bits(1.0f), Bits(1.0f)};
    const std::array<std::uint32_t, 2> infinite{Bits(Infinite), Bits(Infinite)};
    const std::array<std::uint32_t, 2> otherNan{Bits(Nan) | 2u, Bits(Nan) | 3u};
    Require(Compare(value, nan).major == 2, "a NaN in place of a value is not a large difference");
    Require(Compare(value, infinite).major == 2, "an infinity in place of a value is not a large difference");
    Require(Compare(nan, otherNan).same == 2, "two NaNs with other bits are not the same");
}

void CheckTail() {
    const std::array<std::uint8_t, 7> reference{1, 2, 3, 4, 5, 6, 7};
    auto tested = reference;
    tested.back() = 200;
    const auto result = Compare(reference, tested);
    Require(result.Words() == 2 && result.same == 1, "a range that ends inside a word: " + Text(result));
    bool refused = false;
    try {
        static_cast<void>(Compare(reference, std::array<std::uint8_t, 6>{}));
    } catch (const std::runtime_error&) {
        refused = true;
    }
    Require(refused, "ranges of different sizes were compared");
}

template <class Action>
bool Refuses(const Action& action, std::string_view reason) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        return std::string_view(error.what()).find(reason) != std::string_view::npos;
    }
    return false;
}

void CheckStream(const std::filesystem::path& file) {
    const StreamedPass first{{{0x1000, 4096}, {0x9000, 100}}, std::vector<std::byte>(4196, std::byte{1})};
    const StreamedPass second{{{0x2000, 3u << 20u}}, std::vector<std::byte>(3u << 20u, std::byte{3})};
    const auto send = [&](const std::string& name, const StreamedPass& pass) { PassStream::Writer(file).Send(name, pass); };
    const auto take = [&](const std::string& name) { static_cast<void>(PassStream::Reader(file).Take(name)); };
    {
        auto writer = PassStream::Writer(file);
        writer.Send("0.0", first);
        writer.Send("32.0", second);
        writer.Send("0.1", {});
        writer.Finish();
    }
    {
        auto reader = PassStream::Reader(file);
        Require(reader.Take("32.0") == second, "a pass of another queue that comes later in the stream does not hold its bytes");
        Require(Refuses([&] { reader.End(); }, "holds pass 0.0, which this replay did not run"), "a pass that was read ahead and never asked for was not named");
        Require(reader.Take("0.0") == first, "a pass that was read ahead does not hold its bytes");
        Require(Refuses([&] { reader.End(); }, "holds pass 0.1, which this replay did not run"), "a pass at the end that was never asked for was not named");
        Require(reader.Take("0.1") == StreamedPass{}, "a pass that changed nothing holds bytes");
        reader.End();
        Require(Refuses([&] { static_cast<void>(reader.Take("0.2")); }, "ended without pass 0.2"), "a pass that the reference does not have was found");
    }
    constexpr std::uintmax_t EndBytes = 32;
    const auto whole = std::filesystem::file_size(file) - EndBytes;
    std::filesystem::resize_file(file, whole);
    {
        auto reader = PassStream::Reader(file);
        for (const char* const name : {"0.0", "32.0", "0.1"}) static_cast<void>(reader.Take(name));
        Require(Refuses([&] { reader.End(); }, "did not finish"), "a reference whose replay did not finish was accepted");
    }
    std::filesystem::resize_file(file, whole - 10);
    Require(Refuses([&] { take("0.1"); }, "ended inside the header"), "a stream that ends inside a header was not refused");
    std::filesystem::resize_file(file, whole - 100);
    Require(Refuses([&] { take("0.1"); }, "ended inside pass 32.0"), "a stream that ends inside a pass was not refused");
    for (const char letter : {'x', '\0'}) {
        std::ofstream(file, std::ios::binary | std::ios::trunc) << std::string(64, letter);
        Require(Refuses([&] { take("0.0"); }, "is not a pass stream"), "a file that is no pass stream was not refused");
    }
    for (const auto& runs : {std::vector<StreamedPass::Run>{{0x1000, 9}}, std::vector<StreamedPass::Run>{{0x1000, 7}}, std::vector<StreamedPass::Run>{{0x1000, 8}, {0x2000, 0}}}) {
        send("0.0", {runs, std::vector<std::byte>(8)});
        Require(Refuses([&] { take("0.0"); }, "do not fit its bytes"), "runs that do not fit the bytes of their pass were not refused");
    }
    {
        auto writer = PassStream::Writer(file);
        writer.Send("0.0", first);
        writer.Send("0.0", first);
    }
    Require(Refuses([&] { take("0.1"); }, "holds pass 0.0 twice"), "a pass that the reference holds twice was not refused");
    std::filesystem::remove(file);
}

}

int main() {
    try {
        CheckBands();
        CheckDirection();
        CheckSpecialValues();
        CheckTail();
        CheckStream(std::filesystem::temp_directory_path() / ("agc_driver_pass_comparison-" + std::to_string(std::random_device{}()) + ".bin"));
        std::puts("pass comparison tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
