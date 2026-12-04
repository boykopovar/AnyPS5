#include "SceTypes.hpp"
#include "prx/libScePad/include/Pad.hpp"
#include "prx/libScePad/include/PadState.hpp"
#include <array>
#include <cerrno>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Require(bool condition) {
    if (!condition) std::abort();
}

template <typename TCall>
static bool Throws(TCall call) {
    try {
        call();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

int main() {
    std::array<PadData, 64> samples{};
    auto* const extSamples = reinterpret_cast<PadDataExtended*>(samples.data());

    Require(scePadReadExt(1, nullptr, 0) == PAD_ERROR_NOT_INITIALIZED);
    Require(scePadReadExt(12345, extSamples, 1) == PAD_ERROR_NOT_INITIALIZED);

    Require(scePadInit_nid_postfix() == PAD_OK);

    Require(scePadReadExt(12345, nullptr, 1) == PAD_ERROR_INVALID_ARG);
    Require(scePadReadExt(12345, extSamples, 0) == PAD_ERROR_INVALID_ARG);
    Require(scePadReadExt(12345, extSamples, -1) == PAD_ERROR_INVALID_ARG);
    Require(scePadReadExt(12345, extSamples, 65) == PAD_ERROR_INVALID_ARG);
    Require(scePadReadExt(12345, extSamples, INT_MIN) == PAD_ERROR_INVALID_ARG);
    Require(scePadReadExt(12345, extSamples, INT_MAX) == PAD_ERROR_INVALID_ARG);
    Require(scePadReadExt(0, extSamples, 1) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadReadExt(-1, extSamples, 1) == PAD_ERROR_INVALID_HANDLE);
    Require(scePadReadExt(12345, extSamples, 1) == PAD_ERROR_INVALID_HANDLE);

    const int handle = scePadOpen_nid_postfix(0x10000000, PAD_PORT_TYPE_STANDARD, 0, nullptr);
    Require(handle > 0);
    Require(scePadReadExt(handle, nullptr, 1) == PAD_ERROR_INVALID_ARG);
    Require(scePadReadExt(handle, extSamples, 0) == PAD_ERROR_INVALID_ARG);
    Require(scePadReadExt(handle, extSamples, 65) == PAD_ERROR_INVALID_ARG);

    const int initialRead = scePadReadExt(handle, extSamples, 1);
    Require(initialRead == 1);
    Require(samples[0].connected);
    Require(samples[0].left_stick_x == 0x80 && samples[0].left_stick_y == 0x80);
    Require(samples[0].right_stick_x == 0x80 && samples[0].right_stick_y == 0x80);
    Require(samples[0].extension_unit_data_data_length == 0);

    PadInputState first{};
    first.buttons = 0x4000;
    PadInputState second{};
    second.buttons = 0x8000;
    PadInputState third{};
    third.buttons = 0x1000;
    PadPublishInputForPort_nid_postfix(0, first);
    PadPublishInputForPort_nid_postfix(0, second);
    PadPublishInputForPort_nid_postfix(0, third);

    Require(scePadReadExt(handle, extSamples, 2) == 2);
    Require(samples[0].buttons == 0x4000);
    Require(samples[1].buttons == 0x8000);
    Require(scePadReadExt(handle, extSamples, 64) == 1);
    Require(samples[0].buttons == 0x1000);

    errno = 71;
    Require(scePadReadExt(handle, reinterpret_cast<PadDataExtended*>(0x10), 1) == PAD_ERROR_INVALID_ARG);
    Require(errno == 71);

#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t pageSize = info.dwPageSize;
    void* page = VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READONLY);
    Require(page != nullptr);
#else
    const long size = sysconf(_SC_PAGESIZE);
    Require(size > 0);
    const std::size_t pageSize = static_cast<std::size_t>(size);
    void* page = mmap(nullptr, pageSize, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(page != MAP_FAILED);
#endif
    errno = 73;
    Require(scePadReadExt(handle, static_cast<PadDataExtended*>(page), 1) == PAD_ERROR_INVALID_ARG);
    Require(errno == 73);
#ifdef _WIN32
    Require(VirtualFree(page, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(page, pageSize) == 0);
#endif

    const int special = scePadOpen_nid_postfix(200, PAD_PORT_TYPE_SPECIAL, 0, nullptr);
    Require(special > 0);
    Require(Throws([&] { scePadReadExt(special, extSamples, 1); }));
    Require(scePadClose_nid_postfix(special) == PAD_OK);

    const int remote = scePadOpen_nid_postfix(PAD_USER_ID_SYSTEM, PAD_PORT_TYPE_REMOTE, 0, nullptr);
    Require(remote > 0);
    Require(Throws([&] { scePadReadExt(remote, extSamples, 1); }));
    Require(scePadClose_nid_postfix(remote) == PAD_OK);

    Require(scePadClose_nid_postfix(handle) == PAD_OK);
    return 0;
}
