#include "prx/libSceVideoOut/include/DualSenseHaptics.hpp"
#include "prx/libScePad/include/PadHapticBuffer.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <span>
#include <stdexcept>
#include <vector>

namespace {

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "dualsense_haptics: %s\n", message);
    std::exit(1);
}

void ReportLayout() {
    std::array<std::int8_t, DualSenseHaptics::SamplesBytes> samples{};
    for (std::size_t index = 0; index < samples.size(); ++index) samples[index] = static_cast<std::int8_t>(index * 3 - 96);
    const auto report = DualSenseHaptics::Report(5, 0x2A, samples);
    std::array<std::uint8_t, DualSenseHaptics::ReportBytes> expected{};
    expected[0] = 0x32;
    expected[1] = 0x50;
    expected[2] = 0x91;
    expected[3] = 0x07;
    expected[4] = 0xFE;
    for (std::size_t index = 5; index <= 9; ++index) expected[index] = DualSenseHaptics::ControllerQueueFrames;
    expected[10] = 0x2A;
    expected[11] = 0x92;
    expected[12] = 64;
    for (std::size_t index = 0; index < samples.size(); ++index) expected[13 + index] = static_cast<std::uint8_t>(samples[index]);
    expected[138] = 0xFB;
    expected[139] = 0x6F;
    expected[140] = 0x69;
    expected[141] = 0xCC;
    for (std::size_t index = 0; index < expected.size(); ++index) {
        if (report[index] == expected[index]) continue;
        std::fprintf(stderr, "dualsense_haptics: report byte %zu is 0x%02x, expected 0x%02x\n", index, report[index], expected[index]);
        std::exit(1);
    }
}

void PowerReportLayout() {
    const auto report = DualSenseHaptics::PowerReport(3);
    std::array<std::uint8_t, DualSenseHaptics::PowerReportBytes> expected{};
    expected[0] = 0x31;
    expected[1] = 0x30;
    expected[2] = 0x10;
    expected[4] = 0x62;
    expected[42] = 0x01;
    expected[74] = 0x82;
    expected[75] = 0x1A;
    expected[76] = 0x1F;
    expected[77] = 0x26;
    Require(report == expected, "the power report has the wrong layout or CRC32");
}

void BufferAveragesTo3kHz() {
    PadHapticBuffer buffer;
    std::vector<float> pad(48 * 4 * 2, 0.0f);
    for (std::size_t frame = 0; frame < 48 * 2; ++frame) {
        pad[frame * 4 + 2] = frame < 16 ? 1.0f : frame < 32 ? -0.5f : 0.25f;
        pad[frame * 4 + 3] = -1.0f;
    }
    buffer.Push(pad.data() + 2, pad.data() + 3, 4, 48 * 2, 48000);
    Require(buffer.Frames() == 6, "96 frames at 48 kHz are 6 frames at 3 kHz");
    for (int round = 0; round < 26; ++round) buffer.Push(pad.data() + 2, pad.data() + 3, 4, 48 * 2, 48000);
    Require(buffer.Frames() == PadHapticBuffer::MaxFrames, "the buffer keeps only its newest frames");
    std::array<std::int8_t, PadHapticBuffer::BlockFrames * 2> block{};
    Require(buffer.Take(block), "a full block is taken");
    Require(buffer.Frames() == PadHapticBuffer::MaxFrames - PadHapticBuffer::BlockFrames, "taking a block removes its frames");
    const std::array<std::int8_t, 6> left{127, -64, 32, 32, 32, 32};
    for (std::size_t frame = 0; frame < 6; ++frame) {
        Require(block[frame * 2] == left[(frame + 2) % 6], "channel 0 holds the 16-frame averages in order");
        Require(block[frame * 2 + 1] == -127, "channel 1 holds its own averages");
    }
    PadHapticBuffer partial;
    partial.Push(pad.data() + 2, pad.data() + 3, 4, 20, 48000);
    Require(!partial.Take(block), "less than a block is not taken");
}

void BufferCancelsLargeSamples() {
    const float peak = std::numeric_limits<float>::max();
    const std::array<float, 4> samples{peak, peak, -peak, -peak};
    PadHapticBuffer buffer;
    for (std::size_t i = 0; i < PadHapticBuffer::BlockFrames; ++i)
        buffer.Push(samples.data(), samples.data(), 1, 4, 12000);
    std::array<std::int8_t, PadHapticBuffer::BlockFrames * 2> block{};
    Require(buffer.Take(block), "a block of cancelling samples is available");
    for (auto value : block) Require(value == 0, "equal positive and negative samples average to silence");
}

void BufferFollowsTheInputRate() {
    PadHapticBuffer buffer;
    std::vector<float> pad(441 * 4, 0.5f);
    buffer.Push(pad.data(), pad.data() + 1, 4, 441, 44100);
    Require(buffer.Frames() == 30, "441 frames at 44.1 kHz are 30 frames at 3 kHz");
}

