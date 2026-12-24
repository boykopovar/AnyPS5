#include "prx/libSceGnmDriver/include/Api.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <string>

namespace {

constexpr std::uint32_t ReportBytes = 0x1040;
constexpr std::uint32_t ShortReportBytes = 0x1000;
constexpr std::uint32_t Untouched = 0x5a17c0deu;
constexpr int ReportUnaligned = static_cast<int>(0x80000001u);
constexpr int ReportWrongSize = static_cast<int>(0x80000002u);
constexpr std::uintptr_t UnalignedAddress = 0x20;

void Require(bool condition, const std::string& what) {
    if (!condition) throw std::runtime_error("Gnm mip stats report: " + what);
}

template<typename TAction>
std::string ExpectFailure(TAction action) {
    try { action(); }
    catch (const std::runtime_error& error) {
        const std::string message = error.what();
        Require(message.find("sceGnm") != std::string::npos, "an unexpected exception: " + message);
        return message;
    }
    throw std::runtime_error("Gnm mip stats report: expected an exception");
}

class Report {
public:
    Report() { Refill(); }
    void* Address() { return words.data(); }
    void Refill() { std::fill(words.begin(), words.end(), Untouched); }
    bool IsUntouched() const { return std::all_of(words.begin(), words.end(), [](std::uint32_t word) { return word == Untouched; }); }

private:
    alignas(64) std::array<std::uint32_t, ReportBytes / 4> words;
};

void* UnalignedBuffer() {
    return reinterpret_cast<void*>(UnalignedAddress);
}

void TestRequestBeforeSetup() {
    Report report;
    const auto failure = ExpectFailure([&] { sceGnmRequestMipStatsReportAndReset(report.Address(), ReportBytes); });
    Require(failure.find("sceGnmRequestMipStatsReportAndReset") != std::string::npos, "a request before a setup does not name its export");
    Require(report.IsUntouched(), "a request before a setup wrote into the report buffer");
}

void TestMeasuredSequence() {
    Require(sceGnmDisableMipStatsReport() == 0, "a disable before any setup does not return 0");
    Require(sceGnmDisableMipStatsReport() == 0, "a second disable before any setup does not return 0");
    Report report;
    Require(sceGnmSetupMipStatsReport(report.Address(), ReportBytes) == 0, "a setup with a 64-byte-aligned buffer of 0x1040 bytes does not return 0");
    Require(report.IsUntouched(), "a setup wrote into the report buffer");
    Require(sceGnmRequestMipStatsReportAndReset(report.Address(), ReportBytes) == 0, "a request while set up does not return 0");
    Require(report.IsUntouched(), "a request while set up wrote into the report buffer");
    Require(sceGnmDisableMipStatsReport() == 0, "a disable after a setup does not return 0");
    Require(sceGnmDisableMipStatsReport() == 0, "a second disable after a setup does not return 0");
    Require(sceGnmRequestMipStatsReportAndReset(report.Address(), ReportBytes) == 0, "a request after a disable does not return 0");
    Require(report.IsUntouched(), "a request after a disable wrote into the report buffer");
    Require(sceGnmSetupMipStatsReport(report.Address(), ReportBytes) == 0, "a setup after a disable does not return 0");
    Require(sceGnmSetupMipStatsReport(report.Address(), ReportBytes) == 0, "a second setup without a disable does not return 0");
    Require(report.IsUntouched(), "a second setup wrote into the report buffer");
}

void TestRefusedArguments() {
    Report report;
    Require(sceGnmSetupMipStatsReport(UnalignedBuffer(), ReportBytes) == ReportUnaligned, "a setup with address 0x20 does not return 0x80000001");
    Require(sceGnmRequestMipStatsReportAndReset(UnalignedBuffer(), ReportBytes) == ReportUnaligned, "a request with address 0x20 does not return 0x80000001");
    Require(sceGnmSetupMipStatsReport(report.Address(), ShortReportBytes) == ReportWrongSize, "a setup with size 0x1000 does not return 0x80000002");
    Require(sceGnmRequestMipStatsReportAndReset(report.Address(), ShortReportBytes) == ReportWrongSize, "a request with size 0x1000 does not return 0x80000002");
    Require(report.IsUntouched(), "a refused call wrote into the report buffer");
    Require(sceGnmSetupMipStatsReport(report.Address(), ReportBytes) == 0, "a setup after a refused call does not return 0");
    Require(sceGnmRequestMipStatsReportAndReset(report.Address(), ReportBytes) == 0, "a request after a refused call does not return 0");
}

void TestUnmeasuredArguments() {
    Report report;
    const std::uint32_t sizes[] = {0, 4, ShortReportBytes - 4, ShortReportBytes + 4, ReportBytes - 4, ReportBytes + 4, 2 * ReportBytes};
    for (const auto size : sizes) {
        ExpectFailure([&] { sceGnmSetupMipStatsReport(report.Address(), size); });
        ExpectFailure([&] { sceGnmRequestMipStatsReportAndReset(report.Address(), size); });
    }
    ExpectFailure([&] { sceGnmSetupMipStatsReport(UnalignedBuffer(), ShortReportBytes); });
    ExpectFailure([&] { sceGnmRequestMipStatsReportAndReset(UnalignedBuffer(), ShortReportBytes); });
    ExpectFailure([&] { sceGnmSetupMipStatsReport(nullptr, ReportBytes); });
    ExpectFailure([&] { sceGnmRequestMipStatsReportAndReset(nullptr, ReportBytes); });
    Require(report.IsUntouched(), "a call with unmeasured arguments wrote into the report buffer");
}

}

int main() {
    try {
        TestRequestBeforeSetup();
        TestMeasuredSequence();
        TestRefusedArguments();
        TestUnmeasuredArguments();
        std::puts("gnm mip stats report tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
