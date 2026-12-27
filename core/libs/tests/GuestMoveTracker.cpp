#include "prx/libSceMoveTracker/include/Api.hpp"
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace {

void Require(bool value) { if (!value) std::abort(); }

template <typename TCall>
bool Faults(TCall call, const char* function) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        const char* message = error.what();
        return std::strstr(message, function) != nullptr && std::strstr(message, "faults on") != nullptr;
    }
    return false;
}

constexpr int kErrInvalidArg = static_cast<int>(0x80ef0003);
constexpr std::uint32_t kFill = 0xaaaaaaaau;

void CheckGetVersion() {
    errno = 71;
    Require(sceMoveTrackerGetVersion() == 2);
    Require(errno == 71);
    Require(sceMoveTrackerGetVersion() == 2);
}

void CheckInitValidation() {
    std::uint8_t memory[16]{};
    Require(sceMoveTrackerInit(nullptr, 1, 0, 0) == kErrInvalidArg);
    Require(sceMoveTrackerInit(memory, 0, 0, 0) == kErrInvalidArg);
    Require(sceMoveTrackerInit(memory, 1, 8, 0) == kErrInvalidArg);
    Require(sceMoveTrackerInit(memory, 1, 0, 8) == kErrInvalidArg);
    Require(sceMoveTrackerInit(nullptr, 0, 8, 8) == kErrInvalidArg);
    errno = 71;
    Require(sceMoveTrackerInit(reinterpret_cast<void*>(0x10), 1, 0, 0) == kErrInvalidArg);
    Require(errno == 71);
}

void CheckRecordStop() {
    errno = 71;
    Require(sceMoveTrackerRecordStop() == 0);
    Require(errno == 71);
    errno = 0;
    Require(sceMoveTrackerRecordStop() == 0);
    Require(errno == 0);
}

}

int main() {
    CheckGetVersion();
    CheckInitValidation();
    CheckRecordStop();
    std::array<std::uint32_t, 2> total{kFill, kFill};
    std::array<std::uint32_t, 2> processing{kFill, kFill};

    errno = 71;
    Require(sceMoveTrackerGetWorkingMemorySize(nullptr, nullptr) == kErrInvalidArg);
    Require(errno == 71);
    errno = 71;
    Require(Faults([&] { sceMoveTrackerGetWorkingMemorySize(reinterpret_cast<std::uint32_t*>(0x10), processing.data()); }, "sceMoveTrackerGetWorkingMemorySize"));
    Require(errno == 71 && processing[0] == kFill);
    errno = 71;
    Require(Faults([&] { sceMoveTrackerGetWorkingMemorySize(total.data(), reinterpret_cast<std::uint32_t*>(0x10)); }, "sceMoveTrackerGetWorkingMemorySize"));
    Require(errno == 71 && total[0] == 0xa00000);
    total[0] = kFill;
    errno = 71;
    Require(sceMoveTrackerGetWorkingMemorySize(total.data(), nullptr) == kErrInvalidArg);
    Require(errno == 71);
    errno = 71;
    Require(sceMoveTrackerGetWorkingMemorySize(nullptr, processing.data()) == kErrInvalidArg);
    Require(errno == 71);
    Require(total[0] == kFill && total[1] == kFill && processing[0] == kFill && processing[1] == kFill);

    errno = 71;
    Require(sceMoveTrackerGetWorkingMemorySize(total.data(), processing.data()) == 0);
    Require(errno == 71);
    Require(total[0] == 0xa00000 && processing[0] == 0x800000);
    Require(total[1] == kFill && processing[1] == kFill);
    return 0;
}