void BufferScalesByRumblePercent() {
    std::vector<float> pad(48 * 4 * 2, 0.0f);
    for (std::size_t frame = 0; frame < 48 * 2; ++frame) {
        pad[frame * 4 + 2] = 1.0f;
        pad[frame * 4 + 3] = -1.0f;
    }
    const auto first = [&pad](unsigned percent) {
        PadHapticBuffer buffer;
        for (int round = 0; round < 6; ++round) buffer.Push(pad.data() + 2, pad.data() + 3, 4, 48 * 2, 48000, percent);
        std::array<std::int8_t, PadHapticBuffer::BlockFrames * 2> block{};
        Require(buffer.Take(block), "a full block is taken");
        return std::array<std::int8_t, 2>{block[0], block[1]};
    };
    Require(first(100) == std::array<std::int8_t, 2>{127, -127}, "full intensity passes the samples unchanged");
    Require(first(50) == std::array<std::int8_t, 2>{64, -64}, "half intensity halves the samples");
    Require(first(0) == std::array<std::int8_t, 2>{0, 0}, "zero intensity silences the stream");
}

void ReportsArePaced() {
    using namespace std::chrono;
    const steady_clock::time_point start{seconds(100)};
    Require(DualSenseHaptics::ReportInterval == nanoseconds(10666666), "one 32-frame block at 3 kHz lasts 10.67 ms");
    auto next = DualSenseHaptics::NextReport(start - DualSenseHaptics::ReportInterval, start);
    Require(next == start, "the first report goes out at once");
    for (int report = 1; report <= 4; ++report) {
        next = DualSenseHaptics::NextReport(next, start);
        Require(next == start + report * DualSenseHaptics::ReportInterval, "buffered reports are spaced one interval apart");
    }
    const auto resumed = start + seconds(1);
    Require(DualSenseHaptics::NextReport(next, resumed) == resumed, "a report after a pause goes out at once, without a catch-up burst");
    const auto maxTime = (steady_clock::time_point::max)();
    const auto limit = maxTime - DualSenseHaptics::ReportInterval;
    Require(DualSenseHaptics::NextReport(limit - nanoseconds(1), start) == maxTime - nanoseconds(1), "reports just below the overflow limit advance by one interval");
    Require(DualSenseHaptics::NextReport(limit, start) == maxTime, "reports at the overflow limit saturate to max time");
    Require(DualSenseHaptics::NextReport(maxTime - nanoseconds(1), start) == maxTime, "reports near max time saturate without signed overflow");
    Require(DualSenseHaptics::NextReport(maxTime, start) == maxTime, "reports at max time saturate to max time");
}

std::uint32_t ComputeExpectedCrc32(std::span<const std::uint8_t> report) {
    std::uint32_t crc = 0xFFFFFFFFu;
    const auto feed = [&crc](std::uint8_t byte) {
        crc ^= byte;
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc & 1u) != 0 ? (crc >> 1u) ^ 0xEDB88320u : crc >> 1u;
        }
    };
    feed(0xA2);
    for (std::size_t index = 0; index + 4 < report.size(); ++index) {
        feed(report[index]);
    }
    return crc ^ 0xFFFFFFFFu;
}

bool HasValidCrcTrailer(std::span<const std::uint8_t> report) {
    if (report.size() < 4) return false;
    const std::uint32_t expected = ComputeExpectedCrc32(report);
    for (std::size_t index = 0; index < 4; ++index) {
        if (report[report.size() - 4 + index] != static_cast<std::uint8_t>(expected >> (8u * index))) {
            return false;
        }
    }
    return true;
}

void CheckHapticsSignBounds() {
    for (std::size_t len = 0; len < 4; ++len) {
        std::array<std::uint8_t, 16> backing{};
        backing.fill(0xA5);
        const std::array<std::uint8_t, 16> expected = backing;
        bool threw = false;
        try {
            DualSenseHaptics::Sign(std::span<std::uint8_t>(backing.data() + 4, len));
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        Require(threw, "Sign rejects reports shorter than 4 bytes");
        Require(backing == expected, "Sign leaves short report backing buffer untouched");
    }

    std::array<std::uint8_t, 4> exact4{0x11, 0x22, 0x33, 0x44};
    DualSenseHaptics::Sign(exact4);
    Require(HasValidCrcTrailer(exact4), "Sign writes valid CRC trailer for 4-byte buffer");

    std::array<std::uint8_t, 5> report5{0x31, 0x10, 0x20, 0x30, 0x40};
    DualSenseHaptics::Sign(report5);
    Require(report5[0] == 0x31 && HasValidCrcTrailer(report5), "Sign writes valid CRC trailer for 5-byte buffer");

    const auto power = DualSenseHaptics::PowerReport(1);
    Require(power[0] == 0x31 && power[1] == 0x10 && HasValidCrcTrailer(power), "PowerReport produces valid CRC trailer");

    std::array<std::int8_t, DualSenseHaptics::SamplesBytes> samples{};
    samples[0] = 12;
    samples[DualSenseHaptics::SamplesBytes - 1] = -7;
    const auto haptics = DualSenseHaptics::Report(1, 2, samples);
    Require(haptics[0] == 0x32 && haptics[1] == 0x10 && haptics[10] == 2, "Report preserves header fields");
    Require(static_cast<std::int8_t>(haptics[DualSenseHaptics::SamplesOffset]) == 12 && HasValidCrcTrailer(haptics), "Report produces valid CRC trailer");
}

}

int main() {
    ReportLayout();
    PowerReportLayout();
    BufferAveragesTo3kHz();
    BufferCancelsLargeSamples();
    BufferFollowsTheInputRate();
    BufferScalesByRumblePercent();
    ReportsArePaced();
    CheckHapticsSignBounds();
    std::puts("dualsense haptics tests passed");
    return 0;
}
