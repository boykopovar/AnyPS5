#ifndef CORE_LIBS_PRX_LIBSCEVIDEOOUT_DUALSENSESTATUS_HPP
#define CORE_LIBS_PRX_LIBSCEVIDEOOUT_DUALSENSESTATUS_HPP

#include <cstddef>
#include <cstdint>

namespace DualSenseStatus {

struct TriggerStatus {
    bool microphoneMuted = false;
    std::uint8_t leftEffect = 0;
    std::uint8_t leftStatus = 0;
    std::uint8_t rightEffect = 0;
    std::uint8_t rightStatus = 0;
};

inline std::uint8_t ReleasedStatus(std::uint8_t effect, std::uint8_t status, std::uint8_t value) {
    const bool resistance = effect == 1 || effect == 4;
    return resistance && status == 1 && value == 0 ? 0 : status;
}

inline bool Parse(const std::uint8_t* report, std::size_t size, TriggerStatus& status) {
    if (report == nullptr || size == 0) return false;
    std::size_t state = 0;
    if (report[0] == 0x01 && size >= 64) state = 1;
    else if (report[0] == 0x31 && size >= 78) state = 2;
    else return false;
    status.microphoneMuted = (report[state + 53] & 0x04u) != 0;
    status.rightStatus = static_cast<std::uint8_t>(report[state + 41] >> 4u);
    status.leftStatus = static_cast<std::uint8_t>(report[state + 42] >> 4u);
    status.rightEffect = static_cast<std::uint8_t>(report[state + 47] & 0x0Fu);
    status.leftEffect = static_cast<std::uint8_t>(report[state + 47] >> 4u);
    status.leftStatus = ReleasedStatus(status.leftEffect, status.leftStatus, report[state + 4]);
    status.rightStatus = ReleasedStatus(status.rightEffect, status.rightStatus, report[state + 5]);
    return true;
}

}

#endif
