#include "prx/libScePad/include/Pad.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <source_location>
#include <string>
#include <string_view>

namespace {

constexpr int kInvalidArg = static_cast<int>(0x80920001u);
constexpr int kInvalidHandle = static_cast<int>(0x80920003u);
constexpr int kAlreadyOpened = static_cast<int>(0x80920004u);
constexpr int kNotInitialized = static_cast<int>(0x80920005u);
constexpr int kNoHandle = static_cast<int>(0x80920008u);
constexpr int kInvalidUserId = static_cast<int>(0x809b0001u);
constexpr int kInvalidPortIndex = static_cast<int>(0x809b0003u);
constexpr int kUnknownUser = static_cast<int>(0x809b0081u);
constexpr int kUser = 0x10000000;
constexpr std::uintptr_t kUnmappedAddress = 0x10;
constexpr int kCallerErrno = 71;
constexpr std::uint32_t kVillageAttribute3 = 0x08460440u;
constexpr std::uint32_t kMirageAttribute3 = 0x00400000u;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "Pad VR port check failed at line %u\n", location.line());
    std::abort();
}

void EnterTitle(std::uint32_t attribute3, std::string_view name) {
    auto root = std::filesystem::temp_directory_path() / (std::string(name) + std::to_string(getpid_nid_postfix()));
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root / "app0" / "sce_sys");
    std::ofstream(root / "app0" / "sce_sys" / "param.json")
        << R"({"titleId":"PPSA99001","localizedParameters":{"en-US":{"titleName":"VR ports"}},"attribute3":)" << attribute3 << "}";
    std::filesystem::current_path(root);
}

std::array<std::uint8_t, 56> VrEffect(std::uint32_t mode, std::uint8_t first, std::uint8_t second) {
    std::array<std::uint8_t, 56> effect{};
    std::memcpy(effect.data(), &mode, sizeof(mode));
    effect[8] = first;
    effect[9] = second;
    return effect;
}

void ClosedGate() {
    EnterTitle(kMirageAttribute3, "guest_pad_vr_ports_closed_");
    Require(scePadInit_nid_postfix() == PAD_OK);
    for (const int type : {3, 4}) {
        for (const int user : {kUser, -1, 0x7ffffff0}) {
            for (const int index : {0, 1}) Require(scePadOpen_nid_postfix(user, type, index, nullptr) == kInvalidArg);
        }
        Require(scePadGetHandle(kUser, type, 0) == kNoHandle);
    }
    for (const int type : {1, 5}) Require(scePadOpen_nid_postfix(kUser, type, 0, nullptr) == kInvalidArg);
    Require(scePadOpen_nid_postfix(-1, PAD_PORT_TYPE_STANDARD, 0, nullptr) == kInvalidUserId);
}

void OpenGate() {
    EnterTitle(kVillageAttribute3, "guest_pad_vr_ports_open_");
    const auto validEffect = VrEffect(1, 3, 5);
    const auto invalidEffect = VrEffect(7, 0, 0);
    const auto effect = reinterpret_cast<const PadVrTriggerEffect*>(validEffect.data());
    const auto badEffect = reinterpret_cast<const PadVrTriggerEffect*>(invalidEffect.data());
    Require(scePadOpen_nid_postfix(kUser, 3, 0, nullptr) == kNotInitialized);
    Require(scePadGetHandle(kUser, 3, 0) == kNotInitialized);
    PadVrControllerData earlyState;
    Require(scePadVrControllerReadState(PAD_VR_HANDLE, &earlyState) == kNotInitialized);
    Require(scePadVrControllerSetTriggerEffect(PAD_VR_HANDLE, nullptr) == kInvalidArg);
    Require(scePadVrControllerSetTriggerEffect(PAD_VR_HANDLE, badEffect) == kInvalidArg);
    Require(scePadVrControllerSetTriggerEffect(PAD_VR_HANDLE, effect) == kNotInitialized);
    Require(scePadClose_nid_postfix(PAD_VR_HANDLE) == kNotInitialized);
    Require(scePadInit_nid_postfix() == PAD_OK);
    for (const int type : {3, 4}) {
        Require(scePadGetHandle(kUser, type, 0) == kNoHandle);
        Require(scePadOpen_nid_postfix(kUser, type, 1, nullptr) == kInvalidPortIndex);
        Require(scePadOpen_nid_postfix(-1, type, 0, nullptr) == kInvalidUserId);
        Require(scePadOpen_nid_postfix(kUser + PAD_MAX_CONTROLLERS, type, 0, nullptr) == kUnknownUser);
    }
    const int left = scePadOpen_nid_postfix(kUser, 3, 0, nullptr);
    const int right = scePadOpen_nid_postfix(kUser, 4, 0, nullptr);
    Require(left > 0 && right > 0 && left != right);
    Require(scePadOpen_nid_postfix(kUser, 3, 0, nullptr) == kAlreadyOpened);
    Require(scePadGetHandle(kUser, 3, 0) == left && scePadGetHandle(kUser, 4, 0) == right);
    Require(scePadGetHandle(kUser + 1, 3, 0) == kNoHandle);
    const int second = scePadOpen_nid_postfix(kUser + 1, 3, 0, nullptr);
    Require(second > 0 && second != left && second != right);
    const int standard = scePadOpen_nid_postfix(kUser, PAD_PORT_TYPE_STANDARD, 0, nullptr);
    Require(standard == PAD_HANDLE_BASE);
    Require(scePadVrControllerSetTriggerEffect(left, nullptr) == kInvalidArg);
    errno = kCallerErrno;
    Require(scePadVrControllerSetTriggerEffect(left, reinterpret_cast<const PadVrTriggerEffect*>(kUnmappedAddress)) == kInvalidArg);
    Require(errno == kCallerErrno);
    Require(scePadVrControllerSetTriggerEffect(left, effect) == PAD_OK);
    Require(scePadVrControllerSetTriggerEffect(right, effect) == PAD_OK);
    Require(scePadVrControllerSetTriggerEffect(standard, effect) == kInvalidHandle);
    Require(scePadVrControllerSetTriggerEffect(left, badEffect) == kInvalidArg);

    PadVrControllerData state;
    std::memset(&state, 0x5a, sizeof(state));
    Require(scePadVrControllerReadState(left, &state) == PAD_OK);
    Require(state.connected == 0 && state.connectedCount == 0 && state.stick[0] == 0x80 && state.stick[1] == 0x80);
    PadVrControllerDeviceInformation info;
    std::memset(&info, 0x5a, sizeof(info));
    Require(scePadVrControllerGetDeviceInformation(right, &info) == PAD_OK);
    const PadVrControllerDeviceInformation zero{};
    Require(std::memcmp(&info, &zero, sizeof(info)) == 0);

    Require(scePadClose_nid_postfix(left) == PAD_OK);
    Require(scePadVrControllerSetTriggerEffect(left, effect) == kInvalidHandle);
    Require(scePadGetHandle(kUser, 3, 0) == kNoHandle);
    Require(scePadGetHandle(kUser, 4, 0) == right);
    Require(scePadVrControllerReadState(left, &state) == kInvalidHandle);
    Require(scePadClose_nid_postfix(left) == kInvalidHandle);
    Require(scePadOpen_nid_postfix(kUser, 3, 0, nullptr) == left);
    Require(scePadGetHandle(kUser, PAD_PORT_TYPE_STANDARD, 0) == standard);
}

}

int main(int argc, char** argv) {
    const std::string_view mode = argc > 1 ? argv[1] : "";
    if (mode == "closed") ClosedGate();
    else if (mode == "open") OpenGate();
    else return 1;
    return 0;
}
