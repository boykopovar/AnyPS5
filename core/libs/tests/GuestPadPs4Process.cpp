#include "ProcessParametersFixture.hpp"
#include "SceTypes.hpp"
#include "prx/libkernel_sys/libkernel_sys.hpp"
#include "prx/libScePad/include/Pad.hpp"
#include "prx/libScePad/include/PadState.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <string_view>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace {

constexpr int kInvalidColor = static_cast<int>(0x80920006);

void RequireAt(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "guest_pad_ps4_process: line %d\n", line);
    std::exit(EXIT_FAILURE);
}

#define Require(condition) RequireAt((condition), __LINE__)

void RequireTouch(int handle, std::uint16_t hostY, std::uint16_t guestY) {
    PadInputState input;
    input.touch[0] = {true, 1919, hostY, 0};
    input.touch[1] = {true, 7, hostY, 0};
    PadPublishInputForPort_nid_postfix(0, input);
    PadData data{};
    Require(scePadReadState(handle, &data) == PAD_OK);
    Require(data.touch_data_touch_num == 2);
    Require(data.touch_data_touch0_x == 1919 && data.touch_data_touch0_y == guestY);
    Require(data.touch_data_touch1_x == 7 && data.touch_data_touch1_y == guestY);
    PadData samples[64]{};
    const int count = scePadRead_nid_postfix(handle, samples, 64);
    Require(count > 0 && samples[count - 1].touch_data_touch0_y == guestY && samples[count - 1].touch_data_touch1_y == guestY);
}

void RequireLightBar(int handle, const PadLightBarParam& color, int result) {
    const PadLightBarParam before{40, 50, 60};
    Require(scePadSetLightBar(handle, &before) == PAD_OK);
    Require(scePadSetLightBar(handle, &color) == result);
    const PadLightBarParam& expected = result == PAD_OK ? color : before;
    std::uint32_t seen = 0xffffffff;
    PadOutputState output{};
    Require(PadFetchOutputForPort_nid_postfix(0, &seen, &output));
    Require(output.lightBarValid && output.lightBar[0] == expected.r && output.lightBar[1] == expected.g && output.lightBar[2] == expected.b);
}

void Check(bool ps4) {
    Require(ProcessParametersFixture::SetCompiledSdkVersion(0x01000000));
    Require(sceKernelIsPs4Process() == (ps4 ? 1 : 0));
    Require(scePadInit_nid_postfix() == PAD_OK);
    const int handle = scePadOpen_nid_postfix(0x10000000, PAD_PORT_TYPE_STANDARD, 0, nullptr);
    Require(handle > 0);

    PadControllerInformation info{};
    Require(scePadGetControllerInformation(handle, &info) == PAD_OK);
    Require(info.touchPadInfo.pixelDensity == 44.86f);
    Require(info.touchPadInfo.resolution.x == 1920 && info.touchPadInfo.resolution.y == (ps4 ? 942 : 1080));
    RequireTouch(handle, 0, 0);
    RequireTouch(handle, 540, ps4 ? 471 : 540);
    RequireTouch(handle, 1079, ps4 ? 941 : 1079);

    const int dark = ps4 ? kInvalidColor : PAD_OK;
    RequireLightBar(handle, {0, 0, 0}, dark);
    RequireLightBar(handle, {12, 12, 12}, dark);
    RequireLightBar(handle, {13, 0, 0}, PAD_OK);
    RequireLightBar(handle, {0, 13, 0}, PAD_OK);
    RequireLightBar(handle, {0, 0, 13}, PAD_OK);
    const PadLightBarParam black{};
    Require(scePadSetLightBar(handle + 1, &black) == PAD_ERROR_INVALID_HANDLE);

    for (int mode = 1; mode <= 5; ++mode) Require(scePadSetVibrationMode(handle, mode) == (ps4 || mode < 3 ? PAD_OK : PAD_ERROR_INVALID_ARG));
    Require(scePadSetVibrationMode(handle, 6) == PAD_ERROR_INVALID_ARG);
    Require(scePadClose_nid_postfix(handle) == PAD_OK);
}

void WritePs4ParamSfo(const std::filesystem::path& directory) {
    struct Entry {
        std::uint16_t key;
        std::uint16_t format;
        std::uint32_t length;
        std::uint32_t maximum;
        std::uint32_t offset;
    };
    const std::uint32_t header[5] = {0x46535000, 0x0101, 52, 72, 2};
    const Entry entries[2] = {{0, 0x0204, 8, 8, 0}, {6, 0x0204, 10, 12, 8}};
    std::filesystem::create_directories(directory / "app0" / "sce_sys");
    std::ofstream file(directory / "app0" / "sce_sys" / "param.sfo", std::ios::binary);
    file.write(reinterpret_cast<const char*>(header), sizeof(header));
    file.write(reinterpret_cast<const char*>(entries), sizeof(entries));
    file << std::string("TITLE\0TITLE_ID\0\0\0\0\0\0", 20)
         << std::string("Example\0", 8)
         << "CUSA00000"
         << std::string("\0\0\0", 3);
    Require(file.good());
}

}

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "ps4-child") {
        Check(true);
        return 0;
    }

    Check(false);

    const auto directory = std::filesystem::temp_directory_path() / ("pad-ps4-process-" + std::to_string(std::random_device{}()));
    WritePs4ParamSfo(directory);
#ifdef _WIN32
    std::wstring executable(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
    Require(length != 0 && length < executable.size());
    executable.resize(length);
    std::wstring command = L"\"" + executable + L"\" ps4-child";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION child{};
    Require(CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, directory.c_str(), &startup, &child) != 0);
    Require(WaitForSingleObject(child.hProcess, INFINITE) == WAIT_OBJECT_0);
    DWORD status = 1;
    Require(GetExitCodeProcess(child.hProcess, &status) != 0);
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
#else
    std::string executable = std::filesystem::absolute(argv[0]).string();
    std::string mode = "ps4-child";
    char* arguments[] = {executable.data(), mode.data(), nullptr};
    const auto previous = std::filesystem::current_path();
    std::filesystem::current_path(directory);
    pid_t child = 0;
    Require(::posix_spawn(&child, executable.c_str(), nullptr, nullptr, arguments, environ) == 0);
    int status = 0;
    Require(::waitpid(child, &status, 0) == child);
    std::filesystem::current_path(previous);
#endif
    std::filesystem::remove_all(directory);
    Require(status == 0);
    return 0;
}
