#include "prx/libSceNpSpeechToText/include/InventoryExports.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"

namespace {

constexpr int SCE_NP_STT_ERROR_INVALID_ARGUMENT = static_cast<int>(0x8193F003u);
constexpr std::uint32_t INITIALIZE_PARAM_VALUE = 0x20000;
constexpr int SCE_NP_STT_ERROR_NOT_INITIALIZED = static_cast<int>(0x8193F000);

}

extern "C" {

APS5_DUMMY_FUN

}

extern "C" {

int APS5_VABI sceNpSpeechToTextCreateContext() {
    return SCE_NP_STT_ERROR_NOT_INITIALIZED;
}

int APS5_VABI sceNpSpeechToTextDestroyContext() {
    return SCE_NP_STT_ERROR_NOT_INITIALIZED;
}

int APS5_VABI sceNpSpeechToTextGetEvent() {
    return SCE_NP_STT_ERROR_NOT_INITIALIZED;
}

int APS5_VABI sceNpSpeechToTextInitialize(const void* param) {
    if (param == nullptr) return SCE_NP_STT_ERROR_INVALID_ARGUMENT;
    std::uint8_t header[sizeof(std::uint32_t)];
    const int savedErrno = errno;
    bool copied = GuestCopyIn_nid_no_patch(header, param, sizeof(header));
    errno = savedErrno;
    if (!copied) GuestFault_nid_no_patch(__func__);
    std::uint32_t value;
    std::memcpy(&value, header, sizeof(value));
    if (value != INITIALIZE_PARAM_VALUE) return SCE_NP_STT_ERROR_INVALID_ARGUMENT;
    std::uint8_t tail[64 - sizeof(header)];
    copied = GuestCopyIn_nid_no_patch(tail, static_cast<const std::uint8_t*>(param) + sizeof(header), sizeof(tail));
    errno = savedErrno;
    if (!copied) GuestFault_nid_no_patch(__func__);
    for (std::size_t index = 0; index < sizeof(tail); ++index) {
        if (tail[index] != 0) return SCE_NP_STT_ERROR_INVALID_ARGUMENT;
    }
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceNpSpeechToTextStart() {
    return SCE_NP_STT_ERROR_NOT_INITIALIZED;
}

int APS5_VABI sceNpSpeechToTextStop() {
    return SCE_NP_STT_ERROR_NOT_INITIALIZED;
}

int APS5_VABI sceNpSpeechToTextTerminate() {
    return SCE_NP_STT_ERROR_NOT_INITIALIZED;
}

}
