#include "SceTypes.hpp"
#include "prx/libScePad/include/Pad.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <limits>

namespace {

constexpr int kInvalidArg = static_cast<int>(0x80920001u);
constexpr int kInvalidHandle = static_cast<int>(0x80920003u);
constexpr int kNotPermitted = static_cast<int>(0x80920101u);
constexpr int kInvalidBufferLength = static_cast<int>(0x80920102u);
constexpr int kInvalidReportId = static_cast<int>(0x80920104u);
constexpr std::uint8_t kFill = 0x5a;
constexpr std::size_t kExtendedSampleSize = 0x80;

alignas(16) std::array<std::uint8_t, kExtendedSampleSize * 64> samples{};
alignas(16) std::array<std::uint8_t, 0x40> report{};

void Require(bool condition) {
    if (!condition) {
        std::abort();
    }
}

template <std::size_t Size>
bool Filled(const std::array<std::uint8_t, Size>& bytes) {
    for (std::uint8_t byte : bytes) {
        if (byte != kFill) return false;
    }
    return true;
}

PadDataExtended* Samples() {
    return reinterpret_cast<PadDataExtended*>(samples.data());
}

void RequireReadExt(int handle, int status) {
    samples.fill(kFill);
    Require(scePadReadExt(handle, nullptr, 1) == kInvalidArg);
    Require(scePadReadExt(handle, nullptr, 0) == kInvalidArg);
    for (int count : {std::numeric_limits<int>::min(), -1, 0, 65}) {
        Require(scePadReadExt(handle, Samples(), count) == kInvalidArg);
    }
    for (int count : {1, 2, 64}) {
        Require(scePadReadExt(handle, Samples(), count) == status);
    }
    Require(Filled(samples));
}

template <typename Call>
void RequireReport(Call call, int handle, int status) {
    report.fill(kFill);
    Require(call(handle, 0x30, false, 0) == kInvalidArg);
    Require(call(handle, 0x30, false, 0x40) == kInvalidArg);
    Require(call(handle, 0x00, false, 0x41) == kInvalidArg);
    for (std::uint64_t size : std::initializer_list<std::uint64_t>{0x41, 0x1000, std::numeric_limits<std::uint64_t>::max()}) {
        Require(call(handle, 0x30, true, size) == kInvalidBufferLength);
    }
    Require(call(handle, 0x00, true, 0x41) == kInvalidBufferLength);
    for (std::uint8_t id : std::initializer_list<std::uint8_t>{0x00, 0x01, 0x2f, 0x50, 0xff}) {
        Require(call(handle, id, true, 0) == kInvalidReportId);
        Require(call(handle, id, true, 0x40) == kInvalidReportId);
    }
    for (std::uint8_t id : std::initializer_list<std::uint8_t>{0x30, 0x31, 0x4e, 0x4f}) {
        Require(call(handle, id, true, 0) == status);
        Require(call(handle, id, true, 1) == status);
        Require(call(handle, id, true, 0x40) == status);
    }
    Require(Filled(report));
}

void RequireAnswers(int handle, int readStatus, int reportStatus) {
    RequireReadExt(handle, readStatus);
    RequireReport([](int h, std::uint8_t id, bool buffer, std::uint64_t size) {
        return scePadGetFeatureReport(h, id, buffer ? report.data() : nullptr, static_cast<std::size_t>(size));
    }, handle, reportStatus);
    RequireReport([](int h, std::uint8_t id, bool buffer, std::uint64_t size) {
        return scePadSetFeatureReport(h, id, buffer ? report.data() : nullptr, static_cast<std::size_t>(size));
    }, handle, reportStatus);
    RequireReport([](int h, std::uint8_t id, bool buffer, std::uint64_t size) {
        return scePadOutputReport(h, id, buffer ? report.data() : nullptr, size);
    }, handle, reportStatus);
}

}

int main() {
    for (int handle : {-1, 0, PAD_HANDLE_BASE, PAD_REMOTE_HANDLE, PAD_SPECIAL_HANDLE, 9999}) {
        RequireAnswers(handle, kInvalidHandle, PAD_OK);
    }

    Require(scePadInit_nid_postfix() == PAD_OK);
    const int standard = scePadOpen_nid_postfix(0x10000000, PAD_PORT_TYPE_STANDARD, 0, nullptr);
    Require(standard == PAD_HANDLE_BASE);
    const int special = scePadOpen_nid_postfix(0x10000000, PAD_PORT_TYPE_SPECIAL, 0, nullptr);
    Require(special == PAD_SPECIAL_HANDLE);
    const int remote = scePadOpen_nid_postfix(PAD_USER_ID_SYSTEM, PAD_PORT_TYPE_REMOTE, 0, nullptr);
    Require(remote == PAD_REMOTE_HANDLE);

    for (int handle : {standard, special, remote}) {
        RequireAnswers(handle, kNotPermitted, kNotPermitted);
    }
    for (int handle : {-1, 0, 9999, PAD_HANDLE_BASE + 1, PAD_SPECIAL_HANDLE + 1, 0x3710704}) {
        RequireAnswers(handle, kInvalidHandle, PAD_OK);
    }

    Require(scePadClose_nid_postfix(remote) == PAD_OK);
    Require(scePadClose_nid_postfix(special) == PAD_OK);
    Require(scePadClose_nid_postfix(standard) == PAD_OK);
    return 0;
}
