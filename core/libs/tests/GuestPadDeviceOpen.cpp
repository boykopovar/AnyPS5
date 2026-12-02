#include "SceTypes.hpp"
#include "prx/libScePad/include/Pad.hpp"
#include "prx/libScePad/include/PadState.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace {

constexpr int alreadyOpened = static_cast<int>(0x80920004);

void Require(bool value) {
    if (!value) {
        std::fprintf(stderr, "check failed\n");
        std::exit(1);
    }
}

template <typename Call> bool Throws(Call call) {
    try {
        call();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

}

int main() {
    Require(scePadDeviceOpen(1, PAD_PORT_TYPE_STANDARD, 0) == PAD_ERROR_NOT_INITIALIZED);
    Require(scePadInit_nid_postfix() == PAD_OK);
    for (std::uint64_t device = 1; device <= 24; ++device) {
        Require(Throws([device] { scePadDeviceOpen(device, PAD_PORT_TYPE_STANDARD, 0); }));
    }
    Require(scePadDeviceOpen(25, PAD_PORT_TYPE_STANDARD, 0) == alreadyOpened);
}
