#include "SceTypes.hpp"
#include "prx/libScePad/include/Pad.hpp"
#include "prx/libScePad/include/PadState.hpp"
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>

extern "C" int APS5_VABI libScePadUnknown_oARLr0ca9N8_nid_no_patch(int handle, std::uint8_t* out);

static void Require(bool value) { if (!value) std::abort(); }

int main() {
    int busType = -1;
    int jack = -1;
    PadContainerIdInformation container{};
    Require(scePadGetParticularMode() == PAD_ERROR_NOT_INITIALIZED);
    Require(scePadGetControllerBusType(1, &busType) == PAD_ERROR_NOT_INITIALIZED);
    Require(scePadGetControllerBusType(1, nullptr) == PAD_ERROR_NOT_INITIALIZED);
    Require(scePadGetJackState(1, &jack) == PAD_ERROR_NOT_INITIALIZED);
    Require(scePadIsControllerUpdateRequired(1) == PAD_ERROR_NOT_INITIALIZED);
    Require(scePadGetContainerIdInformation(1, &container) == PAD_ERROR_NOT_INITIALIZED);
    Require(busType == -1 && jack == -1);

    Require(scePadInit_nid_postfix() == PAD_OK);
    Require(scePadGetParticularMode() == 0);
    Require(scePadSetParticularMode(true) == PAD_OK);
    Require(scePadGetParticularMode() == 1);
    Require(scePadSetParticularMode(false) == PAD_OK);
    Require(scePadGetParticularMode() == 0);

    for (int handle : {-1, 0, 1, 12345}) {
        Require(scePadGetControllerBusType(handle, nullptr) == PAD_ERROR_INVALID_ARG);
        Require(scePadGetJackState(handle, nullptr) == PAD_ERROR_INVALID_ARG);
        Require(scePadGetContainerIdInformation(handle, nullptr) == PAD_ERROR_INVALID_ARG);
        Require(scePadGetControllerBusType(handle, &busType) == PAD_ERROR_INVALID_HANDLE);
        Require(scePadGetJackState(handle, &jack) == PAD_ERROR_INVALID_HANDLE);
        Require(scePadIsControllerUpdateRequired(handle) == PAD_ERROR_INVALID_HANDLE);
        Require(scePadGetContainerIdInformation(handle, &container) == PAD_ERROR_INVALID_HANDLE);
    }
    Require(busType == -1 && jack == -1 && container.size == 0);

    const int handle = scePadOpen_nid_postfix(0x10000000, PAD_PORT_TYPE_STANDARD, 0, nullptr);
    Require(handle > 0);
    Require(scePadGetControllerBusType(handle, nullptr) == PAD_ERROR_INVALID_ARG);
    errno = 71;
    Require(scePadGetControllerBusType(handle, reinterpret_cast<int*>(0x10)) == PAD_ERROR_INVALID_ARG);
    Require(errno == 71);
    alignas(16) int busBuffer[3] = {-1, -1, -1};
    Require(scePadGetControllerBusType(handle, &busBuffer[1]) == PAD_OK);
    Require(busBuffer[0] == -1 && busBuffer[1] == PAD_CONNECT_TYPE_BLUETOOTH && busBuffer[2] == -1);
    PadSetPortUsb_nid_postfix(0, true);
    Require(scePadGetControllerBusType(handle, &busBuffer[1]) == PAD_OK);
    Require(busBuffer[0] == -1 && busBuffer[1] == PAD_CONNECT_TYPE_USB && busBuffer[2] == -1);
    PadInfo padInfo{};
    Require(scePadGetInfo_nid_postfix(&padInfo) == PAD_OK && padInfo.padTypeInfo[0].connectType == PAD_CONNECT_TYPE_USB);
    PadSetPortUsb_nid_postfix(0, false);
    Require(scePadGetInfo_nid_postfix(&padInfo) == PAD_OK && padInfo.padTypeInfo[0].connectType == PAD_CONNECT_TYPE_BLUETOOTH);
    Require(scePadGetJackState(handle, nullptr) == PAD_ERROR_INVALID_ARG);
    errno = 71;
    Require(scePadGetJackState(handle, reinterpret_cast<int*>(0x10)) == PAD_ERROR_INVALID_ARG);
    Require(errno == 71);
    alignas(16) int jackBuffer[3] = {-1, -1, -1};
    Require(scePadGetJackState(handle, &jackBuffer[1]) == PAD_OK);
    Require(jackBuffer[0] == -1 && jackBuffer[1] == 0 && jackBuffer[2] == -1);
    Require(scePadIsControllerUpdateRequired(handle) == 0);
    std::memset(&container, 0x5a, sizeof(container));
    Require(scePadGetContainerIdInformation(handle, &container) == PAD_OK);
    Require(container.size == 0 && container.id[0] == '\0');
    for (size_t i = 1; i < sizeof(container.id); ++i) {
        Require(static_cast<unsigned char>(container.id[i]) == 0x5a);
    }
    errno = 71;
    Require(scePadGetContainerIdInformation(handle, reinterpret_cast<PadContainerIdInformation*>(0x10)) == PAD_ERROR_INVALID_ARG);
    Require(errno == 71);

    PadSetPortConnected_nid_postfix(0, false);
    Require(scePadGetControllerBusType(handle, &busType) == static_cast<int>(0x80920007));
    Require(scePadGetJackState(handle, &jack) == static_cast<int>(0x80920007));
    Require(scePadIsControllerUpdateRequired(handle) == static_cast<int>(0x80920007));
    Require(scePadGetContainerIdInformation(handle, &container) == static_cast<int>(0x80920007));
    PadSetPortConnected_nid_postfix(0, true);
    Require(scePadGetJackState(handle, &jack) == PAD_OK);

    Require(scePadClose_nid_postfix(handle) == PAD_OK);
    Require(scePadGetJackState(handle, &jack) == PAD_ERROR_INVALID_HANDLE);

    const int special = scePadOpen_nid_postfix(0x10000000, PAD_PORT_TYPE_SPECIAL, 0, nullptr);
    Require(special > 0);
    Require(scePadGetControllerBusType(special, &busType) == static_cast<int>(0x80920007));
    Require(scePadGetJackState(special, &jack) == static_cast<int>(0x80920007));
    Require(scePadIsControllerUpdateRequired(special) == static_cast<int>(0x80920007));
    Require(scePadGetContainerIdInformation(special, &container) == static_cast<int>(0x80920007));
    Require(scePadClose_nid_postfix(special) == PAD_OK);

    const int remote = scePadOpen_nid_postfix(PAD_USER_ID_SYSTEM, PAD_PORT_TYPE_REMOTE, 0, nullptr);
    Require(remote > 0);
    std::uint8_t unknownOut = 0x5A;
    Require(libScePadUnknown_oARLr0ca9N8_nid_no_patch(remote, &unknownOut) == PAD_ERROR_INVALID_HANDLE);
    Require(unknownOut == 0x5A);
    Require(scePadClose_nid_postfix(remote) == PAD_OK);
}
