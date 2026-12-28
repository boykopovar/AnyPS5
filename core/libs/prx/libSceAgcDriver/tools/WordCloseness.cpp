#include "WordCloseness.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <tuple>

namespace AgcDriver {

namespace {

enum class Band : std::uint8_t { Same, Rounding, Minor, Major };

struct Difference {
    Band band = Band::Same;
    double higher = 0;
};

struct Limits {
    std::int64_t rounding;
    std::int64_t minor;
};

Band bandOf(std::int64_t steps, Limits limits) {
    const auto distance = steps < 0 ? -steps : steps;
    return distance == 0 ? Band::Same : distance <= limits.rounding ? Band::Rounding : distance <= limits.minor ? Band::Minor : Band::Major;
}

Difference scaled(std::int64_t reference, std::int64_t tested, Limits limits, double scale) {
    return {bandOf(tested - reference, limits), static_cast<double>(tested - reference) / scale};
}

double relative(double reference, double tested) {
    const auto largest = std::max(std::abs(reference), std::abs(tested));
    return largest == 0 ? 0 : (tested - reference) / largest;
}

Difference floatChannel(float reference, float tested) {
    constexpr float Smallest = 1e-12f;
    constexpr float ZeroDistance = 1e-6f;
    if (std::isnan(reference) || std::isnan(tested)) return {std::isnan(reference) && std::isnan(tested) ? Band::Same : Band::Major, 0};
    if (reference == tested) return {};
    const auto countsAsFloat = [](float value) { return value == 0 || (std::abs(value) >= Smallest && std::isfinite(value)); };
    if (!countsAsFloat(reference) || !countsAsFloat(tested)) return {Band::Major, 0};
    const auto difference = relative(reference, tested);
    if (std::abs(tested - reference) <= ZeroDistance || std::abs(difference) <= 1.0 / 256) return {Band::Rounding, difference};
    return {std::abs(difference) <= 1.0 / 16 ? Band::Minor : Band::Major, difference};
}

double halfValue(std::uint32_t bits) {
    const auto exponent = (bits >> 10u) & 0x1fu;
    const auto mantissa = static_cast<double>(bits & 0x3ffu);
    const auto magnitude = exponent == 0 ? std::ldexp(mantissa, -24) : std::ldexp(mantissa + 1024, static_cast<int>(exponent) - 25);
    return (bits & 0x8000u) != 0 ? -magnitude : magnitude;
}

Difference halfChannel(std::uint32_t reference, std::uint32_t tested) {
    constexpr double ZeroDistance = 1.0 / 4096;
    const auto special = [](std::uint32_t bits) { return (bits & 0x7c00u) == 0x7c00u; };
    if (special(reference) || special(tested)) {
        const auto isNan = [&](std::uint32_t bits) { return special(bits) && (bits & 0x3ffu) != 0; };
        return {reference == tested || (isNan(reference) && isNan(tested)) ? Band::Same : Band::Major, 0};
    }
    const auto first = halfValue(reference);
    const auto second = halfValue(tested);
    if (first == second) return {};
    const auto difference = relative(first, second);
    if (std::abs(second - first) <= ZeroDistance || std::abs(difference) <= 1.0 / 256) return {Band::Rounding, difference};
    return {std::abs(difference) <= 1.0 / 16 ? Band::Minor : Band::Major, difference};
}

template <class... Channels>
Difference worst(Channels... channels) {
    Difference result;
    for (const auto& channel : {channels...}) {
        result.band = std::max(result.band, channel.band);
        result.higher += channel.higher / sizeof...(channels);
    }
    return result;
}

std::uint32_t bitsOf(std::uint32_t word, unsigned at, unsigned count) {
    return (word >> at) & ((1u << count) - 1u);
}

template <unsigned At, unsigned Count>
Difference unormChannel(std::uint32_t reference, std::uint32_t tested, Limits limits) {
    return scaled(bitsOf(reference, At, Count), bitsOf(tested, At, Count), limits, static_cast<double>((1u << Count) - 1u));
}

Difference exactWord(std::uint32_t reference, std::uint32_t tested) {
    return {reference == tested ? Band::Same : Band::Major, 0};
}

Difference floatWord(std::uint32_t reference, std::uint32_t tested) {
    return floatChannel(std::bit_cast<float>(reference), std::bit_cast<float>(tested));
}

Difference halfWord(std::uint32_t reference, std::uint32_t tested) {
    return worst(halfChannel(reference & 0xffffu, tested & 0xffffu), halfChannel(reference >> 16u, tested >> 16u));
}

Difference unorm8Word(std::uint32_t reference, std::uint32_t tested) {
    constexpr Limits Bytes{1, 16};
    return worst(unormChannel<0, 8>(reference, tested, Bytes), unormChannel<8, 8>(reference, tested, Bytes), unormChannel<16, 8>(reference, tested, Bytes), unormChannel<24, 8>(reference, tested, Bytes));
}

Difference unorm10Word(std::uint32_t reference, std::uint32_t tested) {
    constexpr Limits Tens{4, 64};
    return worst(unormChannel<0, 10>(reference, tested, Tens), unormChannel<10, 10>(reference, tested, Tens), unormChannel<20, 10>(reference, tested, Tens), unormChannel<30, 2>(reference, tested, {0, 0}));
}

Difference float11Word(std::uint32_t reference, std::uint32_t tested) {
    constexpr Limits Steps{1, 4};
    return worst(unormChannel<0, 11>(reference, tested, Steps), unormChannel<11, 11>(reference, tested, Steps), unormChannel<22, 10>(reference, tested, Steps));
}

Difference unorm16Word(std::uint32_t reference, std::uint32_t tested) {
    constexpr Limits Shorts{2, 64};
    return worst(unormChannel<0, 16>(reference, tested, Shorts), unormChannel<16, 16>(reference, tested, Shorts));
}

struct Format {
    std::string_view name;
    Difference (*compare)(std::uint32_t, std::uint32_t);
};

constexpr std::array<Format, 7> Formats{{
    {"exact", exactWord},
    {"32_float", floatWord},
    {"16_16_float", halfWord},
    {"8_8_8_8_unorm", unorm8Word},
    {"10_10_10_2_unorm", unorm10Word},
    {"11_11_10_float", float11Word},
    {"16_16_unorm", unorm16Word},
}};

}

WordCloseness CompareWords(std::span<const std::byte> reference, std::span<const std::byte> tested) {
    if (reference.size() != tested.size()) throw std::runtime_error("word closeness: the two sides have different sizes");
    std::array<WordCloseness, Formats.size()> results;
    for (std::size_t index = 0; index < Formats.size(); ++index) results[index].format = Formats[index].name;
    std::uint64_t same = 0;
    for (std::size_t at = 0; at < reference.size(); at += sizeof(std::uint32_t)) {
        std::uint32_t first = 0;
        std::uint32_t second = 0;
        const auto bytes = std::min(sizeof(std::uint32_t), reference.size() - at);
        std::memcpy(&first, reference.data() + at, bytes);
        std::memcpy(&second, tested.data() + at, bytes);
        if (first == second) {
            ++same;
            continue;
        }
        for (std::size_t index = 0; index < Formats.size(); ++index) {
            const auto difference = Formats[index].compare(first, second);
            auto& result = results[index];
            result.higher += difference.higher;
            ++(difference.band == Band::Same ? result.same : difference.band == Band::Rounding ? result.rounding : difference.band == Band::Minor ? result.minor : result.major);
        }
    }
    auto best = *std::ranges::min_element(results, {}, [](const WordCloseness& result) { return std::tuple(result.major, result.minor, result.rounding); });
    best.same += same;
    return best;
}

}
