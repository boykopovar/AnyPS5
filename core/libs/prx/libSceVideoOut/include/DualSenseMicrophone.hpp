#ifndef CORE_LIBS_PRX_LIBSCEVIDEOOUT_DUALSENSEMICROPHONE_HPP
#define CORE_LIBS_PRX_LIBSCEVIDEOOUT_DUALSENSEMICROPHONE_HPP

#include <array>
#include <cstdint>

namespace DualSenseMicrophone {

constexpr std::uint8_t MuteControl = 0x10;

constexpr std::array<std::uint8_t, 47> MuteEffect(bool muted) {
    std::array<std::uint8_t, 47> effect{};
    effect[1] = 0x01 | 0x02;
    effect[8] = muted ? 0x01 : 0x00;
    effect[9] = muted ? MuteControl : 0x00;
    return effect;
}

}

#endif
