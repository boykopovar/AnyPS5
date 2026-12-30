#include "ProcessParametersFixture.hpp"
#include "SceTypes.hpp"
#include "prx/libScePad/include/Pad.hpp"
#include <cstdlib>
#include <initializer_list>

static void Require(bool value) { if (!value) std::abort(); }

int main() {
    for (int handle : {-1, 0, 1, 12345})
        for (int mode : {-1, 0, 1, 4})
            Require(scePadSetVibrationMode(handle, mode) == PAD_ERROR_NOT_INITIALIZED);

    Require(ProcessParametersFixture::SetCompiledSdkVersion(0x08000000));
    Require(scePadInit_nid_postfix() == PAD_OK);
    for (int handle : {-1, 0, 12345}) {
        Require(scePadSetVibrationMode(handle, -1) == PAD_ERROR_INVALID_ARG);
        Require(scePadSetVibrationMode(handle, 0) == PAD_ERROR_INVALID_ARG);
        for (int mode : {1, 2, 3, 4, 5})
            Require(scePadSetVibrationMode(handle, mode) == PAD_ERROR_INVALID_HANDLE);
        Require(scePadSetVibrationMode(handle, 6) == PAD_ERROR_INVALID_ARG);
    }

    const int handle = scePadOpen_nid_postfix(0x10000000, 0, 0, nullptr);
    Require(handle > 0);
    Require(scePadSetVibrationMode(handle, 0) == PAD_ERROR_INVALID_ARG);
    Require(scePadSetVibrationMode(handle, 1) == PAD_OK);
    Require(scePadSetVibrationMode(handle, 2) == PAD_OK);
    Require(scePadSetVibrationMode(handle, 3) == PAD_OK);
    Require(scePadSetVibrationMode(handle, 4) == PAD_OK);
    Require(scePadSetVibrationMode(handle, 5) == PAD_OK);
    Require(scePadSetVibrationMode(handle, 6) == PAD_ERROR_INVALID_ARG);

    struct Limit { std::uint32_t sdk; int highest; };
    for (const Limit limit : {Limit{0x02990001, 2}, Limit{0x03000000, 3}, Limit{0x07590001, 3}, Limit{0x08000000, 5}, Limit{0x13000000, 5}}) {
        Require(ProcessParametersFixture::SetCompiledSdkVersion(limit.sdk));
        for (int mode = 1; mode <= 6; ++mode) {
            const bool allowed = mode <= limit.highest;
            Require(scePadSetVibrationMode(handle, mode) == (allowed ? PAD_OK : PAD_ERROR_INVALID_ARG));
            Require(scePadSetVibrationMode(12345, mode) == (allowed ? PAD_ERROR_INVALID_HANDLE : PAD_ERROR_INVALID_ARG));
        }
    }
    Require(ProcessParametersFixture::SetCompiledSdkVersion(0x08000000));
    Require(scePadClose_nid_postfix(handle) == PAD_OK);
    Require(scePadSetVibrationMode(handle, 1) == PAD_ERROR_INVALID_HANDLE);

    const int special = scePadOpen_nid_postfix(0x10000000, PAD_PORT_TYPE_SPECIAL, 0, nullptr);
    Require(special > 0);
    Require(scePadSetVibrationMode(special, 1) == PAD_OK);
    Require(scePadSetVibrationMode(special, 4) == PAD_OK);
    Require(scePadSetVibrationMode(special, 6) == PAD_ERROR_INVALID_ARG);
    Require(scePadClose_nid_postfix(special) == PAD_OK);
    Require(scePadSetVibrationMode(special, 1) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadClose_nid_postfix(-1) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadClose_nid_postfix(0) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadClose_nid_postfix(12345) == PAD_ERROR_INVALID_HANDLE);
}
